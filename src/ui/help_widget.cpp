#include "ui/help_widget.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/i18n.hpp"

#include <imgui.h>

#include <algorithm>
#include <string>

namespace rb::ui {

void RenderSectionHelpButton(const char* glossaryKey, bool sameLine) {
    if (!glossaryKey) return;
    if (sameLine) {
        ImGui::SameLine();
    }

    const AppLanguage lang = GetActiveLanguage();
    const ChartGlossaryEntry* entry = LookupGlossaryEntry(glossaryKey, lang);

    ImGui::PushID(glossaryKey);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.28f, 0.44f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.46f, 0.72f, 1.00f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.28f, 0.56f, 0.85f, 1.00f));
    const bool clicked = ImGui::SmallButton("(?)");
    ImGui::PopStyleColor(3);

    const std::string popupId = std::string(Tr(lang, "Guia Didactica", "Field Guide")) + "###HelpModal_" + glossaryKey;

    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && !ImGui::IsPopupOpen(popupId.c_str())) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
        if (entry != nullptr) {
            ImGui::TextColored(ImVec4(0.30f, 0.88f, 1.0f, 1.0f), "%.*s",
                               static_cast<int>(entry->title.size()), entry->title.data());
            ImGui::TextUnformatted(entry->explanation.data(), entry->explanation.data() + entry->explanation.size());
            ImGui::Spacing();
            ImGui::TextDisabled("%s", Tr(lang,
                                           "Haz clic en (?) para abrir la guia completa paso a paso.",
                                           "Click (?) to open the complete step-by-step guide."));
        } else {
            ImGui::TextDisabled("%s", Tr(lang,
                                           "Sin documentacion disponible para esta seccion.",
                                           "No documentation available for this section."));
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    if (clicked) {
        ImGui::OpenPopup(popupId.c_str());
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float modalW = std::clamp(vp ? vp->WorkSize.x * 0.44f : 620.0f, 460.0f, 740.0f);
    const float modalH = std::clamp(vp ? vp->WorkSize.y * 0.58f : 480.0f, 360.0f, 620.0f);
    ImGui::SetNextWindowSize(ImVec2(modalW, modalH), ImGuiCond_Appearing);
    if (vp) {
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    }

    bool open = true;
    if (ImGui::BeginPopupModal(popupId.c_str(), &open, ImGuiWindowFlags_NoSavedSettings)) {
        if (entry != nullptr) {
            ImGui::TextColored(ImVec4(0.30f, 0.88f, 1.0f, 1.0f), "%.*s",
                               static_cast<int>(entry->title.size()), entry->title.data());
            ImGui::Separator();

            ImGui::BeginChild("##HelpBodyScroll", ImVec2(-1.0f, -38.0f), false);

            ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.28f, 1.0f), "%s",
                               Tr(lang, "1. QUE ES ESTA SECCION", "1. WHAT THIS SECTION IS"));
            ImGui::TextWrapped("%.*s", static_cast<int>(entry->explanation.size()), entry->explanation.data());
            ImGui::Spacing();

            if (!entry->howToUse.empty()) {
                ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.55f, 1.0f), "%s",
                                   Tr(lang, "2. COMO USARLA PASO A PASO", "2. HOW TO USE STEP BY STEP"));
                ImGui::TextWrapped("%.*s", static_cast<int>(entry->howToUse.size()), entry->howToUse.data());
                ImGui::Spacing();
            }

            if (!entry->howToInterpret.empty()) {
                ImGui::TextColored(ImVec4(0.45f, 0.82f, 1.0f, 1.0f), "%s",
                                   Tr(lang, "3. COMO INTERPRETAR LO QUE VES", "3. HOW TO READ THE DATA"));
                ImGui::TextWrapped("%.*s", static_cast<int>(entry->howToInterpret.size()), entry->howToInterpret.data());
                ImGui::Spacing();
            }

            if (!entry->gr86ActionGuide.empty()) {
                ImGui::TextColored(ImVec4(1.0f, 0.58f, 0.25f, 1.0f), "%s",
                                   Tr(lang, "4. QUE HACER EN PISTA O EN EL GARAJE (GR86)",
                                            "4. WHAT TO DO ON TRACK OR IN GARAGE (GR86)"));
                ImGui::TextWrapped("%.*s", static_cast<int>(entry->gr86ActionGuide.size()), entry->gr86ActionGuide.data());
            }

            ImGui::EndChild();
        } else {
            ImGui::TextDisabled(Tr(lang,
                                   "No se encontro la entrada '%s' en el glosario.",
                                   "Glossary entry '%s' not found."),
                                glossaryKey);
        }

        ImGui::Separator();
        if (ImGui::Button(Tr(lang, "Cerrar", "Close"), ImVec2(120.0f, 0.0f)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::PopID();
}

} // namespace rb::ui
