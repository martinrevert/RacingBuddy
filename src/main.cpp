#include "ai/llm_advisor.hpp"
#include "audio/ptt_controller.hpp"
#include "audio/tts_engine.hpp"
#include "audio/voice_backends_advanced.hpp"
#include "core/input_manager.hpp"
#include "core/irsdk_client.hpp"
#include "core/logger.hpp"
#include "core/telemetry_pipeline.hpp"
#include "core/telemetry_types.hpp"
#include "core/version.hpp"
#include "db/storage_repository.hpp"
#include "ui/dx11_overlay.hpp"
#include "ui/ui_controller.hpp"

#include <imgui.h>
#include <implot.h>
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string_view>
#include <thread>

namespace {

std::filesystem::path GetUserDataDirectory() {
    char* localAppData = nullptr;
    size_t len = 0;
    if (_dupenv_s(&localAppData, &len, "LOCALAPPDATA") == 0 && localAppData != nullptr) {
        std::filesystem::path p(localAppData);
        std::free(localAppData);
        return p / "RacingBuddy";
    }
    return std::filesystem::current_path() / "data";
}

std::filesystem::path ResolveAudioAssetsDirectory(const std::filesystem::path& userDir) {
    std::error_code ec;
    wchar_t exeBuf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const auto exeAudioDir = std::filesystem::path(exeBuf).parent_path() / "assets" / "audio";
        if (std::filesystem::exists(exeAudioDir, ec)) {
            return exeAudioDir;
        }
    }
    const auto cwdAudioDir = std::filesystem::current_path(ec) / "assets" / "audio";
    if (!ec && std::filesystem::exists(cwdAudioDir, ec)) {
        return cwdAudioDir;
    }
    return userDir / "assets" / "audio";
}

void AttachParentConsoleForCli() noexcept {
    // When built with /SUBSYSTEM:WINDOWS and invoked interactively from a terminal without pipe redirection,
    // attach to the parent console so CLI output remains visible without spawning a console in GUI launches.
    if (GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* fOut = nullptr;
            FILE* fErr = nullptr;
            (void)freopen_s(&fOut, "CONOUT$", "w", stdout);
            (void)freopen_s(&fErr, "CONOUT$", "w", stderr);
        }
    }
}

int PrintHelp() {
    AttachParentConsoleForCli();
    std::printf("%s v%s - Native C++20 iRacing Companion App (Toyota GR86)\n\n",
                rb::kAppName.data(), rb::kVersionString.data());
    std::printf("Usage: RacingBuddy.exe [options]\n\n");
    std::printf("GUI Launch Options:\n");
    std::printf("  (default)             Start in Garage Dashboard and auto-connect to iRacing live telemetry\n");
    std::printf("  --overlays, --hud     Start directly in transparent In-Car Overlays (HUD) mode\n");
    std::printf("  --live                Explicitly enable live iRacing shared-memory telemetry (default)\n");
    std::printf("  --offline, --no-live  Run in offline analysis mode without connecting to iRacing shared memory\n");
    std::printf("  --log-level <lvl>     Set log level: trace, debug, info (default), warn, error, critical, off\n\n");
    std::printf("CLI Diagnostics:\n");
    std::printf("  --version             Print version metadata and exit\n");
    std::printf("  --self-check          Verify embedded third-party libraries and exit\n");
    std::printf("  --help, -h            Show this help message and exit\n");
    return 0;
}

