#include "ui/interpretation_view.hpp"
#include "core/i18n.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

namespace rb::ui {

void InterpretationView::Render(const TelemetryAnalysisResult& analysis,
                                const JumpToZoneCallback& onJumpToZone) {
    const AppLanguage lang = GetActiveLanguage();
    if (!ImGui::Begin(Tr(lang,
                         "Interpretacion del Ingeniero de Pista###InterpretationWindow",
                         "Trackside Engineer Interpretation###InterpretationWindow"))) {
        ImGui::End();
        return;
    }

    if (!analysis.hasValidData) {
        ImGui::TextDisabled("%s", Tr(lang,
                                     "Carga una vuelta (.ibt o Garage61 JSON) o conecta iRacing para generar el diagnostico pedagogico.",
                                     "Load a real lap (.ibt or Garage61 JSON) or connect iRacing to generate the trackside diagnostic."));
        RenderSectionHelpButton("interpretation_panel");
        ImGui::End();
        return;
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang,
                          "DIAGNOSTICO ANALITICO (Tecnica Piloto -> Chasis GR86)",
                          "ANALYTICAL DIAGNOSTIC (Driver Technique -> GR86 Chassis)"));
    RenderSectionHelpButton("interpretation_panel");
    ImGui::Separator();

    // Quick telemetry KPI badges (wrapping cleanly across two compact rows when P1 sensors exist)
    ImGui::Text("Trail-Braking Overlap: %.1f%%", analysis.trailBrakingOverlapPct);
    ImGui::SameLine(230.0f);
    if (analysis.frontBumpstopPenetrationMm > 0.5f) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                           Tr(lang, "Topes Delanteros: +%.1f mm", "Front Bumpstops: +%.1f mm"),
                           analysis.frontBumpstopPenetrationMm);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.9f, 0.45f, 1.0f), "%s",
                           Tr(lang, "Topes Delanteros: Libre", "Front Bumpstops: Clear"));
    }

    if (analysis.hasRealRideHeightData || analysis.hasBrakeAbsCutData || analysis.hasSteeringTorqueData) {
        bool firstBadge = true;
        if (analysis.hasRealRideHeightData) {
            const ImVec4 spCol = (analysis.minSplitterRideHeightMm < 5.0f)
                                     ? ImVec4(1.0f, 0.38f, 0.34f, 1.0f)
                                     : ImVec4(0.45f, 0.92f, 0.60f, 1.0f);
            ImGui::TextColored(spCol, Tr(lang, "Splitter Min: %.1f mm", "Splitter Min: %.1f mm"),
                               analysis.minSplitterRideHeightMm);
            firstBadge = false;
        }
        if (analysis.hasBrakeAbsCutData) {
            if (!firstBadge) ImGui::SameLine(0.0f, 16.0f);
            const ImVec4 absCol = (analysis.maxBrakeAbsCutPct > 35.0f)
                                      ? ImVec4(1.0f, 0.72f, 0.28f, 1.0f)
                                      : ImVec4(0.75f, 0.85f, 0.95f, 1.0f);
            ImGui::TextColored(absCol, Tr(lang, "Recorte ABS: %.0f%%", "ABS Cut: %.0f%%"),
                               analysis.maxBrakeAbsCutPct);
            firstBadge = false;
        }
        if (analysis.hasSteeringTorqueData) {
            if (!firstBadge) ImGui::SameLine(0.0f, 16.0f);
            const ImVec4 ffbCol = (analysis.frontTireTorqueDropoffPct > 10.0f)
                                      ? ImVec4(1.0f, 0.72f, 0.28f, 1.0f)
                                      : ImVec4(0.75f, 0.85f, 0.95f, 1.0f);
            ImGui::TextColored(ffbCol, Tr(lang, "Sat. FFB Del: %.1f%%", "FFB Front Sat: %.1f%%"),
                               analysis.frontTireTorqueDropoffPct);
        }
    }

    if (analysis.hasTcCutData || analysis.hasShiftData || analysis.hasFfbClippingData ||
        analysis.hasVertRollPitchData || analysis.hasEngineHealthData) {
        bool firstExt = true;
        if (analysis.hasTcCutData) {
            const ImVec4 tcCol = (analysis.tcCutActivePct > 3.5f)
                                     ? ImVec4(1.0f, 0.55f, 0.22f, 1.0f)
                                     : ImVec4(0.45f, 0.90f, 0.58f, 1.0f);
            ImGui::TextColored(tcCol, "TC Cut: %.1f%%", analysis.tcCutActivePct);
            firstExt = false;
        }
        if (analysis.hasShiftData) {
            if (!firstExt) ImGui::SameLine(0.0f, 14.0f);
            const ImVec4 shCol = (analysis.earlyShiftCount >= 2 || analysis.revLimiterTimeSec > 0.30f)
                                     ? ImVec4(1.0f, 0.72f, 0.25f, 1.0f)
                                     : ImVec4(0.45f, 0.90f, 0.58f, 1.0f);
            ImGui::TextColored(shCol, Tr(lang, "Cambios: %d cortos / %.2fs lim", "Shifts: %d early / %.2fs lim"),
                               analysis.earlyShiftCount, analysis.revLimiterTimeSec);
            firstExt = false;
        }
        if (analysis.hasFfbClippingData) {
            if (!firstExt) ImGui::SameLine(0.0f, 14.0f);
            const ImVec4 clipCol = (analysis.ffbClippingPct > 8.0f)
                                       ? ImVec4(1.0f, 0.45f, 0.35f, 1.0f)
                                       : ImVec4(0.45f, 0.90f, 0.58f, 1.0f);
            ImGui::TextColored(clipCol, "FFB Clip: %.1f%%", analysis.ffbClippingPct);
        }
        if (analysis.hasVertRollPitchData || analysis.hasEngineHealthData || analysis.hasWindVectorData) {
            bool firstRow3 = true;
            if (analysis.hasVertRollPitchData) {
                const ImVec4 rpCol = (analysis.peakRollRateDegS > 13.0f || analysis.meanEntryPitchRateDegS > 5.0f)
                                         ? ImVec4(1.0f, 0.72f, 0.28f, 1.0f)
                                         : ImVec4(0.75f, 0.85f, 0.95f, 1.0f);
                ImGui::TextColored(rpCol,
                                   Tr(lang, "Rolido %.1f | Cabeceo %.1f deg/s | Vert %.2f G",
                                      "Roll %.1f | Pitch %.1f deg/s | Vert %.2f G"),
                                   analysis.peakRollRateDegS, analysis.meanEntryPitchRateDegS, analysis.peakVertAccelG);
                firstRow3 = false;
            }
            if (analysis.hasEngineHealthData && (analysis.maxWaterTempC > 10.0f || analysis.maxOilTempC > 10.0f)) {
                if (!firstRow3) ImGui::SameLine(0.0f, 14.0f);
                const ImVec4 engCol = (analysis.maxWaterTempC > 105.0f || analysis.maxOilTempC > 125.0f)
                                          ? ImVec4(1.0f, 0.38f, 0.34f, 1.0f)
                                          : ImVec4(0.75f, 0.85f, 0.95f, 1.0f);
                ImGui::TextColored(engCol, Tr(lang, "Motor: Agua %.0fC / Aceite %.0fC", "Engine: Water %.0fC / Oil %.0fC"),
                                   analysis.maxWaterTempC, analysis.maxOilTempC);
            }
        }
    }

    ImGui::Spacing();

    for (std::size_t idx = 0; idx < analysis.findings.size(); ++idx) {
        const auto& f = analysis.findings[idx];

        ImVec4 accent(0.35f, 0.85f, 1.0f, 1.0f);
        if (f.severity == FindingSeverity::Critical) {
            accent = ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
        } else if (f.severity == FindingSeverity::Warning) {
            accent = ImVec4(1.0f, 0.78f, 0.25f, 1.0f);
        } else if (f.patternId == "CLEAN_EXECUTION") {
            accent = ImVec4(0.25f, 0.9f, 0.45f, 1.0f);
        }

        ImGui::PushID(static_cast<int>(idx));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.11f, 0.13f, 0.17f, 0.95f));
        ImGui::BeginChild("FindingCard", ImVec2(-1.0f, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY);

        const char* catBadge = (f.category == FindingCategory::DriverTechnique)
                                   ? Tr(lang, "[PILOTO]", "[DRIVER]")
                                   : Tr(lang, "[CHASIS GR86]", "[GR86 CHASSIS]");
        ImGui::TextColored(accent, "%s %s", catBadge, f.title.c_str());

        // Put Impact badge + Inspect Zone button on a clean metadata row so buttons NEVER clip on narrow panes
        const bool hasImpact = (f.estimatedTimeLossSec > 0.01f);
        const bool hasZone = (f.endDistMeters > f.startDistMeters && f.startDistMeters >= 0.0f &&
                              f.patternId != "CLEAN_EXECUTION" && f.patternId != "MISSING_TRAIL_BRAKE");
        if (hasImpact || hasZone) {
            if (hasImpact) {
                if (f.highTimeImpact) {
                    ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f),
                                       Tr(lang, "Impacto: +%.2f s [ALTO]", "Time Loss: +%.2f s [HIGH]"),
                                       f.estimatedTimeLossSec);
                } else {
                    ImGui::TextDisabled(Tr(lang, "Impacto est.: +%.2f s", "Est. loss: +%.2f s"),
                                        f.estimatedTimeLossSec);
                }
            }
            if (hasZone) {
                if (hasImpact) ImGui::SameLine(0.0f, 12.0f);
                if (ImGui::SmallButton(Tr(lang, "Inspeccionar Zona", "Inspect Zone")) && onJumpToZone) {
                    const float pad = 90.0f;
                    const float s = (f.startDistMeters > pad) ? (f.startDistMeters - pad) : 0.0f;
                    const float e = f.endDistMeters + pad;
                    const float mid = 0.5f * (f.startDistMeters + f.endDistMeters);
                    onJumpToZone(s, e, mid);
                }
            }
        }

        ImGui::TextWrapped("%s", f.diagnosis.c_str());
        ImGui::TextColored(ImVec4(0.55f, 0.95f, 0.65f, 1.0f), "%s", Tr(lang, "Accion:", "Action:"));
        ImGui::SameLine();
        ImGui::TextWrapped("%s", f.recommendation.c_str());

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::End();
}

} // namespace rb::ui
