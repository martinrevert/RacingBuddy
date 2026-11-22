#include "ui/setup_view.hpp"
#include "core/session_info_parser.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>

namespace rb::ui {

void SetupView::Render(const TelemetryRecording &recording,
                       const SetupDiagnosticReport &report,
                       StorageRepository* repo,
                       UnitSystem unitSystem) {
                         if (!ImGui::Begin("Setup Toyota GR86 & Calculador de "
                                           "Presiones")) {
                           ImGui::End();
                           return;
                         }

                         if (recording.laps.empty()) {
                           ImGui::TextDisabled(
                               "Sin vueltas cargadas. Abre un archivo .ibt, "
                               "Garage61 JSON o completa una tanda en "
                               "iRacing.");
                           RenderSectionHelpButton("setup_panel");
                           ImGui::End();
                           return;
                         }

                         // 1. Stint Validation Header
                         const char *stintBadge =
                             "SIN TANDA VALIDA (3+ VUELTAS)";
                         ImVec4 badgeColor(1.0f, 0.72f, 0.25f, 1.0f);
                         if (report.stint.classification ==
                             StintClassification::Qualifying) {
                           stintBadge =
                               "TANDA CLASIFICACION (>=3 VUELTAS LIMPIAS)";
                           badgeColor = ImVec4(0.25f, 0.90f, 0.45f, 1.0f);
                         } else if (report.stint.classification ==
                                    StintClassification::RaceStint) {
                           stintBadge = "TANDA LARGA / RESISTENCIA (>=8 "
                                        "VUELTAS LIMPIAS)";
                           badgeColor = ImVec4(0.25f, 0.85f, 1.0f, 1.0f);
                         } else if (report.hasAnalyzedLap) {
                           stintBadge = "ANALISIS DETERMINISTA ORIENTATIVO (<3 "
                                        "VUELTAS LIMPIAS)";
                         }

                         ImGui::TextColored(badgeColor, "%s (Vuelta #%d)",
                                            stintBadge,
                                            report.analyzedLapNumber);
                         RenderSectionHelpButton("setup_panel");
                         ImGui::TextWrapped(
                             "%s", report.stint.summaryMessage.c_str());
                         ImGui::TextDisabled(
                             "Descartadas -> Outlaps: %zu | Incidentes: %zu | "
                             "Fuera de ritmo (>1.0s): %zu",
                             report.stint.rejectedOutlaps,
                             report.stint.rejectedIncidents,
                             report.stint.rejectedOutliers);

                         ImGui::Separator();

                         // 1B. Current GR86 Suspension Readout & Measured
                         // Dynamic Balance Metrics
                         const auto &s = recording.metadata.setup;
                         const auto frontArbTxt =
                             (s.frontArbSize ==
                              gr86::FrontArbSize::Disconnected)
                                 ? "Disconnected"
                                 : (std::string(
                                        s.frontArbSize ==
                                                gr86::FrontArbSize::Stiff
                                            ? "Stiff "
                                            : "Soft ") +
                                    std::to_string(s.frontArbSetting));
                         const auto rearArbTxt =
                             (s.rearArbSize == gr86::RearArbSize::Disconnected)
                                 ? "Disconnected"
                                 : ("Soft " + std::to_string(s.rearArbSetting));

                         ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                                            "Diagnostico Determinista de "
                                            "Suspension y Balance (GR86)");
                         RenderSectionHelpButton("setup_balance");
                             ImGui::TextDisabled(
                                 "Setup Leido -> F ARB: %s | R ARB: %s | "
                                 "Springs: %s / %s | Bump/Reb F: %d/%d | R: "
                                 "%d/%d | Tope F: %s | Wing: %d deg",
                                 frontArbTxt.c_str(), rearArbTxt.c_str(),
                                 FormatSpringValue(s.frontSpringRateNmm,
                                                   unitSystem)
                                     .c_str(),
                                 FormatSpringValue(s.rearSpringRateNmm,
                                                   unitSystem)
                                     .c_str(),
                                 static_cast<int>(s.frontBumpClicks),
                                 static_cast<int>(s.frontReboundClicks),
                                 static_cast<int>(s.rearBumpClicks),
                                 static_cast<int>(s.rearReboundClicks),
                             FormatLengthFineValue(s.frontBumpRubberLengthMm,
                                                   unitSystem)
                                 .c_str(),
                             static_cast<int>(s.rearWingAngle));

