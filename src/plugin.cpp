#include <windows.h>
#include <bcrypt.h>

#include "rbr.hpp"
#include "upload.hpp"

#include <cmath>
#include <cstdio>
#include <utility>

namespace fs = std::filesystem;

namespace {
static_assert(sizeof(void*) == 4, "Build the RBR plugin for x86.");

// Reviewed against this installation's RBR SSE and RallySimFans DLL.
// RSF updates are rejected until its ABI profile is checked again.
constexpr char rbrHash[] = "5bb1b0c8f6719faecad63b0aafd7541089d1d1ff7a4c9bb68ed49bb53dc6f63b";
constexpr char rsfHash[] = "0b0213634ac222f25f86e166b0c4226c5f6513ae3d47d738057321a1aeb698f8";
constexpr uintptr_t rsfPluginTable = 0x002CE080;
constexpr uintptr_t rsfStageStarted = 0x001AA2B0;
constexpr uintptr_t rsfHandleResults = 0x001AA800;
constexpr uintptr_t rsfEventMode = 0x003D9D74;   // RSF interface integer query 9; Hotlap = 2.
constexpr uintptr_t rsfTrackId = 0x003DE0F8;     // RSF interface integer query 2.
constexpr uintptr_t rsfPenaltySeconds = 0x003DE094;
constexpr uintptr_t rbrReplaySave = 0x0009B030;  // Also used by RSF's replay save flow.
constexpr uintptr_t rbrReplayRecorder = 0x00493634;
constexpr uintptr_t rbrMap = 0x01260804;
constexpr uintptr_t rbrSlot = 0x01260808;
constexpr int hotlapRank = 2;
constexpr size_t stageStartedIndex = 6;
constexpr size_t resultsIndex = 7;
constexpr char pluginName[] = "Fastest-Attempt-Plugin";
constexpr wchar_t settingsSection[] = L"Fastest-Attempt-Plugin";

UploadState* state{};
uintptr_t rbr{};
uintptr_t rsf{};
RbrStageStarted originalStart{};
RbrHandleResults originalResults{};
std::atomic_bool attached{false};

struct Run {
    int track{};
    int car{};
    int slot{-1};
    std::string token;
};

// Start, finish and frontend input are delivered on RBR's game thread.
Run active;

int ReadInt(uintptr_t address) {
    return *reinterpret_cast<const volatile int*>(address);
}

fs::path Settings() {
    return state->root / L"Plugins" / L"Fastest-Attempt-Plugin.ini";
}

int CarId(int slot) {
    if (slot < 0 || slot > 7) return 0;
    wchar_t section[12]{};
    swprintf_s(section, L"Car%02d", slot);
    const auto file = state->root / L"Cars" / L"Cars.ini";
    return static_cast<int>(GetPrivateProfileIntW(section, L"RSFCarID", 0, file.c_str()));
}

void __fastcall OnStageStarted(void* self, void*, int map, const char* player, bool falseStart) {
    originalStart(self, map, player, falseStart);
    active = {};
    if (!attached.load() || !state->enabled.load() || ReadInt(rsf + rsfEventMode) != hotlapRank) return;
    try {
        const int slot = ReadInt(rbr + rbrSlot);
        const int track = ReadInt(rsf + rsfTrackId);
        const int car = CarId(slot);
        auto token = ReadDeviceToken(*state);
        if (token.empty()) {
            Log(*state, "Hotlap skipped: link your Telegram account and put Fastest-Attempt-Plugin.token in Plugins.");
        } else if (car > 0 && track > 0) {
            active = {track, car, slot, std::move(token)};
        } else {
            Log(*state, "Hotlap skipped: RSF car or track was unavailable at the start.");
        }
    } catch (...) {
        active = {};
    }
}

void Save(const Run& run, float seconds) {
    if (ReadInt(rsf + rsfEventMode) != hotlapRank || ReadInt(rsf + rsfTrackId) != run.track
        || ReadInt(rbr + rbrSlot) != run.slot || CarId(run.slot) != run.car
        || ReadDeviceToken(*state) != run.token) return;

    // RSF's penalty counter is carried separately from the RBR finish callback.
    const int penalty = ReadInt(rsf + rsfPenaltySeconds);
    const double total = static_cast<double>(seconds) + penalty;
    if (penalty < 0 || total > 86400.0) return;
    const auto time = static_cast<int>(std::llround(total * 1000));
    if (time <= 0) return;
    auto* recorder = *reinterpret_cast<void**>(rbr + rbrReplayRecorder);
    if (!recorder) return;

    unsigned random{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&random), sizeof(random),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return;
    char name[16]{};
    sprintf_s(name, "HU%08X", random);
    const auto file = state->root / L"Replays" / (std::string(name) + ".rpl");
    if (fs::exists(file) || fs::exists(state->outbox / (std::string(name) + ".job"))) return;
    const auto save = reinterpret_cast<RbrSaveReplay>(rbr + rbrReplaySave);
    // Call the game's entry point so RSF's existing replay hook writes the companion INI.
    const int saved = save(recorder, name, ReadInt(rbr + rbrMap), run.slot, 1);
    if (saved == 1 && Enqueue(*state, file, {run.car, run.track, time}, run.token)) {
        Log(*state, "Queued Hotlap Rank: car=" + std::to_string(run.car) + " track=" +
            std::to_string(run.track) + " time_ms=" + std::to_string(time));
    } else {
        Log(*state, "RSF replay capture failed; no upload was queued.");
    }
}

void __fastcall OnResults(void* self, void*, float split1, float split2, float finish,
    const char* player) {
    auto run = std::exchange(active, Run{});
    const bool hotlap = attached.load() && state->enabled.load() && run.track > 0
        && ReadInt(rsf + rsfEventMode) == hotlapRank && std::isfinite(finish) && finish > 0.0f;
    originalResults(self, split1, split2, finish, player);
    if (hotlap) {
        try { Save(run, finish); }
        catch (...) { Log(*state, "Hotlap replay could not be captured."); }
    }
}

bool InstallCallbacks() {
    const auto vtable = reinterpret_cast<void**>(rsf + rsfPluginTable);
    const auto start = reinterpret_cast<void*>(rsf + rsfStageStarted);
    const auto finish = reinterpret_cast<void*>(rsf + rsfHandleResults);
    if (vtable[stageStartedIndex] != start || vtable[resultsIndex] != finish) return false;

    DWORD previous{};
    if (!VirtualProtect(vtable + stageStartedIndex, 2 * sizeof(void*), PAGE_READWRITE, &previous)) return false;
    originalStart = reinterpret_cast<RbrStageStarted>(start);
    originalResults = reinterpret_cast<RbrHandleResults>(finish);
    InterlockedExchangePointer(vtable + stageStartedIndex, reinterpret_cast<void*>(&OnStageStarted));
    InterlockedExchangePointer(vtable + resultsIndex, reinterpret_cast<void*>(&OnResults));
    DWORD ignored{};
    VirtualProtect(vtable + stageStartedIndex, 2 * sizeof(void*), previous, &ignored);
    attached.store(true);
    return true;
}

DWORD WINAPI Worker(void*) {
    try {
        if (HashFile(state->executable) != rbrHash) {
            Log(*state, "Unsupported RBR SSE build. Capture is inactive.");
            return 0;
        }
        HMODULE module{};
        // RSFstub loads the game plugin during startup, independently of DLL scan order.
        while (state->running.load() && !module) {
            module = GetModuleHandleW(L"RallySimFans.hu.dll");
            if (!module) Sleep(250);
        }
        if (!module) return 0;
        wchar_t path[MAX_PATH]{};
        if (GetModuleFileNameW(module, path, MAX_PATH) >= MAX_PATH
            || HashFile(path) != rsfHash) {
            Log(*state, "Unsupported RSF build. Capture is inactive.");
            return 0;
        }
        rsf = reinterpret_cast<uintptr_t>(module);
        if (!InstallCallbacks()) {
            Log(*state, "RSF callbacks did not match. Capture is inactive.");
            return 0;
        }
        Log(*state, "RSF Hotlap Rank callbacks attached.");
        while (state->running.load()) {
            try { UploadPending(*state); }
            catch (...) { Log(*state, "Cannot read the local upload queue."); }
            Sleep(2500);
        }
    } catch (...) {
        Log(*state, "Plugin initialization failed.");
    }
    return 0;
}

class HotlapPlugin final : public RbrPlugin {
public:
    explicit HotlapPlugin(RbrGame* game) : game_(game) {}
    ~HotlapPlugin() override {
        state->enabled.store(false);
        state->running.store(false);
    }
    const char* GetName() override { return pluginName; }
    void DrawFrontEndPage() override {
        game_->SetFont(1);
        game_->SetMenuColor(4);
        game_->WriteText(50, 80, pluginName);
        game_->DrawSelection(45, 125, 420, 22);
        game_->SetMenuColor(3);
        game_->WriteText(55, 125, state->enabled.load() ? "Upload hotlaps: On" : "Upload hotlaps: Off");
    }
    void DrawResultsUI() override {}
    void HandleFrontEndEvents(char, bool, bool, bool left, bool right, bool select) override {
        if (!left && !right && !select) return;
        const bool enabled = !state->enabled.load();
        if (!WritePrivateProfileStringW(settingsSection, L"Enabled",
            enabled ? L"1" : L"0", Settings().c_str())) {
            Log(*state, "Cannot save the toggle in Fastest-Attempt-Plugin.ini.");
            return;
        }
        state->enabled.store(enabled);
        active = {};
    }
    void TickFrontEndPage(float) override {}
    void StageStarted(int, const char*, bool) override {}
    void HandleResults(float, float, float, const char*) override {}
    void CheckPoint(float, int, const char*) override {}

private:
    RbrGame* game_;
};
}

