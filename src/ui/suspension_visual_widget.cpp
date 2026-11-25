#include "ui/suspension_visual_widget.hpp"
#include "core/i18n.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb::ui {
namespace {

void DrawCenteredText(ImDrawList* dl, float cx, float y, ImU32 color, const char* text) {
    const ImVec2 sz = ImGui::CalcTextSize(text);
    dl->AddText(ImVec2(cx - sz.x * 0.5f, y), color, text);
}

void DrawAxleBadge(ImDrawList* dl, float cx, float y, ImU32 fillCol, ImU32 borderCol, ImU32 textCol, const char* text) {
    const ImVec2 sz = ImGui::CalcTextSize(text);
    const float padX = 14.0f;
    const float padY = 3.0f;
    const ImVec2 p0(cx - sz.x * 0.5f - padX, y - padY);
    const ImVec2 p1(cx + sz.x * 0.5f + padX, y + sz.y + padY);
    dl->AddRectFilled(p0, p1, fillCol, 10.0f);
    dl->AddRect(p0, p1, borderCol, 10.0f, 0, 1.0f);
    dl->AddText(ImVec2(cx - sz.x * 0.5f, y), textCol, text);
}

struct SuspAxleGeometry {
    float headerY = 0.0f;
    float barTopY = 0.0f;
    float barH = 74.0f;
    float rowY[7]{};
    float rowH = 20.0f;
    float blockBottomY = 0.0f;
};

[[nodiscard]] SuspAxleGeometry ComputeSuspAxleGeometry(float startY, float lineH) noexcept {
    SuspAxleGeometry g{};
    g.rowH = std::max(20.0f, lineH + 5.0f);
    g.barH = 74.0f;
    g.headerY = startY;
    g.barTopY = g.headerY + lineH + 10.0f;
    const float firstRowY = g.barTopY + g.barH + 10.0f;
    for (int r = 0; r < 7; ++r) {
        g.rowY[r] = firstRowY + static_cast<float>(r) * g.rowH;
    }
    g.blockBottomY = firstRowY + 7.0f * g.rowH + 10.0f;
    return g;
}

void DrawCornerShockGraphic(ImDrawList* dl,
                            float centerX,
                            const SuspAxleGeometry& geom,
                            float barW,
                            bool isFront,
                            const char* cornerTitle,
                            const SuspensionCornerLabMetrics& cm,
                            UnitSystem unitSystem) {
    const ImU32 colHeader = IM_COL32(226, 232, 240, 255);
    const ImU32 colBg = IM_COL32(34, 38, 46, 255);
    const ImU32 colBorder = IM_COL32(72, 80, 92, 220);
    const ImU32 colBumpZone = IM_COL32(190, 48, 42, 95);
    const ImU32 colBumpLine = IM_COL32(235, 78, 65, 230);
    const ImU32 colNeutral = IM_COL32(215, 222, 232, 200);
    const ImU32 colText = IM_COL32(236, 240, 244, 255);
    const ImU32 colMuted = IM_COL32(155, 162, 172, 255);

    DrawCenteredText(dl, centerX, geom.headerY, colHeader, cornerTitle);

    const float x0 = centerX - barW * 0.5f;
    const float y0 = geom.barTopY;
    const float barH = geom.barH;
    const float maxScaleMm = std::max(38.0f, cm.maxCompressionMm + 4.0f);

    // Shock housing background
    dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x0 + barW, y0 + barH), colBg, 6.0f);

    // Front Bump Rubber zone (top section above bumpstopGapMm)
    if (isFront && cm.bumpstopGapMm > 2.0f && cm.bumpstopGapMm < maxScaleMm) {
        const float bumpFrac = std::clamp(cm.bumpstopGapMm / maxScaleMm, 0.1f, 0.92f);
        const float bumpY = y0 + barH * (1.0f - bumpFrac);
        dl->AddRectFilled(ImVec2(x0 + 1.0f, y0 + 1.0f), ImVec2(x0 + barW - 1.0f, bumpY), colBumpZone, 5.0f, ImDrawFlags_RoundCornersTop);
        dl->AddLine(ImVec2(x0, bumpY), ImVec2(x0 + barW, bumpY), colBumpLine, 1.8f);
    }

    // Active max compression fill (bottom-up)
    const float compFrac = std::clamp(cm.maxCompressionMm / maxScaleMm, 0.04f, 1.0f);
    const float compY = y0 + barH * (1.0f - compFrac);
    const bool hitBump = isFront && (cm.bumpstopContactPct > 1.5f);
    const ImU32 fillCol = hitBump
                              ? IM_COL32(232, 82, 62, 235)
                              : (std::fabs(cm.lowSpeedSymmetryPct) > 2.5f
                                     ? IM_COL32(238, 176, 52, 225)
                                     : IM_COL32(48, 198, 128, 225));
    dl->AddRectFilled(ImVec2(x0 + 4.0f, compY), ImVec2(x0 + barW - 4.0f, y0 + barH - 2.0f), fillCol, 4.0f);

    // Straight-line neutral ride deflection marker
    const float neutralFrac = std::clamp(cm.meanStraightDeflMm / maxScaleMm, 0.02f, 0.96f);
    const float neutralY = y0 + barH * (1.0f - neutralFrac);
    dl->AddLine(ImVec2(x0 - 3.0f, neutralY), ImVec2(x0 + barW + 3.0f, neutralY), colNeutral, 1.6f);

    dl->AddRect(ImVec2(x0, y0), ImVec2(x0 + barW, y0 + barH), colBorder, 6.0f, 0, 1.2f);

    // Static garage corner geometry & weight (matching iRacing Metric / Imperial precision)
    const ImU32 colGarage = IM_COL32(195, 224, 248, 255);
    const std::string wtStr = FormatWeightValue(cm.cornerWeightLbs, unitSystem);
    DrawCenteredText(dl, centerX, geom.rowY[0], colGarage, wtStr.c_str());

    char rhBuf[48]{};
    if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(rhBuf, sizeof(rhBuf), "%.3f in", LengthMmToDisplay(cm.rideHeightMm, unitSystem));
    } else {
        std::snprintf(rhBuf, sizeof(rhBuf), "%.1f mm", cm.rideHeightMm);
    }
    DrawCenteredText(dl, centerX, geom.rowY[1], colGarage, rhBuf);

    char fhBuf[48]{};
    if (unitSystem == UnitSystem::Imperial) {
        std::snprintf(fhBuf, sizeof(fhBuf), "%.2f in", LengthMmToDisplay(cm.fenderHeightMm, unitSystem));
    } else {
        std::snprintf(fhBuf, sizeof(fhBuf), "%.1f mm", cm.fenderHeightMm);
    }
    DrawCenteredText(dl, centerX, geom.rowY[2], colGarage, fhBuf);

    // Dynamic telemetry readouts aligned to shared axle rows
    char b1[48]{};
    std::snprintf(b1, sizeof(b1), "%.1f / %.1f %s",
                  LengthMmToDisplay(cm.meanStraightDeflMm, unitSystem),
                  LengthMmToDisplay(cm.maxCompressionMm, unitSystem),
                  LengthFineUnitLabel(unitSystem));
    DrawCenteredText(dl, centerX, geom.rowY[3], colText, b1);

    const AppLanguage lang = GetActiveLanguage();
    char b2[48]{};
    if (isFront) {
        std::snprintf(b2, sizeof(b2), "%+.1f %s (%.1f%%)",
                      LengthMmToDisplay(cm.bumpstopMarginMm, unitSystem),
                      LengthFineUnitLabel(unitSystem),
                      cm.bumpstopContactPct);
        DrawCenteredText(dl, centerX, geom.rowY[4], hitBump ? IM_COL32(255, 110, 90, 255) : IM_COL32(90, 230, 145, 255), b2);
    } else {
        DrawCenteredText(dl, centerX, geom.rowY[4], colMuted, Tr(lang, "N/A (solo Del)", "N/A (Front only)"));
    }

    char b3[48]{};
    std::snprintf(b3, sizeof(b3), "%+.1f%% (%.0f/%.0f%%)",
                  cm.lowSpeedSymmetryPct, cm.lowSpeedTimePct, cm.highSpeedTimePct);
    const ImU32 symCol = (std::fabs(cm.lowSpeedSymmetryPct) > 2.5f)
                             ? IM_COL32(255, 196, 72, 255)
                             : IM_COL32(95, 232, 148, 255);
    DrawCenteredText(dl, centerX, geom.rowY[5], symCol, b3);

    DrawCenteredText(dl, centerX, geom.rowY[6], colMuted,
                     cm.actionHint.size() > 44 ? cm.actionHint.substr(0, 44).c_str() : cm.actionHint.c_str());
}

