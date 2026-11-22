#pragma once

#include "ai/llm_advisor.hpp"
#include "analysis/ghost_manager.hpp"
#include "analysis/math_channels.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/input_bindings.hpp"
#include "core/input_manager.hpp"
#include "core/telemetry_source.hpp"
#include "core/telemetry_types.hpp"
#include "db/storage_repository.hpp"
#include "ui/dashboard_panels.hpp"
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

    // Loads a synthetic scenario or external file into the Garage Dashboard
    void LoadSyntheticScenario(SyntheticScenario scenario);
    void ClearSessionData();
    void IngestCompletedLiveLap(LapTelemetryData lap);
    bool LoadIbtFromPath(const std::string& pathUtf8);
    bool LoadGarage61FromPath(const std::string& pathUtf8);

    void Render(const TelemetrySnapshot& snapshot, bool pttActive);

    [[nodiscard]] const TelemetryRecording& Recording() const noexcept { return recording_; }
    [[nodiscard]] int SelectedLapIndex() const noexcept { return selectedLapIdx_; }

private:
    void BuildAdaptiveDockLayout(unsigned int dockspaceId, float width, float height);
    void RenderGarageDashboard();
    void RenderSessionManagerPanel();
    void RenderPlaceholderPanels();
    void SelectLap(int index);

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
    bool showSettingsWindow_ = true;
    bool reloadVoiceBackendsRequested_ = false;

    StorageRepository* repo_ = nullptr;
    TelemetryRecording recording_;
    GhostManager ghostManager_;
    MathChannelsData currentMath_;
    TelemetryAnalysisResult currentAnalysis_;
    SetupDiagnosticReport currentSetupReport_;

    int selectedLapIdx_ = -1;
    int selectedScenarioIdx_ = 0;
    char filePathBuf_[512]{};
    std::string statusMessage_ = "Listo. Selecciona un escenario GR86 o importa un archivo .ibt / Garage61.";

    TelemetryWorkbenchView workbenchView_;
    InterpretationView interpretationView_;
    SetupView setupView_;
    SettingsView settingsView_;
    HudRenderer hudRenderer_;
    ai::LlmAdvisor llmAdvisor_;
    AiTerminalPanel aiTerminalPanel_{&llmAdvisor_};
};

} // namespace rb::ui
