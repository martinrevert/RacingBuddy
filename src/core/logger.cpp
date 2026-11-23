#include "core/logger.hpp"

#include <spdlog/async.h>
#include <spdlog/sinks/null_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>

namespace rb {
namespace {

std::mutex g_loggerMutex;
std::shared_ptr<spdlog::logger> g_asyncLogger;
std::filesystem::path g_activeLogFile;
std::atomic<LogLevel> g_currentLevel{LogLevel::Info};

[[nodiscard]] spdlog::level::level_enum ToSpdlogLevel(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:    return spdlog::level::trace;
        case LogLevel::Debug:    return spdlog::level::debug;
        case LogLevel::Info:     return spdlog::level::info;
        case LogLevel::Warn:     return spdlog::level::warn;
        case LogLevel::Error:    return spdlog::level::err;
        case LogLevel::Critical: return spdlog::level::critical;
        case LogLevel::Off:      return spdlog::level::off;
    }
    return spdlog::level::info;
}

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

} // namespace

void InitializeAsyncLogger(const std::filesystem::path& logsDir, LogLevel initialLevel) {
    std::lock_guard<std::mutex> lock(g_loggerMutex);

    std::error_code ec;
    if (!logsDir.empty()) {
        std::filesystem::create_directories(logsDir, ec);
    }

    const std::filesystem::path logFile = logsDir.empty()
                                              ? std::filesystem::path("racingbuddy.log")
                                              : (logsDir / "racingbuddy.log");
    g_activeLogFile = logFile;

    if (!spdlog::thread_pool()) {
        spdlog::init_thread_pool(8192, 1);
    }

    // 5 MB per rotating log file, keep up to 5 files (25 MB max footprint in %LOCALAPPDATA%\RacingBuddy\logs)
    constexpr std::size_t kMaxFileSizeBytes = 5ULL * 1024ULL * 1024ULL;
    constexpr std::size_t kMaxFiles = 5;

    auto fileSink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        logFile.string(), kMaxFileSizeBytes, kMaxFiles);

    // Always drop/overwrite oldest if queue fills so caller threads never block (AGENTS.md real-time safety)
    auto logger = std::make_shared<spdlog::async_logger>(
        "racingbuddy",
        fileSink,
        spdlog::thread_pool(),
        spdlog::async_overflow_policy::overrun_oldest);

    logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [tid %t] [%s:%#] %v");
    const auto spdLevel = ToSpdlogLevel(initialLevel);
    logger->set_level(spdLevel);
    logger->flush_on(spdlog::level::warn);

    spdlog::set_default_logger(logger);
    spdlog::set_level(spdLevel);
    spdlog::flush_every(std::chrono::seconds(2));

    g_asyncLogger = std::move(logger);
    g_currentLevel.store(initialLevel, std::memory_order_release);
}

void ShutdownAsyncLogger() {
    std::lock_guard<std::mutex> lock(g_loggerMutex);
    if (g_asyncLogger) {
        g_asyncLogger->flush();
        g_asyncLogger.reset();
    }
    spdlog::shutdown();
    auto fallback = std::make_shared<spdlog::logger>("", std::make_shared<spdlog::sinks::null_sink_mt>());
    fallback->set_level(spdlog::level::off);
    spdlog::set_default_logger(std::move(fallback));
}

void FlushAsyncLogger() {
    std::lock_guard<std::mutex> lock(g_loggerMutex);
    if (g_asyncLogger) {
        g_asyncLogger->flush();
    }
}

void SetLogLevel(LogLevel level) {
    std::lock_guard<std::mutex> lock(g_loggerMutex);
    g_currentLevel.store(level, std::memory_order_release);
    const auto spdLevel = ToSpdlogLevel(level);
    spdlog::set_level(spdLevel);
    if (g_asyncLogger) {
        g_asyncLogger->set_level(spdLevel);
    }
}

LogLevel GetLogLevel() noexcept {
    return g_currentLevel.load(std::memory_order_acquire);
}

LogLevel ParseLogLevel(std::string_view text, LogLevel fallback) noexcept {
    const std::string lower = ToLowerAscii(text);
    if (lower == "trace") return LogLevel::Trace;
    if (lower == "debug") return LogLevel::Debug;
    if (lower == "info") return LogLevel::Info;
    if (lower == "warn" || lower == "warning") return LogLevel::Warn;
    if (lower == "error" || lower == "err") return LogLevel::Error;
    if (lower == "critical" || lower == "fatal") return LogLevel::Critical;
    if (lower == "off") return LogLevel::Off;
    return fallback;
}

const char* FormatLogLevelName(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:    return "trace";
        case LogLevel::Debug:    return "debug";
        case LogLevel::Info:     return "info";
        case LogLevel::Warn:     return "warn";
        case LogLevel::Error:    return "error";
        case LogLevel::Critical: return "critical";
        case LogLevel::Off:      return "off";
    }
    return "info";
}

std::filesystem::path ActiveLogFilePath() {
    std::lock_guard<std::mutex> lock(g_loggerMutex);
    return g_activeLogFile;
}

} // namespace rb
