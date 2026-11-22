#include "ui/interpretation_view.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

namespace rb::ui {

void InterpretationView::Render(const TelemetryAnalysisResult& analysis,
                                const JumpToZoneCallback& onJumpToZone) {
    if (!ImGui::Begin("Interpretacion del Ingeniero de Pista")) {
        ImGui::End();
        return;
    }

    if (!analysis.hasValidData) {
        ImGui::TextDisabled("Carga una vuelta (.ibt, Garage61 o escenario sintetico) para generar el diagnostico pedagogico.");
        RenderSectionHelpButton("interpretation_panel");
        ImGui::End();
        return;
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f),
                       "DIAGNOSTICO ANALITICO (Tecnica Piloto -> Chasis GR86)");
    RenderSectionHelpButton("interpretation_panel");
    ImGui::Separator();

    // Quick telemetry badges
    ImGui::Text("Trail-Braking Overlap: %.1f%%", analysis.trailBrakingOverlapPct);
    ImGui::SameLine(240.0f);
    if (analysis.frontBumpstopPenetrationMm > 0.5f) {
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                           "Topes Delanteros: +%.1f mm", analysis.frontBumpstopPenetrationMm);
    } else {
        ImGui::TextColored(ImVec4(0.35f, 0.9f, 0.45f, 1.0f), "Topes Delanteros: Libre");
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
        ImGui::BeginChild("FindingCard", ImVec2(-1.0f, 118.0f), true);

        const char* catBadge = (f.category == FindingCategory::DriverTechnique) ? "[PILOTO]" : "[CHASIS GR86]";
        ImGui::TextColored(accent, "%s %s", catBadge, f.title.c_str());

        if (f.estimatedTimeLossSec > 0.01f) {
            ImGui::SameLine();
            if (f.highTimeImpact) {
                ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.45f, 1.0f),
                                   "(Impacto: +%.2f s [ALTO])", f.estimatedTimeLossSec);
            } else {
                ImGui::TextDisabled("(Impacto est.: +%.2f s)", f.estimatedTimeLossSec);
            }
        }

        if (f.endDistMeters > f.startDistMeters && f.startDistMeters > 0.0f) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Inspeccionar Zona") && onJumpToZone) {
                const float pad = 120.0f;
                const float s = (f.startDistMeters > pad) ? (f.startDistMeters - pad) : 0.0f;
                const float e = f.endDistMeters + pad;
                const float mid = 0.5f * (f.startDistMeters + f.endDistMeters);
                onJumpToZone(s, e, mid);
            }
        }

        ImGui::TextWrapped("%s", f.diagnosis.c_str());
        ImGui::TextColored(ImVec4(0.55f, 0.95f, 0.65f, 1.0f), "Accion:");
        ImGui::SameLine();
        ImGui::TextWrapped("%s", f.recommendation.c_str());

        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::End();
}

} // namespace rb::ui