void DrawSuspCenterRows(ImDrawList* dl,
                        float originX,
                        float canvasW,
                        float midCX,
                        const SuspAxleGeometry& geom,
                        const char* axleTitle,
                        const char* row1Title,
                        AppLanguage lang) {
    const ImU32 colBadgeBg = IM_COL32(34, 42, 56, 235);
    const ImU32 colBadgeBorder = IM_COL32(78, 98, 128, 220);
    const ImU32 colBadgeText = IM_COL32(240, 245, 252, 255);
    const ImU32 colLabel = IM_COL32(160, 170, 184, 255);
    const ImU32 colStripe = IM_COL32(255, 255, 255, 8);

    DrawAxleBadge(dl, midCX, geom.headerY, colBadgeBg, colBadgeBorder, colBadgeText, axleTitle);

    const float lineH = ImGui::GetTextLineHeight();
    const float stripePadTop = std::max(1.0f, (geom.rowH - lineH) * 0.45f);
    for (int r : {0, 2, 4, 6}) {
        const float y0 = geom.rowY[r] - stripePadTop;
        const float y1 = y0 + geom.rowH;
        dl->AddRectFilled(ImVec2(originX + 16.0f, y0), ImVec2(originX + canvasW - 16.0f, y1), colStripe, 4.0f);
    }

    DrawCenteredText(dl, midCX, geom.rowY[0], colLabel, Tr(lang, "Peso Esquina", "Corner Weight"));
    DrawCenteredText(dl, midCX, geom.rowY[1], colLabel, Tr(lang, "Altura Chasis", "Ride Height"));
    DrawCenteredText(dl, midCX, geom.rowY[2], colLabel, Tr(lang, "Altura Guardabarro", "Fender Height"));
    DrawCenteredText(dl, midCX, geom.rowY[3], colLabel, Tr(lang, "Recta / Comp. Max", "Straight / Max Comp."));
    DrawCenteredText(dl, midCX, geom.rowY[4], colLabel, row1Title);
    DrawCenteredText(dl, midCX, geom.rowY[5], colLabel, Tr(lang, "Simetria (Baja/Alta)", "Symmetry (Low/High)"));
    DrawCenteredText(dl, midCX, geom.rowY[6], colLabel, Tr(lang, "Accion Sugerida", "Suggested Action"));
}

} // namespace

