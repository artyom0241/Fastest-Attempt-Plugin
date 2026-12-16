#include "upload.hpp"

#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <array>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <string_view>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace {
constexpr wchar_t defaultEndpoint[] = L"http://localhost:3000/api/hotlap";
constexpr size_t maxReplay = 20 * 1024 * 1024;
constexpr size_t maxIni = 64 * 1024;
constexpr char hex[] = "0123456789abcdef";

std::vector<char> ReadFileBytes(const fs::path& path, size_t maximum) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const auto length = stream.tellg();
    if (length <= 0 || static_cast<std::uintmax_t>(length) > maximum) return {};
    std::vector<char> bytes(static_cast<size_t>(length));
    return stream.seekg(0).read(bytes.data(), length) ? std::move(bytes) : std::vector<char>{};
}

std::string Hash(const char* bytes, size_t length) {
    BCRYPT_ALG_HANDLE algorithm{};
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return {};
    std::array<unsigned char, 32> hash{};
    const auto status = BCryptHash(algorithm, nullptr, 0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(bytes)), static_cast<ULONG>(length),
        hash.data(), static_cast<ULONG>(hash.size()));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    if (status < 0) return {};
    std::string encoded;
    for (const auto byte : hash) {
        encoded += hex[byte >> 4];
        encoded += hex[byte & 15];
    }
    return encoded;
}

std::string GenerateDriverId() {
    std::array<unsigned char, 16> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()),
        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return {};
    std::string id;
    for (const auto byte : bytes) {
        id += hex[byte >> 4];
        id += hex[byte & 15];
    }
    return id;
}

class InternetHandle {
public:
    explicit InternetHandle(HINTERNET value) : value_(value) {}
    ~InternetHandle() { if (value_) WinHttpCloseHandle(value_); }
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
    operator HINTERNET() const { return value_; }

private:
    HINTERNET value_;
};

DWORD Send(const UploadState& state, const Result& result, bool check, std::vector<char>& body,
    const std::wstring& contentType = L"") {
    const auto& endpoint = state.endpoint;
    auto route = endpoint.path;
    if (check) route += route == L"/" ? L"check" : L"/check";

    const InternetHandle session(WinHttpOpen(L"Fastest-Attempt-Plugin/1",
        WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr, 0));
    if (!session || !WinHttpSetTimeouts(session, 2000, 2000, 5000, 5000)) return 0;
    const InternetHandle connection(WinHttpConnect(session, endpoint.host.c_str(), endpoint.port, 0));
    if (!connection) return 0;
    const DWORD flags = endpoint.secure ? WINHTTP_FLAG_SECURE : 0;
    const InternetHandle request(WinHttpOpenRequest(connection, L"POST", route.c_str(),
        nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!request) return 0;
    DWORD disable = WINHTTP_DISABLE_REDIRECTS;
    if (!WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable))) return 0;

    std::wstring headers = L"X-RBR-Driver-ID: " + std::wstring(state.driverId.begin(), state.driverId.end()) + L"\r\n";
    headers += L"X-RSF-Car-ID: " + std::to_wstring(result.car) + L"\r\n";
    headers += L"X-RSF-Track-ID: " + std::to_wstring(result.track) + L"\r\n";
    if (check) headers += L"X-RSF-Time-Ms: " + std::to_wstring(result.timeMs) + L"\r\n";
    if (!contentType.empty()) headers += L"Content-Type: " + contentType + L"\r\n";

    const auto size = static_cast<DWORD>(body.size());
    if (!WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
        body.empty() ? nullptr : body.data(), size, size, 0)) return 0;
    if (!WinHttpReceiveResponse(request, nullptr)) return 0;
    DWORD status{}, statusSize = sizeof(status);
    return WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) ? status : 0;
}

void Append(std::vector<char>& dest, const std::string& value) {
    dest.insert(dest.end(), value.begin(), value.end());
}

DWORD Submit(const UploadState& state, const fs::path& base, const Result& result) {
    std::vector<char> body;
    const DWORD check = Send(state, result, true, body);
    if (check != 200 || !state.enabled.load()) return check == 200 ? 0 : check;
    fs::path file = base;
    const auto replay = ReadFileBytes(file.replace_extension(L".rpl"), maxReplay);
    const auto ini = ReadFileBytes(file.replace_extension(L".ini"), maxIni);
    if (replay.size() < 36 || ini.empty()) return 400;

    // A fresh boundary keeps the binary content independent of multipart framing.
    std::array<char, 32> random{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(random.data()),
        static_cast<ULONG>(random.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) return 0;
    const std::string boundary = "Hotlap-" + Hash(random.data(), random.size());
    body.reserve(replay.size() + ini.size() + 1024);
    Append(body, "--" + boundary + "\r\nContent-Disposition: form-data; name=\"time_ms\"\r\n\r\n"
        + std::to_string(result.timeMs) + "\r\n");
    Append(body, "--" + boundary + "\r\nContent-Disposition: form-data; name=\"driver_name\"\r\n\r\n"
        + result.driverName + "\r\n");
    Append(body, "--" + boundary + "\r\nContent-Disposition: form-data; name=\"replay\"; "
        "filename=\"hotlap.rpl\"\r\nContent-Type: application/octet-stream\r\n\r\n");
    body.insert(body.end(), replay.begin(), replay.end());
    Append(body, "\r\n--" + boundary + "\r\nContent-Disposition: form-data; name=\"replay_ini\"; "
        "filename=\"hotlap.ini\"\r\nContent-Type: application/octet-stream\r\n\r\n");
    body.insert(body.end(), ini.begin(), ini.end());
    Append(body, "\r\n--" + boundary + "--\r\n");
    if (!state.enabled.load()) return 0;
    return Send(state, result, false, body,
        L"multipart/form-data; boundary=" + std::wstring(boundary.begin(), boundary.end()));
}
}

