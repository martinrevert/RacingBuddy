#pragma once

#include "analysis/stint_validator.hpp"
#include "core/telemetry_types.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace rb {

// Empirically calibrated (or baseline Manual V2) GR86 tire target window.
// trackId == 0 represents the global Toyota GR86 tire build calibration;
// trackId > 0 represents an optional track-specific override stored in SQLite.
struct TireCalibrationProfile {
    std::string carKey = "toyota_gr86";
    int64_t trackId = 0;
    float targetHotPsiFront = gr86::kTargetHotTirePressurePsi;
    float targetHotPsiRear = gr86::kTargetHotTirePressurePsi;
    float optimalTempMinC = gr86::kOptimalTireTempMinC;
    float optimalTempPeakC = gr86::kOptimalTireTempRaceMaxC;
    float optimalTempMaxC = gr86::kOptimalTireTempPeakMaxC;
    float measuredOptimalBetaDeg = 0.0f;
    float measuredPeakCombinedG = 0.0f;
    float trackTempRefC = 25.0f;
    int32_t runsAnalyzed = 0;
    bool isCalibrated = false;
    std::string notes;
    std::string updatedAt;
};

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
    Optimal85To100C = 1,        // Ideal race & general window (min..peak)
    QualifyingPeak100To105C = 2,// Peak qualifying grip (peak..max; caution for race longevity)
    OverheatedAbove105C = 3     // Above optimal ceiling
};

struct TireCornerDiagnostic {
    float startingColdPsi = 25.0f;
    float lastHotPsi = 30.0f;
    float targetHotPsi = gr86::kTargetHotTirePressurePsi;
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
    float targetHotPsiFront = gr86::kTargetHotTirePressurePsi;
    float targetHotPsiRear = gr86::kTargetHotTirePressurePsi;
    float optimalTempMinC = gr86::kOptimalTireTempMinC;
    float optimalTempPeakC = gr86::kOptimalTireTempRaceMaxC;
    float optimalTempMaxC = gr86::kOptimalTireTempPeakMaxC;
    bool usingEmpiricalCalibration = false;
    bool anyThermalOverpressure = false;
    bool anyThermalUnderpressure = false;
    bool anyCamberOutOfWindow = false;
    bool anyColdTire = false;
    bool anyRaceOver100C = false;
    bool anyOverheated105C = false;
};

// Computes target cold pressures (toward calibrated or default 30.0 psi / 207 kPa hot) and OMI thermal diagnostics.
[[nodiscard]] TireDiagnosticSummary AnalyzeTireDiagnostics(const gr86::GarageSetup& setup,
                                                           const StintValidationResult& stint,
                                                           const LapTelemetryData* overrideRefLap = nullptr,
                                                           const TireCalibrationProfile* calibration = nullptr);

} // namespace rb