extern "C" RbrPlugin* __cdecl RBR_CreatePlugin(RbrGame* game) {
    if (!game) return nullptr;
    try {
        const auto executable = GetModuleHandleW(nullptr);
        wchar_t path[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(executable, path, MAX_PATH);
        if (length == 0 || length >= MAX_PATH) return nullptr;
        rbr = reinterpret_cast<uintptr_t>(executable);
        state = new UploadState;
        state->executable = fs::path(path);
        state->root = state->executable.parent_path();
        state->outbox = state->root / L"Plugins" / L"Fastest-Attempt-Plugin-outbox";
        fs::create_directories(state->outbox);
        const auto settings = Settings();
        const auto previous = GetPrivateProfileIntW(L"HotlapUploader", L"Enabled", 0, settings.c_str());
        state->enabled.store(GetPrivateProfileIntW(settingsSection, L"Enabled",
            static_cast<int>(previous), settings.c_str()) == 1);

        // The vtable callbacks remain valid until RBR exits, even on frontend destruction.
        HMODULE pin{};
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&RBR_CreatePlugin), &pin)) return nullptr;
        const auto thread = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
        if (thread) CloseHandle(thread);
        else Log(*state, "Cannot start the upload worker.");
        return new HotlapPlugin(game);
    } catch (...) {
        return nullptr;
    }
}