std::string HashFile(const fs::path& file) {
    const auto bytes = ReadFileBytes(file, 64 * 1024 * 1024);
    return bytes.empty() ? std::string{} : Hash(bytes.data(), bytes.size());
}

UploadEndpoint LoadEndpoint(const fs::path& settings, const wchar_t* section) {
    constexpr wchar_t absent[] = L"\x01";
    wchar_t saved[2049]{};
    const auto length = GetPrivateProfileStringW(section, L"Endpoint", absent, saved,
        static_cast<DWORD>(std::size(saved)), settings.c_str());
    if (length == std::size(saved) - 1) return {};

    std::wstring_view value(saved, length);
    if (value == absent) {
        if (!WritePrivateProfileStringW(section, L"Endpoint", defaultEndpoint, settings.c_str())) return {};
        value = defaultEndpoint;
    }
    if (value.empty() || value.find_first_of(L" \t\r\n\\?#") != std::wstring_view::npos) return {};

    URL_COMPONENTSW url{};
    url.dwStructSize = sizeof(url);
    url.dwHostNameLength = static_cast<DWORD>(-1);
    url.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(value.data(), static_cast<DWORD>(value.size()), ICU_REJECT_USERPWD, &url)
        || !url.dwHostNameLength || !url.dwUrlPathLength || !url.nPort
        || (url.nScheme != INTERNET_SCHEME_HTTP && url.nScheme != INTERNET_SCHEME_HTTPS)) return {};

    std::wstring route(url.lpszUrlPath, url.dwUrlPathLength);
    while (route.size() > 1 && route.back() == L'/') route.pop_back();
    return {std::wstring(url.lpszHostName, url.dwHostNameLength), std::move(route),
        url.nPort, url.nScheme == INTERNET_SCHEME_HTTPS};
}

std::string LoadDriverId(const fs::path& settings, const wchar_t* section) {
    wchar_t saved[34]{};
    if (GetPrivateProfileStringW(section, L"DriverId", L"", saved,
        static_cast<DWORD>(std::size(saved)), settings.c_str()) == 32
        && std::wstring(saved).find_first_not_of(L"0123456789abcdef") == std::wstring::npos) {
        std::string id;
        for (size_t i = 0; i < 32; ++i) id += static_cast<char>(saved[i]);
        return id;
    }
    const auto id = GenerateDriverId();
    if (id.empty()) return {};
    const std::wstring value(id.begin(), id.end());
    return WritePrivateProfileStringW(section, L"DriverId", value.c_str(), settings.c_str()) ? id : std::string{};
}

void Log(const UploadState& state, const std::string& message) {
    static std::mutex mutex;
    const std::lock_guard lock(mutex);
    SYSTEMTIME local{};
    GetLocalTime(&local);
    std::ofstream file(state.root / L"Plugins" / L"Fastest-Attempt-Plugin.log", std::ios::app);
    file << local.wYear << '-' << local.wMonth << '-' << local.wDay
         << ' ' << local.wHour << ':' << local.wMinute << ':' << local.wSecond
         << "  " << message << '\n';
}

bool Enqueue(const UploadState& state, const fs::path& replay, const Result& result) {
    fs::path ini = replay;
    ini.replace_extension(L".ini");
    std::error_code error;
    if (!fs::is_regular_file(replay, error) || !fs::is_regular_file(ini, error)) return false;
    if (state.driverId.empty()) return false;

    auto job = state.outbox / replay.filename();
    const auto pendingReplay = job;
    const auto pendingIni = job.replace_extension(L".ini");
    job.replace_extension(L".job");
    auto temp = job;
    temp.replace_extension(L".tmp");
    fs::copy_file(replay, pendingReplay, error);
    if (!error) fs::copy_file(ini, pendingIni, error);
    if (!error) {
        std::ofstream stream(temp);
        stream << state.driverId << ' ' << result.car << ' ' << result.track << ' '
               << result.timeMs << ' ' << std::quoted(result.driverName) << '\n';
        stream.close();
        if (stream && MoveFileExW(temp.c_str(), job.c_str(), MOVEFILE_WRITE_THROUGH)) {
            fs::remove(replay, error);
            fs::remove(ini, error);
            return true;
        }
    }
    fs::remove(temp, error);
    fs::remove(pendingReplay, error);
    fs::remove(pendingIni, error);
    return false;
}

void UploadPending(const UploadState& state) {
    if (!state.enabled.load() || state.driverId.empty() || state.endpoint.host.empty()) return;
    std::error_code error;
    for (const auto& item : fs::directory_iterator(state.outbox, error)) {
        if (!state.enabled.load() || !state.running.load()) return;
        if (item.path().extension() != L".job") continue;
        Result result{};
        std::string owner;
        {
            std::ifstream job(item.path());
            if (!(job >> owner >> result.car >> result.track >> result.timeMs
                >> std::quoted(result.driverName))) continue;
        }
        if (owner != state.driverId) continue;
        const auto status = Submit(state, item.path(), result);
        if (status == 201 || status == 409) {
            Log(state, status == 201 ? "Personal best uploaded." : "Result skipped: existing best is faster or equal.");
            if (!fs::remove(item.path(), error)) continue;
            auto file = item.path();
            fs::remove(file.replace_extension(L".rpl"), error);
            fs::remove(file.replace_extension(L".ini"), error);
        } else if (status == 400 || status == 413 || status == 415 || status == 422) {
            Log(state, "Result held for review, HTTP " + std::to_string(status));
            auto held = item.path();
            fs::rename(item.path(), held.replace_extension(L".held"), error);
        } else {
            // Leave the record on disk on disconnect or server failure.
            return;
        }
    }
}
