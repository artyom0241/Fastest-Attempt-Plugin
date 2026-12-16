#pragma once

#include <atomic>
#include <filesystem>
#include <string>

struct UploadState {
    std::filesystem::path root;
    std::filesystem::path executable;
    std::filesystem::path outbox;
    std::string driverId;
    std::atomic_bool enabled{true};
    std::atomic_bool running{true};
};

struct Result {
    int car;
    int track;
    int timeMs;
    std::string driverName;
};

std::string HashFile(const std::filesystem::path& file);
std::string LoadDriverId(const std::filesystem::path& settings, const wchar_t* section);
void Log(const UploadState& state, const std::string& message);
bool Enqueue(const UploadState& state, const std::filesystem::path& replay, const Result& result);
void UploadPending(const UploadState& state);
