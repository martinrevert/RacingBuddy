#pragma once

#include "core/input_bindings.hpp"
#include "core/input_manager.hpp"

#include <optional>
#include <string>

namespace rb::ui {

class SettingsView {
public:
    struct RenderResult {
        bool settingsChanged = false;
    };

    RenderResult Render(AppSettings& settings,
                        InputManager* inputManager,
                        bool* windowOpen = nullptr);

    [[nodiscard]] bool IsCapturingBinding() const noexcept { return capturingAction_.has_value(); }

private:
    void RenderShortcutRow(const char* label,
                           const char* hint,
                           ShortcutAction action,
                           InputBinding& binding,
                           InputManager* inputManager,
                           bool& outChanged);

    std::optional<ShortcutAction> capturingAction_;
    std::string statusBanner_;
};

} // namespace rb::ui