                         const auto &b = report.balance;
    ImGui::Text("Balance Entrada: Sub %.0f%% / Sob %.0f%% | Apoyo: Sub %.0f%% / Sob %.0f%% | Salida: Sob %.0f%% / Sub %.0f%% | Aero >%s: Sub %.0f%% / Sob %.0f%%",
                b.entryUndersteerPct, b.entryOversteerPct,
                b.midCornerPushPct, b.midCornerLoosePct,
                b.powerOversteerPct, b.pushOnExitPct,
                unitSystem == UnitSystem::Metric ? "125 km/h" : "78 mph",
                b.aeroUndersteerPct, b.aeroRearInstabilityPct);
    ImGui::Text("Suspension (Histograma): Simetria Baja Vel F %+.1f%% / R %+.1f%% (Meta +/-2.5%%) | Baja/Alta Vel F %.0f%%/%.0f%% | R %.0f%%/%.0f%% | Tope Del: %s (%.1f%%)",
                b.frontDamperAsymRatio * 100.0f,
                b.rearDamperAsymRatio * 100.0f,
                b.frontLowSpeedTimePct, b.frontHighSpeedTimePct,
                b.rearLowSpeedTimePct, b.rearHighSpeedTimePct,
                FormatLengthFineValue(b.maxFrontBumpstopMm, unitSystem).c_str(),
                b.bumpstopContactPct);
    ImGui::Text("Frenos & F8: ABS activo en %.0f%% del frenado | Pedal >80%% en %.0f%% | Pico Pedal %.0f%% | Decel Max %.2f G (Brake Bias fijo 50.0%%)",
                b.absActivePctOfBraking,
                b.brakeOver80PctOfBraking,
                b.maxBrakePct,
                b.peakDecelG);
    ImGui::Text("Modelo Empirico Neumatico (3 Canales): Beta Optimo %.1f deg (Pico %.2f G, Sobre-slip %.0f%%) | Ackermann (+Sub/-Sob) E %+.1f / M %+.1f / S %+.1f deg | dT/dt Pico %.2f C/s (@ %.0f %s)",
                b.optimalSlipAngleBetaDeg,
                b.peakLateralGripG,
                b.overSlipDropoffPct,
                b.meanEntryUndersteerGradDeg,
                b.meanMidUndersteerGradDeg,
                b.meanExitUndersteerGradDeg,
                b.maxFrontThermalRateCS,
                DistMetersToDisplay(b.thermalHotspotDistMeters, unitSystem),
                DistanceUnitLabel(unitSystem));

    ImGui::Separator();

