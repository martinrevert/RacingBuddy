#include "ui/ui_controller.hpp"
#include "core/garage61_importer.hpp"
#include "core/ibt_reader.hpp"
#include "core/logger.hpp"
#include "core/session_info_parser.hpp"
#include "core/version.hpp"
#include "ui/help_widget.hpp"

#include <commdlg.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rb::ui {
namespace {

constexpr const char *kScenarioNames[] = {
    "(Ninguno - Datos Reales)",
    "Demo 0 - Referencia Limpia GR86",
    "Demo 1 - Abuso de ABS y Frenada Tardia",
    "Demo 2 - Frenada en 2 Tiempos + Sin Trail-Brake",
    "Demo 3 - Contacto con Topes Delanteros",
    "Demo 4 - Tanda Clasificacion (3 Vueltas Limpias)",
    "Demo 5 - Stint Resistencia (12 Vueltas OMI/Fuel)"};

[[nodiscard]] std::string WideToUtf8(const std::wstring &w) {
  if (w.empty())
    return "";
  const int needed =
      WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                          nullptr, 0, nullptr, nullptr);
  if (needed <= 0)
    return "";
  std::string out(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()),
                      out.data(), needed, nullptr, nullptr);
  return out;
}

[[nodiscard]] std::wstring DefaultIracingTelemetryDir() {
  PWSTR docsPath = nullptr;
  std::filesystem::path dir;
  if (SUCCEEDED(
          SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docsPath)) &&
      docsPath != nullptr) {
    dir = std::filesystem::path(docsPath);
    CoTaskMemFree(docsPath);
    const std::filesystem::path iracingTelem = dir / "iRacing" / "telemetry";
    std::error_code ec;
    if (std::filesystem::exists(iracingTelem, ec)) {
      return iracingTelem.wstring();
    }
    if (std::filesystem::exists(dir, ec)) {
      return dir.wstring();
    }
  }
  return L"";
}

[[nodiscard]] std::string BrowseForTelemetryFile(HWND owner, bool isIbt) {
  wchar_t fileBuf[1024]{};
  const std::wstring initialDir = DefaultIracingTelemetryDir();

  OPENFILENAMEW ofn{};
  ofn.lStructSize = sizeof(ofn);
  ofn.hwndOwner = owner;
  ofn.lpstrFile = fileBuf;
  ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
  ofn.lpstrFilter =
      isIbt
          ? L"iRacing Telemetry (*.ibt)\0*.ibt\0Todos los archivos (*.*)\0*.*\0"
          : L"Garage61 Telemetry JSON (*.json)\0*.json\0Todos los archivos "
            L"(*.*)\0*.*\0";
  ofn.nFilterIndex = 1;
  ofn.lpstrDefExt = isIbt ? L"ibt" : L"json";
  ofn.lpstrInitialDir = initialDir.empty() ? nullptr : initialDir.c_str();
  ofn.lpstrTitle = isIbt ? L"Seleccionar archivo de telemetria .ibt"
                         : L"Seleccionar archivo JSON de Garage61";
  ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;

  if (GetOpenFileNameW(&ofn)) {
    return WideToUtf8(fileBuf);
  }
  return "";
}

} // namespace

void UIController::Initialize(StorageRepository *repo,
                              std::filesystem::path hudLayoutPath,
                              std::filesystem::path settingsPath,
                              InputManager *inputManager,
                              bool forceStartInHud) {
  repo_ = repo;
  hudLayoutPath_ = std::move(hudLayoutPath);
  settingsPath_ = std::move(settingsPath);
  inputManager_ = inputManager;

  if (!hudLayoutPath_.empty()) {
    if (auto loaded = LoadHudLayoutFile(hudLayoutPath_); loaded.has_value()) {
      hudLayout_ = loaded.value();
    }
  }
  if (!settingsPath_.empty()) {
    if (auto loadedCfg = LoadAppSettingsFile(settingsPath_);
        loadedCfg.has_value()) {
      settings_ = loadedCfg.value();
    }
  }

  const bool startInHud = forceStartInHud || settings_.startInHudMode;
  currentMode_ = startInHud ? UIMode::InCarHud : UIMode::GarageDashboard;
  manualDashboardOverride_ = !startInHud;
  hudEditMode_ = false;
  workbenchView_.SetUnitSystem(settings_.unitSystem);
  aiTerminalPanel_.LoadFromSettings(settings_);
  ClearSessionData();
}

