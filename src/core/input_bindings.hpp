#pragma once

#include "core/logger.hpp"
#include "core/result.hpp"
#include "core/unit_system.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

namespace rb {

enum class InputDeviceKind : uint8_t {
    Unbound = 0,
    Keyboard = 1,
    GamepadJoystick = 2
};

enum class ShortcutAction : uint8_t {
    ToggleHudMode = 0,
    ToggleHudEditMode = 1,
    PushToTalk = 2
};

struct InputBinding {
    InputDeviceKind kind = InputDeviceKind::Unbound;

    // Keyboard fields
    int virtualKey = 0;
    bool ctrl = false;
    bool alt = false;
    bool shift = false;

    // DirectInput Joystick / Steering Wheel fields
    std::string deviceGuid;
    std::string deviceName;
    int buttonIndex = -1; // 0..127

    [[nodiscard]] bool IsBound() const noexcept { return kind != InputDeviceKind::Unbound; }
    [[nodiscard]] bool operator==(const InputBinding& other) const noexcept = default;
};

struct AppSettings {
    // All shortcuts start unbound so the user chooses their own keyboard or wheel bindings without conflicts.
    InputBinding toggleHudBinding{};
    InputBinding toggleHudEditBinding{};
    InputBinding pushToTalkBinding{};

    bool startInHudMode = false;
    UnitSystem unitSystem = UnitSystem::Metric;
    LogLevel logLevel = LogLevel::Info;
    bool audioDuckingEnabled = true;
    float audioDuckingAttenuation = 0.45f;
    bool preferPiperTts = false;
    bool preferWhisperStt = false;
    int aiProviderIndex = 0; // 0 = Ollama Local, 1 = Google Gemini
    std::string ollamaModel = "qwen2.5:7b";
    std::string ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
    int ollamaTimeoutSec = 60;
    std::string geminiApiKey;
    std::string geminiModel = "gemini-3.5-flash-lite";
    int geminiTimeoutSec = 30;

    void ResetShortcutDefaults() noexcept;
};

[[nodiscard]] std::string FormatBindingLabel(const InputBinding& binding);
[[nodiscard]] std::string FormatVirtualKeyName(int vk);

[[nodiscard]] Result<AppSettings> LoadAppSettingsFile(const std::filesystem::path& filePath);
[[nodiscard]] Result<void> SaveAppSettingsFile(const std::filesystem::path& filePath,
                                               const AppSettings& settings);

} // namespace rb
