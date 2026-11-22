#include "core/result.hpp"
#include "core/telemetry_types.hpp"
#include "core/version.hpp"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <regex>
#include <string>

TEST_CASE("SemVer metadata is valid", "[phase0][version]") {
    const std::string version(rb::kVersionString);
    const std::regex semverPattern(R"(^\d+\.\d+\.\d+$)");
    REQUIRE(std::regex_match(version, semverPattern));
    REQUIRE(rb::kAppName == "RacingBuddy");
}

TEST_CASE("Result<T, E> zero-exception value and error semantics", "[phase0][result]") {
    const rb::Result<int> okResult(42);
    REQUIRE(okResult.has_value());
    REQUIRE(static_cast<bool>(okResult));
    REQUIRE(okResult.value() == 42);
    REQUIRE(okResult.value_or(0) == 42);

    const rb::Result<int> errResult(rb::ErrorCode::GuardrailViolation);
    REQUIRE_FALSE(errResult.has_value());
    REQUIRE_FALSE(static_cast<bool>(errResult));
    REQUIRE(errResult.error() == rb::ErrorCode::GuardrailViolation);
    REQUIRE(errResult.value_or(99) == 99);

    const rb::Result<void> okVoid = rb::Result<void>::Ok();
    REQUIRE(okVoid.has_value());

    const rb::Result<void> errVoid(rb::ErrorCode::Timeout);
    REQUIRE_FALSE(errVoid.has_value());
    REQUIRE(errVoid.error() == rb::ErrorCode::Timeout);
}

TEST_CASE("Telemetry structures satisfy lock-free alignment and GR86 invariants", "[phase0][gr86]") {
    REQUIRE(alignof(rb::TelemetrySnapshot) == 64);
    REQUIRE(std::is_trivially_copyable_v<rb::TelemetrySnapshot>);
    REQUIRE(std::is_trivially_copyable_v<rb::TelemetrySample>);

    const rb::gr86::GarageSetup defaults{};
    REQUIRE(defaults.brakeBiasPct == Catch::Approx(50.0f));
    REQUIRE(defaults.crossWeightPct == Catch::Approx(50.0f));
    REQUIRE(defaults.rearToeInMm >= 0.0f);
    REQUIRE(rb::gr86::IsValidRearWingAngle(5));
    REQUIRE(rb::gr86::IsValidRearWingAngle(10));
    REQUIRE(rb::gr86::IsValidRearWingAngle(15));
    REQUIRE_FALSE(rb::gr86::IsValidRearWingAngle(12));
}

TEST_CASE("SafeDivide guards against zero, NaN, and Inf", "[phase0][math]") {
    REQUIRE(rb::SafeDivide(10.0f, 2.0f) == Catch::Approx(5.0f));
    REQUIRE(rb::SafeDivide(10.0f, 0.0f, -1.0f) == Catch::Approx(-1.0f));
    REQUIRE(rb::SafeDivide(std::numeric_limits<float>::quiet_NaN(), 2.0f, 0.0f) == Catch::Approx(0.0f));
    REQUIRE(rb::SafeDivide(1.0f, std::numeric_limits<float>::infinity(), 0.0f) == Catch::Approx(0.0f));
}

TEST_CASE("Core third-party dependencies initialize cleanly", "[phase0][deps]") {
    const rb::RuntimeCheckSummary check = rb::RunCoreRuntimeSelfCheck();
    REQUIRE(check.sqliteVersion != nullptr);
    REQUIRE(check.zlibVersion != nullptr);
    REQUIRE(check.yamlOk);
    REQUIRE(check.simdjsonOk);
}