int RunSelfCheck(bool versionOnly) {
    AttachParentConsoleForCli();

    if (versionOnly) {
        std::printf("%s %s\n", rb::kAppName.data(), rb::kVersionString.data());
        return 0;
    }

    const rb::RuntimeCheckSummary check = rb::RunCoreRuntimeSelfCheck();
    std::printf("%s v%s (Self-Check)\n", rb::kAppName.data(), rb::kVersionString.data());
    std::printf("  ImGui:    %s\n", IMGUI_VERSION);
    std::printf("  ImPlot:   %s\n", IMPLOT_VERSION);
    std::printf("  SQLite3:  %s\n", check.sqliteVersion ? check.sqliteVersion : "unavailable");
    std::printf("  zlib:     %s\n", check.zlibVersion ? check.zlibVersion : "unavailable");
    std::printf("  yaml-cpp: %s\n", check.yamlOk ? "OK" : "FAILED");
    std::printf("  simdjson: %s\n", check.simdjsonOk ? "OK" : "FAILED");

    return (check.yamlOk && check.simdjsonOk && check.sqliteVersion && check.zlibVersion) ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[]) {
    bool showHelp = false;
    bool versionOnly = false;
    bool selfCheck = false;
    bool startInOverlaysFlag = false;
    bool connectLiveIrSdk = true;
    bool cliLogLevelProvided = false;
    std::string_view cliLogLevelArg;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--help" || arg == "-h") showHelp = true;
        else if (arg == "--version") versionOnly = true;
        else if (arg == "--self-check") selfCheck = true;
        else if (arg == "--hud" || arg == "--overlays") startInOverlaysFlag = true;
        else if (arg == "--live") connectLiveIrSdk = true;
        else if (arg == "--offline" || arg == "--no-live") connectLiveIrSdk = false;
        else if (arg == "--log-level" && (i + 1) < argc) {
            cliLogLevelProvided = true;
            cliLogLevelArg = std::string_view(argv[++i]);
        }
    }

    if (showHelp) {
        return PrintHelp();
    }
    if (versionOnly || selfCheck) {
        return RunSelfCheck(versionOnly);
    }

    const auto userDir = GetUserDataDirectory();
    const auto settingsPath = userDir / "settings.json";
    rb::AppSettings bootSettings{};
    const auto loadedCfg = rb::LoadAppSettingsFile(settingsPath);
    if (loadedCfg.has_value()) {
        bootSettings = loadedCfg.value();
    }

    rb::LogLevel initialLevel = bootSettings.logLevel;
    bool invalidCliLevel = false;
    if (cliLogLevelProvided) {
        const rb::LogLevel parsed = rb::ParseLogLevel(cliLogLevelArg, rb::LogLevel::Off);
        // Differentiate explicit "off" from invalid token
        if (parsed == rb::LogLevel::Off && cliLogLevelArg != "off" && cliLogLevelArg != "OFF") {
            initialLevel = bootSettings.logLevel;
            invalidCliLevel = true;
        } else {
            initialLevel = parsed;
        }
    }

    rb::InitializeAsyncLogger(userDir / "logs", initialLevel);
    RB_LOG_INFO("RacingBuddy v{} starting (log_level={}, mode={}, telemetry={})",
                rb::kVersionString,
                rb::FormatLogLevelName(initialLevel),
                (startInOverlaysFlag || bootSettings.startInHudMode) ? "overlays" : "dashboard",
                connectLiveIrSdk ? "live" : "offline");
    if (invalidCliLevel) {
        RB_LOG_WARN("Invalid --log-level argument '{}'; using '{}'",
                    cliLogLevelArg, rb::FormatLogLevelName(initialLevel));
    }
    if (!loadedCfg.has_value()) {
        RB_LOG_DEBUG("No persisted settings loaded from '{}'; using defaults", settingsPath.string());
    }
    RB_LOG_TRACE("Resolved user directory '{}', async log file '{}'",
                 userDir.string(), rb::ActiveLogFilePath().string());

    const bool launchIntoOverlays = startInOverlaysFlag || bootSettings.startInHudMode;

    rb::StorageRepository repo;
    const auto dbPath = userDir / "racingbuddy.db";
    if (const auto dbRes = repo.Initialize(dbPath, std::filesystem::current_path() / "db" / "migrations"); !dbRes) {
        RB_LOG_ERROR("Failed to initialize SQLite repository at '{}': {}",
                     dbPath.string(), rb::ErrorCodeToString(dbRes.error()));
    }

    rb::ui::Dx11Overlay overlay;
    if (!overlay.Initialize(GetModuleHandleW(nullptr), 1600, 960, launchIntoOverlays)) {
        RB_LOG_CRITICAL("Failed to initialize DirectX 11 / DirectComposition overlay window. Aborting.");
        rb::ShutdownAsyncLogger();
        std::fprintf(stderr, "Failed to initialize DirectX 11 / DirectComposition overlay.\n");
        return 1;
    }

    rb::InputManager inputManager;
    inputManager.Initialize(overlay.Hwnd());
    RB_LOG_INFO("DirectInput8 initialized ({} wheel/joystick device(s) detected)",
                inputManager.GetConnectedJoysticks().size());

    const auto assetsAudioDir = ResolveAudioAssetsDirectory(userDir);

    rb::ui::UIController ui;
    ui.Initialize(&repo, userDir / "hud_layout.json", settingsPath, &inputManager, startInOverlaysFlag);
    ui.SetAudioAssetsDir(assetsAudioDir);
    if (cliLogLevelProvided && !invalidCliLevel) {
        rb::SetLogLevel(initialLevel);
    }

    rb::TelemetryPipeline pipeline;
    rb::audio::TtsEngine ttsEngine;
    rb::audio::PttController pttController;
    rb::ai::LlmAdvisor pttAdvisor;

    bool lastPreferPiper = ui.Settings().preferPiperTts;
    bool lastPreferWhisper = ui.Settings().preferWhisperStt;
    std::string lastGeminiApiKey = ui.Settings().geminiApiKey;
    std::string lastGeminiModel = ui.Settings().geminiModel;

    if (connectLiveIrSdk) {
        const auto& cfg = ui.Settings();
        auto ttsBackend = rb::audio::CreatePreferredTtsBackend(assetsAudioDir, cfg.preferPiperTts);
        auto sttBackend = rb::audio::CreatePreferredSttBackend(assetsAudioDir, cfg.preferWhisperStt);
        const std::string ttsName(ttsBackend->Name());
        const std::string sttName(sttBackend->Name());
        RB_LOG_INFO("Voice backends initialized (assets='{}'): TTS='{}', STT='{}'",
                    assetsAudioDir.string(), ttsName, sttName);

        pipeline.Start(std::make_unique<rb::LiveIrSdkSource>());
        ttsEngine.Start(&pipeline, std::move(ttsBackend), cfg.audioDuckingEnabled, cfg.audioDuckingAttenuation);
        pttController.SetGeminiApiKey(cfg.geminiApiKey);
        pttController.SetGeminiModel(cfg.geminiModel);
        pttController.Start(&pipeline, &pttAdvisor, &ttsEngine, std::move(sttBackend),
                            cfg.pushToTalkBinding.virtualKey,
                            [&inputManager]() { return inputManager.IsPushToTalkHeldAtomic(); });
        ui.SetActiveVoiceBackends(ttsName, sttName);
    } else {
        auto probeTts = rb::audio::CreatePreferredTtsBackend(assetsAudioDir, ui.Settings().preferPiperTts);
        auto probeStt = rb::audio::CreatePreferredSttBackend(assetsAudioDir, ui.Settings().preferWhisperStt);
        ui.SetActiveVoiceBackends(std::string(probeTts->Name()), std::string(probeStt->Name()));
    }

    rb::TelemetrySnapshot snapshot{};

    while (!overlay.ShouldClose()) {
        if (pipeline.IsRunning()) {
            snapshot = pipeline.ReadLatestSnapshot();
            if (auto completedLap = pipeline.PopCompletedLap(); completedLap.has_value()) {
                ui.IngestCompletedLiveLap(std::move(*completedLap));
            }
        }

        const auto& cfg = ui.Settings();
        ttsEngine.SetDuckingConfig(cfg.audioDuckingEnabled, cfg.audioDuckingAttenuation);
        if (cfg.geminiApiKey != lastGeminiApiKey) {
            lastGeminiApiKey = cfg.geminiApiKey;
            pttController.SetGeminiApiKey(cfg.geminiApiKey);
        }
        if (cfg.geminiModel != lastGeminiModel) {
            lastGeminiModel = cfg.geminiModel;
            pttController.SetGeminiModel(cfg.geminiModel);
        }

        const bool voiceReloadRequested = ui.ConsumeVoiceReloadRequest();
        if (voiceReloadRequested || cfg.preferPiperTts != lastPreferPiper || cfg.preferWhisperStt != lastPreferWhisper) {
            lastPreferPiper = cfg.preferPiperTts;
            lastPreferWhisper = cfg.preferWhisperStt;
            auto newTts = rb::audio::CreatePreferredTtsBackend(assetsAudioDir, cfg.preferPiperTts);
            auto newStt = rb::audio::CreatePreferredSttBackend(assetsAudioDir, cfg.preferWhisperStt);
            const std::string ttsName(newTts->Name());
            const std::string sttName(newStt->Name());
            RB_LOG_INFO("Voice backends reloaded: TTS='{}', STT='{}'", ttsName, sttName);
            if (connectLiveIrSdk) {
                ttsEngine.SetBackend(std::move(newTts));
                pttController.SetBackend(std::move(newStt));
            }
            ui.SetActiveVoiceBackends(ttsName, sttName);
        }

        rb::ActionPollResult actions{};
        if (!ui.IsCapturingShortcut()) {
            actions = inputManager.PollActions(cfg);
        }

        ui.UpdateMode(snapshot.connected, snapshot.isInPitLane, snapshot.speedMs,
                      overlay.Hwnd(), actions.toggleHudPressed, actions.toggleHudEditPressed);
        const bool hudOverlayMode = (ui.CurrentMode() == rb::ui::UIMode::InCarHud);
        if (overlay.IsOverlayMode() != hudOverlayMode) {
            overlay.SetOverlayMode(hudOverlayMode);
        }
        const bool hudInteractive = ui.IsHudEditMode();
        if (overlay.IsOverlayInteractive() != hudInteractive) {
            overlay.SetOverlayInteractive(hudInteractive);
        }

        if (!overlay.BeginFrame(hudOverlayMode)) {
            break;
        }
        ui.Render(snapshot, pttController.IsPttActive() || actions.pushToTalkHeld);
        overlay.EndFrame(true);

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    RB_LOG_INFO("Shutting down RacingBuddy subsystems cleanly");
    ui.SaveAppSettings();
    ui.SaveHudLayout();
    pttController.Stop();
    ttsEngine.Stop();
    pipeline.Stop();
    inputManager.Shutdown();
    overlay.Shutdown();
    repo.Close();
    rb::ShutdownAsyncLogger();
    return 0;
}
