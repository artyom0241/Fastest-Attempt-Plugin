#pragma once

#include <atomic>
#include <filesystem>
#include <string>

struct UploadState {
    std::filesystem::path root;
    std::filesystem::path executable;
    std::filesystem::path outbox;
    std::atomic_bool enabled{false};
    std::atomic_bool running{true};
};

struct Result {
    int car;
    int track;
    int timeMs;
};

std::string HashFile(const std::filesystem::path& file);
std::string ReadDeviceToken(const UploadState& state);
void Log(const UploadState& state, const std::string& message);
bool Enqueue(const UploadState& state, const std::filesystem::path& replay, Result result,
    const std::string& token);
void UploadPending(const UploadState& state);
