#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

struct UploadEndpoint {
    std::wstring host;
    std::wstring path;
    std::uint16_t port{};
    bool secure{};
};

struct UploadState {
    std::filesystem::path root;
    std::filesystem::path executable;
    std::filesystem::path outbox;
    UploadEndpoint endpoint;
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
UploadEndpoint LoadEndpoint(const std::filesystem::path& settings, const wchar_t* section);
std::string LoadDriverId(const std::filesystem::path& settings, const wchar_t* section);
void Log(const UploadState& state, const std::string& message);
bool Enqueue(const UploadState& state, const std::filesystem::path& replay, const Result& result);
void UploadPending(const UploadState& state);
