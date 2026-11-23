#pragma once

#include "audio/ptt_controller.hpp"
#include "core/input_bindings.hpp"
#include "core/input_manager.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace rb::ui {

class SettingsView {
public:
    struct RenderResult {
        bool settingsChanged = false;
        bool reloadVoiceBackends = false;
        bool languageChanged = false;
    };

    void SetAudioAssetsDir(std::filesystem::path dir) { assetsAudioDir_ = std::move(dir); }
    void SetActiveVoiceBackends(std::string ttsName, std::string sttName) {
        activeTtsBackend_ = std::move(ttsName);
        activeSttBackend_ = std::move(sttName);
    }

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
    char geminiKeyBuf_[256] = "";
    char claudeKeyBuf_[256] = "";
    char openaiKeyBuf_[256] = "";
    char openrouterKeyBuf_[256] = "";
    bool aiKeysSynced_ = false;
    bool showApiKeys_ = false;
    std::filesystem::path assetsAudioDir_;
    std::string activeTtsBackend_ = "Windows SAPI5/OneCore";
    std::string activeSttBackend_ = "Windows Native Speech";
    std::vector<audio::AudioInputDeviceInfo> audioCaptureDevices_;
    std::vector<audio::AudioInputDeviceInfo> audioRenderDevices_;
    bool audioDevicesEnumerated_ = false;
};

} // namespace rb::ui
