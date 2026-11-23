#pragma once

#include "ai/llm_advisor.hpp"
#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/input_bindings.hpp"
#include "core/input_manager.hpp"
#include "core/telemetry_types.hpp"
#include "db/storage_repository.hpp"
#include "ui/dashboard_panels.hpp"
#include "ui/empirical_lab_view.hpp"
#include "ui/hud_layout.hpp"
#include "ui/hud_renderer.hpp"
#include "ui/interpretation_view.hpp"
#include "ui/settings_view.hpp"
#include "ui/setup_view.hpp"
#include "ui/telemetry_views.hpp"

#include <windows.h>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rb::ui {

enum class UIMode : uint8_t {
    InCarHud = 0,
    GarageDashboard = 1
};

enum class ReferenceSelectionMode : uint8_t {
    AutoRecordOrTrackBest = 0,
    SessionLap = 1,
    HistoricalDbBest = 2,
    ImportedExternalGhost = 3
};

class UIController {
public:
    void Initialize(StorageRepository* repo,
                    std::filesystem::path hudLayoutPath = {},
                    std::filesystem::path settingsPath = {},
                    InputManager* inputManager = nullptr,
                    bool forceStartInHud = false);

    // State machine transition following AGENTS.md Section 3 + configurable HUD Edit Mode
    void UpdateMode(bool connected,
                    bool isInPitLane,
                    float speedMs,
                    HWND hwnd,
                    bool toggleHotkeyPressed,
                    bool toggleHudEditPressed = false);
    [[nodiscard]] UIMode CurrentMode() const noexcept { return currentMode_; }
    [[nodiscard]] bool IsHudEditMode() const noexcept { return currentMode_ == UIMode::InCarHud && hudEditMode_; }
    [[nodiscard]] bool IsCapturingShortcut() const noexcept { return settingsView_.IsCapturingBinding(); }
    [[nodiscard]] const AppSettings& Settings() const noexcept { return settings_; }
    void SaveHudLayout() const;
    void SaveAppSettings() const;
    void RequestLayoutReset() noexcept { layoutBuilt_ = false; }
    void SetAudioAssetsDir(std::filesystem::path dir) { settingsView_.SetAudioAssetsDir(std::move(dir)); }
    void SetActiveVoiceBackends(std::string ttsName, std::string sttName) {
        settingsView_.SetActiveVoiceBackends(std::move(ttsName), std::move(sttName));
    }
    [[nodiscard]] bool ConsumeVoiceReloadRequest() noexcept {
        const bool req = reloadVoiceBackendsRequested_;
        reloadVoiceBackendsRequested_ = false;
        return req;
    }

    void ClearSessionData();
    void IngestCompletedLiveLap(LapTelemetryData lap);
    bool LoadIbtFromPath(const std::string& pathUtf8);
    bool LoadGarage61FromPath(const std::string& pathUtf8);

    void Render(const TelemetrySnapshot& snapshot, bool pttActive);

    [[nodiscard]] const TelemetryRecording& Recording() const noexcept { return recording_; }
    [[nodiscard]] const TelemetryAnalysisResult& CurrentAnalysis() const noexcept { return currentAnalysis_; }
    [[nodiscard]] const SetupDiagnosticReport& CurrentSetupReport() const noexcept { return currentSetupReport_; }
    [[nodiscard]] const std::vector<CornerSegmentMetrics>& CurrentCorners() const noexcept { return currentCorners_; }
    [[nodiscard]] float HistoricalTrackRecordSec() const noexcept { return historicalTrackRecordSec_; }
    [[nodiscard]] float ActiveGhostLapSec() const noexcept { return ghostManager_.ActiveLapTimeSeconds(); }
    [[nodiscard]] const std::string& ActiveGhostOrigin() const noexcept { return activeGhostOriginDesc_; }
    [[nodiscard]] uint64_t ContextRevision() const noexcept { return contextRevision_; }
    [[nodiscard]] int SelectedLapIndex() const noexcept { return selectedLapIdx_; }

private:
    void BuildAdaptiveDockLayout(unsigned int dockspaceId, float width, float height);
    void RenderGarageDashboard();
    void RenderSessionManagerPanel();
    void RenderPlaceholderPanels();
    void SelectLap(int index, bool persistStint = true);
    void ReloadActiveTireCalibration();
    [[nodiscard]] int FindSessionRecordLapIndex() const noexcept;
    void ApplySelectedReferenceGhost();
    bool ImportExternalGhostFromPath(const std::string& pathUtf8, bool isIbt);

    UIMode currentMode_ = UIMode::GarageDashboard;
    bool manualDashboardOverride_ = true;
    bool hudEditMode_ = false;
    bool layoutBuilt_ = false;
    bool lastWideLayout_ = true;

    std::filesystem::path hudLayoutPath_;
    std::filesystem::path settingsPath_;
    HudLayoutConfig hudLayout_{};
    AppSettings settings_{};
    InputManager* inputManager_ = nullptr;
    bool focusSettingsRequested_ = false;
    bool focusEmpiricalLabRequested_ = false;
    bool showSettingsWindow_ = true;
    bool reloadVoiceBackendsRequested_ = false;

    StorageRepository* repo_ = nullptr;
    TelemetryRecording recording_;
    GhostManager ghostManager_;
    MathChannelsData currentMath_;
    TelemetryAnalysisResult currentAnalysis_;
    SetupDiagnosticReport currentSetupReport_;
    std::vector<CornerSegmentMetrics> currentCorners_;
    float historicalTrackRecordSec_ = 0.0f;
    uint64_t contextRevision_ = 0;
    std::optional<TireCalibrationProfile> activeTireCalibration_;

    int selectedLapIdx_ = -1;
    ReferenceSelectionMode refMode_ = ReferenceSelectionMode::AutoRecordOrTrackBest;
    int refSessionLapIdx_ = -1;
    bool hasExternalGhost_ = false;
    int64_t externalGhostTrackId_ = 0;
    float externalGhostLapTimeSec_ = 0.0f;
    std::vector<GhostSample> externalGhostSamples_;
    std::string externalGhostLabel_;
    std::string activeGhostOriginDesc_;
    std::string loadedFileName_;
    std::string statusMessage_ = "Sin telemetria cargada. Conecta iRacing o abre un archivo .ibt / Garage61 JSON.";

    TelemetryWorkbenchView workbenchView_;
    EmpiricalLabView empiricalLabView_;
    InterpretationView interpretationView_;
    SetupView setupView_;
    SettingsView settingsView_;
    HudRenderer hudRenderer_;
    ai::LlmAdvisor llmAdvisor_;
    AiTerminalPanel aiTerminalPanel_{&llmAdvisor_};
};

} // namespace rb::ui
