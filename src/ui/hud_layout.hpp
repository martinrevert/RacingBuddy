#pragma once

#include "core/result.hpp"

#include <filesystem>

namespace rb::ui {

struct NormalizedPoint {
    float x = 0.5f;
    float y = 0.5f;
};

// Persistent normalized positions (0.0..1.0) and visibility for all In-Car HUD overlay widgets.
struct HudLayoutConfig {
    NormalizedPoint deltaBar{0.50f, 0.035f};
    NormalizedPoint pedals{0.50f, 0.085f};
    NormalizedPoint coachingToast{0.50f, 0.240f};
    NormalizedPoint pttIndicator{0.93f, 0.045f};

    bool showDeltaBar = true;
    bool showPedals = true;
    bool showCoachingToast = true;
    bool showPttIndicator = true;

    static void ClampPoint(NormalizedPoint& pt) noexcept;
    void ClampAll() noexcept;
    void ResetDefaults() noexcept;
};

[[nodiscard]] Result<HudLayoutConfig> LoadHudLayoutFile(const std::filesystem::path& filePath);
[[nodiscard]] Result<void> SaveHudLayoutFile(const std::filesystem::path& filePath,
                                             const HudLayoutConfig& config);

} // namespace rb::ui
