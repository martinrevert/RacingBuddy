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

enum class TireTempBandStatus : uint8_t {
    ColdBelow85C = 0,
    Optimal85To100C = 1,        // Ideal race & general window (85-100 C)
    QualifyingPeak100To105C = 2,// Peak qualifying grip (~100-105 C; caution for race longevity)
    OverheatedAbove105C = 3     // Above 105 C optimal ceiling
};

struct TireCornerDiagnostic {
    float startingColdPsi = 25.0f;
    float lastHotPsi = 30.0f;
    float recommendedColdPsi = 25.0f;
    float coldDeltaPsi = 0.0f;

    // OMI: [0]=Outer, [1]=Middle, [2]=Inner (Celsius)
    std::array<float, 3> tempsOmiC{86.0f, 89.0f, 92.0f};
    std::array<float, 3> treadRemainingPct{100.0f, 100.0f, 100.0f};

    float avgTempC = 89.0f;            // (T_O + T_M + T_I) / 3
    float idealMiddleTempC = 89.0f;    // (T_O + T_I) / 2 (ideal halfway point for smooth linear gradient)
    float pressureTempDeltaC = 0.0f;   // T_M - (T_O + T_I) / 2
    float camberTempDeltaC = 0.0f;     // T_I - T_O (ideal: inner hotter than outer, <= 7.0 C)
    bool hasSmoothLinearGradient = true; // T_I > T_M > T_O and |pressureTempDeltaC| <= 2.5 C
    TirePressureStatus pressureStatus = TirePressureStatus::Optimal;
    TireCamberStatus camberStatus = TireCamberStatus::Optimal;
    TireTempBandStatus tempBandStatus = TireTempBandStatus::Optimal85To100C;
    std::string note;
};

struct TireDiagnosticSummary {
    std::array<TireCornerDiagnostic, 4> corners{};
    bool anyThermalOverpressure = false;
    bool anyThermalUnderpressure = false;
    bool anyCamberOutOfWindow = false;
    bool anyColdTire = false;
    bool anyRaceOver100C = false;
    bool anyOverheated105C = false;
};

// Computes target cold pressures (toward 30.0 psi / 207 kPa hot) and OMI thermal diagnostics.
[[nodiscard]] TireDiagnosticSummary AnalyzeTireDiagnostics(const gr86::GarageSetup& setup,
                                                           const StintValidationResult& stint,
                                                           const LapTelemetryData* overrideRefLap = nullptr);

} // namespace rb