void UIController::ClearSessionData() {
  selectedScenarioIdx_ = 0;
  recording_ = TelemetryRecording{};
  ghostManager_.Clear();
  currentMath_ = MathChannelsData{};
  currentAnalysis_ = TelemetryAnalysisResult{};
  currentSetupReport_ = SetupDiagnosticReport{};
  selectedLapIdx_ = -1;
  workbenchView_.SetLapData(nullptr, nullptr, nullptr);
  statusMessage_ = "Sin telemetria cargada. Conecta iRacing o abre un archivo "
                   ".ibt / Garage61 JSON.";
}

void UIController::IngestCompletedLiveLap(LapTelemetryData lap) {
  selectedScenarioIdx_ = 0;
  if (recording_.metadata.track.trackId == 0 && lap.size() > 0) {
    recording_.metadata.track.trackName = "Live iRacing Session";
    recording_.metadata.track.trackLengthMeters = lap.trackLengthMeters;
  }
  recording_.laps.push_back(std::move(lap));
  const auto &stored = recording_.laps.back();
  (void)ghostManager_.ConsiderCompletedLap(stored, repo_);
  SelectLap(static_cast<int>(recording_.laps.size()) - 1);
  statusMessage_ =
      "Vuelta en vivo registrada: " + std::to_string(recording_.laps.size()) +
      " vueltas.";
  RB_LOG_INFO("Ingested live completed lap #{} ({:.3f} s)", stored.lapNumber,
              stored.lapTimeSeconds);
}

void UIController::SaveHudLayout() const {
  if (!hudLayoutPath_.empty()) {
    (void)SaveHudLayoutFile(hudLayoutPath_, hudLayout_);
  }
}

void UIController::SaveAppSettings() const {
  if (!settingsPath_.empty()) {
    (void)SaveAppSettingsFile(settingsPath_, settings_);
  }
}

void UIController::UpdateMode(bool connected, bool isInPitLane, float speedMs,
                              HWND hwnd, bool toggleHotkeyPressed,
                              bool toggleHudEditPressed) {
  (void)hwnd;
  if (toggleHudEditPressed) {
    if (currentMode_ == UIMode::GarageDashboard) {
      manualDashboardOverride_ = false;
      currentMode_ = UIMode::InCarHud;
      hudEditMode_ = true;
    } else {
      hudEditMode_ = !hudEditMode_;
      if (!hudEditMode_) {
        SaveHudLayout();
      }
    }
    return;
  }

  if (toggleHotkeyPressed) {
    if (currentMode_ == UIMode::GarageDashboard) {
      manualDashboardOverride_ = false;
      currentMode_ = UIMode::InCarHud;
      return;
    } else {
      if (hudEditMode_) {
        hudEditMode_ = false;
        SaveHudLayout();
      }
      manualDashboardOverride_ = true;
      currentMode_ = UIMode::GarageDashboard;
      return;
    }
  }

  if (hudEditMode_) {
    return;
  }

  if (manualDashboardOverride_) {
    currentMode_ = UIMode::GarageDashboard;
    return;
  }

  if (connected) {
    // AGENTS.md Section 3A & 3B
    if (speedMs > 1.0f && !isInPitLane) {
      currentMode_ = UIMode::InCarHud;
    } else if (speedMs < 0.2f && isInPitLane) {
      currentMode_ = UIMode::GarageDashboard;
    }
  }
}

