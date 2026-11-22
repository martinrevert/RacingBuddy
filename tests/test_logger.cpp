#include "core/logger.hpp"

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

TEST_CASE("LogLevel parsing and formatting cover all severity levels", "[logging]") {
    REQUIRE(rb::ParseLogLevel("trace") == rb::LogLevel::Trace);
    REQUIRE(rb::ParseLogLevel("DEBUG") == rb::LogLevel::Debug);
    REQUIRE(rb::ParseLogLevel("Info") == rb::LogLevel::Info);
    REQUIRE(rb::ParseLogLevel("warn") == rb::LogLevel::Warn);
    REQUIRE(rb::ParseLogLevel("warning") == rb::LogLevel::Warn);
    REQUIRE(rb::ParseLogLevel("error") == rb::LogLevel::Error);
    REQUIRE(rb::ParseLogLevel("err") == rb::LogLevel::Error);
    REQUIRE(rb::ParseLogLevel("critical") == rb::LogLevel::Critical);
    REQUIRE(rb::ParseLogLevel("off") == rb::LogLevel::Off);
    REQUIRE(rb::ParseLogLevel("invalid", rb::LogLevel::Info) == rb::LogLevel::Info);

    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Trace)) == "trace");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Debug)) == "debug");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Info)) == "info");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Warn)) == "warn");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Error)) == "error");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Critical)) == "critical");
    REQUIRE(std::string(rb::FormatLogLevelName(rb::LogLevel::Off)) == "off");
}

TEST_CASE("Async file logger defaults to INFO and supports all 6 log levels on disk", "[logging]") {
    const auto logsDir = std::filesystem::temp_directory_path() / "rb_async_logs_test" / "logs";
    std::error_code ec;
    std::filesystem::remove_all(logsDir.parent_path(), ec);

    rb::InitializeAsyncLogger(logsDir, rb::LogLevel::Info);
    REQUIRE(rb::GetLogLevel() == rb::LogLevel::Info);
    REQUIRE(rb::ActiveLogFilePath() == (logsDir / "racingbuddy.log"));

    RB_LOG_TRACE("trace-hidden-at-info");
    RB_LOG_DEBUG("debug-hidden-at-info");
    RB_LOG_INFO("info-visible-default");
    RB_LOG_WARN("warn-visible-default");

    rb::SetLogLevel(rb::LogLevel::Trace);
    REQUIRE(rb::GetLogLevel() == rb::LogLevel::Trace);

    RB_LOG_TRACE("trace-visible-now");
    RB_LOG_DEBUG("debug-visible-now");
    RB_LOG_INFO("info-visible-now");
    RB_LOG_WARN("warn-visible-now");
    RB_LOG_ERROR("error-visible-now");
    RB_LOG_CRITICAL("critical-visible-now");

    rb::ShutdownAsyncLogger();

    const auto logFile = logsDir / "racingbuddy.log";
    REQUIRE(std::filesystem::exists(logFile));

    std::ifstream in(logFile, std::ios::binary);
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string text = ss.str();

    std::filesystem::remove_all(logsDir.parent_path(), ec);

    REQUIRE(text.find("trace-hidden-at-info") == std::string::npos);
    REQUIRE(text.find("debug-hidden-at-info") == std::string::npos);
    REQUIRE(text.find("info-visible-default") != std::string::npos);
    REQUIRE(text.find("warn-visible-default") != std::string::npos);

    REQUIRE(text.find("trace-visible-now") != std::string::npos);
    REQUIRE(text.find("debug-visible-now") != std::string::npos);
    REQUIRE(text.find("info-visible-now") != std::string::npos);
    REQUIRE(text.find("warn-visible-now") != std::string::npos);
    REQUIRE(text.find("error-visible-now") != std::string::npos);
    REQUIRE(text.find("critical-visible-now") != std::string::npos);
}
