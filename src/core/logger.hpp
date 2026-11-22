#pragma once

#ifndef SPDLOG_ACTIVE_LEVEL
#define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE
#endif

#include <spdlog/spdlog.h>

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace rb {

enum class LogLevel : uint8_t {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
    Critical = 5,
    Off = 6
};

// Initializes a lock-free/non-blocking asynchronous rotating file logger under <logsDir>/racingbuddy.log.
// Default runtime level is Info, while all 6 severity levels are compiled and dynamically switchable.
void InitializeAsyncLogger(const std::filesystem::path& logsDir, LogLevel initialLevel = LogLevel::Info);
void ShutdownAsyncLogger();
void FlushAsyncLogger();

void SetLogLevel(LogLevel level);
[[nodiscard]] LogLevel GetLogLevel() noexcept;
[[nodiscard]] LogLevel ParseLogLevel(std::string_view text, LogLevel fallback = LogLevel::Info) noexcept;
[[nodiscard]] const char* FormatLogLevelName(LogLevel level) noexcept;
[[nodiscard]] std::filesystem::path ActiveLogFilePath();

} // namespace rb

#define RB_LOG_TRACE(...)    SPDLOG_TRACE(__VA_ARGS__)
#define RB_LOG_DEBUG(...)    SPDLOG_DEBUG(__VA_ARGS__)
#define RB_LOG_INFO(...)     SPDLOG_INFO(__VA_ARGS__)
#define RB_LOG_WARN(...)     SPDLOG_WARN(__VA_ARGS__)
#define RB_LOG_ERROR(...)    SPDLOG_ERROR(__VA_ARGS__)
#define RB_LOG_CRITICAL(...) SPDLOG_CRITICAL(__VA_ARGS__)