void UIController::LoadSyntheticScenario(SyntheticScenario scenario) {
  // Load clean baseline first as reference Ghost when analyzing flaw scenarios
  ghostManager_.Clear();
  if (scenario != SyntheticScenario::CleanReferenceLap) {
    SyntheticGr86Source refSrc(SyntheticScenario::CleanReferenceLap, 191,
                               3660.0f);
    const auto refRec = refSrc.GenerateRecording();
    if (!refRec.laps.empty()) {
      (void)ghostManager_.ConsiderCompletedLap(refRec.laps[0], repo_);
    }
  }

  SyntheticGr86Source src(scenario, 191, 3660.0f);
  recording_ = src.GenerateRecording();
  if (repo_ && repo_->IsOpen()) {
    (void)repo_->UpsertTrack(recording_.metadata.track);
  }

  int initialIdx = -1;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    if (!recording_.laps[static_cast<std::size_t>(i)].isOutLap) {
      initialIdx = i;
      break;
    }
  }
  if (initialIdx < 0 && !recording_.laps.empty())
    initialIdx = 0;

  SelectLap(initialIdx);
  const int comboIdx = static_cast<int>(scenario) + 1;
  selectedScenarioIdx_ = comboIdx;
  statusMessage_ =
      "Escenario demo GR86 cargado: " + std::string(kScenarioNames[comboIdx]);
}

bool UIController::LoadIbtFromPath(const std::string &pathUtf8) {
  auto res = ReadIbtFile(std::filesystem::path(pathUtf8));
  if (!res) {
    RB_LOG_ERROR("Failed to read .ibt file '{}': {}", pathUtf8,
                 ErrorCodeToString(res.error()));
    statusMessage_ =
        "Error al leer .ibt: " + std::string(ErrorCodeToString(res.error()));
    return false;
  }

  selectedScenarioIdx_ = 0;
  recording_ = std::move(res.value());
  ghostManager_.Clear();
  if (repo_ && repo_->IsOpen()) {
    (void)repo_->UpsertTrack(recording_.metadata.track);
    (void)ghostManager_.LoadBestFromRepository(
        *repo_, recording_.metadata.track.trackId);
  }
  for (const auto &lap : recording_.laps) {
    (void)ghostManager_.ConsiderCompletedLap(lap, repo_);
  }

  int firstIdx = recording_.laps.empty() ? -1 : 0;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &lap = recording_.laps[static_cast<std::size_t>(i)];
    if (!lap.isOutLap && !lap.isFirstLaunchLap && lap.isValid &&
        lap.lapTimeSeconds > 1.0f) {
      firstIdx = i;
      break;
    }
  }
  if (firstIdx == 0 && !recording_.laps.empty() &&
      (recording_.laps[0].isOutLap || recording_.laps[0].isFirstLaunchLap)) {
    for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
      if (!recording_.laps[static_cast<std::size_t>(i)].isOutLap &&
          recording_.laps[static_cast<std::size_t>(i)].lapTimeSeconds > 1.0f) {
        firstIdx = i;
        break;
      }
    }
  }
  SelectLap(firstIdx);
  statusMessage_ = "Archivo .ibt cargado (" +
                   std::to_string(recording_.laps.size()) + " vueltas).";
  RB_LOG_INFO("Loaded .ibt '{}' ({} laps, track='{}')", pathUtf8,
              recording_.laps.size(), recording_.metadata.track.trackName);
  return true;
}

bool UIController::LoadGarage61FromPath(const std::string &pathUtf8) {
  auto res = ImportGarage61JsonFile(std::filesystem::path(pathUtf8));
  if (!res) {
    RB_LOG_ERROR("Failed to import Garage61 JSON '{}': {}", pathUtf8,
                 ErrorCodeToString(res.error()));
    statusMessage_ = "Error al importar Garage61 JSON: " +
                     std::string(ErrorCodeToString(res.error()));
    return false;
  }

  selectedScenarioIdx_ = 0;
  recording_ = std::move(res.value());
  ghostManager_.Clear();
  for (const auto &lap : recording_.laps) {
    (void)ghostManager_.ConsiderCompletedLap(lap, repo_);
  }

  SelectLap(recording_.laps.empty() ? -1 : 0);
  statusMessage_ = "JSON Garage61 cargado (" +
                   std::to_string(recording_.laps.size()) + " vueltas).";
  RB_LOG_INFO("Loaded Garage61 JSON '{}' ({} laps)", pathUtf8,
              recording_.laps.size());
  return true;
}

