#include "ui/ui_controller.hpp"
#include "cars/car_registry.hpp"
#include "core/garage61_importer.hpp"
#include "core/i18n.hpp"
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
  const bool en = IsEnglish(GetActiveLanguage());
  ofn.lpstrFilter =
      isIbt
          ? (en ? L"iRacing Telemetry (*.ibt)\0*.ibt\0All Files (*.*)\0*.*\0"
                : L"iRacing Telemetry (*.ibt)\0*.ibt\0Todos los archivos (*.*)\0*.*\0")
          : (en ? L"Garage61 Telemetry JSON (*.json)\0*.json\0All Files (*.*)\0*.*\0"
                : L"Garage61 Telemetry JSON (*.json)\0*.json\0Todos los archivos (*.*)\0*.*\0");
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
  recording_ = TelemetryRecording{};
  loadedFileName_.clear();
  ghostManager_.Clear();
  refMode_ = ReferenceSelectionMode::AutoRecordOrTrackBest;
  refSessionLapIdx_ = -1;
  activeGhostOriginDesc_.clear();
  currentMath_ = MathChannelsData{};
  currentAnalysis_ = TelemetryAnalysisResult{};
  currentSetupReport_ = SetupDiagnosticReport{};
  selectedLapIdx_ = -1;
  workbenchView_.SetLapData(nullptr, nullptr, nullptr);
  statusMessage_ = Tr(GetActiveLanguage(),
                      "Sin telemetria cargada. Conecta iRacing o abre un archivo .ibt / Garage61 JSON.",
                      "No telemetry loaded. Connect iRacing or open an .ibt / Garage61 JSON file.");
}

int UIController::FindSessionRecordLapIndex() const noexcept {
  int bestIdx = -1;
  float bestTime = 0.0f;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &l = recording_.laps[static_cast<std::size_t>(i)];
    if (!GhostManager::IsLapEligibleForGhost(l)) {
      continue;
    }
    if (bestIdx < 0 || l.lapTimeSeconds < bestTime) {
      bestTime = l.lapTimeSeconds;
      bestIdx = i;
    }
  }
  return bestIdx;
}

void UIController::ApplySelectedReferenceGhost() {
  const AppLanguage lang = GetActiveLanguage();
  const int recIdx = FindSessionRecordLapIndex();

  if (refMode_ == ReferenceSelectionMode::SessionLap) {
    if (refSessionLapIdx_ < 0 || refSessionLapIdx_ >= static_cast<int>(recording_.laps.size())) {
      refSessionLapIdx_ = recIdx >= 0 ? recIdx : (!recording_.laps.empty() ? 0 : -1);
    }
    if (refSessionLapIdx_ >= 0 && refSessionLapIdx_ < static_cast<int>(recording_.laps.size())) {
      const auto &lap = recording_.laps[static_cast<std::size_t>(refSessionLapIdx_)];
      auto samples = GhostManager::BuildGhostSamplesFromLap(lap);
      if (ghostManager_.SetActiveGhost(lap.trackId, lap.lapTimeSeconds, std::move(samples),
                                       recording_.metadata.track.trackLengthMeters).has_value()) {
        activeGhostOriginDesc_ = std::string(Tr(lang, "Vuelta de sesion #", "Session Lap #")) +
                                 std::to_string(lap.lapNumber);
        return;
      }
    }
    ghostManager_.Clear();
    activeGhostOriginDesc_ = Tr(lang, "Vuelta no apta como referencia", "Lap ineligible as reference");
    return;
  }

  if (refMode_ == ReferenceSelectionMode::HistoricalDbBest) {
    if (repo_ && repo_->IsOpen() && recording_.metadata.track.trackId > 0) {
      const auto loadRes = ghostManager_.LoadBestFromRepository(
          *repo_, recording_.metadata.track.trackId, recording_.metadata.track.trackLengthMeters);
      if (loadRes.has_value() && loadRes.value()) {
        activeGhostOriginDesc_ = std::string(Tr(lang, "Record historico SQLite (ID ", "SQLite Track Record (ID ")) +
                                 std::to_string(recording_.metadata.track.trackId) + ")";
        return;
      }
    }
    ghostManager_.Clear();
    activeGhostOriginDesc_ = Tr(lang, "Sin record historico en SQLite para esta pista/variante",
                                "No SQLite historical record for this track/variant");
    return;
  }

  if (refMode_ == ReferenceSelectionMode::ImportedExternalGhost) {
    if (hasExternalGhost_ &&
        ghostManager_.SetActiveGhost(externalGhostTrackId_, externalGhostLapTimeSec_, externalGhostSamples_,
                                     recording_.metadata.track.trackLengthMeters).has_value()) {
      activeGhostOriginDesc_ = std::string(Tr(lang, "Ghost importado: ", "Imported Ghost: ")) + externalGhostLabel_;
      return;
    }
    ghostManager_.Clear();
    activeGhostOriginDesc_ = Tr(lang, "Sin ghost externo importado", "No external ghost imported");
    return;
  }

  // ReferenceSelectionMode::AutoRecordOrTrackBest:
  // 1) Offline / session RECORD comes first so any .ibt compares against its own clean RECORD lap.
  if (recIdx >= 0) {
    const auto &recLap = recording_.laps[static_cast<std::size_t>(recIdx)];
    auto samples = GhostManager::BuildGhostSamplesFromLap(recLap);
    if (ghostManager_.SetActiveGhost(recLap.trackId, recLap.lapTimeSeconds, std::move(samples),
                                     recording_.metadata.track.trackLengthMeters).has_value()) {
      activeGhostOriginDesc_ = std::string(Tr(lang, "RECORD sesion (Vuelta #", "Session RECORD (Lap #")) +
                               std::to_string(recLap.lapNumber) + ")";
      return;
    }
  }
  // 2) Fallback when session has no clean RECORD yet (e.g. outlaps/1x only) -> SQLite track+variant best.
  if (repo_ && repo_->IsOpen() && recording_.metadata.track.trackId > 0) {
    const auto loadRes = ghostManager_.LoadBestFromRepository(
        *repo_, recording_.metadata.track.trackId, recording_.metadata.track.trackLengthMeters);
    if (loadRes.has_value() && loadRes.value()) {
      activeGhostOriginDesc_ = std::string(Tr(lang, "Record historico SQLite (ID ", "SQLite Track Record (ID ")) +
                               std::to_string(recording_.metadata.track.trackId) + ")";
      return;
    }
  }
  ghostManager_.Clear();
  activeGhostOriginDesc_.clear();
}

