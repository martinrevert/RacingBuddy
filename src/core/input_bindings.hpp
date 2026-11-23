#pragma once

#include "core/i18n.hpp"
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
    AppLanguage language = AppLanguage::Spanish;
    UnitSystem unitSystem = UnitSystem::Metric;
    LogLevel logLevel = LogLevel::Info;
    bool audioDuckingEnabled = true;
    float audioDuckingAttenuation = 0.45f;
    bool preferPiperTts = false;
    bool preferWhisperStt = false;
    std::string pttAudioDeviceId;        // Empty = Windows default capture device
    std::string pttAudioDeviceName;      // Cached friendly name for UI display
    std::string ttsAudioOutputDeviceId;  // Empty = Windows default render device
    std::string ttsAudioOutputDeviceName;// Cached friendly name for UI display
    int aiProviderIndex = 0; // 0 = Ollama Local, 1 = Google Gemini, 2 = Claude, 3 = OpenAI, 4 = OpenRouter
    std::string ollamaModel = "qwen2.5:7b";
    std::string ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
    int ollamaTimeoutSec = 60;
    std::string geminiApiKey;
    std::string geminiModel = "gemini-3.5-flash-lite";
    int geminiTimeoutSec = 30;
    std::string claudeApiKey;
    std::string claudeModel = "claude-sonnet-4-20250514";
    int claudeTimeoutSec = 45;
    std::string openaiApiKey;
    std::string openaiModel = "gpt-4o-mini";
    int openaiTimeoutSec = 45;
    std::string openrouterApiKey;
    std::string openrouterModel = "anthropic/claude-sonnet-4";
    int openrouterTimeoutSec = 45;

    void ResetShortcutDefaults() noexcept;
};

[[nodiscard]] std::string FormatBindingLabel(const InputBinding& binding,
                                             AppLanguage lang = GetActiveLanguage());
[[nodiscard]] std::string FormatVirtualKeyName(int vk);

[[nodiscard]] Result<AppSettings> LoadAppSettingsFile(const std::filesystem::path& filePath);
[[nodiscard]] Result<void> SaveAppSettingsFile(const std::filesystem::path& filePath,
                                               const AppSettings& settings);

} // namespace rb
