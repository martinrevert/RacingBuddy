#pragma once

#include "core/telemetry_types.hpp"
#include "ui/hud_layout.hpp"

#include <cstdint>

namespace rb::ui {

struct HudRenderActions {
    bool layoutChanged = false;
    bool requestExitEditMode = false;
    bool requestResetDefaults = false;
};

// Zero-allocation In-Car HUD renderer using ImGui::GetBackgroundDrawList() (AGENTS.md Section 3A)
// with interactive HUD edit mode for repositioning & persisting overlays.
class HudRenderer {
public:
    HudRenderActions Render(const TelemetrySnapshot& snapshot,
                            bool pttActive,
                            double nowSeconds,
                            HudLayoutConfig& layout,
                            bool editMode,
                            const char* toggleEditLabel = "") noexcept;

private:
    enum class DragWidget : uint8_t {
        None = 0,
        DeltaBar = 1,
        Pedals = 2,
        CoachingToast = 3,
        PttIndicator = 4
    };

    CoachingEventCode lastEvent_ = CoachingEventCode::None;
    double eventShownUntilSec_ = 0.0;
    double eventFadeStartSec_ = 0.0;
    DragWidget activeDrag_ = DragWidget::None;
};

} // namespace rb::ui
