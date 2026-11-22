#pragma once

#include "analysis/stint_validator.hpp"
#include "core/telemetry_types.hpp"

#include <array>
#include <string>

namespace rb {

enum class TirePressureStatus : uint8_t {
    Optimal = 0,
    UnderInflated = 1,
    OverInflated = 2
};

enum class TireCamberStatus : uint8_t {
    Optimal = 0,
    InsufficientNegative = 1,
    ExcessiveNegative = 2
};

struct TireCornerDiagnostic {
    float startingColdPsi = 25.0f;
    float lastHotPsi = 30.0f;
    float recommendedColdPsi = 25.0f;
    float coldDeltaPsi = 0.0f;

    // OMI: [0]=Outer, [1]=Middle, [2]=Inner (Celsius)
    std::array<float, 3> tempsOmiC{75.0f, 80.0f, 86.0f};
    std::array<float, 3> treadRemainingPct{100.0f, 100.0f, 100.0f};

    float pressureTempDeltaC = 0.0f; // T_M - (T_O + T_I) / 2
    float camberTempDeltaC = 0.0f;   // T_I - T_O
    TirePressureStatus pressureStatus = TirePressureStatus::Optimal;
    TireCamberStatus camberStatus = TireCamberStatus::Optimal;
    std::string note;
};

struct TireDiagnosticSummary {
    std::array<TireCornerDiagnostic, 4> corners{};
    bool anyThermalOverpressure = false;
    bool anyThermalUnderpressure = false;
    bool anyCamberOutOfWindow = false;
};

// Computes target cold pressures (toward 30.0 psi / 207 kPa hot) and OMI thermal diagnostics.
[[nodiscard]] TireDiagnosticSummary AnalyzeTireDiagnostics(const gr86::GarageSetup& setup,
                                                           const StintValidationResult& stint,
                                                           const LapTelemetryData* overrideRefLap = nullptr);

} // namespace rb
