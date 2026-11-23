#include "ui/tire_visual_widget.hpp"
#include "core/i18n.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb::ui {
namespace {

[[nodiscard]] ImVec4 LerpColor(const ImVec4& a, const ImVec4& b, float t) noexcept {
    const float u = std::clamp(t, 0.0f, 1.0f);
    return ImVec4(a.x + (b.x - a.x) * u,
                  a.y + (b.y - a.y) * u,
                  a.z + (b.z - a.z) * u,
                  a.w + (b.w - a.w) * u);
}

// Thermal color ramp anchored to the active calibrated (or baseline) tire window
[[nodiscard]] ImU32 TireTempColorU32(float tempC,
                                     float optMinC,
                                     float optPeakC,
                                     float optMaxC) noexcept {
    const ImVec4 cDeepBlue(0.11f, 0.45f, 0.72f, 1.0f); // Very cold
    const ImVec4 cTeal(0.11f, 0.56f, 0.52f, 1.0f);     // Warming up
    const ImVec4 cGreen(0.18f, 0.76f, 0.44f, 1.0f);    // Optimal race window
    const ImVec4 cAmber(0.92f, 0.68f, 0.18f, 1.0f);    // Qualy peak / warning
    const ImVec4 cRed(0.88f, 0.28f, 0.22f, 1.0f);      // Overheated

    const float coldFloor = std::max(35.0f, optMinC - 25.0f);
    ImVec4 col = cGreen;
    if (tempC <= coldFloor) {
        col = cDeepBlue;
    } else if (tempC < optMinC) {
        const float midCold = coldFloor + 0.55f * (optMinC - coldFloor);
        if (tempC < midCold) {
            col = LerpColor(cDeepBlue, cTeal, (tempC - coldFloor) / std::max(1.0f, midCold - coldFloor));
        } else {
            col = LerpColor(cTeal, cGreen, (tempC - midCold) / std::max(1.0f, optMinC - midCold));
        }
    } else if (tempC <= optPeakC) {
        col = cGreen;
    } else if (tempC <= optMaxC) {
        col = LerpColor(cGreen, cAmber, (tempC - optPeakC) / std::max(1.0f, optMaxC - optPeakC));
    } else {
        col = LerpColor(cAmber, cRed, (tempC - optMaxC) / 10.0f);
    }
    return ImGui::ColorConvertFloat4ToU32(col);
}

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

struct AxleLayoutGeometry {
    float headerY = 0.0f;
    float omiLabelY = 0.0f;
    float tireRectY = 0.0f;
    float tireH = 88.0f;
    float lineTopY = 0.0f;
    float lineBotY = 0.0f;
    float rowY[4]{};
    float rowH = 22.0f;
    float blockBottomY = 0.0f;
};

[[nodiscard]] AxleLayoutGeometry ComputeAxleGeometry(float startY, float lineH) noexcept {
    AxleLayoutGeometry g{};
    g.rowH = std::max(22.0f, lineH + 7.0f);
    g.tireH = 86.0f;

    g.headerY = startY;
    g.omiLabelY = g.headerY + lineH + 10.0f;
    g.tireRectY = g.omiLabelY + lineH + 4.0f;
    g.lineTopY = g.tireRectY + g.tireH + 5.0f;
    g.lineBotY = g.lineTopY + 18.0f;

    const float firstRowY = g.lineBotY + 8.0f;
    for (int r = 0; r < 4; ++r) {
        g.rowY[r] = firstRowY + static_cast<float>(r) * g.rowH;
    }
    g.blockBottomY = firstRowY + 4.0f * g.rowH + 10.0f;
    return g;
}

void DrawSingleTire(ImDrawList* dl,
                    float centerX,
                    const AxleLayoutGeometry& geom,
                    float tireW,
                    float spreadHalfW,
                    bool isRightSide,
                    const char* cornerHeader,
                    const TireCornerDiagnostic& corner,
                    const TireDiagnosticSummary& summary,
                    UnitSystem unitSystem) {
    const ImU32 colHeader = IM_COL32(226, 232, 240, 255);
    const ImU32 colMuted = IM_COL32(155, 162, 172, 255);
    const ImU32 colText = IM_COL32(236, 240, 244, 255);
    const ImU32 colLine = IM_COL32(175, 182, 190, 200);
    const ImU32 colWornBg = IM_COL32(198, 202, 208, 235);
    const ImU32 colGroove = IM_COL32(24, 26, 30, 255);

    DrawCenteredText(dl, centerX, geom.headerY, colHeader, cornerHeader);

    // Visual band order: Left tires display O | M | I; Right tires display I | M | O
    const char* bandLabels[3] = {isRightSide ? "I" : "O", "M", isRightSide ? "O" : "I"};
    const int srcIdx[3] = {isRightSide ? 2 : 0, 1, isRightSide ? 0 : 2};

    const float gap = 2.0f;
    const float bandW = (tireW - 2.0f * gap) / 3.0f;
    const float x0 = centerX - tireW * 0.5f;
    const float y0 = geom.tireRectY;
    const float rounding = std::min(12.0f, bandW * 0.48f);

    // Column labels O M I / I M O above the tire
    for (int b = 0; b < 3; ++b) {
        const float bx = x0 + static_cast<float>(b) * (bandW + gap);
        DrawCenteredText(dl, bx + bandW * 0.5f, geom.omiLabelY, colMuted, bandLabels[b]);
    }

    // Draw each of the 3 rounded vertical tread bands
    for (int b = 0; b < 3; ++b) {
        const float bx0 = x0 + static_cast<float>(b) * (bandW + gap);
        const float bx1 = bx0 + bandW;
        const ImDrawFlags cornerFlags = (b == 0)
                                            ? ImDrawFlags_RoundCornersLeft
                                            : (b == 2 ? ImDrawFlags_RoundCornersRight : ImDrawFlags_RoundCornersNone);

        // Full tire silhouette background (gray top shows worn-away rubber)
        dl->AddRectFilled(ImVec2(bx0, y0), ImVec2(bx1, y0 + geom.tireH), colWornBg, rounding, cornerFlags);

        const int si = srcIdx[b];
        const float treadFrac = std::clamp(corner.treadRemainingPct[static_cast<std::size_t>(si)] / 100.0f, 0.05f, 1.0f);
        const float fillTopY = y0 + geom.tireH * (1.0f - treadFrac);
        const ImU32 fillCol = TireTempColorU32(corner.tempsOmiC[static_cast<std::size_t>(si)],
                                               summary.optimalTempMinC,
                                               summary.optimalTempPeakC,
                                               summary.optimalTempMaxC);

        // Clip fill inside the band so bottom corners remain smoothly rounded and top edge stays crisp
        dl->PushClipRect(ImVec2(bx0, fillTopY), ImVec2(bx1, y0 + geom.tireH), true);
        dl->AddRectFilled(ImVec2(bx0, y0), ImVec2(bx1, y0 + geom.tireH), fillCol, rounding, cornerFlags);
        dl->PopClipRect();

        // Crisp subtle border around each band
        dl->AddRect(ImVec2(bx0, y0), ImVec2(bx1, y0 + geom.tireH), colGroove, rounding, cornerFlags, 1.2f);
    }

    // Leader lines below tire pointing to 3 spread numeric columns
    const float lineTopY = geom.lineTopY;
    const float lineBotY = geom.lineBotY;
    const float lineMidY = 0.5f * (lineTopY + lineBotY);
    const float colX[3] = {centerX - spreadHalfW, centerX, centerX + spreadHalfW};
    const float srcX[3] = {x0 + bandW * 0.5f, centerX, x0 + 2.0f * (bandW + gap) + bandW * 0.5f};

    // Left leader
    dl->AddLine(ImVec2(srcX[0], lineTopY), ImVec2(srcX[0], lineMidY), colLine, 1.2f);
    dl->AddLine(ImVec2(srcX[0], lineMidY), ImVec2(colX[0], lineBotY - 3.0f), colLine, 1.2f);
    dl->AddLine(ImVec2(colX[0], lineBotY - 3.0f), ImVec2(colX[0], lineBotY), colLine, 1.2f);
    // Middle leader
    dl->AddLine(ImVec2(srcX[1], lineTopY), ImVec2(colX[1], lineBotY), colLine, 1.2f);
    // Right leader
    dl->AddLine(ImVec2(srcX[2], lineTopY), ImVec2(srcX[2], lineMidY), colLine, 1.2f);
    dl->AddLine(ImVec2(srcX[2], lineMidY), ImVec2(colX[2], lineBotY - 3.0f), colLine, 1.2f);
    dl->AddLine(ImVec2(colX[2], lineBotY - 3.0f), ImVec2(colX[2], lineBotY), colLine, 1.2f);

    // Row 0: Temperature & Row 1: Tread remaining (%)
    for (int b = 0; b < 3; ++b) {
        const int si = srcIdx[b];
        char tBuf[16]{};
        std::snprintf(tBuf, sizeof(tBuf), "%.0f",
                      TempCToDisplay(corner.tempsOmiC[static_cast<std::size_t>(si)], unitSystem));
        DrawCenteredText(dl, colX[b], geom.rowY[0], colText, tBuf);

        char wBuf[16]{};
        std::snprintf(wBuf, sizeof(wBuf), "%.0f",
                      std::clamp(corner.treadRemainingPct[static_cast<std::size_t>(si)], 0.0f, 100.0f));
        DrawCenteredText(dl, colX[b], geom.rowY[1], colText, wBuf);
    }

    // Row 2: Cold -> Hot Pressure & Row 3: Suggested New Cold Pressure
    const std::string coldHotTxt = FormatPressureValue(corner.startingColdPsi, unitSystem) + " -> " +
                                   FormatPressureValue(corner.lastHotPsi, unitSystem);
    DrawCenteredText(dl, centerX, geom.rowY[2], colMuted, coldHotTxt.c_str());

    const float coldChangePsi = corner.recommendedColdPsi - corner.startingColdPsi;
    if (std::fabs(coldChangePsi) >= 0.35f) {
        const std::string sugTxt = FormatPressureValue(corner.recommendedColdPsi, unitSystem) + " (" +
                                   FormatPressureDelta(coldChangePsi, unitSystem) + ")";
        const ImU32 colSug = (coldChangePsi > 0.0f) ? IM_COL32(85, 225, 255, 255) : IM_COL32(255, 195, 75, 255);
        DrawCenteredText(dl, centerX, geom.rowY[3], colSug, sugTxt.c_str());
    } else {
        const std::string okTxt = FormatPressureValue(corner.startingColdPsi, unitSystem) + " (OK)";
        DrawCenteredText(dl, centerX, geom.rowY[3], IM_COL32(75, 232, 130, 255), okTxt.c_str());
    }
}

void DrawAxleCenterRows(ImDrawList* dl,
                        float originX,
                        float canvasW,
                        float midCX,
                        const AxleLayoutGeometry& geom,
                        const char* axleLabel,
                        const char* tempLabel,
                        AppLanguage lang) {
    const ImU32 colBadgeBg = IM_COL32(34, 42, 56, 235);
    const ImU32 colBadgeBorder = IM_COL32(78, 98, 128, 220);
    const ImU32 colBadgeText = IM_COL32(240, 245, 252, 255);
    const ImU32 colLabel = IM_COL32(160, 170, 184, 255);
    const ImU32 colStripe = IM_COL32(255, 255, 255, 8);

    DrawAxleBadge(dl, midCX, geom.headerY, colBadgeBg, colBadgeBorder, colBadgeText, axleLabel);

    const float lineH = ImGui::GetTextLineHeight();
    const float stripePadTop = std::max(1.0f, (geom.rowH - lineH) * 0.45f);
    for (int r : {0, 2}) {
        const float y0 = geom.rowY[r] - stripePadTop;
        const float y1 = y0 + geom.rowH;
        dl->AddRectFilled(ImVec2(originX + 16.0f, y0), ImVec2(originX + canvasW - 16.0f, y1), colStripe, 4.0f);
    }

    const bool narrow = (canvasW < 620.0f);
    DrawCenteredText(dl, midCX, geom.rowY[0], colLabel, tempLabel);
    DrawCenteredText(dl, midCX, geom.rowY[1], colLabel,
                     narrow ? Tr(lang, "Banda (%)", "Tread (%)")
                            : Tr(lang, "Banda restante (%)", "Tread remaining (%)"));
    DrawCenteredText(dl, midCX, geom.rowY[2], colLabel,
                     narrow ? Tr(lang, "Frio -> Cal.", "Cold -> Hot")
                            : Tr(lang, "Presion Frio -> Caliente", "Cold -> Hot Pressure"));
    DrawCenteredText(dl, midCX, geom.rowY[3], colLabel,
                     narrow ? Tr(lang, "Frio Sug.", "Suggested Cold")
                            : Tr(lang, "Frio Sugerido", "Suggested Cold"));
}

} // namespace