void RenderSuspensionPlatformGraphic(const ChassisSuspensionLabResult& lab,
                                     UnitSystem unitSystem,
                                     const char* widgetId) {
    ImGui::PushID(widgetId);
    const AppLanguage lang = GetActiveLanguage();
    const float availW = std::max(460.0f, ImGui::GetContentRegionAvail().x);

    ImGui::TextColored(ImVec4(0.95f, 0.96f, 0.98f, 1.0f), "%s",
                       Tr(lang, "Mapa de 4 Suspensiones & Topes", "4-Corner Suspension & Bumpstop Map"));
    if (availW >= 720.0f) {
        ImGui::SameLine();
        ImGui::TextDisabled(" | ");
        ImGui::SameLine();
    }
    ImGui::TextColored(ImVec4(0.30f, 0.90f, 0.80f, 1.0f),
                       Tr(lang,
                          "Agregado de Tanda (%d vueltas) | Rolido %.2f deg/G | Reparto Del %.1f%%",
                          "Stint Aggregate (%d laps) | Roll %.2f deg/G | Front Share %.1f%%"),
                       lab.lapsAggregated, lab.rollGradientDegPerG, lab.measuredFrontRollSharePct);

    ImGui::Spacing();

    const float lineH = ImGui::GetTextLineHeight();
    const float canvasW = std::clamp(availW, 480.0f, 1020.0f);
    const SuspAxleGeometry frontGeom = ComputeSuspAxleGeometry(14.0f, lineH);
    const float divGap = 16.0f;
    const float divRelY = frontGeom.blockBottomY;
    const SuspAxleGeometry rearGeom = ComputeSuspAxleGeometry(divRelY + divGap, lineH);
    const float canvasH = rearGeom.blockBottomY + 8.0f;

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##SuspGraphicCanvas", ImVec2(canvasW, canvasH));
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(origin, ImVec2(origin.x + canvasW, origin.y + canvasH), IM_COL32(20, 21, 24, 255), 8.0f);
    dl->AddRect(origin, ImVec2(origin.x + canvasW, origin.y + canvasH), IM_COL32(55, 60, 70, 200), 8.0f);

    const float leftCX = origin.x + canvasW * 0.21f;
    const float midCX = origin.x + canvasW * 0.50f;
    const float rightCX = origin.x + canvasW * 0.79f;
    const float barW = std::clamp(canvasW * 0.065f, 44.0f, 62.0f);

    auto toScreen = [&](SuspAxleGeometry g) {
        g.headerY += origin.y;
        g.barTopY += origin.y;
        for (float& ry : g.rowY) ry += origin.y;
        g.blockBottomY += origin.y;
        return g;
    };

    const SuspAxleGeometry frontScreen = toScreen(frontGeom);
    DrawSuspCenterRows(dl, origin.x, canvasW, midCX, frontScreen,
                       Tr(lang, "EJE DELANTERO", "FRONT AXLE"),
                       Tr(lang, "Margen Tope (% vta)", "Bump Margin (% lap)"), lang);
    DrawCornerShockGraphic(dl, leftCX, frontScreen, barW, true,
                           Tr(lang, "Del. Izq. (FL)", "Front Left (FL)"), lab.corners[0], unitSystem);
    DrawCornerShockGraphic(dl, rightCX, frontScreen, barW, true,
                           Tr(lang, "Del. Der. (FR)", "Front Right (FR)"), lab.corners[1], unitSystem);

    const float divScreenY = origin.y + divRelY;
    dl->AddLine(ImVec2(origin.x + 20.0f, divScreenY), ImVec2(origin.x + canvasW - 20.0f, divScreenY),
                IM_COL32(55, 62, 74, 210), 1.0f);

    const SuspAxleGeometry rearScreen = toScreen(rearGeom);
    DrawSuspCenterRows(dl, origin.x, canvasW, midCX, rearScreen,
                       Tr(lang, "EJE TRASERO", "REAR AXLE"),
                       Tr(lang, "Tope (Solo Del)", "Bumpstop (Front only)"), lang);
    DrawCornerShockGraphic(dl, leftCX, rearScreen, barW, false,
                           Tr(lang, "Tras. Izq. (RL)", "Rear Left (RL)"), lab.corners[2], unitSystem);
    DrawCornerShockGraphic(dl, rightCX, rearScreen, barW, false,
                           Tr(lang, "Tras. Der. (RR)", "Rear Right (RR)"), lab.corners[3], unitSystem);

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", Tr(lang,
                                "Leyenda: linea blanca = altura neutra en recta | zona roja superior = Front Bump Rubber | verde = centrado, ambar = revisar histograma, rojo = impacto en tope.",
                                "Legend: white line = straight neutral height | red upper zone = Front Bump Rubber | green = centered, amber = check histogram, red = bumpstop contact."));
    ImGui::PopStyleColor();
    ImGui::PopID();
}

} // namespace rb::ui