    // 1a. Systemic Vehicle Balance & Coupling View (El Auto como Sistema Acoplado)
    const auto &sys = report.systemic;
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "Vision Sistemica Acoplada (Barras ARB + Muelles + Alturas/Rake + Topes + Amortiguadores + Aero)");
    const float rsdDelta = sys.frontRollStiffnessShareProposedPct - sys.frontRollStiffnessShareCurrentPct;
    ImGui::Text("Distribucion Rigidez al Rolido Delantera (%% RSD): %.1f%% -> %.1f%% (%+.1f%% %s)",
                sys.frontRollStiffnessShareCurrentPct,
                sys.frontRollStiffnessShareProposedPct,
                rsdDelta,
                std::fabs(rsdDelta) < 0.2f ? "Sin cambio"
                                           : (rsdDelta < 0.0f ? "mas rotacion" : "mas estabilidad"));
    ImGui::Text("Rake Estatico: %s -> %s (%+.1f %s) | Margen Libre Tope Delantero: %s -> %s (%+.1f %s)",
                FormatLengthFineValue(sys.staticRakeCurrentMm, unitSystem).c_str(),
                FormatLengthFineValue(sys.staticRakeProposedMm, unitSystem).c_str(),
                LengthMmToDisplay(sys.staticRakeDeltaMm, unitSystem),
                LengthFineUnitLabel(unitSystem),
                FormatLengthFineValue(sys.frontBumpstopClearanceCurrentMm, unitSystem).c_str(),
                FormatLengthFineValue(sys.frontBumpstopClearanceProposedMm, unitSystem).c_str(),
                LengthMmToDisplay(sys.frontBumpstopClearanceDeltaMm, unitSystem),
                LengthFineUnitLabel(unitSystem));

    if (ImGui::BeginTable("SystemicPhaseMatrix", 9,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Fase", ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn("Barras", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Muelles", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Rake", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Topes", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Amort.", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Alin/Aero", ImGuiTableColumnFlags_WidthStretch, 0.65f);
      ImGui::TableSetupColumn("Neto (+Sub/-Sob)", ImGuiTableColumnFlags_WidthStretch, 0.80f);
      ImGui::TableSetupColumn("Coordinacion Sistemica", ImGuiTableColumnFlags_WidthStretch, 2.20f);
      ImGui::TableHeadersRow();
      for (const auto &ph : sys.phases) {
        if (ph.phaseName.empty()) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(ph.phaseName.c_str());
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.barsShiftPct);
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.springsShiftPct);
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.perchRakeShiftPct);
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.bumpstopShiftPct);
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.dampersShiftPct);
        ImGui::TableNextColumn();
        ImGui::Text("%+.1f%%", ph.alignmentAeroShiftPct);
        ImGui::TableNextColumn();
        const ImVec4 netCol = ph.stackingAlert
                                  ? ImVec4(1.0f, 0.45f, 0.30f, 1.0f)
                                  : (std::fabs(ph.netCombinedShiftPct) >= 2.0f
                                         ? ImVec4(0.30f, 0.92f, 0.50f, 1.0f)
                                         : ImVec4(0.75f, 0.78f, 0.82f, 1.0f));
        ImGui::TextColored(netCol, "%+.1f%%", ph.netCombinedShiftPct);
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", ph.coordinationNote.c_str());
      }
      ImGui::EndTable();
    }
    for (const auto &sNote : sys.systemicNotes) {
      ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "* %s", sNote.c_str());
    }

    ImGui::Separator();

    // 1a-bis. Complete 6-Section Garage Audit for the Selected Lap (or Stint)
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "Auditoria Completa de las 6 Secciones del Garaje (Vuelta #%d - Que Funciona Bien vs Que Variar)",
                       report.analyzedLapNumber);
    if (ImGui::BeginTable("SixGarageSectionsAudit", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Seccion Garaje iRacing", ImGuiTableColumnFlags_WidthStretch, 1.30f);
      ImGui::TableSetupColumn("Estado", ImGuiTableColumnFlags_WidthStretch, 0.50f);
      ImGui::TableSetupColumn("Lo que Funciona Bien", ImGuiTableColumnFlags_WidthStretch, 1.85f);
      ImGui::TableSetupColumn("Que Ajustar en Esta Vuelta", ImGuiTableColumnFlags_WidthStretch, 1.95f);
      ImGui::TableHeadersRow();
      for (const auto &sec : report.sectionAssessments) {
        if (sec.sectionName.empty()) continue;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(sec.sectionName.c_str());
        ImGui::TableNextColumn();
        if (sec.status == GarageSectionStatus::Optimal) {
          ImGui::TextColored(ImVec4(0.25f, 0.92f, 0.45f, 1.0f), "OK");
        } else if (sec.status == GarageSectionStatus::Attention) {
          ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f), "ATENCION");
        } else {
          ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.32f, 1.0f), "AJUSTAR");
        }
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", sec.whatWorksWell.c_str());
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s", sec.whatNeedsAdjustment.c_str());
      }
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 1b. Side-by-Side Front & Rear Suspension Sheet (Actual -> Propuesto + Variacion)
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "Hoja de Suspension GR86 - Cuanto Variar en Garage (Actual -> Propuesto)");
    const auto &curS = recording.metadata.setup;
    const auto &propS = report.proposedSetup;

    auto renderRow = [](const char *param, const std::string &curTxt,
                        const std::string &propTxt, const std::string &deltaTxt,
                        bool changed) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(param);
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(curTxt.c_str());
      ImGui::TableNextColumn();
      if (changed) {
        ImGui::TextColored(ImVec4(0.25f, 0.95f, 0.45f, 1.0f), "%s",
                           propTxt.c_str());
      } else {
        ImGui::TextDisabled("%s", propTxt.c_str());
      }
      ImGui::TableNextColumn();
      if (changed) {
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.25f, 1.0f), "%s",
                           deltaTxt.c_str());
      } else {
        ImGui::TextDisabled("Mantener");
      }
    };

    auto fmtClicks = [](int8_t c) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%+d clics", static_cast<int>(c));
      return std::string(buf);
    };
    auto fmtClicksDelta = [](int8_t cur, int8_t prop) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%+d clics",
                    static_cast<int>(prop) - static_cast<int>(cur));
      return std::string(buf);
    };
    auto fmtDeg = [](float d) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%.1f deg", d);
      return std::string(buf);
    };
    auto fmtDegDelta = [](float cur, float prop) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%+.1f deg", prop - cur);
      return std::string(buf);
    };
    auto fmtPerch = [&](float mm) {
      char buf[48];
      if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(buf, sizeof(buf), "%.3f in", mm / 25.4f);
      } else {
        std::snprintf(buf, sizeof(buf), "%.1f mm", mm);
      }
      return std::string(buf);
    };
    auto fmtPerchDelta = [&](float curMm, float propMm) {
      const float d = propMm - curMm;
      char buf[64];
      const char *dir = (d < 0.0f) ? " (sube altura L+R)" : " (baja altura L+R)";
      if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(buf, sizeof(buf), "%+.3f in%s", d / 25.4f, dir);
      } else {
        std::snprintf(buf, sizeof(buf), "%+.1f mm%s", d, dir);
      }
      return std::string(buf);
    };
    auto fmtSpringDelta = [&](float curNmm, float propNmm) {
      const float dNmm = propNmm - curNmm;
      char buf[48];
      if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(buf, sizeof(buf), "%+.0f lbs/in", dNmm * 5.710147f);
      } else {
        std::snprintf(buf, sizeof(buf), "%+.1f N/mm", dNmm);
      }
      return std::string(buf);
    };
    auto fmtBumpRubberDelta = [&](float curMm, float propMm) {
      const float d = propMm - curMm;
      char buf[48];
      if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(buf, sizeof(buf), "%+.3f in", d / 25.4f);
      } else {
        std::snprintf(buf, sizeof(buf), "%+.1f mm", d);
      }
      return std::string(buf);
    };
    auto fmtFrontArb = [](gr86::FrontArbSize sz, uint8_t set) {
      if (sz == gr86::FrontArbSize::Disconnected) return std::string("Disconnected");
      return std::string(sz == gr86::FrontArbSize::Stiff ? "Stiff " : "Soft ") +
             std::to_string(set);
    };
    auto fmtRearArb = [](gr86::RearArbSize sz, uint8_t set) {
      if (sz == gr86::RearArbSize::Disconnected) return std::string("Disconnected");
      return std::string("Soft ") + std::to_string(set);
    };

    const float sheetAvailW = ImGui::GetContentRegionAvail().x;
    const bool sideBySide = (sheetAvailW >= 780.0f);
    if (sideBySide) {
      ImGui::Columns(2, "SuspensionCornersCols", false);
    }

    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "FRONT CORNERS (LF / RF)");
    if (ImGui::BeginTable("FrontCornersSheet", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Parametro", ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn("Actual", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Propuesto", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Variar", ImGuiTableColumnFlags_WidthStretch, 1.15f);
      ImGui::TableHeadersRow();

      renderRow("Spring Rate",
                FormatSpringValue(curS.frontSpringRateNmm, unitSystem),
                FormatSpringValue(propS.frontSpringRateNmm, unitSystem),
                fmtSpringDelta(curS.frontSpringRateNmm, propS.frontSpringRateNmm),
                std::fabs(propS.frontSpringRateNmm - curS.frontSpringRateNmm) > 0.1f);
      renderRow("Spring Perch Offset",
                fmtPerch(curS.frontSpringPerchOffsetMm),
                fmtPerch(propS.frontSpringPerchOffsetMm),
                fmtPerchDelta(curS.frontSpringPerchOffsetMm, propS.frontSpringPerchOffsetMm),
                std::fabs(propS.frontSpringPerchOffsetMm - curS.frontSpringPerchOffsetMm) > 0.05f);
      renderRow("Bump Stiffness",
                fmtClicks(curS.frontBumpClicks),
                fmtClicks(propS.frontBumpClicks),
                fmtClicksDelta(curS.frontBumpClicks, propS.frontBumpClicks),
                propS.frontBumpClicks != curS.frontBumpClicks);
      renderRow("Rebound Stiffness",
                fmtClicks(curS.frontReboundClicks),
                fmtClicks(propS.frontReboundClicks),
                fmtClicksDelta(curS.frontReboundClicks, propS.frontReboundClicks),
                propS.frontReboundClicks != curS.frontReboundClicks);
      renderRow("Camber",
                fmtDeg(curS.frontCamberDeg),
                fmtDeg(propS.frontCamberDeg),
                fmtDegDelta(curS.frontCamberDeg, propS.frontCamberDeg),
                std::fabs(propS.frontCamberDeg - curS.frontCamberDeg) > 0.05f);
      renderRow("Front Toe-in",
                FormatToeValue(curS.frontToeInMm, unitSystem),
                FormatToeValue(propS.frontToeInMm, unitSystem),
                FormatToeValue(propS.frontToeInMm - curS.frontToeInMm, unitSystem),
                std::fabs(propS.frontToeInMm - curS.frontToeInMm) > 0.05f);
      renderRow("Bump Rubber Length",
                FormatLengthFineValue(curS.frontBumpRubberLengthMm, unitSystem),
                FormatLengthFineValue(propS.frontBumpRubberLengthMm, unitSystem),
                fmtBumpRubberDelta(curS.frontBumpRubberLengthMm, propS.frontBumpRubberLengthMm),
                std::fabs(propS.frontBumpRubberLengthMm - curS.frontBumpRubberLengthMm) > 0.1f);
      const std::string curFArb = fmtFrontArb(curS.frontArbSize, curS.frontArbSetting);
      const std::string propFArb = fmtFrontArb(propS.frontArbSize, propS.frontArbSetting);
      renderRow("Front ARB", curFArb, propFArb, "Cambiar barra", curFArb != propFArb);

      ImGui::EndTable();
    }

    if (sideBySide) {
      ImGui::NextColumn();
    } else {
      ImGui::Spacing();
    }

    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "REAR CORNERS (LR / RR)");
    if (ImGui::BeginTable("RearCornersSheet", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Parametro", ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn("Actual", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Propuesto", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Variar", ImGuiTableColumnFlags_WidthStretch, 1.15f);
      ImGui::TableHeadersRow();

      renderRow("Spring Rate",
                FormatSpringValue(curS.rearSpringRateNmm, unitSystem),
                FormatSpringValue(propS.rearSpringRateNmm, unitSystem),
                fmtSpringDelta(curS.rearSpringRateNmm, propS.rearSpringRateNmm),
                std::fabs(propS.rearSpringRateNmm - curS.rearSpringRateNmm) > 0.1f);
      renderRow("Spring Perch Offset",
                fmtPerch(curS.rearSpringPerchOffsetMm),
                fmtPerch(propS.rearSpringPerchOffsetMm),
                fmtPerchDelta(curS.rearSpringPerchOffsetMm, propS.rearSpringPerchOffsetMm),
                std::fabs(propS.rearSpringPerchOffsetMm - curS.rearSpringPerchOffsetMm) > 0.05f);
      renderRow("Bump Stiffness",
                fmtClicks(curS.rearBumpClicks),
                fmtClicks(propS.rearBumpClicks),
                fmtClicksDelta(curS.rearBumpClicks, propS.rearBumpClicks),
                propS.rearBumpClicks != curS.rearBumpClicks);
      renderRow("Rebound Stiffness",
                fmtClicks(curS.rearReboundClicks),
                fmtClicks(propS.rearReboundClicks),
                fmtClicksDelta(curS.rearReboundClicks, propS.rearReboundClicks),
                propS.rearReboundClicks != curS.rearReboundClicks);
      renderRow("Camber",
                fmtDeg(curS.rearCamberDeg),
                fmtDeg(propS.rearCamberDeg),
                fmtDegDelta(curS.rearCamberDeg, propS.rearCamberDeg),
                std::fabs(propS.rearCamberDeg - curS.rearCamberDeg) > 0.05f);
      renderRow("Rear Toe-in (LR/RR)",
                FormatToeValue(curS.rearToeInMm, unitSystem),
                FormatToeValue(propS.rearToeInMm, unitSystem),
                FormatToeValue(propS.rearToeInMm - curS.rearToeInMm, unitSystem),
                std::fabs(propS.rearToeInMm - curS.rearToeInMm) > 0.05f);
      const std::string curRArb = fmtRearArb(curS.rearArbSize, curS.rearArbSetting);
      const std::string propRArb = fmtRearArb(propS.rearArbSize, propS.rearArbSetting);
      renderRow("Rear ARB", curRArb, propRArb, "Cambiar barra", curRArb != propRArb);
      const std::string curWing = std::to_string(static_cast<int>(curS.rearWingAngle)) + " deg";
      const std::string propWing = std::to_string(static_cast<int>(propS.rearWingAngle)) + " deg";
      renderRow("Rear Wing Angle", curWing, propWing,
                (static_cast<int>(propS.rearWingAngle) - static_cast<int>(curS.rearWingAngle) > 0 ? "+5 deg" : "-5 deg"),
                curS.rearWingAngle != propS.rearWingAngle);

      ImGui::EndTable();
    }

    if (sideBySide) {
      ImGui::Columns(1);
    }

    ImGui::Spacing();
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "IN-CAR DIALS & FRENOS (GARAJE / CAJA NEGRA F8)");
    if (ImGui::BeginTable("InCarDialsSheet", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("Parametro", ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn("Actual", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Propuesto", ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn("Variar", ImGuiTableColumnFlags_WidthStretch, 1.15f);
      ImGui::TableHeadersRow();

      auto fmtPads = [](gr86::BrakePadCompound p) {
        if (p == gr86::BrakePadCompound::LowFriction) return std::string("Low Friction");
        if (p == gr86::BrakePadCompound::HighFriction) return std::string("High Friction");
        return std::string("Medium Friction");
      };
      renderRow("Brake Pressure Bias", "50.0%", "50.0% (Fijo)", "Bloqueado GR86", false);
      const std::string curPads = fmtPads(curS.brakePads);
      const std::string propPads = fmtPads(propS.brakePads);
      renderRow("Brake Pads", curPads, propPads, "Cambiar compuesto", curPads != propPads);
      renderRow("ABS Setting (F8)",
                std::to_string(curS.absSetting) + " (ABS)",
                std::to_string(propS.absSetting) + " (ABS)",
                std::to_string(static_cast<int>(propS.absSetting) - static_cast<int>(curS.absSetting)) + " nivel",
                curS.absSetting != propS.absSetting);
      renderRow("TC Setting (F8)",
                std::to_string(curS.tcSetting) + " (TC)",
                std::to_string(propS.tcSetting) + " (TC)",
                std::to_string(static_cast<int>(propS.tcSetting) - static_cast<int>(curS.tcSetting)) + " nivel",
                curS.tcSetting != propS.tcSetting);
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 2. Adaptive Tire Pressure Calculator (4 columns when wide, 2x2 when narrow)
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "Calculador de Presion en Frio Objetivo (Meta en Caliente: %s)",
                       FormatPressureValue(gr86::kTargetHotTirePressurePsi, unitSystem).c_str());
    RenderSectionHelpButton("setup_tires");
    const float availW = ImGui::GetContentRegionAvail().x;
    const int tireCols = (availW >= 540.0f) ? 4 : 2;
    ImGui::Columns(tireCols, "TireColdPsiCols", true);
    const char* cornerNames[4] = {"Front Left (O M I)", "Front Right (I M O)", "Rear Left (O M I)", "Rear Right (I M O)"};
    const char* tUnit = TempUnitLabel(unitSystem);
    for (int i = 0; i < 4; ++i) {
      const auto &c = report.tires.corners[static_cast<std::size_t>(i)];
      const bool isRightSide = (i == 1 || i == 3);
      ImGui::TextUnformatted(cornerNames[i]);
      ImGui::Text("Frio: %s | Cal: %s",
                  FormatPressureValue(c.startingColdPsi, unitSystem).c_str(),
                  FormatPressureValue(c.lastHotPsi, unitSystem).c_str());
      ImGui::TextColored(ImVec4(0.25f, 0.95f, 0.45f, 1.0f),
                         "Sugerida: %s", FormatPressureValue(c.recommendedColdPsi, unitSystem).c_str());
      if (isRightSide) {
        ImGui::TextDisabled("IMO: %.0f / %.0f / %.0f %s",
                            TempCToDisplay(c.tempsOmiC[2], unitSystem),
                            TempCToDisplay(c.tempsOmiC[1], unitSystem),
                            TempCToDisplay(c.tempsOmiC[0], unitSystem),
                            tUnit);
      } else {
        ImGui::TextDisabled("OMI: %.0f / %.0f / %.0f %s",
                            TempCToDisplay(c.tempsOmiC[0], unitSystem),
                            TempCToDisplay(c.tempsOmiC[1], unitSystem),
                            TempCToDisplay(c.tempsOmiC[2], unitSystem),
                            tUnit);
      }
      const ImVec4 avgCol = (c.tempBandStatus == TireTempBandStatus::Optimal85To100C)
                                ? ImVec4(0.30f, 0.92f, 0.50f, 1.0f)
                                : (c.tempBandStatus == TireTempBandStatus::QualifyingPeak100To105C
                                       ? ImVec4(1.0f, 0.80f, 0.25f, 1.0f)
                                       : ImVec4(1.0f, 0.42f, 0.32f, 1.0f));
      const char* bandLbl = (c.tempBandStatus == TireTempBandStatus::ColdBelow85C) ? "Frio <85C"
                            : (c.tempBandStatus == TireTempBandStatus::Optimal85To100C) ? "Optimo 85-100C"
                            : (c.tempBandStatus == TireTempBandStatus::QualifyingPeak100To105C) ? "Pico Qualy 100-105C"
                            : "Sobrecalentado >105C";
      ImGui::TextColored(avgCol, "T_avg: %.1f %s (%s)",
                         TempCToDisplay(c.avgTempC, unitSystem), tUnit, bandLbl);
      ImGui::TextDisabled("dTp: %+.1f%s (Mid ideal %.0f%s) | I-O: %+.1f%s %s",
                          TempDeltaCToDisplay(c.pressureTempDeltaC, unitSystem), tUnit,
                          TempCToDisplay(c.idealMiddleTempC, unitSystem), tUnit,
                          TempDeltaCToDisplay(c.camberTempDeltaC, unitSystem), tUnit,
                          c.hasSmoothLinearGradient ? "[Lineal OK]" : "[Revisar <=7C]");
      ImGui::NextColumn();
      if (tireCols == 2 && i == 1) {
        ImGui::Separator();
      }
    }
    ImGui::Columns(1);
    ImGui::Separator();

    // 3. Immutable Physical Constraints Reminder
    ImGui::TextDisabled("Restricciones GR86: Brake Bias bloqueado %.1f%% | Cross Weight %.1f%% | Topes solo delanteros | Sin Rear Toe-out",
                        recording.metadata.setup.brakeBiasPct,
                        recording.metadata.setup.crossWeightPct);

    for (const auto& warn : report.warnings) {
      ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "! %s",
                         warn.c_str());
    }

    ImGui::Spacing();

    // 4. Deterministic Recommendations Table
    if (report.proposals.empty()) {
      ImGui::TextColored(
          ImVec4(0.35f, 0.9f, 0.45f, 1.0f),
          "Balance de chasis y presiones dentro de ventana optima.");
    } else if (ImGui::BeginTable("SetupProposalsTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
      ImGui::TableSetupColumn("Componente", ImGuiTableColumnFlags_WidthFixed,
                              150.0f);
      ImGui::TableSetupColumn("Actual", ImGuiTableColumnFlags_WidthFixed,
                              100.0f);
      ImGui::TableSetupColumn("Propuesto", ImGuiTableColumnFlags_WidthFixed,
                              110.0f);
      ImGui::TableSetupColumn("Razonamiento de Ingenieria",
                              ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableHeadersRow();

      for (const auto &p : report.proposals) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.component.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(p.currentValue.c_str());
        ImGui::TableNextColumn();
        ImGui::TextColored(ImVec4(0.25f, 0.95f, 0.45f, 1.0f), "%s",
                           p.proposedValue.c_str());
        ImGui::TableNextColumn();
        ImGui::TextWrapped("%s (Secundario: %s)",
                           p.engineeringReasoning.c_str(),
                           p.secondaryAction.c_str());
      }
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 5. Save Profile / Stint to SQLite3 WAL
    ImGui::InputText("Nombre Perfil", profileNameBuf_, sizeof(profileNameBuf_));
    ImGui::SameLine();
    if (ImGui::Button("Guardar Perfil en SQLite") && repo != nullptr && repo->IsOpen()) {
      StoredSetupProfile prof{};
      prof.trackId = recording.metadata.track.trackId;
      prof.profileName = profileNameBuf_;
      prof.setupYaml = SerializeGr86SetupYaml(report.proposedSetup);
      prof.notes = report.stint.summaryMessage;
      const auto res = repo->SaveSetupProfile(prof);
      saveStatus_ =
          res.has_value()
              ? ("Perfil guardado (ID " + std::to_string(res.value()) + ").")
              : "Error al guardar perfil.";
    }
    if (!saveStatus_.empty()) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.55f, 1.0f), "%s",
                         saveStatus_.c_str());
    }

    ImGui::End();
                       }

} // namespace rb::ui