void UIController::SelectLap(int index) {
  if (index < 0 || index >= static_cast<int>(recording_.laps.size())) {
    selectedLapIdx_ = -1;
    currentMath_ = MathChannelsData{};
    currentAnalysis_ = TelemetryAnalysisResult{};
    workbenchView_.SetLapData(nullptr, nullptr, nullptr);
    return;
  }

  selectedLapIdx_ = index;
  const auto &lap = recording_.laps[static_cast<std::size_t>(index)];
  currentMath_ = ComputeMathChannels(lap, recording_.metadata.setup);
  currentAnalysis_ = AnalyzeLapTelemetry(
      lap, currentMath_, recording_.metadata.setup, &ghostManager_);
  currentSetupReport_ = DiagnoseGr86Setup(
      recording_, &currentAnalysis_, selectedLapIdx_, settings_.unitSystem);
  if (repo_ && repo_->IsOpen() && currentSetupReport_.validForSetupWork) {
    StoredSetupStint stintRow{};
    stintRow.trackId = recording_.metadata.track.trackId;
    stintRow.stintType = (currentSetupReport_.stint.classification ==
                          StintClassification::RaceStint)
                             ? "RACE_STINT"
                             : "QUALIFYING";
    stintRow.lapsCompleted =
        static_cast<int32_t>(currentSetupReport_.stint.validLaps.size());
    stintRow.bestLapTime = currentSetupReport_.stint.bestLapTimeSec;
    stintRow.setupYaml = SerializeGr86SetupYaml(recording_.metadata.setup);
    stintRow.recommendationsJson = currentSetupReport_.recommendationsJson;
    (void)repo_->SaveSetupStint(stintRow);
  }
  workbenchView_.SetLapData(&lap, &currentMath_, &ghostManager_);
}

void UIController::Render(const TelemetrySnapshot &snapshot, bool pttActive) {
  if (currentMode_ == UIMode::InCarHud) {
    const std::string editLbl =
        settings_.toggleHudEditBinding.IsBound()
            ? FormatBindingLabel(settings_.toggleHudEditBinding)
            : "";
    const HudRenderActions actions =
        hudRenderer_.Render(snapshot, pttActive, ImGui::GetTime(), hudLayout_,
                            hudEditMode_, editLbl.c_str());
    if (actions.requestResetDefaults) {
      SaveHudLayout();
    }
    if (actions.requestExitEditMode) {
      hudEditMode_ = false;
      SaveHudLayout();
    }
  } else {
    RenderGarageDashboard();
  }
}

