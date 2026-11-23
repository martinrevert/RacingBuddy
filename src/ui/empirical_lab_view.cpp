#include "ui/empirical_lab_view.hpp"
#include "core/i18n.hpp"
#include "core/ibt_reader.hpp"
#include "ui/suspension_visual_widget.hpp"
#include "ui/tire_visual_widget.hpp"

#include <imgui.h>
#include <implot.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace rb::ui {

bool EmpiricalLabView::LoadIbtRecording(const std::string& pathUtf8,
                                        TelemetryRecording& outRec,
                                        std::string& outLabel) {
    if (pathUtf8.empty()) return false;
    auto res = ReadIbtFile(std::filesystem::path(pathUtf8));
    if (!res) {
        statusNote_ = std::string(Tr(GetActiveLanguage(), "Error al leer .ibt: ", "Failed to read .ibt: ")) +
                      std::string(ErrorCodeToString(res.error()));
        return false;
    }
    outRec = std::move(res.value());
    outLabel = std::filesystem::path(pathUtf8).filename().string();
    return true;
}

void EmpiricalLabView::RecomputeSweep(UnitSystem unitSystem) {
    sweepResult_ = AnalyzePressureSweep(sweepRuns_, sweepLabels_, unitSystem);
}

void EmpiricalLabView::RecomputeAeroSweep(UnitSystem unitSystem) {
    aeroSweepResult_ = AnalyzeAeroWingSweep(aeroSweepRuns_, aeroSweepLabels_, unitSystem);
}

void EmpiricalLabView::RecomputeAB(UnitSystem unitSystem) {
    if (hasRunA_ && hasRunB_) {
        abResult_ = CompareSetupRunsAB(runA_, runB_, labelA_, labelB_, unitSystem);
    } else {
        abResult_ = SetupABComparisonResult{};
    }
}

