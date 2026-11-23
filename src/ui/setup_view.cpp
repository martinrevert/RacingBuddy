#include "ui/setup_view.hpp"
#include "core/i18n.hpp"
#include "core/session_info_parser.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

#include <cmath>
#include <cstdio>

namespace rb::ui {

void SetupView::Render(const TelemetryRecording &recording,
                       const SetupDiagnosticReport &report,
                       StorageRepository* repo,
                       UnitSystem unitSystem,
                       const std::function<void()>& onOpenTireLab) {
    const AppLanguage lang = GetActiveLanguage();
    if (!ImGui::Begin(Tr(lang,
                         "Setup Toyota GR86 & Calculador de Presiones###SetupWindow",
                         "Toyota GR86 Setup & Pressure Calculator###SetupWindow"))) {
        ImGui::End();
        return;
    }

    if (recording.laps.empty()) {
        ImGui::TextDisabled("%s", Tr(lang,
                                     "Sin vueltas cargadas. Abre un archivo .ibt, Garage61 JSON o completa una tanda en iRacing.",
                                     "No laps loaded. Open an .ibt file, Garage61 JSON, or complete a stint in iRacing."));
        RenderSectionHelpButton("setup_panel");
        ImGui::End();
        return;
    }

    // 1. Stint Validation Header
    const char *stintBadge = Tr(lang,
                                "SIN TANDA VALIDA (3+ VUELTAS)",
                                "NO VALID STINT (3+ LAPS)");
    ImVec4 badgeColor(1.0f, 0.72f, 0.25f, 1.0f);
    if (report.stint.classification == StintClassification::Qualifying) {
        stintBadge = Tr(lang,
                        "TANDA CLASIFICACION (>=3 VUELTAS LIMPIAS)",
                        "QUALIFYING STINT (>=3 CLEAN LAPS)");
        badgeColor = ImVec4(0.25f, 0.90f, 0.45f, 1.0f);
    } else if (report.stint.classification == StintClassification::RaceStint) {
        stintBadge = Tr(lang,
                        "TANDA LARGA / RESISTENCIA (>=8 VUELTAS LIMPIAS)",
                        "RACE / ENDURANCE STINT (>=8 CLEAN LAPS)");
        badgeColor = ImVec4(0.25f, 0.85f, 1.0f, 1.0f);
    } else if (report.hasAnalyzedLap) {
        stintBadge = Tr(lang,
                        "ANALISIS DETERMINISTA ORIENTATIVO (<3 VUELTAS LIMPIAS)",
                        "ADVISORY DETERMINISTIC ANALYSIS (<3 CLEAN LAPS)");
    }

    ImGui::TextColored(badgeColor, Tr(lang, "%s (Vuelta #%d)", "%s (Lap #%d)"),
                       stintBadge,
                       report.analyzedLapNumber);
    RenderSectionHelpButton("setup_panel");
    ImGui::TextWrapped("%s", report.stint.summaryMessage.c_str());
    ImGui::TextDisabled(Tr(lang,
                           "Descartadas -> Outlaps: %zu | Incidentes: %zu | Fuera de ritmo (>1.0s): %zu",
                           "Filtered out -> Outlaps: %zu | Incidents: %zu | Off-pace (>1.0s): %zu"),
                        report.stint.rejectedOutlaps,
                        report.stint.rejectedIncidents,
                        report.stint.rejectedOutliers);

    ImGui::Separator();

    // 1B. Current GR86 Suspension Readout & Measured Dynamic Balance Metrics
    const auto &s = recording.metadata.setup;
    const auto frontArbTxt =
        (s.frontArbSize == gr86::FrontArbSize::Disconnected)
            ? "Disconnected"
            : (std::string(s.frontArbSize == gr86::FrontArbSize::Stiff ? "Stiff " : "Soft ") +
               std::to_string(s.frontArbSetting));
    const auto rearArbTxt =
        (s.rearArbSize == gr86::RearArbSize::Disconnected)
            ? "Disconnected"
            : ("Soft " + std::to_string(s.rearArbSetting));

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang,
                          "Diagnostico Determinista de Suspension y Balance (GR86)",
                          "Deterministic Suspension & Balance Diagnostic (GR86)"));
    RenderSectionHelpButton("setup_balance");
    ImGui::TextDisabled(Tr(lang,
                           "Setup Leido -> F ARB: %s | R ARB: %s | Springs: %s / %s | Bump/Reb F: %d/%d | R: %d/%d | Tope F: %s | Wing: %d deg",
                           "Setup Read -> F ARB: %s | R ARB: %s | Springs: %s / %s | Bump/Reb F: %d/%d | R: %d/%d | Front Bump: %s | Wing: %d deg"),
                        frontArbTxt.c_str(), rearArbTxt.c_str(),
                        FormatSpringValue(s.frontSpringRateNmm, unitSystem).c_str(),
                        FormatSpringValue(s.rearSpringRateNmm, unitSystem).c_str(),
                        static_cast<int>(s.frontBumpClicks),
                        static_cast<int>(s.frontReboundClicks),
                        static_cast<int>(s.rearBumpClicks),
                        static_cast<int>(s.rearReboundClicks),
                        FormatLengthFineValue(s.frontBumpRubberLengthMm, unitSystem).c_str(),
                        static_cast<int>(s.rearWingAngle));

    const auto &b = report.balance;
    ImGui::Text(Tr(lang,
                   "Balance Entrada: Sub %.0f%% / Sob %.0f%% | Apoyo: Sub %.0f%% / Sob %.0f%% | Salida: Sob %.0f%% / Sub %.0f%% | Aero >%s: Sub %.0f%% / Sob %.0f%%",
                   "Entry Balance: Push %.0f%% / Loose %.0f%% | Mid: Push %.0f%% / Loose %.0f%% | Exit: Loose %.0f%% / Push %.0f%% | Aero >%s: Push %.0f%% / Loose %.0f%%"),
                b.entryUndersteerPct, b.entryOversteerPct,
                b.midCornerPushPct, b.midCornerLoosePct,
                b.powerOversteerPct, b.pushOnExitPct,
                unitSystem == UnitSystem::Metric ? "125 km/h" : "78 mph",
                b.aeroUndersteerPct, b.aeroRearInstabilityPct);
    ImGui::Text(Tr(lang,
                   "Suspension (Histograma): Simetria Baja Vel F %+.1f%% / R %+.1f%% (Meta +/-2.5%%) | Baja/Alta Vel F %.0f%%/%.0f%% | R %.0f%%/%.0f%% | Tope Del: %s (%.1f%%)",
                   "Suspension (Histogram): Low-Speed Symmetry F %+.1f%% / R %+.1f%% (Target +/-2.5%%) | Low/High F %.0f%%/%.0f%% | R %.0f%%/%.0f%% | Front Bump: %s (%.1f%%)"),
                b.frontDamperAsymRatio * 100.0f,
                b.rearDamperAsymRatio * 100.0f,
                b.frontLowSpeedTimePct, b.frontHighSpeedTimePct,
                b.rearLowSpeedTimePct, b.rearHighSpeedTimePct,
                FormatLengthFineValue(b.maxFrontBumpstopMm, unitSystem).c_str(),
                b.bumpstopContactPct);
    ImGui::Text(Tr(lang,
                   "Frenos & F8: ABS activo en %.0f%% del frenado | Pedal >80%% en %.0f%% | Pico Pedal %.0f%% | Decel Max %.2f G (Brake Bias fijo 50.0%%)",
                   "Brakes & F8: ABS active %.0f%% of braking | Pedal >80%% %.0f%% | Peak Pedal %.0f%% | Max Decel %.2f G (Brake Bias locked 50.0%%)"),
                b.absActivePctOfBraking,
                b.brakeOver80PctOfBraking,
                b.maxBrakePct,
                b.peakDecelG);
    ImGui::Text(Tr(lang,
                   "Modelo Empirico Neumatico (3 Canales): Beta Optimo %.1f deg (Pico %.2f G, Sobre-slip %.0f%%) | Ackermann (+Sub/-Sob) E %+.1f / M %+.1f / S %+.1f deg | dT/dt Pico %.2f C/s (@ %.0f %s)",
                   "Empirical Tire Model (3 Channels): Optimal Beta %.1f deg (Peak %.2f G, Over-slip %.0f%%) | Ackermann (+Push/-Loose) E %+.1f / M %+.1f / X %+.1f deg | Peak dT/dt %.2f C/s (@ %.0f %s)"),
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
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang,
                          "Vision Sistemica Acoplada (Barras ARB + Muelles + Alturas/Rake + Topes + Amortiguadores + Aero)",
                          "Coupled Systemic Chassis View (ARB Bars + Springs + Ride Heights/Rake + Bumpstops + Dampers + Aero)"));
    const float rsdDelta = sys.frontRollStiffnessShareProposedPct - sys.frontRollStiffnessShareCurrentPct;
    ImGui::Text(Tr(lang,
                   "Distribucion Rigidez al Rolido Delantera (%% RSD): %.1f%% -> %.1f%% (%+.1f%% %s)",
                   "Front Roll Stiffness Distribution (%% RSD): %.1f%% -> %.1f%% (%+.1f%% %s)"),
                sys.frontRollStiffnessShareCurrentPct,
                sys.frontRollStiffnessShareProposedPct,
                rsdDelta,
                std::fabs(rsdDelta) < 0.2f ? Tr(lang, "Sin cambio", "No change")
                                           : (rsdDelta < 0.0f ? Tr(lang, "mas rotacion", "more rotation")
                                                              : Tr(lang, "mas estabilidad", "more stability")));
    ImGui::Text(Tr(lang,
                   "Rake Estatico: %s -> %s (%+.1f %s) | Margen Libre Tope Delantero: %s -> %s (%+.1f %s)",
                   "Static Rake: %s -> %s (%+.1f %s) | Front Bumpstop Clearance: %s -> %s (%+.1f %s)"),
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
      ImGui::TableSetupColumn(Tr(lang, "Fase", "Phase"), ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn(Tr(lang, "Barras", "ARBs"), ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn(Tr(lang, "Muelles", "Springs"), ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn("Rake", ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn(Tr(lang, "Topes", "Bumps"), ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn(Tr(lang, "Amort.", "Dampers"), ImGuiTableColumnFlags_WidthStretch, 0.55f);
      ImGui::TableSetupColumn(Tr(lang, "Alin/Aero", "Align/Aero"), ImGuiTableColumnFlags_WidthStretch, 0.65f);
      ImGui::TableSetupColumn(Tr(lang, "Neto (+Sub/-Sob)", "Net (+Push/-Loose)"), ImGuiTableColumnFlags_WidthStretch, 0.80f);
      ImGui::TableSetupColumn(Tr(lang, "Coordinacion Sistemica", "Systemic Coordination"), ImGuiTableColumnFlags_WidthStretch, 2.20f);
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

    if (report.stintAggregate.valid) {
      const auto& sa = report.stintAggregate;
      ImGui::Spacing();
      ImGui::TextColored(ImVec4(0.30f, 0.90f, 0.75f, 1.0f),
                         Tr(lang,
                            "Resumen de Tanda Completa (%d vueltas tecnicas de %d totales | %d recargas): Combustible, Peso, Rake Dinamico, Rolido y Aero",
                            "Full Stint Summary (%d technical laps of %d total | %d pit refuels): Fuel, Weight, Dynamic Rake, Roll & Aero"),
                         sa.lapsAggregated, sa.totalRecordingLaps, sa.refuelStops);
      ImGui::Text(Tr(lang,
                     "Combustible: %.2f %s/vta (Total %.1f %s, -%.1f kg, ~%.1f vtas rest.) | Nose Weight: %.2f%% -> %.2f%% (%+.2f%%)",
                     "Fuel: %.2f %s/lap (Total %.1f %s, -%.1f kg, ~%.1f laps rem.) | Nose Weight: %.2f%% -> %.2f%% (%+.2f%%)"),
                  FuelLitersToDisplay(sa.fuelBurnPerLapL, unitSystem), FuelUnitLabel(unitSystem),
                  FuelLitersToDisplay(sa.totalFuelUsedL, unitSystem), FuelUnitLabel(unitSystem),
                  sa.weightLossKg, sa.estimatedLapsRemaining,
                  sa.noseWeightStartPct, sa.noseWeightEndPct, sa.noseWeightDriftPct);
      ImGui::Text(Tr(lang,
                     "Rake Variable: %s -> %s (%+.2f %s; Alza Del %+.2f / Tras %+.2f %s) | Rolido: %.2f deg/G (Reparto Del %.1f%%) | Dive Frenada: %s",
                     "Variable Rake: %s -> %s (%+.2f %s; Rise F %+.2f / R %+.2f %s) | Roll: %.2f deg/G (Front Share %.1f%%) | Braking Dive: %s"),
                  FormatLengthFineValue(sa.rakeStartMm, unitSystem).c_str(),
                  FormatLengthFineValue(sa.rakeEndMm, unitSystem).c_str(),
                  LengthMmToDisplay(sa.rakeDriftMm, unitSystem), LengthFineUnitLabel(unitSystem),
                  LengthMmToDisplay(sa.frontRhRiseMm, unitSystem),
                  LengthMmToDisplay(sa.rearRhRiseMm, unitSystem), LengthFineUnitLabel(unitSystem),
                  sa.rollGradientDegPerG, sa.measuredFrontRollSharePct,
                  FormatLengthFineValue(sa.brakingDiveMm, unitSystem).c_str());
      ImGui::Text(Tr(lang,
                     "Aero Tanda: Punta %.1f %s | Ackermann Lenta (<110) %+.2f vs Rapida (>130) %+.2f deg (Shift %+.2f deg) | Squat Trasero Aero %+.2f %s",
                     "Stint Aero: Top %.1f %s | Low-Speed (<110) %+.2f vs High-Speed (>130) %+.2f deg (Shift %+.2f deg) | Rear Aero Squat %+.2f %s"),
                  SpeedKmhToDisplay(sa.topSpeedKmh, unitSystem), SpeedUnitLabel(unitSystem),
                  sa.lowSpeedUndersteerDeg, sa.highSpeedUndersteerDeg, sa.aeroBalanceShiftDeg,
                  LengthMmToDisplay(sa.rearAeroSquatMm, unitSystem), LengthFineUnitLabel(unitSystem));
    }

    ImGui::Separator();

    // 1a-bis. Complete 6-Section Garage Audit for the Selected Lap (or Stint)
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       Tr(lang,
                          "Auditoria Completa de las 6 Secciones del Garaje (Vuelta #%d - Que Funciona Bien vs Que Variar)",
                          "Complete 6-Section Garage Audit (Lap #%d - What Works Well vs What to Adjust)"),
                       report.analyzedLapNumber);
    if (ImGui::BeginTable("SixGarageSectionsAudit", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn(Tr(lang, "Seccion Garaje iRacing", "iRacing Garage Section"), ImGuiTableColumnFlags_WidthStretch, 1.30f);
      ImGui::TableSetupColumn(Tr(lang, "Estado", "Status"), ImGuiTableColumnFlags_WidthStretch, 0.50f);
      ImGui::TableSetupColumn(Tr(lang, "Lo que Funciona Bien", "What Works Well"), ImGuiTableColumnFlags_WidthStretch, 1.85f);
      ImGui::TableSetupColumn(Tr(lang, "Que Ajustar en Esta Vuelta", "What to Adjust This Lap"), ImGuiTableColumnFlags_WidthStretch, 1.95f);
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
          ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f), "%s", Tr(lang, "ATENCION", "ATTENTION"));
        } else {
          ImGui::TextColored(ImVec4(1.0f, 0.42f, 0.32f, 1.0f), "%s", Tr(lang, "AJUSTAR", "ADJUST"));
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
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang,
                          "Hoja de Suspension GR86 - Cuanto Variar en Garage (Actual -> Propuesto)",
                          "GR86 Suspension Sheet - Garage Adjustments (Current -> Proposed)"));
    const auto &curS = recording.metadata.setup;
    const auto &propS = report.proposedSetup;

    auto renderRow = [&](const char *param, const std::string &curTxt,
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
        ImGui::TextDisabled("%s", Tr(lang, "Mantener", "Keep"));
      }
    };

    auto fmtClicks = [&](int8_t c) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), Tr(lang, "%+d clics", "%+d clicks"), static_cast<int>(c));
      return std::string(buf);
    };
    auto fmtClicksDelta = [&](int8_t cur, int8_t prop) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), Tr(lang, "%+d clics", "%+d clicks"),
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
      const char *dir = (d < 0.0f) ? Tr(lang, " (sube altura L+R)", " (raises ride L+R)")
                                   : Tr(lang, " (baja altura L+R)", " (lowers ride L+R)");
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
      ImGui::TableSetupColumn(Tr(lang, "Parametro", "Parameter"), ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn(Tr(lang, "Actual", "Current"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Propuesto", "Proposed"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Variar", "Delta"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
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
      auto fmtGarageBump = [unitSystem](float mm) {
        char b[64]{};
        std::snprintf(b, sizeof(b), "%.3f (%s)", mm / 1000.0f,
                      FormatLengthFineValue(mm, unitSystem).c_str());
        return std::string(b);
      };
      renderRow("Bump Rubber Length",
                fmtGarageBump(curS.frontBumpRubberLengthMm),
                fmtGarageBump(propS.frontBumpRubberLengthMm),
                fmtBumpRubberDelta(curS.frontBumpRubberLengthMm, propS.frontBumpRubberLengthMm),
                std::fabs(propS.frontBumpRubberLengthMm - curS.frontBumpRubberLengthMm) > 0.1f);
      const std::string curFArb = fmtFrontArb(curS.frontArbSize, curS.frontArbSetting);
      const std::string propFArb = fmtFrontArb(propS.frontArbSize, propS.frontArbSetting);
      renderRow("Front ARB", curFArb, propFArb, Tr(lang, "Cambiar barra", "Change ARB"), curFArb != propFArb);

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
      ImGui::TableSetupColumn(Tr(lang, "Parametro", "Parameter"), ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn(Tr(lang, "Actual", "Current"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Propuesto", "Proposed"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Variar", "Delta"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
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
      renderRow("Rear Toe-in (LR/RR)",
                FormatToeValue(curS.rearToeInMm, unitSystem),
                FormatToeValue(propS.rearToeInMm, unitSystem),
                FormatToeValue(propS.rearToeInMm - curS.rearToeInMm, unitSystem),
                std::fabs(propS.rearToeInMm - curS.rearToeInMm) > 0.05f);
      const std::string curRArb = fmtRearArb(curS.rearArbSize, curS.rearArbSetting);
      const std::string propRArb = fmtRearArb(propS.rearArbSize, propS.rearArbSetting);
      renderRow("Rear ARB", curRArb, propRArb, Tr(lang, "Cambiar barra", "Change ARB"), curRArb != propRArb);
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
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.35f, 1.0f), "%s",
                       Tr(lang,
                          "IN-CAR DIALS & FRENOS (GARAJE / CAJA NEGRA F8)",
                          "IN-CAR DIALS & BRAKES (GARAGE / BLACK BOX F8)"));
    if (ImGui::BeginTable("InCarDialsSheet", 4,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn(Tr(lang, "Parametro", "Parameter"), ImGuiTableColumnFlags_WidthStretch, 1.35f);
      ImGui::TableSetupColumn(Tr(lang, "Actual", "Current"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Propuesto", "Proposed"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
      ImGui::TableSetupColumn(Tr(lang, "Variar", "Delta"), ImGuiTableColumnFlags_WidthStretch, 1.15f);
      ImGui::TableHeadersRow();

      auto fmtPads = [](gr86::BrakePadCompound p) {
        if (p == gr86::BrakePadCompound::LowFriction) return std::string("Low Friction");
        if (p == gr86::BrakePadCompound::HighFriction) return std::string("High Friction");
        return std::string("Medium Friction");
      };
      renderRow("Brake Pressure Bias", "50.0%", Tr(lang, "50.0% (Fijo)", "50.0% (Fixed)"),
                Tr(lang, "Bloqueado GR86", "GR86 Locked"), false);
      const std::string curPads = fmtPads(curS.brakePads);
      const std::string propPads = fmtPads(propS.brakePads);
      renderRow("Brake Pads", curPads, propPads, Tr(lang, "Cambiar compuesto", "Change compound"), curPads != propPads);
      renderRow("ABS Setting (F8)",
                std::to_string(curS.absSetting) + " (ABS)",
                std::to_string(propS.absSetting) + " (ABS)",
                std::to_string(static_cast<int>(propS.absSetting) - static_cast<int>(curS.absSetting)) +
                    Tr(lang, " nivel", " step"),
                curS.absSetting != propS.absSetting);
      renderRow("TC Setting (F8)",
                std::to_string(curS.tcSetting) + " (TC)",
                std::to_string(propS.tcSetting) + " (TC)",
                std::to_string(static_cast<int>(propS.tcSetting) - static_cast<int>(curS.tcSetting)) +
                    Tr(lang, " nivel", " step"),
                curS.tcSetting != propS.tcSetting);
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 2. Compact Tire Cold-Pressure Summary (Full 4-tire graphic & thermal analysis unified in Laboratorio Empirico GR86)
    if (report.tires.usingEmpiricalCalibration) {
      ImGui::TextColored(ImVec4(0.30f, 0.96f, 0.55f, 1.0f),
                         Tr(lang,
                            "[CON BARRIDO .IBT] Presiones en Frio (Meta Caliente: Del %s / Tras %s)",
                            "[WITH .IBT SWEEP] Cold Pressures (Hot Target: Front %s / Rear %s)"),
                         FormatPressureValue(report.tires.targetHotPsiFront, unitSystem).c_str(),
                         FormatPressureValue(report.tires.targetHotPsiRear, unitSystem).c_str());
    } else {
      ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.26f, 1.0f),
                         Tr(lang,
                            "[SIN BARRIDO] Igualacion L/R por Eje (Objetivo Caliente: Del %s / Tras %s)",
                            "[NO SWEEP] L/R Axle Equalization (Hot Target: Front %s / Rear %s)"),
                         FormatPressureValue(report.tires.targetHotPsiFront, unitSystem).c_str(),
                         FormatPressureValue(report.tires.targetHotPsiRear, unitSystem).c_str());
    }
    RenderSectionHelpButton("setup_tires");
    if (onOpenTireLab) {
      ImGui::SameLine();
      if (ImGui::SmallButton(Tr(lang,
                                "Abrir Analisis de Neumaticos en Laboratorio ->",
                                "Open Tire Analysis in Empirical Lab ->"))) {
        onOpenTireLab();
      }
    }
    if (ImGui::BeginTable("CompactColdPressureSummary", 5,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn(Tr(lang, "Rueda", "Corner"));
      ImGui::TableSetupColumn(Tr(lang, "Frio Actual", "Current Cold"));
      ImGui::TableSetupColumn(Tr(lang, "Caliente Fin Tanda", "Stint-End Hot"));
      ImGui::TableSetupColumn(Tr(lang, "Nuevo Frio Sugerido", "Suggested New Cold"));
      ImGui::TableSetupColumn(Tr(lang, "Estado", "Status"));
      ImGui::TableHeadersRow();
      static constexpr const char* kShortLabelsEs[4] = {"FL (Del Izq)", "FR (Del Der)", "RL (Tras Izq)", "RR (Tras Der)"};
      static constexpr const char* kShortLabelsEn[4] = {"FL (Front L)", "FR (Front R)", "RL (Rear L)", "RR (Rear R)"};
      const char* const* shortLabels = IsEnglish(lang) ? kShortLabelsEn : kShortLabelsEs;
      for (int i = 0; i < 4; ++i) {
        const auto& c = report.tires.corners[static_cast<std::size_t>(i)];
        const float dPsi = c.recommendedColdPsi - c.startingColdPsi;
        ImGui::TableNextRow();
        ImGui::TableNextColumn(); ImGui::TextUnformatted(shortLabels[i]);
        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatPressureValue(c.startingColdPsi, unitSystem).c_str());
        ImGui::TableNextColumn(); ImGui::TextUnformatted(FormatPressureValue(c.lastHotPsi, unitSystem).c_str());
        ImGui::TableNextColumn();
        if (std::fabs(dPsi) >= 0.35f) {
          ImGui::TextColored(ImVec4(0.28f, 0.94f, 0.52f, 1.0f), "%s (%s)",
                             FormatPressureValue(c.recommendedColdPsi, unitSystem).c_str(),
                             FormatPressureDelta(dPsi, unitSystem).c_str());
        } else {
          ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.65f, 1.0f), "%s (OK)",
                             FormatPressureValue(c.startingColdPsi, unitSystem).c_str());
        }
        ImGui::TableNextColumn();
        const char* stLbl = (c.pressureStatus == TirePressureStatus::OverInflated)
                                ? Tr(lang, "Alta -> Bajar frio", "High -> Lower cold")
                                : (c.pressureStatus == TirePressureStatus::UnderInflated
                                       ? Tr(lang, "Baja -> Subir frio", "Low -> Raise cold")
                                       : Tr(lang, "En meta", "On target"));
        ImGui::TextUnformatted(stLbl);
      }
      ImGui::EndTable();
    }
    ImGui::Separator();

    // 3. Immutable Physical Constraints Reminder
    ImGui::TextDisabled(Tr(lang,
                           "Restricciones GR86: Brake Bias bloqueado %.1f%% | Cross Weight %.1f%% | Topes solo delanteros | Sin Rear Toe-out",
                           "GR86 Constraints: Brake Bias locked %.1f%% | Cross Weight %.1f%% | Front-only bumpstops | No Rear Toe-out"),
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
          ImVec4(0.35f, 0.9f, 0.45f, 1.0f), "%s",
          Tr(lang,
             "Balance de chasis y presiones dentro de ventana optima.",
             "Chassis balance and pressures are within the optimal window."));
    } else if (ImGui::BeginTable("SetupProposalsTable", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable)) {
      ImGui::TableSetupColumn(Tr(lang, "Componente", "Component"), ImGuiTableColumnFlags_WidthFixed, 150.0f);
      ImGui::TableSetupColumn(Tr(lang, "Actual", "Current"), ImGuiTableColumnFlags_WidthFixed, 100.0f);
      ImGui::TableSetupColumn(Tr(lang, "Propuesto", "Proposed"), ImGuiTableColumnFlags_WidthFixed, 110.0f);
      ImGui::TableSetupColumn(Tr(lang, "Razonamiento de Ingenieria", "Engineering Reasoning"), ImGuiTableColumnFlags_WidthStretch);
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
        ImGui::TextWrapped(Tr(lang, "%s (Secundario: %s)", "%s (Secondary: %s)"),
                           p.engineeringReasoning.c_str(),
                           p.secondaryAction.c_str());
      }
      ImGui::EndTable();
    }

    ImGui::Separator();

    // 5. Save Profile / Stint to SQLite3 WAL
    ImGui::InputText(Tr(lang, "Nombre Perfil", "Profile Name"), profileNameBuf_, sizeof(profileNameBuf_));
    ImGui::SameLine();
    if (ImGui::Button(Tr(lang, "Guardar Perfil en SQLite", "Save Profile to SQLite")) && repo != nullptr && repo->IsOpen()) {
      StoredSetupProfile prof{};
      prof.trackId = recording.metadata.track.trackId;
      prof.profileName = profileNameBuf_;
      prof.setupYaml = SerializeGr86SetupYaml(report.proposedSetup);
      prof.notes = report.stint.summaryMessage;
      const auto res = repo->SaveSetupProfile(prof);
      saveStatus_ =
          res.has_value()
              ? (std::string(Tr(lang, "Perfil guardado (ID ", "Profile saved (ID ")) +
                 std::to_string(res.value()) + ").")
              : Tr(lang, "Error al guardar perfil.", "Failed to save profile.");
    }
    if (!saveStatus_.empty()) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.55f, 1.0f), "%s",
                         saveStatus_.c_str());
    }

    ImGui::End();
                       }

} // namespace rb::ui