void UIController::BuildAdaptiveDockLayout(unsigned int dockspaceId,
                                           float width, float height) {
  if (width < 200.0f || height < 200.0f)
    return;

  const bool isWide = (width >= 1220.0f);
  layoutBuilt_ = true;
  lastWideLayout_ = isWide;

  ImGui::DockBuilderRemoveNode(dockspaceId);
  ImGui::DockBuilderAddNode(dockspaceId, ImGuiDockNodeFlags_DockSpace);
  ImGui::DockBuilderSetNodeSize(dockspaceId, ImVec2(width, height));

  ImGuiID dockMain = dockspaceId;

  if (isWide) {
    // Horizontal 3-column widescreen engineering layout:
    // Left (~21%): Session Manager + AI Engineer
    // Center (~48%): Telemetry Workbench (widest for ImPlot synced charts +
    // 3-col bottom grid) Right (~31%): Trackside Interpretation + GR86 Setup &
    // Tire Calculator
    const float leftRatio = (width >= 2200.0f) ? 0.18f : 0.21f;
    const float rightRatio = (width >= 2200.0f) ? 0.28f : 0.31f;

    ImGuiID leftId = 0;
    ImGuiID midRightId = 0;
    ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, leftRatio, &leftId,
                                &midRightId);

    ImGuiID rightId = 0;
    ImGuiID centerId = 0;
    const float adjustedRightRatio = rightRatio / (1.0f - leftRatio);
    ImGui::DockBuilderSplitNode(midRightId, ImGuiDir_Right, adjustedRightRatio,
                                &rightId, &centerId);

    ImGuiID leftTopId = 0;
    ImGuiID leftBottomId = 0;
    ImGui::DockBuilderSplitNode(leftId, ImGuiDir_Up, 0.52f, &leftTopId,
                                &leftBottomId);

    ImGuiID rightTopId = 0;
    ImGuiID rightBottomId = 0;
    ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Up, 0.42f, &rightTopId,
                                &rightBottomId);

    ImGui::DockBuilderDockWindow("Gestor de Sesion y Circuito", leftTopId);
    ImGui::DockBuilderDockWindow("Ingeniero AI - Ollama / Google Gemini",
                                 leftBottomId);
    ImGui::DockBuilderDockWindow("Settings / Configuracion", leftBottomId);
    ImGui::DockBuilderDockWindow("Estacion de Telemetria (Telemetry Workbench)",
                                 centerId);
    ImGui::DockBuilderDockWindow("Interpretacion del Ingeniero de Pista",
                                 rightTopId);
    ImGui::DockBuilderDockWindow("Setup Toyota GR86 & Calculador de Presiones",
                                 rightBottomId);
  } else {
    // Compact / split-screen adaptive 2-column layout with tabbed right
    // workspace
    ImGuiID leftId = 0;
    ImGuiID rightId = 0;
    ImGui::DockBuilderSplitNode(dockMain, ImGuiDir_Left, 0.33f, &leftId,
                                &rightId);

    ImGuiID leftTopId = 0;
    ImGuiID leftBottomId = 0;
    ImGui::DockBuilderSplitNode(leftId, ImGuiDir_Up, 0.54f, &leftTopId,
                                &leftBottomId);

    ImGui::DockBuilderDockWindow("Gestor de Sesion y Circuito", leftTopId);
    ImGui::DockBuilderDockWindow("Ingeniero AI - Ollama / Google Gemini",
                                 leftBottomId);
    ImGui::DockBuilderDockWindow("Settings / Configuracion", leftBottomId);
    ImGui::DockBuilderDockWindow("Estacion de Telemetria (Telemetry Workbench)",
                                 rightId);
    ImGui::DockBuilderDockWindow("Setup Toyota GR86 & Calculador de Presiones",
                                 rightId);
    ImGui::DockBuilderDockWindow("Interpretacion del Ingeniero de Pista",
                                 rightId);
  }

  ImGui::DockBuilderFinish(dockspaceId);
}

