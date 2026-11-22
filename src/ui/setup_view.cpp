#include "ui/setup_view.hpp"
#include "core/session_info_parser.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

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
    ImGui::Text("Suspension: Asimetria Amort. F %+.0f%% / R %+.0f%% | Penetracion Tope Delantero: %s (%.1f%% vuelta)",
                b.frontDamperAsymRatio * 100.0f,
                b.rearDamperAsymRatio * 100.0f,
                FormatLengthFineValue(b.maxFrontBumpstopMm, unitSystem).c_str(),
                b.bumpstopContactPct);

    ImGui::Separator();

    // 2. Adaptive Tire Pressure Calculator (4 columns when wide, 2x2 when narrow)
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "Calculador de Presion en Frio Objetivo (Meta en Caliente: %s)",
                       FormatPressureValue(gr86::kTargetHotTirePressurePsi, unitSystem).c_str());
    RenderSectionHelpButton("setup_tires");
    const float availW = ImGui::GetContentRegionAvail().x;
    const int tireCols = (availW >= 540.0f) ? 4 : 2;
    ImGui::Columns(tireCols, "TireColdPsiCols", true);
    const char* cornerNames[4] = {"Front Left", "Front Right", "Rear Left", "Rear Right"};
    const char* tUnit = TempUnitLabel(unitSystem);
    for (int i = 0; i < 4; ++i) {
      const auto &c = report.tires.corners[static_cast<std::size_t>(i)];
      ImGui::TextUnformatted(cornerNames[i]);
      ImGui::Text("Frio: %s | Cal: %s",
                  FormatPressureValue(c.startingColdPsi, unitSystem).c_str(),
                  FormatPressureValue(c.lastHotPsi, unitSystem).c_str());
      ImGui::TextColored(ImVec4(0.25f, 0.95f, 0.45f, 1.0f),
                           "Sugerida: %s", FormatPressureValue(c.recommendedColdPsi, unitSystem).c_str());
                           ImGui::TextDisabled(
                               "OMI: %.0f / %.0f / %.0f %s",
                               TempCToDisplay(c.tempsOmiC[0], unitSystem),
                               TempCToDisplay(c.tempsOmiC[1], unitSystem),
                               TempCToDisplay(c.tempsOmiC[2], unitSystem),
                               tUnit);
                           ImGui::TextDisabled(
                               "dTp: %+.1f%s | dTc: %+.1f%s",
                               TempDeltaCToDisplay(c.pressureTempDeltaC,
                                                   unitSystem),
                               tUnit,
                               TempDeltaCToDisplay(c.camberTempDeltaC,
                                                   unitSystem),
                               tUnit);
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
