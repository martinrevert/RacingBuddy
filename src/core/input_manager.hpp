#pragma once

#include "core/input_bindings.hpp"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct IDirectInput8W;
struct IDirectInputDevice8W;

namespace rb {

struct ConnectedJoystickInfo {
    std::string guidString;
    std::string productName;
};

struct ActionPollResult {
    bool toggleHudPressed = false;
    bool toggleHudEditPressed = false;
    bool pushToTalkHeld = false;
};

// Polls global keyboard shortcuts and all attached DirectInput8 steering wheels / joysticks / button boxes.
class InputManager {
public:
    InputManager() = default;
    ~InputManager();

    InputManager(const InputManager&) = delete;
    InputManager& operator=(const InputManager&) = delete;

    void Initialize(HWND hwnd);
    void Shutdown();
    void RefreshDevices();

    [[nodiscard]] std::vector<ConnectedJoystickInfo> GetConnectedJoysticks() const;

    // Captures the next pressed keyboard combo or steering wheel/joystick button during Settings assignment.
    // Returns true if a binding was captured (or cancelled with ESC, leaving outCancelled=true).
    [[nodiscard]] bool PollCaptureBinding(InputBinding& outBinding, bool& outCancelled);
    void BeginCaptureSnapshot();

    // Evaluates configured bindings each UI frame and updates thread-safe PTT held flag.
    [[nodiscard]] ActionPollResult PollActions(const AppSettings& settings);

    // Thread-safe query usable by PttController (Thread 6) for wheel button or keyboard PTT.
    [[nodiscard]] bool IsPushToTalkHeldAtomic() const noexcept {
        return pttHeldAtomic_.load(std::memory_order_acquire);
    }

    // Pure testable helpers
    [[nodiscard]] static bool IsKeyboardBindingDown(const InputBinding& binding) noexcept;
    [[nodiscard]] static bool IsModifierKeyVk(int vk) noexcept;

private:
    struct JoystickDevice {
        std::string guidString;
        std::string productName;
        IDirectInputDevice8W* device = nullptr;
        std::array<bool, 128> currentButtons{};
        std::array<bool, 128> prevButtons{};
    };

    static BOOL CALLBACK EnumJoysticksCallback(const void* pdidInstance, void* pContext);
    void PollAllJoysticks();
    [[nodiscard]] bool IsBindingHeld(const InputBinding& binding) const noexcept;

    HWND hwnd_ = nullptr;
    IDirectInput8W* directInput_ = nullptr;
    mutable std::mutex devicesMutex_;
    std::vector<JoystickDevice> joysticks_;

    bool prevHudToggleHeld_ = false;
    bool prevHudEditHeld_ = false;
    std::array<bool, 256> captureInitialKeys_{};
    std::atomic<bool> pttHeldAtomic_{false};
};

} // namespace rb
