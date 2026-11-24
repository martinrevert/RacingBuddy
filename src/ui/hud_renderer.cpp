#include "ui/hud_renderer.hpp"
#include "core/i18n.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace rb::ui {
namespace {

[[nodiscard]] const char* EventBannerText(CoachingEventCode code, AppLanguage lang) noexcept {
    switch (code) {
        case CoachingEventCode::BrakeEarly:    return Tr(lang, "FRENA MAS TARDE (+6m)", "BRAKE LATER (+6m)");
        case CoachingEventCode::BrakeLate:     return Tr(lang, "FRENA ANTES! (-5m)", "BRAKE EARLIER! (-5m)");
        case CoachingEventCode::TurnInEarly:   return Tr(lang, "ESPERA EL GIRO", "WAIT TURN-IN");
        case CoachingEventCode::TurnInLate:    return Tr(lang, "GIRA ANTES AL VERTICE", "TURN IN EARLIER");
        case CoachingEventCode::ThrottleEarly: return Tr(lang, "ESPERA ACELERADOR", "WAIT ON THROTTLE");
        case CoachingEventCode::ThrottleLate:  return Tr(lang, "ACELERA ANTES", "THROTTLE EARLIER");
        case CoachingEventCode::AbsAbuse:      return Tr(lang, "REGULA ABS (65-80%)", "MODULATE ABS (65-80%)");
        case CoachingEventCode::None:          break;
    }
    return "";
}

[[nodiscard]] bool PointInRect(ImVec2 p, ImVec2 minPt, ImVec2 maxPt) noexcept {
    return p.x >= minPt.x && p.x <= maxPt.x && p.y >= minPt.y && p.y <= maxPt.y;
}

struct EyeButtonRect {
    ImVec2 minPt{};
    ImVec2 maxPt{};
};

[[nodiscard]] EyeButtonRect ComputeEyeButtonRect(ImVec2 widgetMin, ImVec2 widgetMax, const char* tag) noexcept {
    const ImVec2 tagSz = ImGui::CalcTextSize(tag);
    const float btnW = 24.0f;
    const float btnH = std::max(18.0f, tagSz.y + 4.0f);
    const float tagRight = widgetMin.x + tagSz.x + 12.0f;
    const float rightEdge = std::max(widgetMax.x, tagRight + btnW + 4.0f);
    return EyeButtonRect{
        ImVec2(rightEdge - btnW, widgetMin.y - btnH),
        ImVec2(rightEdge, widgetMin.y)
    };
}

void DrawEyeIcon(ImDrawList* draw,
                 EyeButtonRect rect,
                 bool visible,
                 bool hovered) noexcept {
    const ImU32 bgCol = hovered
                            ? (visible ? IM_COL32(35, 95, 130, 245) : IM_COL32(130, 50, 45, 245))
                            : (visible ? IM_COL32(18, 28, 42, 235) : IM_COL32(48, 24, 24, 235));
    const ImU32 iconCol = visible
                              ? (hovered ? IM_COL32(130, 235, 255, 255) : IM_COL32(70, 215, 255, 240))
                              : (hovered ? IM_COL32(255, 145, 120, 255) : IM_COL32(235, 105, 85, 235));

    draw->AddRectFilled(rect.minPt, rect.maxPt, bgCol, 4.0f);
    draw->AddRect(rect.minPt, rect.maxPt, iconCol, 4.0f, 0, 1.2f);

    const float cx = (rect.minPt.x + rect.maxPt.x) * 0.5f;
    const float cy = (rect.minPt.y + rect.maxPt.y) * 0.5f;
    const float rx = 7.0f;
    const float ry = 4.6f;

    // Upper and lower eye eyelids via cubic bezier curves
    draw->AddBezierCubic(ImVec2(cx - rx, cy),
                         ImVec2(cx - rx * 0.45f, cy - ry * 1.35f),
                         ImVec2(cx + rx * 0.45f, cy - ry * 1.35f),
                         ImVec2(cx + rx, cy),
                         iconCol, 1.5f);
    draw->AddBezierCubic(ImVec2(cx - rx, cy),
                         ImVec2(cx - rx * 0.45f, cy + ry * 1.35f),
                         ImVec2(cx + rx * 0.45f, cy + ry * 1.35f),
                         ImVec2(cx + rx, cy),
                         iconCol, 1.5f);

    if (visible) {
        draw->AddCircleFilled(ImVec2(cx, cy), 2.3f, iconCol);
    } else {
        draw->AddCircle(ImVec2(cx, cy), 2.0f, iconCol, 0, 1.2f);
        draw->AddLine(ImVec2(cx - rx + 1.0f, cy + ry + 1.0f),
                      ImVec2(cx + rx - 1.0f, cy - ry - 1.0f),
                      iconCol, 1.8f);
    }
}

void DrawEditableHandle(ImDrawList* draw,
                        ImVec2 minPt,
                        ImVec2 maxPt,
                        const char* tag,
                        bool hovered,
                        bool dragging,
                        bool visible,
                        EyeButtonRect eyeRect,
                        bool eyeHovered) noexcept {
    const ImU32 fillCol = !visible
                              ? IM_COL32(25, 18, 22, 115)
                              : (dragging
                                     ? IM_COL32(35, 165, 255, 55)
                                     : (hovered ? IM_COL32(35, 165, 255, 32) : IM_COL32(20, 28, 40, 25)));
    const ImU32 borderCol = !visible
                                ? (hovered ? IM_COL32(255, 145, 120, 230) : IM_COL32(215, 95, 80, 175))
                                : (dragging
                                       ? IM_COL32(255, 215, 60, 255)
                                       : (hovered ? IM_COL32(70, 215, 255, 255) : IM_COL32(70, 180, 235, 190)));

    draw->AddRectFilled(minPt, maxPt, fillCol, 6.0f);
    draw->AddRect(minPt, maxPt, borderCol, 6.0f, 0, dragging ? 2.5f : 1.5f);

    // Corner resize/move grip dots
    draw->AddCircleFilled(ImVec2(minPt.x + 6.0f, minPt.y + 6.0f), 3.0f, borderCol);
    draw->AddCircleFilled(ImVec2(maxPt.x - 6.0f, minPt.y + 6.0f), 3.0f, borderCol);

    const ImVec2 tagSz = ImGui::CalcTextSize(tag);
    draw->AddRectFilled(ImVec2(minPt.x, minPt.y - tagSz.y - 4.0f),
                        ImVec2(minPt.x + tagSz.x + 12.0f, minPt.y),
                        IM_COL32(16, 22, 32, 235), 4.0f);
    draw->AddText(ImVec2(minPt.x + 6.0f, minPt.y - tagSz.y - 2.0f), borderCol, tag);

    DrawEyeIcon(draw, eyeRect, visible, eyeHovered);
}

} // namespace