bool UIController::ImportExternalGhostFromPath(const std::string &pathUtf8, bool isIbt) {
  auto res = isIbt ? ReadIbtFile(std::filesystem::path(pathUtf8))
                   : ImportGarage61JsonFile(std::filesystem::path(pathUtf8));
  const AppLanguage lang = GetActiveLanguage();
  if (!res) {
    statusMessage_ = std::string(Tr(lang, "Error al importar Ghost: ", "Failed to import Ghost: ")) +
                     std::string(ErrorCodeToString(res.error()));
    return false;
  }

  const auto &extRec = res.value();
  int bestIdx = -1;
  float bestTime = 0.0f;
  for (int i = 0; i < static_cast<int>(extRec.laps.size()); ++i) {
    const auto &l = extRec.laps[static_cast<std::size_t>(i)];
    if (!GhostManager::IsLapEligibleForGhost(l)) continue;
    if (bestIdx < 0 || l.lapTimeSeconds < bestTime) {
      bestTime = l.lapTimeSeconds;
      bestIdx = i;
    }
  }
  if (bestIdx < 0) {
    // Allow best valid-coverage non-outlap if external file is a single-lap hotlap without multi-lap tags
    for (int i = 0; i < static_cast<int>(extRec.laps.size()); ++i) {
      const auto &l = extRec.laps[static_cast<std::size_t>(i)];
      if (l.isOutLap || l.isInLap || l.isPaceLap || l.isIncomplete || l.lapTimeSeconds <= 12.0f || l.size() < 2) {
        continue;
      }
      if (bestIdx < 0 || l.lapTimeSeconds < bestTime) {
        bestTime = l.lapTimeSeconds;
        bestIdx = i;
      }
    }
  }

  if (bestIdx < 0) {
    statusMessage_ = Tr(lang, "El archivo seleccionado no contiene ninguna vuelta valida para Ghost.",
                        "Selected file has no valid lap usable as a Ghost.");
    return false;
  }

  const auto &picked = extRec.laps[static_cast<std::size_t>(bestIdx)];
  auto samples = GhostManager::BuildGhostSamplesFromLap(picked);
  if (!GhostManager::IsValidGhostSampleSet(picked.lapTimeSeconds, samples, extRec.metadata.track.trackLengthMeters)) {
    statusMessage_ = Tr(lang, "La mejor vuelta del archivo no supera la validacion fisica de Ghost.",
                        "Best lap in file failed physical Ghost validation.");
    return false;
  }

  hasExternalGhost_ = true;
  externalGhostTrackId_ = extRec.metadata.track.trackId;
  externalGhostLapTimeSec_ = picked.lapTimeSeconds;
  externalGhostSamples_ = std::move(samples);
  externalGhostLabel_ = std::filesystem::path(pathUtf8).filename().string() + " (L" +
                        std::to_string(picked.lapNumber) + ")";
  refMode_ = ReferenceSelectionMode::ImportedExternalGhost;
  ApplySelectedReferenceGhost();
  if (selectedLapIdx_ >= 0) {
    SelectLap(selectedLapIdx_, false);
  }
  statusMessage_ = std::string(Tr(lang, "Ghost externo cargado: ", "Loaded external Ghost: ")) +
                   externalGhostLabel_ + " [" + FormatLapTimeMmSsMs(externalGhostLapTimeSec_) + "]";
  return true;
}