void UIController::RenderGarageDashboard() {
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->Pos);
  ImGui::SetNextWindowSize(viewport->Size);
  ImGui::SetNextWindowViewport(viewport->ID);

  const ImGuiWindowFlags hostFlags =
      ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::Begin("RacingBuddyDockHost", nullptr, hostFlags);
  ImGui::PopStyleVar(3);

  const std::string hudLbl = FormatBindingLabel(settings_.toggleHudBinding);
  const std::string editLbl =
      FormatBindingLabel(settings_.toggleHudEditBinding);
  const std::string pttLbl = FormatBindingLabel(settings_.pushToTalkBinding);

  if (ImGui::BeginMenuBar()) {
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s v%s",
                       kAppName.data(), kVersionString.data());
    ImGui::Separator();
    ImGui::Text("Circuito: %s (ID %lld)",
                recording_.metadata.track.trackName.empty()
                    ? "N/A"
                    : recording_.metadata.track.trackName.c_str(),
                static_cast<long long>(recording_.metadata.track.trackId));
    ImGui::Separator();
    if (ImGui::SmallButton("Restaurar Layout")) {
      layoutBuilt_ = false;
    }
    ImGui::SameLine();
    char hudBtnBuf[96];
    if (settings_.toggleHudBinding.IsBound()) {
      std::snprintf(hudBtnBuf, sizeof(hudBtnBuf), "Modo HUD (%s)",
                    hudLbl.c_str());
    } else {
      std::snprintf(hudBtnBuf, sizeof(hudBtnBuf), "Modo HUD");
    }
    if (ImGui::SmallButton(hudBtnBuf)) {
      manualDashboardOverride_ = false;
      currentMode_ = UIMode::InCarHud;
    }
    if (!settings_.toggleHudBinding.IsBound() &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
      ImGui::SetTooltip("Sin atajo asignado aun: configuralo en Settings para "
                        "alternar con teclado o volante.");
    }
    ImGui::SameLine();
    char editBtnBuf[96];
    if (settings_.toggleHudEditBinding.IsBound()) {
      std::snprintf(editBtnBuf, sizeof(editBtnBuf), "Editar HUD (%s)",
                    editLbl.c_str());
    } else {
      std::snprintf(editBtnBuf, sizeof(editBtnBuf), "Editar HUD");
    }
    if (ImGui::SmallButton(editBtnBuf)) {
      manualDashboardOverride_ = false;
      currentMode_ = UIMode::InCarHud;
      hudEditMode_ = true;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Settings")) {
      showSettingsWindow_ = true;
      focusSettingsRequested_ = true;
    }
    ImGui::Separator();
    ImGui::TextDisabled("PTT: %s", pttLbl.c_str());
    ImGui::EndMenuBar();
  }

  const ImGuiID dockspaceId = ImGui::GetID("RacingBuddyDockSpace");
  const ImVec2 availSize = ImGui::GetContentRegionAvail();
  const bool isWideNow = (availSize.x >= 1220.0f);
  if (!layoutBuilt_ || isWideNow != lastWideLayout_) {
    BuildAdaptiveDockLayout(dockspaceId, availSize.x, availSize.y);
  }

  ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);
  ImGui::End();

  RenderSessionManagerPanel();
  workbenchView_.SetUnitSystem(settings_.unitSystem);
  workbenchView_.Render();
  interpretationView_.Render(
      currentAnalysis_, [this](float startM, float endM, float focusM) {
        workbenchView_.FocusDistanceRange(startM, endM, focusM);
      });
  setupView_.Render(recording_, currentSetupReport_, repo_,
                    settings_.unitSystem);
  aiTerminalPanel_.SetGeminiApiKey(settings_.geminiApiKey);
  aiTerminalPanel_.Render(recording_, currentAnalysis_, currentSetupReport_);
  if (aiTerminalPanel_.SyncChangesToSettings(settings_)) {
    SaveAppSettings();
  }

  if (showSettingsWindow_) {
    if (focusSettingsRequested_) {
      ImGui::SetNextWindowFocus();
      focusSettingsRequested_ = false;
    }
    const UnitSystem prevUnits = settings_.unitSystem;
    const auto res =
        settingsView_.Render(settings_, inputManager_, &showSettingsWindow_);
    if (res.settingsChanged) {
      SaveAppSettings();
      if (settings_.unitSystem != prevUnits) {
        workbenchView_.SetUnitSystem(settings_.unitSystem);
        SelectLap(selectedLapIdx_);
      }
    }
    if (res.reloadVoiceBackends) {
      reloadVoiceBackendsRequested_ = true;
    }
  }
}