HudRenderActions HudRenderer::Render(const TelemetrySnapshot& snapshot,
                                     bool pttActive,
                                     double nowSeconds,
                                     HudLayoutConfig& layout,
                                     bool editMode,
                                     const char* toggleEditLabel) noexcept {
    HudRenderActions actions{};
    const AppLanguage lang = GetActiveLanguage();
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    if (!draw || io.DisplaySize.x <= 1.0f || io.DisplaySize.y <= 1.0f) {
        return actions;
    }

    const float dispW = io.DisplaySize.x;
    const float dispH = io.DisplaySize.y;

    // 1. Dynamic Delta Bar
    const float deltaCenterX = layout.deltaBar.x * dispW;
    const float deltaTopY = layout.deltaBar.y * dispH;
    const float barHalfW = 140.0f;
    const float deltaH = 30.0f;
    const ImVec2 deltaMin(deltaCenterX - barHalfW - 8.0f, deltaTopY - 4.0f);
    const ImVec2 deltaMax(deltaCenterX + barHalfW + 8.0f, deltaTopY + deltaH + 4.0f);

    if (layout.showDeltaBar || editMode) {
        const float delta = snapshot.deltaToGhostSec;
        const bool gaining = (delta <= 0.0f);
        const ImU32 deltaCol = gaining ? IM_COL32(25, 230, 95, 245) : IM_COL32(235, 50, 50, 245);

        draw->AddRectFilled(ImVec2(deltaCenterX - barHalfW, deltaTopY),
                            ImVec2(deltaCenterX + barHalfW, deltaTopY + deltaH),
                            IM_COL32(14, 16, 22, 195), 6.0f);

        const float normDelta = std::clamp(-delta / 1.5f, -1.0f, 1.0f);
        if (normDelta >= 0.0f) {
            draw->AddRectFilled(ImVec2(deltaCenterX, deltaTopY + 23.0f),
                                ImVec2(deltaCenterX + normDelta * (barHalfW - 8.0f), deltaTopY + 27.0f), deltaCol);
        } else {
            draw->AddRectFilled(ImVec2(deltaCenterX + normDelta * (barHalfW - 8.0f), deltaTopY + 23.0f),
                                ImVec2(deltaCenterX, deltaTopY + 27.0f), deltaCol);
        }

        char deltaBuf[32];
        std::snprintf(deltaBuf, sizeof(deltaBuf), "%+.3f s", delta);
        const ImVec2 txtSz = ImGui::CalcTextSize(deltaBuf);
        draw->AddText(ImVec2(deltaCenterX - txtSz.x * 0.5f, deltaTopY + 4.0f), deltaCol, deltaBuf);
    }

    // 2. Comparative Pedal Traces (Brake vs Ghost + ABS alert, Throttle vs Ghost)
    const float pedalCenterX = layout.pedals.x * dispW;
    const float pedalTopY = layout.pedals.y * dispH;
    const float barW = 24.0f;
    const float barH = 120.0f;
    const float pedalGap = 18.0f;
    const float brakeX = pedalCenterX - (barW + pedalGap * 0.5f);
    const float throtX = pedalCenterX + pedalGap * 0.5f;
    const ImVec2 pedalMin(brakeX - 10.0f, pedalTopY - 6.0f);
    const ImVec2 pedalMax(throtX + barW + 10.0f, pedalTopY + barH + 24.0f);

    if (layout.showPedals || editMode) {
        draw->AddRectFilled(ImVec2(brakeX, pedalTopY), ImVec2(brakeX + barW, pedalTopY + barH),
                            IM_COL32(18, 20, 26, 185), 3.0f);

        ImU32 brakeCol = IM_COL32(225, 35, 35, 225);
        if (snapshot.absIntervening) {
            brakeCol = IM_COL32(255, 210, 0, 255);
        } else if (snapshot.brake > 0.80f) {
            brakeCol = IM_COL32(255, 130, 0, 235);
        }

        const float previewBrake = editMode && !snapshot.connected ? 0.72f : std::clamp(snapshot.brake, 0.0f, 1.0f);
        draw->AddRectFilled(ImVec2(brakeX, pedalTopY + barH * (1.0f - previewBrake)),
                            ImVec2(brakeX + barW, pedalTopY + barH), brakeCol, 2.0f);

        const float ghostBrakeY = pedalTopY + barH * (1.0f - std::clamp(snapshot.ghostBrake, 0.0f, 1.0f));
        draw->AddLine(ImVec2(brakeX - 3.0f, ghostBrakeY),
                      ImVec2(brakeX + barW + 3.0f, ghostBrakeY),
                      IM_COL32(255, 255, 255, 245), 2.5f);

        if (snapshot.absIntervening) {
            draw->AddText(ImVec2(brakeX - 4.0f, pedalTopY + barH + 4.0f),
                          IM_COL32(255, 215, 0, 255), "ABS!");
        } else if (previewBrake > 0.80f) {
            draw->AddText(ImVec2(brakeX - 6.0f, pedalTopY + barH + 4.0f),
                          IM_COL32(255, 140, 0, 240), ">80%");
        }

        draw->AddRectFilled(ImVec2(throtX, pedalTopY), ImVec2(throtX + barW, pedalTopY + barH),
                            IM_COL32(18, 20, 26, 185), 3.0f);

        const float previewThrot = editMode && !snapshot.connected ? 0.35f : std::clamp(snapshot.throttle, 0.0f, 1.0f);
        draw->AddRectFilled(ImVec2(throtX, pedalTopY + barH * (1.0f - previewThrot)),
                            ImVec2(throtX + barW, pedalTopY + barH), IM_COL32(30, 225, 70, 225), 2.0f);

        const float ghostThrotY = pedalTopY + barH * (1.0f - std::clamp(snapshot.ghostThrottle, 0.0f, 1.0f));
        draw->AddLine(ImVec2(throtX - 3.0f, ghostThrotY),
                      ImVec2(throtX + barW + 3.0f, ghostThrotY),
                      IM_COL32(255, 255, 255, 245), 2.5f);
    }

    // 3. Floating Coaching Notification Card (1.2s fade-out in live mode, preview visible in edit mode)
    const float toastCenterX = layout.coachingToast.x * dispW;
    const float toastTopY = layout.coachingToast.y * dispH;
    const float toastHalfW = 135.0f;
    const float toastH = 40.0f;
    const ImVec2 toastMin(toastCenterX - toastHalfW - 6.0f, toastTopY - 4.0f);
    const ImVec2 toastMax(toastCenterX + toastHalfW + 6.0f, toastTopY + toastH + 4.0f);

    if (snapshot.currentEvent != CoachingEventCode::None) {
        if (snapshot.currentEvent != lastEvent_) {
            lastEvent_ = snapshot.currentEvent;
            eventFadeStartSec_ = nowSeconds;
            eventShownUntilSec_ = nowSeconds + 1.2;
        }
    }

    const bool showLiveToast = (lastEvent_ != CoachingEventCode::None && nowSeconds < eventShownUntilSec_);
    if ((layout.showCoachingToast && showLiveToast) || editMode) {
        float alpha = 1.0f;
        if (!editMode && showLiveToast) {
            const float progress = static_cast<float>((nowSeconds - eventFadeStartSec_) / 1.2);
            alpha = std::clamp(1.0f - progress, 0.0f, 1.0f);
        }
        const uint8_t a8 = static_cast<uint8_t>(alpha * 245.0f);

        const char* msg = showLiveToast ? EventBannerText(lastEvent_, lang)
                                        : Tr(lang, "ALERTA COACHING (EJEMPLO)", "COACHING ALERT (PREVIEW)");
        const ImVec2 msgSz = ImGui::CalcTextSize(msg);
        const float boxW = std::max(240.0f, msgSz.x + 32.0f);

        const ImU32 borderCol = (!editMode && (lastEvent_ == CoachingEventCode::BrakeLate || lastEvent_ == CoachingEventCode::AbsAbuse))
                                    ? IM_COL32(255, 95, 45, a8)
                                    : IM_COL32(70, 210, 255, a8);

        draw->AddRectFilled(ImVec2(toastCenterX - boxW * 0.5f, toastTopY),
                            ImVec2(toastCenterX + boxW * 0.5f, toastTopY + toastH),
                            IM_COL32(14, 18, 26, static_cast<uint8_t>(alpha * 215.0f)), 8.0f);
        draw->AddRect(ImVec2(toastCenterX - boxW * 0.5f, toastTopY),
                      ImVec2(toastCenterX + boxW * 0.5f, toastTopY + toastH),
                      borderCol, 8.0f, 0, 2.0f);
        draw->AddText(ImVec2(toastCenterX - msgSz.x * 0.5f, toastTopY + 11.0f),
                      IM_COL32(255, 255, 255, a8), msg);
    } else if (nowSeconds >= eventShownUntilSec_) {
        lastEvent_ = CoachingEventCode::None;
    }

    // 4. Push-to-Talk (PTT) Indicator
    const float pttCenterX = layout.pttIndicator.x * dispW;
    const float pttCenterY = layout.pttIndicator.y * dispH;
    const ImVec2 pttMin(pttCenterX - 58.0f, pttCenterY - 18.0f);
    const ImVec2 pttMax(pttCenterX + 24.0f, pttCenterY + 18.0f);

    if ((layout.showPttIndicator && pttActive) || editMode) {
        draw->AddRectFilled(ImVec2(pttCenterX - 52.0f, pttCenterY - 15.0f),
                            ImVec2(pttCenterX + 20.0f, pttCenterY + 15.0f),
                            IM_COL32(20, 20, 26, 200), 8.0f);
        const ImU32 dotCol = pttActive ? IM_COL32(255, 55, 55, 255) : IM_COL32(180, 180, 195, 220);
        draw->AddCircleFilled(ImVec2(pttCenterX + 4.0f, pttCenterY), 7.5f, dotCol);
        draw->AddText(ImVec2(pttCenterX - 42.0f, pttCenterY - 8.0f), IM_COL32(255, 255, 255, 255), "PTT");
    }

    // 5. Interactive HUD Edit Mode (Handles + Eye Visibility Toggles + Dragging + Floating Toolbar)
    if (editMode) {
        const char* deltaTag = layout.showDeltaBar
                                   ? Tr(lang, ":: BARRA DELTA", ":: DELTA BAR")
                                   : Tr(lang, ":: BARRA DELTA [OCULTO]", ":: DELTA BAR [HIDDEN]");
        const char* pedalTag = layout.showPedals
                                   ? Tr(lang, ":: PEDALES & ABS", ":: PEDALS & ABS")
                                   : Tr(lang, ":: PEDALES & ABS [OCULTO]", ":: PEDALS & ABS [HIDDEN]");
        const char* toastTag = layout.showCoachingToast
                                   ? Tr(lang, ":: TARJETA COACHING", ":: COACHING TOAST")
                                   : Tr(lang, ":: TARJETA COACHING [OCULTO]", ":: COACHING TOAST [HIDDEN]");
        const char* pttTag = layout.showPttIndicator
                                 ? ":: PTT"
                                 : Tr(lang, ":: PTT [OCULTO]", ":: PTT [HIDDEN]");

        const EyeButtonRect eyeDelta = ComputeEyeButtonRect(deltaMin, deltaMax, deltaTag);
        const EyeButtonRect eyePedal = ComputeEyeButtonRect(pedalMin, pedalMax, pedalTag);
        const EyeButtonRect eyeToast = ComputeEyeButtonRect(toastMin, toastMax, toastTag);
        const EyeButtonRect eyePtt = ComputeEyeButtonRect(pttMin, pttMax, pttTag);

        const ImVec2 mouse = io.MousePos;
        const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const bool mouseClicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

        const bool hovEyeDelta = PointInRect(mouse, eyeDelta.minPt, eyeDelta.maxPt);
        const bool hovEyePedal = PointInRect(mouse, eyePedal.minPt, eyePedal.maxPt);
        const bool hovEyeToast = PointInRect(mouse, eyeToast.minPt, eyeToast.maxPt);
        const bool hovEyePtt = PointInRect(mouse, eyePtt.minPt, eyePtt.maxPt);
        const bool anyEyeHovered = hovEyeDelta || hovEyePedal || hovEyeToast || hovEyePtt;

        bool eyeClicked = false;
        if (mouseClicked && !ImGui::GetIO().WantCaptureMouse) {
            if (hovEyePtt) {
                layout.showPttIndicator = !layout.showPttIndicator;
                actions.layoutChanged = true;
                eyeClicked = true;
            } else if (hovEyeToast) {
                layout.showCoachingToast = !layout.showCoachingToast;
                actions.layoutChanged = true;
                eyeClicked = true;
            } else if (hovEyePedal) {
                layout.showPedals = !layout.showPedals;
                actions.layoutChanged = true;
                eyeClicked = true;
            } else if (hovEyeDelta) {
                layout.showDeltaBar = !layout.showDeltaBar;
                actions.layoutChanged = true;
                eyeClicked = true;
            }
        }

        const bool hovDelta = !anyEyeHovered && PointInRect(mouse, deltaMin, deltaMax);
        const bool hovPedal = !anyEyeHovered && PointInRect(mouse, pedalMin, pedalMax);
        const bool hovToast = !anyEyeHovered && PointInRect(mouse, toastMin, toastMax);
        const bool hovPtt = !anyEyeHovered && PointInRect(mouse, pttMin, pttMax);

        if (!mouseDown) {
            activeDrag_ = DragWidget::None;
        } else if (!eyeClicked && activeDrag_ == DragWidget::None && mouseClicked && !ImGui::GetIO().WantCaptureMouse) {
            if (hovPtt) activeDrag_ = DragWidget::PttIndicator;
            else if (hovToast) activeDrag_ = DragWidget::CoachingToast;
            else if (hovPedal) activeDrag_ = DragWidget::Pedals;
            else if (hovDelta) activeDrag_ = DragWidget::DeltaBar;
        }

        if (activeDrag_ != DragWidget::None && mouseDown) {
            const float dx = io.MouseDelta.x / dispW;
            const float dy = io.MouseDelta.y / dispH;
            if (dx != 0.0f || dy != 0.0f) {
                NormalizedPoint* target = nullptr;
                switch (activeDrag_) {
                    case DragWidget::DeltaBar:      target = &layout.deltaBar; break;
                    case DragWidget::Pedals:        target = &layout.pedals; break;
                    case DragWidget::CoachingToast: target = &layout.coachingToast; break;
                    case DragWidget::PttIndicator:  target = &layout.pttIndicator; break;
                    case DragWidget::None:          break;
                }
                if (target) {
                    target->x += dx;
                    target->y += dy;
                    HudLayoutConfig::ClampPoint(*target);
                    actions.layoutChanged = true;
                }
            }
        }

        if (anyEyeHovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool isVis = (hovEyeDelta && layout.showDeltaBar) ||
                               (hovEyePedal && layout.showPedals) ||
                               (hovEyeToast && layout.showCoachingToast) ||
                               (hovEyePtt && layout.showPttIndicator);
            ImGui::SetTooltip("%s", isVis ? Tr(lang, "Ocultar elemento en el HUD", "Hide HUD widget")
                                          : Tr(lang, "Mostrar elemento en el HUD", "Show HUD widget"));
        } else if (hovDelta || hovPedal || hovToast || hovPtt || activeDrag_ != DragWidget::None) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        }

        DrawEditableHandle(draw, deltaMin, deltaMax, deltaTag,
                           hovDelta, activeDrag_ == DragWidget::DeltaBar,
                           layout.showDeltaBar, eyeDelta, hovEyeDelta);
        DrawEditableHandle(draw, pedalMin, pedalMax, pedalTag,
                           hovPedal, activeDrag_ == DragWidget::Pedals,
                           layout.showPedals, eyePedal, hovEyePedal);
        DrawEditableHandle(draw, toastMin, toastMax, toastTag,
                           hovToast, activeDrag_ == DragWidget::CoachingToast,
                           layout.showCoachingToast, eyeToast, hovEyeToast);
        DrawEditableHandle(draw, pttMin, pttMax, pttTag,
                           hovPtt, activeDrag_ == DragWidget::PttIndicator,
                           layout.showPttIndicator, eyePtt, hovEyePtt);

        const bool hasEditKey = (toggleEditLabel != nullptr && toggleEditLabel[0] != '\0');

        // Floating compact Edit Mode control bar
        ImGui::SetNextWindowPos(ImVec2(dispW * 0.5f, dispH - 72.0f), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.08f, 0.11f, 0.16f, 0.94f));
        ImGui::Begin("##HudEditToolbar", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        if (hasEditKey) {
            ImGui::TextColored(ImVec4(0.30f, 0.88f, 1.0f, 1.0f),
                               Tr(lang, "MODO EDICION HUD (%s)", "HUD EDIT MODE (%s)"), toggleEditLabel);
        } else {
            ImGui::TextColored(ImVec4(0.30f, 0.88f, 1.0f, 1.0f), "%s",
                               Tr(lang, "MODO EDICION HUD", "HUD EDIT MODE"));
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", Tr(lang,
                                     "| Arrastra para mover | Click en el ojo para ocultar/mostrar",
                                     "| Drag to move | Click eye icon to hide/show"));
        ImGui::SameLine();
        if (ImGui::Button(Tr(lang, "Restaurar Posiciones", "Reset Positions"))) {
            layout.ResetDefaults();
            actions.layoutChanged = true;
            actions.requestResetDefaults = true;
        }
        ImGui::SameLine();
        char lockBtnBuf[96];
        if (hasEditKey) {
            std::snprintf(lockBtnBuf, sizeof(lockBtnBuf),
                          Tr(lang, "Guardar y Bloquear (%s)", "Save & Lock (%s)"), toggleEditLabel);
        } else {
            std::snprintf(lockBtnBuf, sizeof(lockBtnBuf), "%s",
                          Tr(lang, "Guardar y Bloquear", "Save & Lock"));
        }
        if (ImGui::Button(lockBtnBuf)) {
            actions.requestExitEditMode = true;
        }
        ImGui::End();
        ImGui::PopStyleColor();
    }

    return actions;
}

} // namespace rb::ui