void UIController::IngestCompletedLiveLap(LapTelemetryData lap) {
  loadedFileName_.clear();
  if (recording_.metadata.track.trackId == 0 && lap.size() > 0) {
    recording_.metadata.track.trackName = "Live iRacing Session";
    recording_.metadata.track.trackLengthMeters = lap.trackLengthMeters;
    recording_.metadata.isToyotaGr86 = true;
  }
  if (lap.trackId == 0 && recording_.metadata.track.trackId > 0) {
    lap.trackId = recording_.metadata.track.trackId;
  }
  if (!ghostManager_.HasActiveGhost() && repo_ && repo_->IsOpen() && lap.trackId > 0 &&
      refMode_ == ReferenceSelectionMode::AutoRecordOrTrackBest) {
    (void)ghostManager_.LoadBestFromRepository(*repo_, lap.trackId, recording_.metadata.track.trackLengthMeters);
  }
  recording_.laps.push_back(std::move(lap));
  const auto &stored = recording_.laps.back();
  StorageRepository *persistRepo = recording_.metadata.isToyotaGr86 ? repo_ : nullptr;
  if (refMode_ == ReferenceSelectionMode::AutoRecordOrTrackBest) {
    if (ghostManager_.ConsiderCompletedLap(stored, persistRepo)) {
      const AppLanguage lang = GetActiveLanguage();
      activeGhostOriginDesc_ = std::string(Tr(lang, "RECORD sesion (Vuelta #", "Session RECORD (Lap #")) +
                               std::to_string(stored.lapNumber) + ")";
    }
  }
  SelectLap(static_cast<int>(recording_.laps.size()) - 1, true);
  const AppLanguage lang = GetActiveLanguage();
  statusMessage_ =
      std::string(Tr(lang, "Vuelta en vivo registrada: ", "Live lap recorded: ")) +
      std::to_string(recording_.laps.size()) +
      Tr(lang, " vueltas.", " laps.");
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

bool UIController::LoadIbtFromPath(const std::string &pathUtf8) {
  auto res = ReadIbtFile(std::filesystem::path(pathUtf8));
  if (!res) {
    RB_LOG_ERROR("Failed to read .ibt file '{}': {}", pathUtf8,
                 ErrorCodeToString(res.error()));
    statusMessage_ =
        std::string(Tr(GetActiveLanguage(), "Error al leer .ibt: ", "Failed to read .ibt: ")) +
        std::string(ErrorCodeToString(res.error()));
    return false;
  }

  loadedFileName_ = std::filesystem::path(pathUtf8).filename().string();
  recording_ = std::move(res.value());
  refMode_ = ReferenceSelectionMode::AutoRecordOrTrackBest;
  refSessionLapIdx_ = -1;
  if (hasExternalGhost_ && externalGhostTrackId_ != 0 &&
      recording_.metadata.track.trackId != 0 &&
      externalGhostTrackId_ != recording_.metadata.track.trackId) {
    hasExternalGhost_ = false;
    externalGhostSamples_.clear();
    externalGhostLabel_.clear();
  }

  const int recIdx = FindSessionRecordLapIndex();
  if (repo_ && repo_->IsOpen() && recording_.metadata.track.trackId > 0) {
    (void)repo_->UpsertTrack(recording_.metadata.track);
    if (recIdx >= 0 && !recording_.metadata.carKey.empty()) {
      const auto &recLap = recording_.laps[static_cast<std::size_t>(recIdx)];
      const auto dbBest = repo_->LoadBestGhostForTrack(
          recording_.metadata.track.trackId, recording_.metadata.carKey);
      const bool beatsDb = !dbBest.has_value() || !dbBest.value().has_value() ||
                           (recLap.lapTimeSeconds < dbBest.value()->lapTimeSeconds - 0.001f);
      if (beatsDb) {
        const auto samples = GhostManager::BuildGhostSamplesFromLap(recLap);
        if (GhostManager::IsValidGhostSampleSet(recLap.lapTimeSeconds, samples,
                                                recording_.metadata.track.trackLengthMeters)) {
          (void)repo_->SaveGhostLap(recLap.trackId, recLap.lapTimeSeconds, true,
                                    samples, recording_.metadata.carKey);
        }
      }
    }
  }
  ApplySelectedReferenceGhost();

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
  SelectLap(firstIdx, true);
  const AppLanguage lang = GetActiveLanguage();
  statusMessage_ = std::string(Tr(lang, "Archivo .ibt cargado (", "Loaded .ibt file (")) +
                   std::to_string(recording_.laps.size()) +
                   Tr(lang, " vueltas).", " laps).");
  RB_LOG_INFO("Loaded .ibt '{}' ({} laps, track='{}', id={})", pathUtf8,
              recording_.laps.size(), recording_.metadata.track.trackName,
              recording_.metadata.track.trackId);
  return true;
}

bool UIController::LoadGarage61FromPath(const std::string &pathUtf8) {
  auto res = ImportGarage61JsonFile(std::filesystem::path(pathUtf8));
  if (!res) {
    RB_LOG_ERROR("Failed to import Garage61 JSON '{}': {}", pathUtf8,
                 ErrorCodeToString(res.error()));
    statusMessage_ = std::string(Tr(GetActiveLanguage(),
                                    "Error al importar Garage61 JSON: ",
                                    "Failed to import Garage61 JSON: ")) +
                     std::string(ErrorCodeToString(res.error()));
    return false;
  }

  loadedFileName_ = std::filesystem::path(pathUtf8).filename().string();
  recording_ = std::move(res.value());
  refMode_ = ReferenceSelectionMode::AutoRecordOrTrackBest;
  refSessionLapIdx_ = -1;

  const int recIdx = FindSessionRecordLapIndex();
  if (repo_ && repo_->IsOpen() && recording_.metadata.track.trackId > 0) {
    (void)repo_->UpsertTrack(recording_.metadata.track);
    if (recIdx >= 0 && !recording_.metadata.carKey.empty()) {
      const auto &recLap = recording_.laps[static_cast<std::size_t>(recIdx)];
      const auto dbBest = repo_->LoadBestGhostForTrack(
          recording_.metadata.track.trackId, recording_.metadata.carKey);
      const bool beatsDb = !dbBest.has_value() || !dbBest.value().has_value() ||
                           (recLap.lapTimeSeconds < dbBest.value()->lapTimeSeconds - 0.001f);
      if (beatsDb) {
        const auto samples = GhostManager::BuildGhostSamplesFromLap(recLap);
        if (GhostManager::IsValidGhostSampleSet(recLap.lapTimeSeconds, samples,
                                                recording_.metadata.track.trackLengthMeters)) {
          (void)repo_->SaveGhostLap(recLap.trackId, recLap.lapTimeSeconds, true,
                                    samples, recording_.metadata.carKey);
        }
      }
    }
  }
  ApplySelectedReferenceGhost();

  SelectLap(recording_.laps.empty() ? -1 : 0, true);
  const AppLanguage lang = GetActiveLanguage();
  statusMessage_ = std::string(Tr(lang, "JSON Garage61 cargado (", "Loaded Garage61 JSON (")) +
                   std::to_string(recording_.laps.size()) +
                   Tr(lang, " vueltas).", " laps).");
  RB_LOG_INFO("Loaded Garage61 JSON '{}' ({} laps)", pathUtf8,
              recording_.laps.size());
  return true;
}

void UIController::ReloadActiveTireCalibration() {
  activeTireCalibration_.reset();
  if (repo_ && repo_->IsOpen()) {
    const auto res = repo_->LoadTireCalibration(
        recording_.metadata.track.trackId, recording_.metadata.carKey);
    if (res.has_value() && res.value().has_value()) {
      activeTireCalibration_ = res.value();
    }
  }
}

void UIController::SelectLap(int index, bool persistStint) {
  if (index < 0 || index >= static_cast<int>(recording_.laps.size())) {
    selectedLapIdx_ = -1;
    currentMath_ = MathChannelsData{};
    currentAnalysis_ = TelemetryAnalysisResult{};
    currentCorners_.clear();
    historicalTrackRecordSec_ = 0.0f;
    workbenchView_.SetLapData(nullptr, nullptr, nullptr);
    empiricalLabView_.InvalidateStintCache();
    ++contextRevision_;
    return;
  }

  ReloadActiveTireCalibration();
  selectedLapIdx_ = index;
  const auto &lap = recording_.laps[static_cast<std::size_t>(index)];
  const auto &carSpec = CarRegistry::ResolveByCarId(recording_.metadata.carId).Spec();
  currentMath_ = ComputeMathChannels(lap, recording_.metadata.setup, &carSpec);
  currentAnalysis_ = AnalyzeLapTelemetry(
      lap, currentMath_, recording_.metadata.setup, &ghostManager_);
  currentCorners_ = SegmentLapCorners(lap, currentMath_, &ghostManager_);
  historicalTrackRecordSec_ = 0.0f;
  if (repo_ && repo_->IsOpen() && recording_.metadata.track.trackId > 0) {
    const auto dbBest = repo_->LoadBestGhostForTrack(
        recording_.metadata.track.trackId, recording_.metadata.carKey);
    if (dbBest.has_value() && dbBest.value().has_value()) {
      historicalTrackRecordSec_ = dbBest.value()->lapTimeSeconds;
    }
  }
  const TireCalibrationProfile *calPtr =
      (activeTireCalibration_.has_value() && activeTireCalibration_->isCalibrated)
          ? &(*activeTireCalibration_)
          : nullptr;
  currentSetupReport_ = DiagnoseVehicleSetup(
      recording_, &currentAnalysis_, selectedLapIdx_, settings_.unitSystem,
      calPtr);
  empiricalLabView_.InvalidateStintCache();
  if (persistStint && repo_ && repo_->IsOpen() && currentSetupReport_.validForSetupWork) {
    StoredSetupStint stintRow{};
    stintRow.trackId = recording_.metadata.track.trackId;
    stintRow.carKey = recording_.metadata.carKey;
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
  ++contextRevision_;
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
    if (actions.layoutChanged || actions.requestResetDefaults) {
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

    const AppLanguage lang = GetActiveLanguage();
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Gestor de Sesion y Circuito###SessionManagerWindow",
           "Session & Track Manager###SessionManagerWindow"),
        leftTopId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Ingeniero AI - Ollama / Google Gemini###AiTerminalWindow",
           "AI Engineer - Ollama / Google Gemini###AiTerminalWindow"),
        leftBottomId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Settings / Configuracion###SettingsWindow",
           "Settings###SettingsWindow"),
        leftBottomId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Estacion de Telemetria (Telemetry Workbench)###TelemetryWorkbenchWindow",
           "Telemetry Workbench###TelemetryWorkbenchWindow"),
        centerId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Laboratorio Empirico GR86###EmpiricalLabWindow",
           "GR86 Empirical Lab###EmpiricalLabWindow"),
        centerId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Interpretacion del Ingeniero de Pista###InterpretationWindow",
           "Trackside Engineer Interpretation###InterpretationWindow"),
        rightTopId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Setup Toyota GR86 & Calculador de Presiones###SetupWindow",
           "Toyota GR86 Setup & Pressure Calculator###SetupWindow"),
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

    const AppLanguage lang = GetActiveLanguage();
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Gestor de Sesion y Circuito###SessionManagerWindow",
           "Session & Track Manager###SessionManagerWindow"),
        leftTopId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Ingeniero AI - Ollama / Google Gemini###AiTerminalWindow",
           "AI Engineer - Ollama / Google Gemini###AiTerminalWindow"),
        leftBottomId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Settings / Configuracion###SettingsWindow",
           "Settings###SettingsWindow"),
        leftBottomId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Estacion de Telemetria (Telemetry Workbench)###TelemetryWorkbenchWindow",
           "Telemetry Workbench###TelemetryWorkbenchWindow"),
        rightId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Laboratorio Empirico GR86###EmpiricalLabWindow",
           "GR86 Empirical Lab###EmpiricalLabWindow"),
        rightId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Setup Toyota GR86 & Calculador de Presiones###SetupWindow",
           "Toyota GR86 Setup & Pressure Calculator###SetupWindow"),
        rightId);
    ImGui::DockBuilderDockWindow(
        Tr(lang, "Interpretacion del Ingeniero de Pista###InterpretationWindow",
           "Trackside Engineer Interpretation###InterpretationWindow"),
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

  const AppLanguage lang = GetActiveLanguage();
  const std::string hudLbl = FormatBindingLabel(settings_.toggleHudBinding, lang);
  const std::string editLbl =
      FormatBindingLabel(settings_.toggleHudEditBinding, lang);
  const std::string pttLbl = FormatBindingLabel(settings_.pushToTalkBinding, lang);

  if (ImGui::BeginMenuBar()) {
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s v%s",
                       kAppName.data(), kVersionString.data());
    ImGui::Separator();
    std::string trackDisp = recording_.metadata.track.trackName.empty()
                                ? "N/A"
                                : recording_.metadata.track.trackName;
    if (!recording_.metadata.track.trackConfig.empty()) {
      trackDisp += " - " + recording_.metadata.track.trackConfig;
    }
    ImGui::Text(Tr(lang, "Circuito: %s (ID %lld)", "Track: %s (ID %lld)"),
                trackDisp.c_str(),
                static_cast<long long>(recording_.metadata.track.trackId));
    ImGui::Separator();
    if (ImGui::SmallButton(Tr(lang, "Restaurar Layout", "Reset Layout"))) {
      layoutBuilt_ = false;
    }
    ImGui::SameLine();
    char hudBtnBuf[96];
    if (settings_.toggleHudBinding.IsBound()) {
      std::snprintf(hudBtnBuf, sizeof(hudBtnBuf), Tr(lang, "Modo HUD (%s)", "HUD Mode (%s)"),
                    hudLbl.c_str());
    } else {
      std::snprintf(hudBtnBuf, sizeof(hudBtnBuf), "%s", Tr(lang, "Modo HUD", "HUD Mode"));
    }
    if (ImGui::SmallButton(hudBtnBuf)) {
      manualDashboardOverride_ = false;
      currentMode_ = UIMode::InCarHud;
    }
    if (!settings_.toggleHudBinding.IsBound() &&
        ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
      ImGui::SetTooltip("%s", Tr(lang,
                                 "Sin atajo asignado aun: configuralo en Settings para alternar con teclado o volante.",
                                 "No shortcut bound yet: assign one in Settings to toggle via keyboard or wheel."));
    }
    ImGui::SameLine();
    char editBtnBuf[96];
    if (settings_.toggleHudEditBinding.IsBound()) {
      std::snprintf(editBtnBuf, sizeof(editBtnBuf), Tr(lang, "Editar HUD (%s)", "Edit HUD (%s)"),
                    editLbl.c_str());
    } else {
      std::snprintf(editBtnBuf, sizeof(editBtnBuf), "%s", Tr(lang, "Editar HUD", "Edit HUD"));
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
  {
    const HWND ownerHwnd =
        static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);
    const bool focusLab = focusEmpiricalLabRequested_;
    focusEmpiricalLabRequested_ = false;
    const auto labActions = empiricalLabView_.Render(
        recording_, currentSetupReport_, activeTireCalibration_, repo_,
        settings_.unitSystem,
        [ownerHwnd]() { return BrowseForTelemetryFile(ownerHwnd, true); },
        focusLab);
    if (labActions.calibrationChanged) {
      ReloadActiveTireCalibration();
      if (selectedLapIdx_ >= 0) {
        SelectLap(selectedLapIdx_, false);
      }
    }
  }
  interpretationView_.Render(
      currentAnalysis_, [this](float startM, float endM, float focusM) {
        workbenchView_.FocusDistanceRange(startM, endM, focusM);
      });
  setupView_.Render(recording_, currentSetupReport_, repo_,
                    settings_.unitSystem,
                    [this]() { focusEmpiricalLabRequested_ = true; });
  aiTerminalPanel_.SetApiKeys(settings_);
  aiTerminalPanel_.SetSessionExtras(currentCorners_, historicalTrackRecordSec_,
                                    ghostManager_.ActiveLapTimeSeconds(),
                                    activeGhostOriginDesc_);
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
      if (settings_.unitSystem != prevUnits || res.languageChanged) {
        workbenchView_.SetUnitSystem(settings_.unitSystem);
        empiricalLabView_.InvalidateStintCache();
        ApplySelectedReferenceGhost();
        if (recording_.laps.empty()) {
          statusMessage_ = Tr(GetActiveLanguage(),
                              "Sin telemetria cargada. Conecta iRacing o abre un archivo (.ibt / Garage61 JSON).",
                              "No telemetry loaded. Connect iRacing or open a telemetry file (.ibt / Garage61 JSON).");
        } else {
          SelectLap(selectedLapIdx_, false);
        }
      }
    }
    if (res.reloadVoiceBackends) {
      reloadVoiceBackendsRequested_ = true;
    }
  }
}