void RenderEndOfRunTireGraphic(const TireDiagnosticSummary& tires,
                               const StintThermalEvolutionResult* evolution,
                               UnitSystem unitSystem,
                               const char* widgetId) {
    ImGui::PushID(widgetId);
    const AppLanguage lang = GetActiveLanguage();
    const float availW = std::max(460.0f, ImGui::GetContentRegionAvail().x);

    // Header row with unmistakable mode pill (CON BARRIDO vs SIN BARRIDO)
    ImGui::TextColored(ImVec4(0.95f, 0.96f, 0.98f, 1.0f), "%s", Tr(lang, "Neumaticos", "Tires"));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Tr(lang, "(al final de la tanda)", "(end of stint)"));
    if (availW >= 680.0f) {
        ImGui::SameLine();
        ImGui::TextDisabled(" | ");
        ImGui::SameLine();
    }
    if (tires.usingEmpiricalCalibration) {
        ImGui::TextColored(ImVec4(0.30f, 0.96f, 0.55f, 1.0f),
                           Tr(lang,
                              "[CON BARRIDO .IBT] Meta Caliente -> Del %s / Tras %s",
                              "[WITH .IBT SWEEP] Hot Target -> Front %s / Rear %s"),
                           FormatPressureValue(tires.targetHotPsiFront, unitSystem).c_str(),
                           FormatPressureValue(tires.targetHotPsiRear, unitSystem).c_str());
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.26f, 1.0f),
                           Tr(lang,
                              "[SIN BARRIDO] Igualacion L/R por eje -> Del %s / Tras %s",
                              "[NO SWEEP] L/R Axle Equalization -> Front %s / Rear %s"),
                           FormatPressureValue(tires.targetHotPsiFront, unitSystem).c_str(),
                           FormatPressureValue(tires.targetHotPsiRear, unitSystem).c_str());
    }

    ImGui::Spacing();

    const float lineH = ImGui::GetTextLineHeight();
    const float canvasW = std::clamp(availW, 480.0f, 1020.0f);
    const AxleLayoutGeometry frontGeom = ComputeAxleGeometry(14.0f, lineH);
    const float divGap = 16.0f;
    const float divRelY = frontGeom.blockBottomY;
    const AxleLayoutGeometry rearGeom = ComputeAxleGeometry(divRelY + divGap, lineH);
    const float canvasH = rearGeom.blockBottomY + 8.0f;

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##TireGraphicCanvas", ImVec2(canvasW, canvasH));
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Dark Garage61-style card background
    dl->AddRectFilled(origin, ImVec2(origin.x + canvasW, origin.y + canvasH), IM_COL32(20, 21, 24, 255), 8.0f);
    dl->AddRect(origin, ImVec2(origin.x + canvasW, origin.y + canvasH), IM_COL32(55, 60, 70, 200), 8.0f);

    const float leftCX = origin.x + canvasW * 0.21f;
    const float midCX = origin.x + canvasW * 0.50f;
    const float rightCX = origin.x + canvasW * 0.79f;
    const float tireW = std::clamp(canvasW * 0.125f, 70.0f, 104.0f);
    const float spreadHalfW = std::clamp(canvasW * 0.105f, 48.0f, 82.0f);

    char tempLbl[48]{};
    std::snprintf(tempLbl, sizeof(tempLbl), Tr(lang, "Temperatura (%s)", "Temperature (%s)"), TempUnitLabel(unitSystem));

    // Convert relative Y offsets to screen coordinates cleanly
    auto toScreen = [&](AxleLayoutGeometry g) {
        g.headerY += origin.y;
        g.omiLabelY += origin.y;
        g.tireRectY += origin.y;
        g.lineTopY += origin.y;
        g.lineBotY += origin.y;
        for (float& ry : g.rowY) ry += origin.y;
        g.blockBottomY += origin.y;
        return g;
    };

    const AxleLayoutGeometry frontScreen = toScreen(frontGeom);
    DrawAxleCenterRows(dl, origin.x, canvasW, midCX, frontScreen, Tr(lang, "DELANTERO", "FRONT"), tempLbl, lang);
    DrawSingleTire(dl, leftCX, frontScreen, tireW, spreadHalfW, false,
                   Tr(lang, "Izq. (FL)", "Left (FL)"), tires.corners[0], tires, unitSystem);
    DrawSingleTire(dl, rightCX, frontScreen, tireW, spreadHalfW, true,
                   Tr(lang, "Der. (FR)", "Right (FR)"), tires.corners[1], tires, unitSystem);

    // Subtle divider between Front and Rear axles with generous vertical clearance
    const float divScreenY = origin.y + divRelY;
    dl->AddLine(ImVec2(origin.x + 20.0f, divScreenY), ImVec2(origin.x + canvasW - 20.0f, divScreenY),
                IM_COL32(55, 62, 74, 210), 1.0f);

    const AxleLayoutGeometry rearScreen = toScreen(rearGeom);
    DrawAxleCenterRows(dl, origin.x, canvasW, midCX, rearScreen, Tr(lang, "TRASERO", "REAR"), tempLbl, lang);
    DrawSingleTire(dl, leftCX, rearScreen, tireW, spreadHalfW, false,
                   Tr(lang, "Izq. (RL)", "Left (RL)"), tires.corners[2], tires, unitSystem);
    DrawSingleTire(dl, rightCX, rearScreen, tireW, spreadHalfW, true,
                   Tr(lang, "Der. (RR)", "Right (RR)"), tires.corners[3], tires, unitSystem);

    ImGui::Spacing();

    // Compact thermal scale legend cleanly separated below card
    ImGui::TextDisabled(Tr(lang,
                           "Escala termica ventana activa (%.0f-%.0f%s, techo %.0f%s):",
                           "Active thermal window scale (%.0f-%.0f%s, ceiling %.0f%s):"),
                        TempCToDisplay(tires.optimalTempMinC, unitSystem),
                        TempCToDisplay(tires.optimalTempPeakC, unitSystem),
                        TempUnitLabel(unitSystem),
                        TempCToDisplay(tires.optimalTempMaxC, unitSystem),
                        TempUnitLabel(unitSystem));
    if (ImGui::GetContentRegionAvail().x >= 680.0f) {
        ImGui::SameLine();
    }
    ImGui::TextColored(ImVec4(0.18f, 0.55f, 0.85f, 1.0f), "%s", Tr(lang, "[Frio]", "[Cold]"));
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.22f, 0.80f, 0.48f, 1.0f), "%s", Tr(lang, "[Optimo]", "[Optimal]"));
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.95f, 0.72f, 0.22f, 1.0f), "%s", Tr(lang, "[Pico]", "[Peak]"));
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.92f, 0.32f, 0.25f, 1.0f), "%s", Tr(lang, "[Sobrecalentado]", "[Overheated]"));

    // Compact single-source-of-truth per-corner diagnostic table (T_avg, dTp, Camber I-O, Action)
    ImGui::Spacing();
    if (ImGui::BeginTable("UnifiedTireCornersTable", 6,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn(Tr(lang, "Rueda", "Corner"), ImGuiTableColumnFlags_WidthStretch, 0.85f);
        ImGui::TableSetupColumn("T_avg", ImGuiTableColumnFlags_WidthStretch, 0.75f);
        ImGui::TableSetupColumn(Tr(lang, "Corona (dTp)", "Crown (dTp)"), ImGuiTableColumnFlags_WidthStretch, 0.90f);
        ImGui::TableSetupColumn("Camber (I-O)", ImGuiTableColumnFlags_WidthStretch, 0.95f);
        ImGui::TableSetupColumn(Tr(lang, "Frio -> Sugerido", "Cold -> Target"), ImGuiTableColumnFlags_WidthStretch, 1.30f);
        ImGui::TableSetupColumn(Tr(lang, "Diagnostico", "Diagnostic"), ImGuiTableColumnFlags_WidthStretch, 2.20f);
        ImGui::TableHeadersRow();
        static constexpr const char* kCornerNames[4] = {"FL (OMI)", "FR (IMO)", "RL (OMI)", "RR (IMO)"};
        const char* tU = TempUnitLabel(unitSystem);
        for (int i = 0; i < 4; ++i) {
            const auto& c = tires.corners[static_cast<std::size_t>(i)];
            const float dCold = c.recommendedColdPsi - c.startingColdPsi;
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(kCornerNames[i]);
            ImGui::TableNextColumn(); ImGui::Text("%.1f %s", TempCToDisplay(c.avgTempC, unitSystem), tU);
            ImGui::TableNextColumn(); ImGui::Text("%+.1f %s", TempDeltaCToDisplay(c.pressureTempDeltaC, unitSystem), tU);
            ImGui::TableNextColumn(); ImGui::Text("%+.1f %s %s", TempDeltaCToDisplay(c.camberTempDeltaC, unitSystem), tU,
                                                  c.hasSmoothLinearGradient ? "[OK]" : Tr(lang, "[Rev]", "[Chk]"));
            ImGui::TableNextColumn();
            if (std::fabs(dCold) >= 0.35f) {
                ImGui::TextColored(ImVec4(0.28f, 0.94f, 0.52f, 1.0f), "%s -> %s (%s)",
                                   FormatPressureValue(c.startingColdPsi, unitSystem).c_str(),
                                   FormatPressureValue(c.recommendedColdPsi, unitSystem).c_str(),
                                   FormatPressureDelta(dCold, unitSystem).c_str());
            } else {
                ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.65f, 1.0f), "%s (OK)",
                                   FormatPressureValue(c.startingColdPsi, unitSystem).c_str());
            }
            ImGui::TableNextColumn(); ImGui::TextWrapped("%s", c.note.c_str());
        }
        ImGui::EndTable();
    }

    // Stint Behavior & New Cold Pressure Explanation right below the 4-tire visual
    if (evolution != nullptr) {
        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.28f, 0.86f, 1.0f, 1.0f), "%s",
                           Tr(lang,
                              "Comportamiento de Neumaticos en el Stint y Nuevas Presiones en Frio",
                              "Stint Tire Behavior & New Cold Pressure Targets"));
        if (!evolution->stintBehaviorSummary.empty()) {
            ImGui::TextWrapped("%s", evolution->stintBehaviorSummary.c_str());
        }
        for (const auto& bullet : evolution->behaviorBullets) {
            ImGui::Bullet();
            ImGui::TextWrapped("%s", bullet.c_str());
        }
    }

    ImGui::PopID();
}

} // namespace rb::ui