void UIController::RenderSessionManagerPanel() {
  if (!ImGui::Begin("Gestor de Sesion y Circuito")) {
    ImGui::End();
    return;
  }

  const HWND ownerHwnd =
      static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);

  ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                     "Importar Telemetria Real (.ibt / Garage61 JSON)");
  RenderSectionHelpButton("session_manager");
  if (ImGui::Button("Abrir .ibt...")) {
    const std::string chosen = BrowseForTelemetryFile(ownerHwnd, true);
    if (!chosen.empty()) {
      std::snprintf(filePathBuf_, sizeof(filePathBuf_), "%s", chosen.c_str());
      LoadIbtFromPath(filePathBuf_);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button("Abrir Garage61 JSON...")) {
    const std::string chosen = BrowseForTelemetryFile(ownerHwnd, false);
    if (!chosen.empty()) {
      std::snprintf(filePathBuf_, sizeof(filePathBuf_), "%s", chosen.c_str());
      LoadGarage61FromPath(filePathBuf_);
    }
  }

  ImGui::InputText("Ruta Archivo", filePathBuf_, sizeof(filePathBuf_));
  if (ImGui::SmallButton("Cargar .ibt (Ruta)")) {
    LoadIbtFromPath(filePathBuf_);
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Cargar JSON (Ruta)")) {
    LoadGarage61FromPath(filePathBuf_);
  }

  ImGui::Separator();
  ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.55f, 1.0f),
                     "Modo Demo / Escenarios Sinteticos GR86 (Opcional)");
  if (ImGui::Combo("Escenario", &selectedScenarioIdx_, kScenarioNames,
                   IM_ARRAYSIZE(kScenarioNames))) {
    if (selectedScenarioIdx_ == 0) {
      ClearSessionData();
    } else {
      LoadSyntheticScenario(
          static_cast<SyntheticScenario>(selectedScenarioIdx_ - 1));
    }
  }

  ImGui::TextWrapped("%s", statusMessage_.c_str());
  ImGui::Separator();

  if (ghostManager_.HasActiveGhost()) {
    ImGui::TextColored(ImVec4(0.82f, 0.42f, 1.0f, 1.0f),
                       "Referencia Activa: %s",
                       FormatLapTimeMmSsMs(ghostManager_.ActiveLapTimeSeconds()).c_str());
  } else {
    ImGui::TextDisabled("Sin vuelta de referencia cargada.");
  }

  ImGui::Separator();
  ImGui::Text("Vueltas de la Sesion (%zu):", recording_.laps.size());
  ImGui::TextDisabled("Colores: Record (violeta) | Buen ritmo <=1s (verde) | Fuera ritmo (naranja) | Incidente (rojo)");

  // Find fastest valid clean lap in the current recording for Record / Pace classification
  float bestCleanTime = 0.0f;
  int bestCleanIdx = -1;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &l = recording_.laps[static_cast<std::size_t>(i)];
    if (l.isValid && !l.isOutLap && !l.isFirstLaunchLap &&
        l.incidentCount == 0 && l.lapTimeSeconds > 5.0f) {
      if (bestCleanIdx < 0 || l.lapTimeSeconds < bestCleanTime) {
        bestCleanTime = l.lapTimeSeconds;
        bestCleanIdx = i;
      }
    }
  }

  ImGui::BeginChild("LapList", ImVec2(-1.0f, -1.0f), true);
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &lap = recording_.laps[static_cast<std::size_t>(i)];
    const char *tag = "BUEN RITMO";
    ImVec4 textColor(0.28f, 0.92f, 0.45f, 1.0f); // Green = good pace

    if (lap.isOutLap) {
      tag = "OUTLAP";
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (lap.isFirstLaunchLap) {
      tag = "LARGADA 1 (Excluida)";
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (lap.incidentCount > 0) {
      tag = "INCIDENTE";
      textColor = ImVec4(1.0f, 0.36f, 0.36f, 1.0f); // Red
    } else if (!lap.isValid) {
      tag = "INCOMPLETA";
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (i == bestCleanIdx) {
      tag = "RECORD";
      textColor = ImVec4(0.82f, 0.42f, 1.0f, 1.0f); // Purple = session record
    } else if (bestCleanIdx >= 0 && (lap.lapTimeSeconds - bestCleanTime) > 1.0f) {
      tag = "FUERA DE RITMO";
      textColor = ImVec4(1.0f, 0.72f, 0.22f, 1.0f); // Orange/amber = off-pace (>1.0s)
    }

    char label[144];
    std::snprintf(label, sizeof(label), "Vuelta %2d | %s | %s%s",
                  lap.lapNumber, FormatLapTimeMmSsMs(lap.lapTimeSeconds).c_str(),
                  tag, lap.incidentCount > 0 ? " (1x+)" : "");
    ImGui::PushStyleColor(ImGuiCol_Text, textColor);
    if (ImGui::Selectable(label, selectedLapIdx_ == i)) {
      SelectLap(i);
    }
    ImGui::PopStyleColor();
  }
  ImGui::EndChild();

  ImGui::End();
}

void UIController::RenderPlaceholderPanels() {}

} // namespace rb::ui