EmpiricalLabActions EmpiricalLabView::Render(const TelemetryRecording& activeRecording,
                                             const SetupDiagnosticReport& activeSetupReport,
                                             const std::optional<TireCalibrationProfile>& activeCalibration,
                                             StorageRepository* repo,
                                             UnitSystem unitSystem,
                                             const BrowseIbtCallback& browseIbtFn,
                                             bool focusWindow) {
    EmpiricalLabActions actions{};
    const AppLanguage lang = GetActiveLanguage();

    if (focusWindow) {
        ImGui::SetNextWindowFocus();
    }
    if (!ImGui::Begin(Tr(lang,
                         "Laboratorio Empirico GR86###EmpiricalLabWindow",
                         "GR86 Empirical Lab###EmpiricalLabWindow"))) {
        ImGui::End();
        return actions;
    }

    if (cachedLang_ != lang) {
        if (!sweepRuns_.empty()) RecomputeSweep(unitSystem);
        if (!aeroSweepRuns_.empty()) RecomputeAeroSweep(unitSystem);
        if (hasRunA_ && hasRunB_) RecomputeAB(unitSystem);
        stintCacheDirty_ = true;
        cachedLang_ = lang;
    }

    if (!manualInitialized_) {
        if (activeCalibration.has_value() && activeCalibration->isCalibrated) {
            manualHotFrontPsi_ = activeCalibration->targetHotPsiFront;
            manualHotRearPsi_ = activeCalibration->targetHotPsiRear;
            manualTempMinC_ = activeCalibration->optimalTempMinC;
            manualTempPeakC_ = activeCalibration->optimalTempPeakC;
            manualTempMaxC_ = activeCalibration->optimalTempMaxC;
            manualInitialized_ = true;
        } else if (!activeRecording.laps.empty()) {
            manualHotFrontPsi_ = std::clamp(0.5f * (activeSetupReport.tires.corners[0].lastHotPsi +
                                                    activeSetupReport.tires.corners[1].lastHotPsi),
                                            22.0f, 33.0f);
            manualHotRearPsi_ = std::clamp(0.5f * (activeSetupReport.tires.corners[2].lastHotPsi +
                                                   activeSetupReport.tires.corners[3].lastHotPsi),
                                           22.0f, 33.0f);
            manualInitialized_ = true;
        }
    }

    // Refresh stint evolution cache whenever session, tire readings, calibration, language, or unit system changes
    const float curTempSig = activeSetupReport.tires.corners[0].avgTempC +
                             activeSetupReport.tires.corners[1].avgTempC * 10.0f +
                             activeSetupReport.tires.corners[2].avgTempC * 100.0f;
    const float curPsiSig = activeSetupReport.tires.corners[0].lastHotPsi +
                            activeSetupReport.tires.corners[2].lastHotPsi * 10.0f;
    const bool needRefresh = stintCacheDirty_ ||
                             cachedTrackId_ != activeRecording.metadata.track.trackId ||
                             cachedLapCount_ != activeRecording.laps.size() ||
                             std::fabs(cachedFirstTempSignature_ - curTempSig) > 0.05f ||
                             std::fabs(cachedFirstHotPsiSignature_ - curPsiSig) > 0.05f ||
                             cachedUsingCal_ != activeSetupReport.tires.usingEmpiricalCalibration ||
                             std::fabs(cachedTargetHotF_ - activeSetupReport.tires.targetHotPsiFront) > 0.01f ||
                             cachedUnits_ != unitSystem;
    if (needRefresh && !activeRecording.laps.empty()) {
        cachedEvolution_ = AnalyzeStintThermalEvolution(activeRecording, activeSetupReport.tires, unitSystem);
        cachedChassisLab_ = AnalyzeStintChassisAndSuspension(activeRecording, unitSystem);
        cachedAeroLab_ = AnalyzeStintAerodynamics(activeRecording, unitSystem);
        cachedTrackId_ = activeRecording.metadata.track.trackId;
        cachedLapCount_ = activeRecording.laps.size();
        cachedFirstTempSignature_ = curTempSig;
        cachedFirstHotPsiSignature_ = curPsiSig;
        cachedUsingCal_ = activeSetupReport.tires.usingEmpiricalCalibration;
        cachedTargetHotF_ = activeSetupReport.tires.targetHotPsiFront;
        cachedUnits_ = unitSystem;
        stintCacheDirty_ = false;
    }

    // Unmistakable High-Contrast Calibration Mode Banner (CON BARRIDO vs SIN BARRIDO)
    {
        const bool hasSweep = activeCalibration.has_value() && activeCalibration->isCalibrated;
        const ImVec4 bgCol = hasSweep ? ImVec4(0.08f, 0.24f, 0.14f, 0.95f) : ImVec4(0.28f, 0.19f, 0.06f, 0.95f);
        const ImVec4 borderCol = hasSweep ? ImVec4(0.25f, 0.88f, 0.48f, 1.0f) : ImVec4(0.98f, 0.72f, 0.22f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, bgCol);
        ImGui::PushStyleColor(ImGuiCol_Border, borderCol);
        ImGui::BeginChild("CalibrationModeBanner", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);
        if (hasSweep) {
            const char* scopeLbl = (activeCalibration->trackId == 0)
                                       ? Tr(lang, "Global GR86", "Global GR86")
                                       : Tr(lang, "Este Circuito", "This Track");
            ImGui::TextColored(ImVec4(0.32f, 0.96f, 0.56f, 1.0f),
                               Tr(lang,
                                  "[MODO ACTIVO: CALIBRADO POR BARRIDO .IBT (%s - %d tandas)]",
                                  "[ACTIVE MODE: CALIBRATED BY .IBT SWEEP (%s - %d runs)]"),
                               scopeLbl, activeCalibration->runsAnalyzed);
            ImGui::Text(Tr(lang,
                           "Meta en caliente medida -> Del: %s | Tras: %s | Ventana: %.0f-%.0f%s (Techo %.0f%s)",
                           "Measured hot target -> Front: %s | Rear: %s | Window: %.0f-%.0f%s (Ceiling %.0f%s)"),
                        FormatPressureValue(activeCalibration->targetHotPsiFront, unitSystem).c_str(),
                        FormatPressureValue(activeCalibration->targetHotPsiRear, unitSystem).c_str(),
                        TempCToDisplay(activeCalibration->optimalTempMinC, unitSystem),
                        TempCToDisplay(activeCalibration->optimalTempPeakC, unitSystem),
                        TempUnitLabel(unitSystem),
                        TempCToDisplay(activeCalibration->optimalTempMaxC, unitSystem),
                        TempUnitLabel(unitSystem));
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.26f, 1.0f), "%s",
                               Tr(lang,
                                  "[SIN BARRIDO CALIBRADO — MODO IGUALACION L/R POR EJE + CORONA OMI/IMO]",
                                  "[NO CALIBRATED SWEEP — AXLE L/R EQUALIZATION + OMI/IMO CROWN MODE]"));
            ImGui::TextWrapped("%s",
                Tr(lang,
                   "Todavia no guardaste un Barrido de Presion (.ibt). RacingBuddy iguala automaticamente Izquierda/Derecha en caliente "
                   "hacia el lado de mayor grip efectivo del eje y corrige corona abombada/concava. Para medir el pico real de agarre P95, "
                   "usa la pestana 'Barrido de Presion (.ibt)'.",
                   "You have not saved a Pressure Sweep (.ibt) yet. RacingBuddy automatically equalizes hot Left/Right pressures toward the "
                   "axle's higher-effective-grip tire and corrects crowned/cupped tread. To measure true P95 peak grip, use the 'Pressure Sweep (.ibt)' tab."));
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
    }

    if (!statusNote_.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", statusNote_.c_str());
    }

    ImGui::Separator();

    if (ImGui::BeginTabBar("EmpiricalLabTabs")) {
        // =========================================================================
        // TAB 1: 4-Tire End-of-Run Graphic & Stint Thermal Evolution
        // =========================================================================
        if (ImGui::BeginTabItem(Tr(lang, "Neumaticos & Evolucion de Stint###EmpiricalTab1",
                                   "Tires & Stint Evolution###EmpiricalTab1"))) {
            if (activeRecording.laps.empty()) {
                ImGui::TextDisabled("%s", Tr(lang,
                                             "Carga un archivo .ibt o completa una tanda para visualizar el grafico de 4 neumaticos y la evolucion termica.",
                                             "Load an .ibt file or complete a stint to visualize the 4-tire chart and thermal evolution."));
            } else {
                // Sensor Mode Badge
                const ImVec4 modeCol = (cachedEvolution_.sensorMode == IbtTireChannelMode::Dynamic60Hz)
                                           ? ImVec4(0.25f, 0.92f, 0.55f, 1.0f)
                                           : ImVec4(0.95f, 0.78f, 0.30f, 1.0f);
                ImGui::TextColored(modeCol, "[%s]", cachedEvolution_.sensorModeBadge.c_str());
                ImGui::TextWrapped("%s", cachedEvolution_.sensorModeExplanation.c_str());
                ImGui::Spacing();

                // Native 4-Tire End-of-Run Visual + Stint Behavior & Cold Suggestions
                RenderEndOfRunTireGraphic(activeSetupReport.tires, &cachedEvolution_, unitSystem, "LabEndOfRunTires");

                ImGui::Separator();

                // Plot 1: Dynamic 60Hz Grip vs Temp Bell Curve (when available)
                if (cachedEvolution_.hasMeasuredTempCurve && !cachedEvolution_.tempBins.empty()) {
                    std::vector<float> temps;
                    std::vector<float> combG;
                    std::vector<float> latG;
                    temps.reserve(cachedEvolution_.tempBins.size());
                    combG.reserve(cachedEvolution_.tempBins.size());
                    latG.reserve(cachedEvolution_.tempBins.size());
                    for (const auto& b : cachedEvolution_.tempBins) {
                        temps.push_back(TempCToDisplay(b.tempC, unitSystem));
                        combG.push_back(b.peakCombinedG95);
                        latG.push_back(b.peakLatG95);
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Curva Empirica Agarre (G) vs Temperatura Carcasa##EmpTempCurve",
                                             "Empirical Grip Curve (G) vs Carcass Temp##EmpTempCurve"),
                                          ImVec2(-1, 210))) {
                        const char* tempAxis = (unitSystem == UnitSystem::Metric)
                                                   ? Tr(lang, "Temp Carcasa (C)", "Carcass Temp (C)")
                                                   : Tr(lang, "Temp Carcasa (F)", "Carcass Temp (F)");
                        ImPlot::SetupAxes(tempAxis, Tr(lang, "Agarre P95 (G)", "P95 Grip (G)"));
                        ImPlot::PlotLine(Tr(lang, "Agarre Combinado P95 (G)", "Combined P95 Grip (G)"),
                                         temps.data(), combG.data(), static_cast<int>(temps.size()));
                        ImPlot::PlotLine(Tr(lang, "Agarre Lateral P95 (G)", "Lateral P95 Grip (G)"),
                                         temps.data(), latG.data(), static_cast<int>(temps.size()));
                        ImPlot::EndPlot();
                    }
                }

                // Plot 2: Lap-by-Lap Grip & Balance Evolution (always works on GR86 pit-snapshot .ibt!)
                if (!cachedEvolution_.lapPoints.empty()) {
                    std::vector<float> lapNums;
                    std::vector<float> lapCombG;
                    std::vector<float> lapLatG;
                    std::vector<float> lapUndersteer;
                    for (const auto& pt : cachedEvolution_.lapPoints) {
                        if (pt.isOutLap) continue;
                        lapNums.push_back(static_cast<float>(pt.lapNumber));
                        lapCombG.push_back(pt.peakCombinedG95);
                        lapLatG.push_back(pt.peakLatG95);
                        lapUndersteer.push_back(pt.meanUndersteerGradDeg);
                    }
                    if (!lapNums.empty() && ImPlot::BeginPlot(Tr(lang,
                                                                 "Evolucion de Agarre por Vuelta (60 Hz Dinamico)##LapGripEvol",
                                                                 "Lap-by-Lap Grip Evolution (Dynamic 60 Hz)##LapGripEvol"),
                                                              ImVec2(-1, 220))) {
                        ImPlot::SetupAxes(Tr(lang, "Vuelta #", "Lap #"), Tr(lang, "Agarre P95 (G)", "P95 Grip (G)"));
                        ImPlot::PlotLine(Tr(lang, "G Combinado P95", "Combined G P95"),
                                         lapNums.data(), lapCombG.data(), static_cast<int>(lapNums.size()));
                        ImPlot::PlotScatter(Tr(lang, "G Combinado P95", "Combined G P95"),
                                            lapNums.data(), lapCombG.data(), static_cast<int>(lapNums.size()));
                        ImPlot::PlotLine(Tr(lang, "G Lateral P95", "Lateral G P95"),
                                         lapNums.data(), lapLatG.data(), static_cast<int>(lapNums.size()));
                        ImPlot::EndPlot();
                    }
                }

                // Quick manual / override calibration controls
                if (ImGui::CollapsingHeader(Tr(lang,
                                               "Ajuste Manual de Meta Calibrada (SQLite)##ManualCalHdr",
                                               "Manual Calibrated Target Override (SQLite)##ManualCalHdr"))) {
                    ImGui::SetNextItemWidth(130.0f);
                    ImGui::SliderFloat(Tr(lang, "Meta Caliente Del (psi)", "Front Hot Target (psi)"),
                                       &manualHotFrontPsi_, 23.0f, 33.0f, "%.1f psi");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(130.0f);
                    ImGui::SliderFloat(Tr(lang, "Meta Caliente Tras (psi)", "Rear Hot Target (psi)"),
                                       &manualHotRearPsi_, 23.0f, 33.0f, "%.1f psi");
                    ImGui::SetNextItemWidth(110.0f);
                    ImGui::SliderFloat(Tr(lang, "Temp Min (C)", "Min Temp (C)"),
                                       &manualTempMinC_, 60.0f, 95.0f, "%.0f C");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(110.0f);
                    ImGui::SliderFloat(Tr(lang, "Temp Pico (C)", "Peak Temp (C)"),
                                       &manualTempPeakC_, manualTempMinC_ + 5.0f, 110.0f, "%.0f C");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(110.0f);
                    ImGui::SliderFloat(Tr(lang, "Temp Techo (C)", "Ceiling Temp (C)"),
                                       &manualTempMaxC_, manualTempPeakC_ + 3.0f, 118.0f, "%.0f C");

                    auto saveManual = [&](int64_t targetTrackId) {
                        if (!repo || !repo->IsOpen()) return;
                        TireCalibrationProfile p{};
                        p.trackId = targetTrackId;
                        p.targetHotPsiFront = manualHotFrontPsi_;
                        p.targetHotPsiRear = manualHotRearPsi_;
                        p.optimalTempMinC = manualTempMinC_;
                        p.optimalTempPeakC = manualTempPeakC_;
                        p.optimalTempMaxC = manualTempMaxC_;
                        p.trackTempRefC = activeRecording.metadata.track.trackTempC;
                        p.runsAnalyzed = 1;
                        p.isCalibrated = true;
                        p.notes = Tr(lang,
                                     "Calibracion ajustada desde Laboratorio Empirico GR86.",
                                     "Calibration overridden from GR86 Empirical Lab.");
                        if (repo->SaveTireCalibration(p).has_value()) {
                            actions.calibrationChanged = true;
                            stintCacheDirty_ = true;
                            statusNote_ = (targetTrackId == 0)
                                              ? Tr(lang, "Calibracion Global GR86 guardada en SQLite.",
                                                   "Global GR86 calibration saved to SQLite.")
                                              : Tr(lang, "Calibracion guardada para este circuito en SQLite.",
                                                   "Track-specific calibration saved to SQLite.");
                        }
                    };

                    if (ImGui::Button(Tr(lang, "Guardar Global GR86", "Save Global GR86"))) saveManual(0);
                    ImGui::SameLine();
                    if (activeRecording.metadata.track.trackId > 0 &&
                        ImGui::Button(Tr(lang, "Guardar para Este Circuito", "Save for This Track"))) {
                        saveManual(activeRecording.metadata.track.trackId);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(Tr(lang,
                                         "Borrar Calibracion (Usar OMI/IMO sin meta fija)",
                                         "Clear Calibration (Use L/R Equalization + OMI/IMO)")) && repo && repo->IsOpen()) {
                        (void)repo->ClearTireCalibration(0);
                        if (activeRecording.metadata.track.trackId > 0) {
                            (void)repo->ClearTireCalibration(activeRecording.metadata.track.trackId);
                        }
                        manualInitialized_ = false;
                        actions.calibrationChanged = true;
                        stintCacheDirty_ = true;
                        statusNote_ = Tr(lang,
                                         "Calibracion eliminada: las presiones se calculan ahora por analisis empirico de corona OMI/IMO e igualacion L/R sin meta fija.",
                                         "Calibration cleared: pressures now use empirical OMI/IMO crown analysis and L/R axle equalization without a fixed target.");
                    }
                }
            }
            ImGui::EndTabItem();
        }

        // =========================================================================
        // TAB 2: Multi-Run Hot Pressure Sweep
        // =========================================================================
        if (ImGui::BeginTabItem(Tr(lang, "Barrido de Presion (.ibt)###EmpiricalTab2",
                                   "Pressure Sweep (.ibt)###EmpiricalTab2"))) {
            if (ImGui::CollapsingHeader(Tr(lang,
                                           "Protocolo Cientifico de Barrido en Test Drive (4 pasos)##SweepProtocolHdr",
                                           "Test Drive Scientific Sweep Protocol (4 steps)##SweepProtocolHdr"),
                                        ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::BulletText("%s", Tr(lang,
                                           "1. Configura iRacing Test Drive con Static Sky (temperatura de pista fija) y mismo setup mecanico.",
                                           "1. Set up iRacing Test Drive with Static Sky (constant track temp) and identical mechanical setup."));
                ImGui::BulletText("%s", Tr(lang,
                                           "2. Haz 3 o 4 tandas de 4-5 vueltas limpias variando SOLO la presion en frio (ej: Minima, +1.5 psi, +3.0 psi, +4.5 psi).",
                                           "2. Run 3 or 4 stints of 4-5 clean laps varying ONLY cold starting pressure (e.g. Minimum, +1.5 psi, +3.0 psi, +4.5 psi)."));
                ImGui::BulletText("%s", Tr(lang,
                                           "3. Al terminar cada tanda, entra a boxes / ESC para que iRacing guarde LastHotPressure y LastTempsOMI en el .ibt.",
                                           "3. At the end of each stint, pit/ESC so iRacing writes LastHotPressure and LastTempsOMI into the .ibt."));
                ImGui::BulletText("%s", Tr(lang,
                                           "4. Agrega los .ibt aqui abajo: RacingBuddy cruzara presion real en boxes vs agarre P95 (60 Hz) y tiempo de vuelta.",
                                           "4. Add the .ibt files below: RacingBuddy will correlate hot pressure vs P95 grip (60 Hz) and lap time."));
            }

            if (ImGui::Button(Tr(lang, "Agregar .ibt al Barrido...", "Add .ibt to Sweep...")) && browseIbtFn) {
                const std::string chosen = browseIbtFn();
                TelemetryRecording rec{};
                std::string lbl;
                if (LoadIbtRecording(chosen, rec, lbl)) {
                    sweepRuns_.push_back(std::move(rec));
                    sweepLabels_.push_back(std::move(lbl));
                    RecomputeSweep(unitSystem);
                    statusNote_ = std::string(Tr(lang, "Archivo agregado al barrido (", "File added to sweep (")) +
                                  std::to_string(sweepRuns_.size()) +
                                  Tr(lang, " tandas).", " runs).");
                }
            }
            ImGui::SameLine();
            if (!activeRecording.laps.empty() && ImGui::Button(Tr(lang, "Agregar Sesion Actual", "Add Current Session"))) {
                sweepRuns_.push_back(activeRecording);
                sweepLabels_.push_back(
                    std::string(Tr(lang, "Sesion Actual (", "Current Session (")) +
                    FormatPressureValue(
                        0.5f * (activeRecording.metadata.setup.startingColdPsi[0] + activeRecording.metadata.setup.startingColdPsi[1]),
                        unitSystem) +
                    ")");
                RecomputeSweep(unitSystem);
            }
            ImGui::SameLine();
            if (!sweepRuns_.empty() && ImGui::Button(Tr(lang, "Quitar Ultimo", "Remove Last"))) {
                sweepRuns_.pop_back();
                sweepLabels_.pop_back();
                RecomputeSweep(unitSystem);
            }
            ImGui::SameLine();
            if (!sweepRuns_.empty() && ImGui::Button(Tr(lang, "Limpiar Barrido", "Clear Sweep"))) {
                sweepRuns_.clear();
                sweepLabels_.clear();
                sweepResult_ = PressureSweepResult{};
            }

            for (const auto& w : sweepResult_.warnings) {
                ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "! %s", w.c_str());
            }

            if (sweepResult_.valid && !sweepResult_.runs.empty()) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.30f, 0.94f, 0.55f, 1.0f), "%s", sweepResult_.verdict.c_str());

                if (ImGui::Button(Tr(lang, "Aplicar y Guardar Calibracion Global GR86", "Apply & Save Global GR86 Calibration")) &&
                    repo && repo->IsOpen()) {
                    TireCalibrationProfile cal = sweepResult_.recommendedCalibration;
                    cal.trackId = 0;
                    if (repo->SaveTireCalibration(cal).has_value()) {
                        manualHotFrontPsi_ = cal.targetHotPsiFront;
                        manualHotRearPsi_ = cal.targetHotPsiRear;
                        manualTempMinC_ = cal.optimalTempMinC;
                        manualTempPeakC_ = cal.optimalTempPeakC;
                        manualTempMaxC_ = cal.optimalTempMaxC;
                        actions.calibrationChanged = true;
                        stintCacheDirty_ = true;
                        statusNote_ = Tr(lang,
                                         "Calibracion empirica global guardada y aplicada al Motor de Setup y al Ingeniero AI.",
                                         "Global empirical calibration saved and applied to Setup Engine and AI Engineer.");
                    }
                }
                if (sweepResult_.recommendedCalibration.trackId > 0) {
                    ImGui::SameLine();
                    if (ImGui::Button(Tr(lang, "Guardar Solo para Este Circuito", "Save for This Track Only")) &&
                        repo && repo->IsOpen()) {
                        TireCalibrationProfile cal = sweepResult_.recommendedCalibration;
                        if (repo->SaveTireCalibration(cal).has_value()) {
                            actions.calibrationChanged = true;
                            stintCacheDirty_ = true;
                            statusNote_ = Tr(lang,
                                             "Calibracion empirica guardada para el circuito actual.",
                                             "Empirical calibration saved for current track.");
                        }
                    }
                }

                // Sweep Plots
                std::vector<float> hotX;
                std::vector<float> combGY;
                std::vector<float> latGY;
                std::vector<float> crownY;
                std::vector<float> steerY;
                for (const auto& r : sweepResult_.runs) {
                    hotX.push_back(PressurePsiToDisplay(r.hotFrontPsi, unitSystem));
                    combGY.push_back(r.peakCombinedG95);
                    latGY.push_back(r.peakLatG95);
                    crownY.push_back(TempDeltaCToDisplay(r.frontCrownDeltaC, unitSystem));
                    steerY.push_back(r.steeringDegPerG);
                }

                if (ImPlot::BeginPlot(Tr(lang,
                                         "Agarre Empirico (G) vs Presion Caliente##SweepGripVsHot",
                                         "Empirical Grip (G) vs Hot Pressure##SweepGripVsHot"),
                                      ImVec2(-1, 210))) {
                    const char* pressAxis = (unitSystem == UnitSystem::Metric)
                                                ? Tr(lang, "Presion Caliente Del (kPa)", "Front Hot Pressure (kPa)")
                                                : Tr(lang, "Presion Caliente Del (psi)", "Front Hot Pressure (psi)");
                    ImPlot::SetupAxes(pressAxis, Tr(lang, "Agarre P95 (G)", "P95 Grip (G)"));
                    ImPlot::PlotLine(Tr(lang, "G Combinado P95", "Combined G P95"),
                                     hotX.data(), combGY.data(), static_cast<int>(hotX.size()));
                    ImPlot::PlotScatter(Tr(lang, "G Combinado P95", "Combined G P95"),
                                        hotX.data(), combGY.data(), static_cast<int>(hotX.size()));
                    ImPlot::PlotLine(Tr(lang, "G Lateral P95", "Lateral G P95"),
                                     hotX.data(), latGY.data(), static_cast<int>(hotX.size()));
                    ImPlot::EndPlot();
                }

                if (ImPlot::BeginPlot(Tr(lang,
                                         "Corona dTp y Sensibilidad Direccion vs Presion Caliente##SweepCrownSteer",
                                         "Crown dTp & Steering Sensitivity vs Hot Pressure##SweepCrownSteer"),
                                      ImVec2(-1, 185))) {
                    const char* pressAxis = (unitSystem == UnitSystem::Metric)
                                                ? Tr(lang, "Presion Caliente Del (kPa)", "Front Hot Pressure (kPa)")
                                                : Tr(lang, "Presion Caliente Del (psi)", "Front Hot Pressure (psi)");
                    ImPlot::SetupAxes(pressAxis, Tr(lang, "dTp / deg por G", "dTp / deg per G"));
                    ImPlot::PlotLine(Tr(lang, "Corona dTp Del (0 = plana)", "Front Crown dTp (0 = flat)"),
                                     hotX.data(), crownY.data(), static_cast<int>(hotX.size()));
                    ImPlot::PlotLine(Tr(lang, "Volante deg / G", "Steering deg / G"),
                                     hotX.data(), steerY.data(), static_cast<int>(hotX.size()));
                    ImPlot::EndPlot();
                }

                // Sweep Table
                if (ImGui::BeginTable("PressureSweepTable", 9, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn(Tr(lang, "Tanda", "Run"));
                    ImGui::TableSetupColumn(Tr(lang, "Frio Del", "Front Cold"));
                    ImGui::TableSetupColumn(Tr(lang, "Caliente Del", "Front Hot"));
                    ImGui::TableSetupColumn(Tr(lang, "Caliente Tras", "Rear Hot"));
                    ImGui::TableSetupColumn(Tr(lang, "Mejor Vuelta", "Best Lap"));
                    ImGui::TableSetupColumn("G Comb P95");
                    ImGui::TableSetupColumn("G Lat P95");
                    ImGui::TableSetupColumn(Tr(lang, "dTp Del", "Front dTp"));
                    ImGui::TableSetupColumn(Tr(lang, "Volante/G", "Steer/G"));
                    ImGui::TableHeadersRow();

                    for (int i = 0; i < static_cast<int>(sweepResult_.runs.size()); ++i) {
                        const auto& r = sweepResult_.runs[static_cast<std::size_t>(i)];
                        const bool isWin = (i == sweepResult_.bestRunIndex);
                        ImGui::TableNextRow();
                        if (isWin) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(30, 90, 50, 110));
                        ImGui::TableNextColumn(); ImGui::Text("%s%s", isWin ? "* " : "", r.label.c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatPressureValue(r.startingColdFrontPsi, unitSystem).c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatPressureValue(r.hotFrontPsi, unitSystem).c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatPressureValue(r.hotRearPsi, unitSystem).c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatLapTimeMmSsMs(r.bestLapSec).c_str());
                        ImGui::TableNextColumn(); ImGui::Text("%.2f G", r.peakCombinedG95);
                        ImGui::TableNextColumn(); ImGui::Text("%.2f G", r.peakLatG95);
                        ImGui::TableNextColumn(); ImGui::Text("%+.1f%s", TempDeltaCToDisplay(r.frontCrownDeltaC, unitSystem), TempUnitLabel(unitSystem));
                        ImGui::TableNextColumn(); ImGui::Text("%.1f", r.steeringDegPerG);
                    }
                    ImGui::EndTable();
                }
            }
            ImGui::EndTabItem();
        }

        // =========================================================================
        // TAB 3: Full-Stint Chassis, Roll, Suspension & Fuel/Weight/Variable Rake
        // =========================================================================
        if (ImGui::BeginTabItem(Tr(lang, "Chasis, Rolido & Suspension###EmpiricalTab3",
                                   "Chassis, Roll & Suspension###EmpiricalTab3"))) {
            if (activeRecording.laps.empty() || !cachedChassisLab_.valid) {
                ImGui::TextDisabled("%s", Tr(lang,
                                             "Carga un archivo .ibt para analizar rolido, cabeceo, 4 suspensiones y rake variable por combustible en toda la tanda.",
                                             "Load an .ibt file to analyze full-stint roll, pitch, 4-corner suspension and fuel-driven variable rake."));
            } else {
                const auto& cl = cachedChassisLab_;
                const auto& fp = cl.fuelAndPlatform;

                ImGui::TextColored(ImVec4(0.30f, 0.90f, 0.80f, 1.0f), "%s", cl.summary.c_str());
                if (cl.hasRealRideHeightData || cl.hasBrakeAbsCutData || cl.hasSteeringTorqueData) {
                    ImGui::Spacing();
                    if (cl.hasRealRideHeightData) {
                        const ImVec4 splitCol = cl.splitterBottomingDetected
                                                    ? ImVec4(1.0f, 0.42f, 0.36f, 1.0f)
                                                    : ImVec4(0.45f, 0.92f, 0.62f, 1.0f);
                        ImGui::TextColored(
                            splitCol,
                            Tr(lang,
                               "Sensores 60Hz Chasis: Rake Dinamico %+.1f %s | Altura Min. Splitter (CFSR): %.1f %s%s",
                               "60Hz Chassis Sensors: Dynamic Rake %+.1f %s | Min Splitter Height (CFSR): %.1f %s%s"),
                            LengthMmToDisplay(cl.meanDynamicRakeMm, unitSystem),
                            LengthFineUnitLabel(unitSystem),
                            LengthMmToDisplay(cl.minSplitterRideHeightMm, unitSystem),
                            LengthFineUnitLabel(unitSystem),
                            cl.splitterBottomingDetected
                                ? Tr(lang, " [ROCE ASFALTO]", " [BOTTOMING]")
                                : "");
                    }
                    if (cl.hasBrakeAbsCutData || cl.hasSteeringTorqueData) {
                        std::string extraLine;
                        char tmpBuf[160]{};
                        if (cl.hasBrakeAbsCutData) {
                            std::snprintf(tmpBuf, sizeof(tmpBuf),
                                          Tr(lang,
                                             "Recorte ABS (BrakeABScutPct): Pico %.0f%% / Prom %.0f%%",
                                             "ABS Pressure Cut (BrakeABScutPct): Peak %.0f%% / Avg %.0f%%"),
                                          cl.maxBrakeAbsCutPct, cl.meanBrakeAbsCutPct);
                            extraLine += tmpBuf;
                        }
                        if (cl.hasSteeringTorqueData) {
                            if (!extraLine.empty()) extraLine += "  |  ";
                            std::snprintf(tmpBuf, sizeof(tmpBuf),
                                          Tr(lang,
                                             "FFB Direccion: Pico %.1f N*m (Saturacion Del: %.1f%%)",
                                             "Steering FFB: Peak %.1f N*m (Front Saturation: %.1f%%)"),
                                          cl.peakSteeringTorqueNm, cl.frontTireTorqueDropoffPct);
                            extraLine += tmpBuf;
                        }
                        const ImVec4 ffbCol = (cl.frontTireTorqueDropoffPct > 12.0f || cl.maxBrakeAbsCutPct > 35.0f)
                                                  ? ImVec4(1.0f, 0.78f, 0.30f, 1.0f)
                                                  : ImVec4(0.75f, 0.85f, 0.95f, 1.0f);
                        ImGui::TextColored(ffbCol, "%s", extraLine.c_str());
                    }
                }
                for (const auto& recTxt : cl.recommendations) {
                    ImGui::Bullet();
                    ImGui::TextWrapped("%s", recTxt.c_str());
                }

                ImGui::Spacing();
                RenderSuspensionPlatformGraphic(cl, unitSystem, "Lab4SuspGraphic");

                ImGui::Separator();

                // Section A: Fuel Burn, Weight Shift & Dynamic Variable Rake across the ENTIRE stint
                ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.28f, 1.0f),
                                   Tr(lang,
                                      "Consumo de Combustible, Peso del Auto y Rake Variable (%d vueltas tecnicas de %d totales | %d recargas)",
                                      "Fuel Burn, Vehicle Mass & Variable Rake (%d technical laps of %d total | %d pit refuels)"),
                                   fp.totalLapsAnalyzed, fp.totalRecordingLaps, fp.refuelStops);
                if (fp.incidentLapsIncluded > 0 || fp.launchLapsIncluded > 0 || fp.inLapsIncluded > 0) {
                    ImGui::TextDisabled(
                        Tr(lang,
                           "Vueltas en analisis tecnico (%d): %d limpias (Setup) | %d largada | %d inlap | %d con incidente (pitlane y picos filtrados a 60 Hz).",
                           "Technical analysis laps (%d): %d clean (Setup) | %d rolling launch | %d in-lap | %d with incidents (pitlane/spikes filtered at 60 Hz)."),
                        fp.totalLapsAnalyzed, fp.cleanLapsAnalyzed, fp.launchLapsIncluded,
                        fp.inLapsIncluded, fp.incidentLapsIncluded);
                }
                ImGui::TextWrapped("%s", fp.summary.c_str());
                for (const auto& fTxt : fp.findings) {
                    ImGui::Bullet();
                    ImGui::TextWrapped("%s", fTxt.c_str());
                }

                if (fp.stints.size() >= 2) {
                    ImGui::Spacing();
                    ImGui::TextColored(ImVec4(0.55f, 0.88f, 1.0f, 1.0f),
                                       Tr(lang,
                                          "Desglose por Stint (%zu stints detectados tras paradas en boxes):",
                                          "Per-Stint Breakdown (%zu stints detected across pit stops):"),
                                       fp.stints.size());
                    if (ImGui::BeginTable("PerStintSummaryTable", 6,
                                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                              ImGuiTableFlags_SizingStretchProp)) {
                        ImGui::TableSetupColumn("Stint", ImGuiTableColumnFlags_WidthStretch, 0.45f);
                        ImGui::TableSetupColumn(Tr(lang, "Vueltas", "Laps"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
                        ImGui::TableSetupColumn(Tr(lang, "Combustible Quemado", "Fuel Burned"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
                        ImGui::TableSetupColumn(Tr(lang, "Peso Perdido", "Weight Loss"), ImGuiTableColumnFlags_WidthStretch, 0.90f);
                        ImGui::TableSetupColumn(Tr(lang, "Rake Inicio -> Fin", "Rake Start -> End"), ImGuiTableColumnFlags_WidthStretch, 1.25f);
                        ImGui::TableSetupColumn(Tr(lang, "Delta Rake", "Rake Delta"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
                        ImGui::TableHeadersRow();
                        const char* fuelU = FuelUnitLabel(unitSystem);
                        const char* fineU = LengthFineUnitLabel(unitSystem);
                        for (const auto& st : fp.stints) {
                            ImGui::TableNextRow();
                            ImGui::TableNextColumn();
                            ImGui::Text("S%d", st.stintIndex);
                            ImGui::TableNextColumn();
                            ImGui::Text(Tr(lang, "V%d-V%d (%d)", "L%d-L%d (%d)"),
                                        st.startLapNumber, st.endLapNumber, st.lapCount);
                            ImGui::TableNextColumn();
                            ImGui::Text("%.2f %s (%.1f->%.1f)",
                                        FuelLitersToDisplay(st.fuelUsedL, unitSystem), fuelU,
                                        FuelLitersToDisplay(st.fuelStartL, unitSystem),
                                        FuelLitersToDisplay(st.fuelEndL, unitSystem));
                            ImGui::TableNextColumn();
                            ImGui::Text("-%.2f kg", st.weightLossKg);
                            ImGui::TableNextColumn();
                            ImGui::Text("%.2f -> %.2f %s",
                                        LengthMmToDisplay(st.rakeStartMm, unitSystem),
                                        LengthMmToDisplay(st.rakeEndMm, unitSystem), fineU);
                            ImGui::TableNextColumn();
                            ImGui::Text("%+.2f %s",
                                        LengthMmToDisplay(st.rakeDriftMm, unitSystem), fineU);
                        }
                        ImGui::EndTable();
                    }
                    ImGui::Spacing();
                }

                if (!fp.lapPoints.empty()) {
                    std::vector<float> lapX, fuelY, massY, rakeY, noseY;
                    for (const auto& pt : fp.lapPoints) {
                        lapX.push_back(static_cast<float>(pt.lapNumber));
                        fuelY.push_back(FuelLitersToDisplay(pt.fuelEndL, unitSystem));
                        massY.push_back(pt.estimatedMassKg);
                        rakeY.push_back(LengthMmToDisplay(pt.dynamicRakeMm, unitSystem));
                        noseY.push_back(pt.estimatedNoseWeightPct);
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Rake Dinamico y Combustible a lo largo de la Tanda##StintRakeFuel",
                                             "Dynamic Rake & Fuel Across Stint##StintRakeFuel"),
                                          ImVec2(-1, 200))) {
                        const char* rakeFuelAxis = (unitSystem == UnitSystem::Metric)
                                                       ? Tr(lang, "Rake (mm) / Combustible (L)", "Rake (mm) / Fuel (L)")
                                                       : Tr(lang, "Rake (in) / Combustible (gal)", "Rake (in) / Fuel (gal)");
                        ImPlot::SetupAxes(Tr(lang, "Vuelta #", "Lap #"), rakeFuelAxis);
                        ImPlot::PlotLine(Tr(lang, "Rake Dinamico", "Dynamic Rake"),
                                         lapX.data(), rakeY.data(), static_cast<int>(lapX.size()));
                        ImPlot::PlotScatter(Tr(lang, "Rake Dinamico", "Dynamic Rake"),
                                            lapX.data(), rakeY.data(), static_cast<int>(lapX.size()));
                        ImPlot::PlotLine(Tr(lang, "Combustible Fin Vuelta", "Lap-End Fuel"),
                                         lapX.data(), fuelY.data(), static_cast<int>(lapX.size()));
                        ImPlot::EndPlot();
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Evolucion de Peso del Auto (kg) y Nose Weight (%)##StintWeightNose",
                                             "Vehicle Mass (kg) & Nose Weight (%) Evolution##StintWeightNose"),
                                          ImVec2(-1, 180))) {
                        ImPlot::SetupAxes(Tr(lang, "Vuelta #", "Lap #"),
                                          Tr(lang, "Peso (kg) / Nose Weight (%)", "Weight (kg) / Nose Weight (%)"));
                        ImPlot::PlotLine("Nose Weight (%)", lapX.data(), noseY.data(), static_cast<int>(lapX.size()));
                        ImPlot::PlotScatter("Nose Weight (%)", lapX.data(), noseY.data(), static_cast<int>(lapX.size()));
                        ImPlot::EndPlot();
                    }
                }

                ImGui::Separator();

                // Section B: 60Hz Stint Body Roll & Pitch Platform Scatter
                ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s",
                                   Tr(lang,
                                      "Rolido y Cabeceo del Chasis (60 Hz Agregado de Tanda)",
                                      "Chassis Roll & Pitch (60 Hz Stint Aggregate)"));
                if (!cl.scatterLatG.empty() && ImPlot::BeginPlot(Tr(lang,
                                                                     "Rolido Carroceria (deg) vs Aceleracion Lateral (G)##StintBodyRoll",
                                                                     "Body Roll (deg) vs Lateral Acceleration (G)##StintBodyRoll"),
                                                                 ImVec2(-1, 200))) {
                    ImPlot::SetupAxes("LatAccel (G)", "Roll (deg)");
                    ImPlot::PlotScatter(Tr(lang, "Muestras Tanda", "Stint Samples"),
                                        cl.scatterLatG.data(), cl.scatterRollDeg.data(), static_cast<int>(cl.scatterLatG.size()));
                    ImPlot::EndPlot();
                }
                if (!cl.scatterLongG.empty() && ImPlot::BeginPlot(Tr(lang,
                                                                      "Cabeceo / Dive (deg) vs Aceleracion Longitudinal (G)##StintPitchDive",
                                                                      "Pitch / Dive (deg) vs Longitudinal Acceleration (G)##StintPitchDive"),
                                                                  ImVec2(-1, 185))) {
                    ImPlot::SetupAxes(Tr(lang, "LongAccel (G) [Neg = Frenada]", "LongAccel (G) [Neg = Braking]"),
                                      "Pitch (deg)");
                    ImPlot::PlotScatter(Tr(lang, "Muestras Tanda", "Stint Samples"),
                                        cl.scatterLongG.data(), cl.scatterPitchDeg.data(), static_cast<int>(cl.scatterLongG.size()));
                    ImPlot::EndPlot();
                }
            }
            ImGui::EndTabItem();
        }

        // =========================================================================
        // TAB 4: Aerodynamics Lab (Single-Stint Speed Balance + 5/10/15 deg Wing Sweep)
        // =========================================================================
        if (ImGui::BeginTabItem(Tr(lang, "Aerodinamia (Ala 5/10/15)###EmpiricalTab4",
                                   "Aerodynamics (Wing 5/10/15)###EmpiricalTab4"))) {
            if (activeRecording.laps.empty() || !cachedAeroLab_.valid) {
                ImGui::TextDisabled("%s", Tr(lang,
                                             "Carga un archivo .ibt para analizar balance aerodinamico (curva lenta vs rapida) y squat de aleron.",
                                             "Load an .ibt file to analyze aerodynamic balance (low vs high speed) and rear wing squat."));
            } else {
                const auto& al = cachedAeroLab_;
                const ImVec4 vCol = (al.recommendedWingDeg != al.currentWingDeg)
                                        ? ImVec4(1.0f, 0.78f, 0.28f, 1.0f)
                                        : ImVec4(0.30f, 0.92f, 0.55f, 1.0f);
                ImGui::TextColored(vCol, "%s", al.verdict.c_str());
                ImGui::TextDisabled(Tr(lang,
                                       "Agregado de Tanda (%d vueltas) | Ala actual: %d deg | Recomendada: %d deg",
                                       "Stint Aggregate (%d laps) | Current Wing: %d deg | Recommended: %d deg"),
                                    al.lapsAggregated, al.currentWingDeg, al.recommendedWingDeg);
                for (const auto& n : al.notes) {
                    ImGui::Bullet();
                    ImGui::TextWrapped("%s", n.c_str());
                }

                if (!al.speedBins.empty()) {
                    std::vector<float> spdX, usY, latGY;
                    for (const auto& b : al.speedBins) {
                        spdX.push_back(SpeedKmhToDisplay(b.centerSpeedKmh, unitSystem));
                        usY.push_back(b.meanUndersteerGradDeg);
                        latGY.push_back(b.peakLatG95);
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Balance Ackermann (+Sub/-Sob) vs Velocidad en Curva##AeroSpeedBal",
                                             "Ackermann Balance (+Push/-Loose) vs Corner Speed##AeroSpeedBal"),
                                          ImVec2(-1, 205))) {
                        ImPlot::SetupAxes(SpeedUnitLabel(unitSystem),
                                          Tr(lang, "Gradiente Ackermann (deg)", "Ackermann Gradient (deg)"));
                        ImPlot::PlotLine(Tr(lang, "Ackermann (+Sub/-Sob)", "Ackermann (+Push/-Loose)"),
                                         spdX.data(), usY.data(), static_cast<int>(spdX.size()));
                        ImPlot::PlotScatter(Tr(lang, "Ackermann (+Sub/-Sob)", "Ackermann (+Push/-Loose)"),
                                            spdX.data(), usY.data(), static_cast<int>(spdX.size()));
                        ImPlot::EndPlot();
                    }
                }
            }

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "%s",
                               Tr(lang,
                                  "Barrido de Aleron Trasero (5 deg / 10 deg / 15 deg) — Punta vs Curva Rapida",
                                  "Rear Wing Sweep (5 deg / 10 deg / 15 deg) — Top Speed vs Fast Corner"));
            if (ImGui::Button(Tr(lang, "Agregar .ibt Aero...", "Add Aero .ibt...")) && browseIbtFn) {
                TelemetryRecording rec{};
                std::string lbl;
                if (LoadIbtRecording(browseIbtFn(), rec, lbl)) {
                    aeroSweepRuns_.push_back(std::move(rec));
                    aeroSweepLabels_.push_back(std::move(lbl));
                    RecomputeAeroSweep(unitSystem);
                }
            }
            ImGui::SameLine();
            if (!activeRecording.laps.empty() && ImGui::Button(Tr(lang, "Agregar Sesion Actual (Aero)", "Add Current Session (Aero)"))) {
                aeroSweepRuns_.push_back(activeRecording);
                aeroSweepLabels_.push_back(
                    std::string(Tr(lang, "Sesion (", "Session (")) +
                    std::to_string(static_cast<int>(activeRecording.metadata.setup.rearWingAngle)) + " deg)");
                RecomputeAeroSweep(unitSystem);
            }
            ImGui::SameLine();
            if (!aeroSweepRuns_.empty() && ImGui::Button(Tr(lang, "Limpiar Barrido Aero", "Clear Aero Sweep"))) {
                aeroSweepRuns_.clear();
                aeroSweepLabels_.clear();
                aeroSweepResult_ = AeroWingSweepResult{};
            }

            for (const auto& w : aeroSweepResult_.warnings) {
                ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "! %s", w.c_str());
            }

            if (aeroSweepResult_.valid && !aeroSweepResult_.runs.empty()) {
                ImGui::TextColored(ImVec4(0.30f, 0.94f, 0.55f, 1.0f), "%s", aeroSweepResult_.verdict.c_str());
                if (ImGui::BeginTable("AeroWingSweepTable", 8, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn(Tr(lang, "Tanda", "Run"));
                    ImGui::TableSetupColumn(Tr(lang, "Ala", "Wing"));
                    ImGui::TableSetupColumn(Tr(lang, "Mejor Vuelta", "Best Lap"));
                    ImGui::TableSetupColumn(Tr(lang, "Vel Punta", "Top Speed"));
                    ImGui::TableSetupColumn(Tr(lang, "G Rapida P95", "Fast G P95"));
                    ImGui::TableSetupColumn("Shift Aero");
                    ImGui::TableSetupColumn(Tr(lang, "Squat Tras", "Rear Squat"));
                    ImGui::TableSetupColumn(Tr(lang, "Consumo/vta", "Fuel/Lap"));
                    ImGui::TableHeadersRow();
                    for (int i = 0; i < static_cast<int>(aeroSweepResult_.runs.size()); ++i) {
                        const auto& r = aeroSweepResult_.runs[static_cast<std::size_t>(i)];
                        const bool isWin = (i == aeroSweepResult_.bestRunIndex);
                        ImGui::TableNextRow();
                        if (isWin) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(30, 90, 50, 110));
                        ImGui::TableNextColumn(); ImGui::Text("%s%s", isWin ? "* " : "", r.label.c_str());
                        ImGui::TableNextColumn(); ImGui::Text("%d deg", r.wingAngleDeg);
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatLapTimeMmSsMs(r.bestLapSec).c_str());
                        ImGui::TableNextColumn(); ImGui::Text("%.1f %s", SpeedKmhToDisplay(r.topSpeedKmh, unitSystem), SpeedUnitLabel(unitSystem));
                        ImGui::TableNextColumn(); ImGui::Text("%.2f G", r.fastCornerPeakLatG95);
                        ImGui::TableNextColumn(); ImGui::Text("%+.2f deg", r.aeroBalanceShiftDeg);
                        ImGui::TableNextColumn(); ImGui::Text("%+.2f %s", LengthMmToDisplay(r.rearAeroSquatMm, unitSystem), LengthFineUnitLabel(unitSystem));
                        ImGui::TableNextColumn(); ImGui::Text("%.2f %s", FuelLitersToDisplay(r.fuelBurnPerLapL, unitSystem), FuelUnitLabel(unitSystem));
                    }
                    ImGui::EndTable();
                }
            }
            ImGui::EndTabItem();
        }

        // =========================================================================
        // TAB 5: A/B Setup Comparison
        // =========================================================================
        if (ImGui::BeginTabItem(Tr(lang, "Comparador A/B de Setup###EmpiricalTab5",
                                   "A/B Setup Comparator###EmpiricalTab5"))) {
            if (ImGui::Button(Tr(lang, "Cargar .ibt Run A...", "Load .ibt Run A...")) && browseIbtFn) {
                if (LoadIbtRecording(browseIbtFn(), runA_, labelA_)) {
                    hasRunA_ = true;
                    RecomputeAB(unitSystem);
                }
            }
            ImGui::SameLine();
            if (!activeRecording.laps.empty() && ImGui::Button(Tr(lang, "Usar Sesion Actual como A", "Use Current Session as A"))) {
                runA_ = activeRecording;
                labelA_ = Tr(lang, "Sesion Actual (A)", "Current Session (A)");
                hasRunA_ = true;
                RecomputeAB(unitSystem);
            }
            ImGui::SameLine();
            if (ImGui::Button(Tr(lang, "Cargar .ibt Run B...", "Load .ibt Run B...")) && browseIbtFn) {
                if (LoadIbtRecording(browseIbtFn(), runB_, labelB_)) {
                    hasRunB_ = true;
                    RecomputeAB(unitSystem);
                }
            }

            const char* unloadedLbl = Tr(lang, "(sin cargar)", "(not loaded)");
            ImGui::TextDisabled("Run A: %s   |   Run B: %s",
                                hasRunA_ ? labelA_.c_str() : unloadedLbl,
                                hasRunB_ ? labelB_.c_str() : unloadedLbl);

            for (const auto& w : abResult_.warnings) {
                ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "! %s", w.c_str());
            }

            if (abResult_.valid) {
                const ImVec4 vCol = (abResult_.lapTimeDeltaSec < -0.05f)
                                        ? ImVec4(0.28f, 0.94f, 0.52f, 1.0f)
                                        : (abResult_.lapTimeDeltaSec > 0.05f
                                               ? ImVec4(1.0f, 0.45f, 0.35f, 1.0f)
                                               : ImVec4(0.55f, 0.85f, 1.0f, 1.0f));
                ImGui::TextColored(vCol, "%s", abResult_.verdict.c_str());
                ImGui::TextDisabled(Tr(lang,
                                       "Parciales (B - A): S1 %+.3fs | S2 %+.3fs | S3 %+.3fs",
                                       "Sectors (B - A): S1 %+.3fs | S2 %+.3fs | S3 %+.3fs"),
                                    abResult_.sectorDeltaSec[0], abResult_.sectorDeltaSec[1], abResult_.sectorDeltaSec[2]);

                // Garage Diff Table
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.28f, 0.86f, 1.0f, 1.0f), "%s",
                                   Tr(lang, "Cambios de Garaje Detectados (A -> B)", "Detected Garage Setup Changes (A -> B)"));
                if (abResult_.garageDiffs.empty()) {
                    ImGui::TextDisabled("%s", Tr(lang,
                                                 "No se detectaron diferencias de setup en el YAML entre Run A y Run B.",
                                                 "No YAML setup differences detected between Run A and Run B."));
                } else if (ImGui::BeginTable("ABGarageDiffTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn(Tr(lang, "Seccion", "Section"));
                    ImGui::TableSetupColumn(Tr(lang, "Parametro", "Parameter"));
                    ImGui::TableSetupColumn("Run A");
                    ImGui::TableSetupColumn("Run B");
                    ImGui::TableHeadersRow();
                    for (const auto& d : abResult_.garageDiffs) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(d.section.c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(d.parameter.c_str());
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(d.valueA.c_str());
                        ImGui::TableNextColumn(); ImGui::TextColored(ImVec4(0.30f, 0.95f, 0.55f, 1.0f), "%s", d.valueB.c_str());
                    }
                    ImGui::EndTable();
                }

                // Spatially Aligned Speed + Delta Plot
                if (!abResult_.distanceM.empty()) {
                    std::vector<float> distDisp(abResult_.distanceM.size());
                    std::vector<float> spdA(abResult_.speedAKmh.size());
                    std::vector<float> spdB(abResult_.speedBKmh.size());
                    for (std::size_t i = 0; i < abResult_.distanceM.size(); ++i) {
                        distDisp[i] = DistMetersToDisplay(abResult_.distanceM[i], unitSystem);
                        spdA[i] = SpeedKmhToDisplay(abResult_.speedAKmh[i], unitSystem);
                        spdB[i] = SpeedKmhToDisplay(abResult_.speedBKmh[i], unitSystem);
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Velocidad Comparada A vs B (Alineada por Distancia)##ABSpeedComp",
                                             "Compared Speed A vs B (Distance-Aligned)##ABSpeedComp"),
                                          ImVec2(-1, 190))) {
                        ImPlot::SetupAxes(DistanceUnitLabel(unitSystem), SpeedUnitLabel(unitSystem));
                        ImPlot::PlotLine("Run A", distDisp.data(), spdA.data(), static_cast<int>(distDisp.size()));
                        ImPlot::PlotLine("Run B", distDisp.data(), spdB.data(), static_cast<int>(distDisp.size()));
                        ImPlot::EndPlot();
                    }
                    if (ImPlot::BeginPlot(Tr(lang,
                                             "Delta Tiempo B - A (Negativo = Run B Mas Rapido)##ABDeltaComp",
                                             "Lap Delta B - A (Negative = Run B Faster)##ABDeltaComp"),
                                          ImVec2(-1, 145))) {
                        ImPlot::SetupAxes(DistanceUnitLabel(unitSystem), "Delta (s)");
                        ImPlot::PlotLine("Delta (s)", distDisp.data(), abResult_.deltaTimeSec.data(), static_cast<int>(distDisp.size()));
                        ImPlot::EndPlot();
                    }
                }

                // Dynamic & Thermal Deltas Table
                if (ImGui::BeginTable("ABMetricsTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn(Tr(lang, "Metrica", "Metric"));
                    ImGui::TableSetupColumn("Run A");
                    ImGui::TableSetupColumn("Run B");
                    ImGui::TableSetupColumn("Delta (B - A)");
                    ImGui::TableHeadersRow();
                    auto rowF = [](const char* name, float a, float b, const char* fmt, const char* dfmt) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn(); ImGui::TextUnformatted(name);
                        ImGui::TableNextColumn(); ImGui::Text(fmt, a);
                        ImGui::TableNextColumn(); ImGui::Text(fmt, b);
                        ImGui::TableNextColumn(); ImGui::Text(dfmt, b - a);
                    };
                    rowF(Tr(lang, "Agarre Lateral P95 (G)", "Lateral Grip P95 (G)"), abResult_.peakLatGA, abResult_.peakLatGB, "%.2f G", "%+.2f G");
                    rowF(Tr(lang, "Frenada P95 (G)", "Braking P95 (G)"), abResult_.peakBrakeGA, abResult_.peakBrakeGB, "%.2f G", "%+.2f G");
                    rowF(Tr(lang, "Ackermann Entrada (+Sub/-Sob)", "Entry Ackermann (+Push/-Loose)"), abResult_.entryUndersteerA, abResult_.entryUndersteerB, "%+.2f deg", "%+.2f deg");
                    rowF(Tr(lang, "Ackermann Apoyo Medio (+Sub/-Sob)", "Mid-Corner Ackermann (+Push/-Loose)"), abResult_.midUndersteerA, abResult_.midUndersteerB, "%+.2f deg", "%+.2f deg");
                    rowF(Tr(lang, "Ackermann Salida (+Sub/-Sob)", "Exit Ackermann (+Push/-Loose)"), abResult_.exitUndersteerA, abResult_.exitUndersteerB, "%+.2f deg", "%+.2f deg");
                    rowF(Tr(lang, "Contacto Tope Delantero (%)", "Front Bumpstop Contact (%)"), abResult_.bumpstopContactPctA, abResult_.bumpstopContactPctB, "%.1f%%", "%+.1f%%");
                    rowF(Tr(lang, "Simetria Histograma Del (%)", "Front Damper Symmetry (%)"), abResult_.frontDamperAsymA, abResult_.frontDamperAsymB, "%+.1f%%", "%+.1f%%");
                    rowF(Tr(lang, "Presion Caliente Del", "Front Hot Pressure"), PressurePsiToDisplay(abResult_.hotFrontPsiA, unitSystem),
                         PressurePsiToDisplay(abResult_.hotFrontPsiB, unitSystem), "%.1f", "%+.1f");
                    rowF(Tr(lang, "Temp Media Del", "Front Avg Temp"), TempCToDisplay(abResult_.frontTempAC, unitSystem),
                         TempCToDisplay(abResult_.frontTempBC, unitSystem), "%.1f", "%+.1f");
                    ImGui::EndTable();
                }
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
    return actions;
}

} // namespace rb::ui