void UIController::RenderSessionManagerPanel() {
  const AppLanguage lang = GetActiveLanguage();
  if (!ImGui::Begin(Tr(lang,
                       "Gestor de Sesion y Circuito###SessionManagerWindow",
                       "Session & Track Manager###SessionManagerWindow"))) {
    ImGui::End();
    return;
  }

  const HWND ownerHwnd =
      static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);

  ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                     Tr(lang,
                        "Importar Telemetria Real (.ibt / Garage61 JSON)",
                        "Import Real Telemetry (.ibt / Garage61 JSON)"));
  RenderSectionHelpButton("session_manager");
  if (ImGui::Button(Tr(lang, "Abrir .ibt...", "Open .ibt..."))) {
    const std::string chosen = BrowseForTelemetryFile(ownerHwnd, true);
    if (!chosen.empty()) {
      LoadIbtFromPath(chosen);
    }
  }
  ImGui::SameLine();
  if (ImGui::Button(Tr(lang, "Abrir Garage61 JSON...", "Open Garage61 JSON..."))) {
    const std::string chosen = BrowseForTelemetryFile(ownerHwnd, false);
    if (!chosen.empty()) {
      LoadGarage61FromPath(chosen);
    }
  }

  if (!loadedFileName_.empty()) {
    ImGui::TextDisabled(Tr(lang, "Archivo: %s", "File: %s"), loadedFileName_.c_str());
  }

  ImGui::TextWrapped("%s", statusMessage_.c_str());
  ImGui::Separator();

  if (recording_.metadata.track.trackId > 0) {
    std::string trkFull = recording_.metadata.track.trackName;
    if (!recording_.metadata.track.trackConfig.empty()) {
      trkFull += " — " + recording_.metadata.track.trackConfig;
    }
    ImGui::TextDisabled(Tr(lang, "Pista/Variante: %s (ID %lld)", "Track/Layout: %s (ID %lld)"),
                        trkFull.c_str(),
                        static_cast<long long>(recording_.metadata.track.trackId));
  }

  if (ghostManager_.HasActiveGhost()) {
    ImGui::TextColored(ImVec4(0.82f, 0.42f, 1.0f, 1.0f),
                       Tr(lang, "Referencia Activa: %s", "Active Reference: %s"),
                       FormatLapTimeMmSsMs(ghostManager_.ActiveLapTimeSeconds()).c_str());
    if (!activeGhostOriginDesc_.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("(%s)", activeGhostOriginDesc_.c_str());
    }
  } else {
    ImGui::TextDisabled("%s", Tr(lang,
                                 "Sin vuelta de referencia cargada.",
                                 "No reference lap loaded."));
  }

  static constexpr const char *kRefModesEs[] = {
      "Auto (RECORD sesion / Live DB)",
      "Elegir vuelta de esta sesion",
      "Record historico SQLite (pista+variante)",
      "Ghost externo importado"};
  static constexpr const char *kRefModesEn[] = {
      "Auto (Session RECORD / Live DB)",
      "Pick lap from this session",
      "SQLite Track+Variant Record",
      "Imported external Ghost"};
  int refModeIdx = static_cast<int>(refMode_);
  ImGui::SetNextItemWidth(-1.0f);
  if (ImGui::Combo(Tr(lang, "Modo Ref.##RefMode", "Ref Mode##RefMode"), &refModeIdx,
                   IsEnglish(lang) ? kRefModesEn : kRefModesEs, 4)) {
    refMode_ = static_cast<ReferenceSelectionMode>(refModeIdx);
    ApplySelectedReferenceGhost();
    if (selectedLapIdx_ >= 0) {
      SelectLap(selectedLapIdx_, false);
    }
  }

  if (refMode_ == ReferenceSelectionMode::SessionLap && !recording_.laps.empty()) {
    const int recIdx = FindSessionRecordLapIndex();
    const std::string curPreview =
        (refSessionLapIdx_ >= 0 && refSessionLapIdx_ < static_cast<int>(recording_.laps.size()))
            ? (std::string(Tr(lang, "V", "L")) +
               std::to_string(recording_.laps[static_cast<std::size_t>(refSessionLapIdx_)].lapNumber) +
               " | " + FormatLapTimeMmSsMs(recording_.laps[static_cast<std::size_t>(refSessionLapIdx_)].lapTimeSeconds))
            : std::string(Tr(lang, "Seleccionar vuelta...", "Select lap..."));
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo(Tr(lang, "##RefLapPicker", "##RefLapPicker"), curPreview.c_str())) {
      for (int li = 0; li < static_cast<int>(recording_.laps.size()); ++li) {
        const auto &cl = recording_.laps[static_cast<std::size_t>(li)];
        if (cl.isPaceLap || cl.isIncomplete || cl.lapTimeSeconds <= 5.0f || cl.size() < 2) {
          continue;
        }
        char itemBuf[96];
        std::snprintf(itemBuf, sizeof(itemBuf), "%s %d | %s%s",
                      Tr(lang, "Vuelta", "Lap"), cl.lapNumber,
                      FormatLapTimeMmSsMs(cl.lapTimeSeconds).c_str(),
                      (li == recIdx) ? " [RECORD]" : (cl.incidentCount > 0 ? " (1x+)" : ""));
        const bool selected = (refSessionLapIdx_ == li);
        if (ImGui::Selectable(itemBuf, selected)) {
          refSessionLapIdx_ = li;
          ApplySelectedReferenceGhost();
          if (selectedLapIdx_ >= 0) {
            SelectLap(selectedLapIdx_, false);
          }
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
  } else if (refMode_ == ReferenceSelectionMode::ImportedExternalGhost) {
    if (ImGui::SmallButton(Tr(lang, "Importar Ghost .ibt...", "Import Ghost .ibt..."))) {
      const std::string chosen = BrowseForTelemetryFile(ownerHwnd, true);
      if (!chosen.empty()) {
        ImportExternalGhostFromPath(chosen, true);
      }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Importar Ghost JSON...", "Import Ghost JSON..."))) {
      const std::string chosen = BrowseForTelemetryFile(ownerHwnd, false);
      if (!chosen.empty()) {
        ImportExternalGhostFromPath(chosen, false);
      }
    }
    if (hasExternalGhost_ && externalGhostTrackId_ != 0 &&
        recording_.metadata.track.trackId != 0 &&
        externalGhostTrackId_ != recording_.metadata.track.trackId) {
      ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.22f, 1.0f),
                         Tr(lang,
                            "Aviso: el Ghost importado pertenece a otro TrackID (%lld).",
                            "Warning: imported Ghost belongs to TrackID %lld."),
                         static_cast<long long>(externalGhostTrackId_));
    }
  }

  ImGui::Separator();

  // Classify laps: find fastest valid clean lap and gather per-status & technical counts.
  float bestCleanTime = 0.0f;
  int bestCleanIdx = -1;
  int maxStintIdx = 1;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &l = recording_.laps[static_cast<std::size_t>(i)];
    if (l.stintIndex > maxStintIdx) {
      maxStintIdx = l.stintIndex;
    }
    if (l.isValid && !l.isOutLap && !l.isInLap && !l.isPaceLap &&
        !l.isIncomplete && !l.isFirstLaunchLap && l.incidentCount == 0 &&
        l.lapTimeSeconds > 5.0f) {
      if (bestCleanIdx < 0 || l.lapTimeSeconds < bestCleanTime) {
        bestCleanTime = l.lapTimeSeconds;
        bestCleanIdx = i;
      }
    }
  }

  int techCount = 0;
  int cleanPaceCount = 0;
  int offPaceCount = 0;
  int incidentCount = 0;
  int launchCount = 0;
  int inLapCount = 0;
  int excludedNonTechCount = 0;
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &l = recording_.laps[static_cast<std::size_t>(i)];
    const bool isTech = !l.isOutLap && !l.isPaceLap && !l.isIncomplete;
    if (isTech) {
      ++techCount;
    }
    if (l.isPaceLap || l.isOutLap || l.isIncomplete) {
      ++excludedNonTechCount;
    } else if (l.isInLap) {
      ++inLapCount;
    } else if (l.isFirstLaunchLap) {
      ++launchCount;
    } else if (l.incidentCount > 0) {
      ++incidentCount;
    } else if (!l.isValid) {
      ++excludedNonTechCount;
    } else if (bestCleanIdx >= 0 && (l.lapTimeSeconds - bestCleanTime) > 1.0f &&
               i != bestCleanIdx) {
      ++offPaceCount;
    } else {
      ++cleanPaceCount;
    }
  }

  ImGui::Text(Tr(lang, "Vueltas de la Sesion (%zu):", "Session Laps (%zu):"), recording_.laps.size());
  ImGui::TextDisabled(
      Tr(lang,
         "Totales: %zu | Tecnicas: %d | Limpias: %d | Fuera Ritmo: %d | Incidentes: %d | Largada: %d | Inlap: %d | Out/Pace/Incomp: %d",
         "Total: %zu | Technical: %d | Clean: %d | Off-Pace: %d | Incidents: %d | Launch: %d | In-lap: %d | Out/Pace/Incomp: %d"),
      recording_.laps.size(), techCount, cleanPaceCount, offPaceCount,
      incidentCount, launchCount, inLapCount, excludedNonTechCount);
  ImGui::TextDisabled("%s",
      Tr(lang,
         "Colores: Record (violeta) | Buen ritmo <=1s (verde) | Fuera ritmo (naranja) | Incidente (rojo) | Largada (celeste) | Inlap (teal)",
         "Colors: Record (purple) | On pace <=1s (green) | Off pace (amber) | Incident (red) | Launch (sky) | In-lap (teal)"));

  ImGui::BeginChild("LapList", ImVec2(-1.0f, -1.0f), true);
  for (int i = 0; i < static_cast<int>(recording_.laps.size()); ++i) {
    const auto &lap = recording_.laps[static_cast<std::size_t>(i)];
    const char *tag = Tr(lang, "BUEN RITMO", "ON PACE");
    ImVec4 textColor(0.28f, 0.92f, 0.45f, 1.0f); // Green = good pace
    bool includedInTechnical = !lap.isOutLap && !lap.isPaceLap && !lap.isIncomplete;
    bool includedInSetupPace = false;

    if (lap.isPaceLap) {
      tag = Tr(lang, "PACE / PREVIA", "PACE / GRID");
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (lap.isOutLap) {
      tag = "OUTLAP";
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (lap.isIncomplete) {
      tag = Tr(lang, "INCOMPLETA", "INCOMPLETE");
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
    } else if (lap.isInLap) {
      tag = "INLAP";
      textColor = ImVec4(0.32f, 0.78f, 0.78f, 1.0f); // Teal
    } else if (lap.isFirstLaunchLap) {
      tag = lap.incidentCount > 0 ? Tr(lang, "LARGADA (1x+)", "LAUNCH (1x+)") : Tr(lang, "LARGADA", "LAUNCH");
      textColor = ImVec4(0.36f, 0.76f, 1.0f, 1.0f); // Sky-blue
    } else if (lap.incidentCount > 0) {
      tag = Tr(lang, "INCIDENTE", "INCIDENT");
      textColor = ImVec4(1.0f, 0.36f, 0.36f, 1.0f); // Red
    } else if (!lap.isValid) {
      tag = Tr(lang, "INCOMPLETA", "INCOMPLETE");
      textColor = ImVec4(0.60f, 0.64f, 0.70f, 1.0f); // Gray
      includedInTechnical = false;
    } else if (i == bestCleanIdx) {
      tag = "RECORD";
      textColor = ImVec4(0.82f, 0.42f, 1.0f, 1.0f); // Purple = session record
      includedInSetupPace = true;
    } else if (bestCleanIdx >= 0 && (lap.lapTimeSeconds - bestCleanTime) > 1.0f) {
      tag = Tr(lang, "FUERA DE RITMO", "OFF PACE");
      textColor = ImVec4(1.0f, 0.72f, 0.22f, 1.0f); // Orange/amber = off-pace (>1.0s)
    } else {
      includedInSetupPace = true;
    }

    const char *incSuffix =
        (!lap.isFirstLaunchLap && lap.incidentCount > 0) ? " (1x+)" : "";
    const char *refuelSuffix = lap.hadRefuel ? Tr(lang, " [Recarga]", " [Refuel]") : "";

    auto formatWetnessShort = [lang](int8_t w) -> const char* {
      switch (w) {
        case 2: return Tr(lang, "Casi seco", "Mostly Dry");
        case 3: return Tr(lang, "Humedo", "Damp");
        case 4: return Tr(lang, "Mojado leve", "Light Wet");
        case 5: return Tr(lang, "Mojado", "Wet");
        case 6: return Tr(lang, "Muy mojado", "Very Wet");
        case 7: return Tr(lang, "Encharcado", "Standing Water");
        default: return Tr(lang, "Seco", "Dry");
      }
    };

    char weatherSuffix[72] = "";
    if (lap.hasWeatherData) {
      const float trkDisp = TempCToDisplay(lap.avgTrackTempC, settings_.unitSystem);
      const char *tUnit = TempUnitLabel(settings_.unitSystem);
      if (lap.maxTrackWetness >= 2 || lap.maxPrecipitationPct > 1.0f) {
        std::snprintf(weatherSuffix, sizeof(weatherSuffix), " | %.1f%s %.0f%% %s",
                      trkDisp, tUnit, lap.avgHumidityPct, formatWetnessShort(lap.maxTrackWetness));
      } else if (lap.avgHumidityPct > 0.5f) {
        std::snprintf(weatherSuffix, sizeof(weatherSuffix), " | %.1f%s %.0f%%",
                      trkDisp, tUnit, lap.avgHumidityPct);
      } else {
        std::snprintf(weatherSuffix, sizeof(weatherSuffix), " | %.1f%s",
                      trkDisp, tUnit);
      }
    }

    char label[256];
    if (maxStintIdx > 1) {
      std::snprintf(label, sizeof(label), Tr(lang, "V%2d [S%d] | %s | %s%s%s%s", "L%2d [S%d] | %s | %s%s%s%s"),
                    lap.lapNumber, lap.stintIndex,
                    FormatLapTimeMmSsMs(lap.lapTimeSeconds).c_str(), tag,
                    incSuffix, refuelSuffix, weatherSuffix);
    } else {
      std::snprintf(label, sizeof(label), Tr(lang, "Vuelta %2d | %s | %s%s%s%s", "Lap %2d | %s | %s%s%s%s"),
                    lap.lapNumber,
                    FormatLapTimeMmSsMs(lap.lapTimeSeconds).c_str(), tag,
                    incSuffix, refuelSuffix, weatherSuffix);
    }

    ImGui::PushStyleColor(ImGuiCol_Text, textColor);
    if (ImGui::Selectable(label, selectedLapIdx_ == i)) {
      SelectLap(i);
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) {
      ImGui::BeginTooltip();
      ImGui::Text(Tr(lang, "Vuelta %d | Stint %d | %.2f %s quemados", "Lap %d | Stint %d | %.2f %s burned"),
                  lap.lapNumber, lap.stintIndex,
                  FuelLitersToDisplay(lap.fuelBurnedLiters, settings_.unitSystem),
                  FuelUnitLabel(settings_.unitSystem));
      if (lap.hasWeatherData) {
        ImGui::TextColored(
            ImVec4(0.45f, 0.85f, 1.0f, 1.0f),
            Tr(lang,
               "Clima: Pista %.1f %s | Aire %.1f %s | Humedad %.0f%% | Viento %.0f %s | %s (Lluvia %.0f%%)",
               "Weather: Track %.1f %s | Air %.1f %s | Humidity %.0f%% | Wind %.0f %s | %s (Rain %.0f%%)"),
            TempCToDisplay(lap.avgTrackTempC, settings_.unitSystem), TempUnitLabel(settings_.unitSystem),
            TempCToDisplay(lap.avgAirTempC, settings_.unitSystem), TempUnitLabel(settings_.unitSystem),
            lap.avgHumidityPct,
            SpeedKmhToDisplay(lap.avgWindSpeedKmh, settings_.unitSystem), SpeedUnitLabel(settings_.unitSystem),
            formatWetnessShort(lap.maxTrackWetness),
            lap.maxPrecipitationPct);
      }
      if (includedInTechnical) {
        ImGui::TextColored(
            ImVec4(0.35f, 0.90f, 0.60f, 1.0f), "%s",
            Tr(lang,
               "Analisis tecnicos (Fuel / Peso / Rake / Chasis / Aero): INCLUIDA",
               "Technical analysis (Fuel / Weight / Rake / Chassis / Aero): INCLUDED"));
        if (lap.incidentCount > 0 || lap.isInLap) {
          ImGui::TextDisabled("%s",
              Tr(lang,
                 "Muestras dentro de pitlane o picos de impacto se filtran a 60 Hz.",
                 "Pit-lane samples and crash acceleration spikes are filtered out at 60 Hz."));
        }
      } else {
        ImGui::TextColored(
            ImVec4(0.75f, 0.75f, 0.75f, 1.0f), "%s",
            Tr(lang,
               "Analisis por vuelta (Rake / Chasis / Aero): EXCLUIDA (su consumo neto si suma al Fuel total)",
               "Per-lap analysis (Rake / Chassis / Aero): EXCLUDED (net fuel burn still counts toward stint total)"));
      }
      if (includedInSetupPace) {
        ImGui::TextColored(
            ImVec4(0.35f, 0.90f, 0.60f, 1.0f), "%s",
            Tr(lang,
               "Ritmo / Record / Ghost / Setup GR86: INCLUIDA",
               "Pace / Record / Ghost / GR86 Setup: INCLUDED"));
      } else {
        ImGui::TextColored(
            ImVec4(1.0f, 0.70f, 0.30f, 1.0f), "%s",
            Tr(lang,
               "Ritmo / Record / Ghost / Setup GR86: EXCLUIDA",
               "Pace / Record / Ghost / GR86 Setup: EXCLUDED"));
      }
      ImGui::EndTooltip();
    }
  }
  ImGui::EndChild();

  ImGui::End();
}

void UIController::RenderPlaceholderPanels() {}

} // namespace rb::ui
