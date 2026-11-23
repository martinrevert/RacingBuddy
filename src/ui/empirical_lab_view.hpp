#pragma once

#include "analysis/empirical_lab.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "core/i18n.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"
#include "db/storage_repository.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace rb::ui {

struct EmpiricalLabActions {
    bool calibrationChanged = false;
};

class EmpiricalLabView {
public:
    using BrowseIbtCallback = std::function<std::string()>;

    EmpiricalLabActions Render(const TelemetryRecording& activeRecording,
                               const SetupDiagnosticReport& activeSetupReport,
                               const std::optional<TireCalibrationProfile>& activeCalibration,
                               StorageRepository* repo,
                               UnitSystem unitSystem,
                               const BrowseIbtCallback& browseIbtFn,
                               bool focusWindow = false);

    void InvalidateStintCache() noexcept { stintCacheDirty_ = true; }

private:
    void RecomputeSweep(UnitSystem unitSystem);
    void RecomputeAeroSweep(UnitSystem unitSystem);
    void RecomputeAB(UnitSystem unitSystem);
    bool LoadIbtRecording(const std::string& pathUtf8, TelemetryRecording& outRec, std::string& outLabel);

    // Cached stint evolution, chassis/suspension/fuel-rake, and aero for currently loaded session
    bool stintCacheDirty_ = true;
    int64_t cachedTrackId_ = -1;
    std::size_t cachedLapCount_ = 0;
    float cachedFirstTempSignature_ = -1.0f;
    float cachedFirstHotPsiSignature_ = -1.0f;
    bool cachedUsingCal_ = false;
    float cachedTargetHotF_ = 0.0f;
    UnitSystem cachedUnits_ = UnitSystem::Metric;
    AppLanguage cachedLang_ = AppLanguage::Spanish;
    StintThermalEvolutionResult cachedEvolution_{};
    ChassisSuspensionLabResult cachedChassisLab_{};
    AeroLabResult cachedAeroLab_{};

    // Multi-run Hot Pressure Sweep state
    std::vector<TelemetryRecording> sweepRuns_;
    std::vector<std::string> sweepLabels_;
    PressureSweepResult sweepResult_{};

    // Multi-run Aero Wing Sweep (5 / 10 / 15 deg) state
    std::vector<TelemetryRecording> aeroSweepRuns_;
    std::vector<std::string> aeroSweepLabels_;
    AeroWingSweepResult aeroSweepResult_{};

    // A/B Setup Comparison state
    bool hasRunA_ = false;
    bool hasRunB_ = false;
    TelemetryRecording runA_{};
    TelemetryRecording runB_{};
    std::string labelA_ = "Run A";
    std::string labelB_ = "Run B";
    SetupABComparisonResult abResult_{};

    // Manual / calibrated target quick-edit controls
    float manualHotFrontPsi_ = 30.0f;
    float manualHotRearPsi_ = 30.0f;
    float manualTempMinC_ = 85.0f;
    float manualTempPeakC_ = 100.0f;
    float manualTempMaxC_ = 105.0f;
    bool manualInitialized_ = false;
    std::string statusNote_;
};

} // namespace rb::ui
