#include "core/input_bindings.hpp"

#include <windows.h>
#include <simdjson.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace rb {
namespace {

[[nodiscard]] std::string JsonEscape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 8);
    for (char c : sv) {
        if (c == '"' || c == '\\') {
            out.push_back('\\');
            out.push_back(c);
        } else {
            out.push_back(c);
        }
    }
    return out;
}

[[nodiscard]] std::string ReadStrOr(simdjson::ondemand::object obj, std::string_view key, std::string fallback = "") {
    auto f = obj.find_field_unordered(key);
    if (f.error()) return fallback;
    std::string_view sv;
    if (f.get_string().get(sv) == simdjson::SUCCESS) return std::string(sv);
    return fallback;
}

[[nodiscard]] int ReadIntOr(simdjson::ondemand::object obj, std::string_view key, int fallback = 0) {
    auto f = obj.find_field_unordered(key);
    if (f.error()) return fallback;
    int64_t v = 0;
    if (f.get_int64().get(v) == simdjson::SUCCESS) return static_cast<int>(v);
    return fallback;
}

[[nodiscard]] bool ReadBoolOr(simdjson::ondemand::object obj, std::string_view key, bool fallback = false) {
    auto f = obj.find_field_unordered(key);
    if (f.error()) return fallback;
    bool b = false;
    if (f.get_bool().get(b) == simdjson::SUCCESS) return b;
    return fallback;
}

[[nodiscard]] float ReadFloatOr(simdjson::ondemand::object obj, std::string_view key, float fallback = 0.0f) {
    auto f = obj.find_field_unordered(key);
    if (f.error()) return fallback;
    double v = 0.0;
    if (f.get_double().get(v) == simdjson::SUCCESS && std::isfinite(v)) return static_cast<float>(v);
    return fallback;
}

[[nodiscard]] InputBinding ParseBindingObject(simdjson::ondemand::object root,
                                              std::string_view key,
                                              const InputBinding& fallback) {
    auto f = root.find_field_unordered(key);
    if (f.error()) return fallback;
    simdjson::ondemand::object obj;
    if (f.get_object().get(obj) != simdjson::SUCCESS) return fallback;

    const std::string kindStr = ReadStrOr(obj, "kind", "keyboard");
    InputBinding b{};
    if (kindStr == "unbound") {
        b.kind = InputDeviceKind::Unbound;
        return b;
    }
    if (kindStr == "joystick") {
        b.kind = InputDeviceKind::GamepadJoystick;
        b.deviceGuid = ReadStrOr(obj, "device_guid", "");
        b.deviceName = ReadStrOr(obj, "device_name", "Joystick");
        b.buttonIndex = ReadIntOr(obj, "button", 0);
        return b;
    }

    b.kind = InputDeviceKind::Keyboard;
    b.virtualKey = ReadIntOr(obj, "vk", fallback.virtualKey);
    b.ctrl = ReadBoolOr(obj, "ctrl", false);
    b.alt = ReadBoolOr(obj, "alt", false);
    b.shift = ReadBoolOr(obj, "shift", false);
    return b;
}

[[nodiscard]] std::string SerializeBindingJson(const InputBinding& b) {
    if (b.kind == InputDeviceKind::Unbound) {
        return "{\"kind\":\"unbound\"}";
    }
    if (b.kind == InputDeviceKind::GamepadJoystick) {
        return "{\"kind\":\"joystick\",\"device_guid\":\"" + JsonEscape(b.deviceGuid) +
               "\",\"device_name\":\"" + JsonEscape(b.deviceName) +
               "\",\"button\":" + std::to_string(b.buttonIndex) + "}";
    }
    return "{\"kind\":\"keyboard\",\"vk\":" + std::to_string(b.virtualKey) +
           ",\"ctrl\":" + (b.ctrl ? "true" : "false") +
           ",\"alt\":" + (b.alt ? "true" : "false") +
           ",\"shift\":" + (b.shift ? "true" : "false") + "}";
}

} // namespace

void AppSettings::ResetShortcutDefaults() noexcept {
    const AppSettings def{};
    toggleHudBinding = def.toggleHudBinding;
    toggleHudEditBinding = def.toggleHudEditBinding;
    pushToTalkBinding = def.pushToTalkBinding;
}

std::string FormatVirtualKeyName(int vk) {
    if (vk >= '0' && vk <= '9') return std::string(1, static_cast<char>(vk));
    if (vk >= 'A' && vk <= 'Z') return std::string(1, static_cast<char>(vk));
    if (vk >= VK_F1 && vk <= VK_F12) return "F" + std::to_string(vk - VK_F1 + 1);
    switch (vk) {
        case VK_SPACE:     return "Space";
        case VK_TAB:       return "Tab";
        case VK_RETURN:    return "Enter";
        case VK_BACK:      return "Backspace";
        case VK_INSERT:    return "Insert";
        case VK_DELETE:    return "Delete";
        case VK_HOME:      return "Home";
        case VK_END:       return "End";
        case VK_PRIOR:     return "PageUp";
        case VK_NEXT:      return "PageDown";
        case VK_OEM_3:     return "Tilde";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PLUS:  return "+";
        default: break;
    }

    const UINT scan = MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC);
    if (scan != 0) {
        char nameBuf[64]{};
        if (GetKeyNameTextA(static_cast<LONG>(scan << 16), nameBuf, sizeof(nameBuf)) > 0) {
            return std::string(nameBuf);
        }
    }
    return "VK_" + std::to_string(vk);
}

std::string FormatBindingLabel(const InputBinding& binding, AppLanguage lang) {
    if (binding.kind == InputDeviceKind::Unbound) {
        return Tr(lang, "Sin asignar", "Unbound");
    }
    if (binding.kind == InputDeviceKind::GamepadJoystick) {
        const std::string dev = binding.deviceName.empty()
                                    ? std::string(Tr(lang, "Volante/Joystick", "Wheel/Joystick"))
                                    : binding.deviceName;
        return dev + (IsEnglish(lang) ? " [Button " : " [Boton ") + std::to_string(binding.buttonIndex + 1) + "]";
    }

    std::string out;
    if (binding.ctrl) out += "Ctrl+";
    if (binding.alt) out += "Alt+";
    if (binding.shift) out += "Shift+";
    out += FormatVirtualKeyName(binding.virtualKey);
    return out;
}

Result<AppSettings> LoadAppSettingsFile(const std::filesystem::path& filePath) {
    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) {
        return ErrorCode::NotFound;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string content = ss.str();
    if (content.empty()) {
        return ErrorCode::ParseError;
    }

    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(content);
        auto doc = parser.iterate(padded);
        simdjson::ondemand::object root;
        if (doc.get_object().get(root) != simdjson::SUCCESS) {
            return ErrorCode::ParseError;
        }

        AppSettings cfg{};
        cfg.toggleHudBinding = ParseBindingObject(root, "toggle_hud", cfg.toggleHudBinding);
        cfg.toggleHudEditBinding = ParseBindingObject(root, "toggle_hud_edit", cfg.toggleHudEditBinding);
        cfg.pushToTalkBinding = ParseBindingObject(root, "push_to_talk", cfg.pushToTalkBinding);
        cfg.startInHudMode = ReadBoolOr(root, "start_in_hud_mode", cfg.startInHudMode);
        cfg.language = ParseAppLanguage(ReadStrOr(root, "language", FormatAppLanguageCode(cfg.language)), cfg.language);
        cfg.unitSystem = ParseUnitSystem(ReadStrOr(root, "unit_system", FormatUnitSystemName(cfg.unitSystem)), cfg.unitSystem);
        cfg.logLevel = ParseLogLevel(ReadStrOr(root, "log_level", FormatLogLevelName(cfg.logLevel)), cfg.logLevel);
        cfg.audioDuckingEnabled = ReadBoolOr(root, "audio_ducking_enabled", cfg.audioDuckingEnabled);
        cfg.audioDuckingAttenuation = std::clamp(ReadFloatOr(root, "audio_ducking_attenuation", cfg.audioDuckingAttenuation), 0.1f, 1.0f);
        cfg.preferPiperTts = ReadBoolOr(root, "prefer_piper_tts", cfg.preferPiperTts);
        cfg.preferWhisperStt = ReadBoolOr(root, "prefer_whisper_stt", cfg.preferWhisperStt);
        cfg.pttAudioDeviceId = ReadStrOr(root, "ptt_audio_device_id", "");
        cfg.pttAudioDeviceName = ReadStrOr(root, "ptt_audio_device_name", "");
        cfg.ttsAudioOutputDeviceId = ReadStrOr(root, "tts_audio_output_device_id", "");
        cfg.ttsAudioOutputDeviceName = ReadStrOr(root, "tts_audio_output_device_name", "");
        cfg.aiProviderIndex = std::clamp(ReadIntOr(root, "ai_provider_index", cfg.aiProviderIndex), 0, 4);
        cfg.ollamaModel = ReadStrOr(root, "ollama_model", cfg.ollamaModel);
        if (cfg.ollamaModel.empty()) cfg.ollamaModel = "qwen2.5:7b";
        cfg.ollamaEndpoint = ReadStrOr(root, "ollama_endpoint", cfg.ollamaEndpoint);
        if (cfg.ollamaEndpoint.empty()) cfg.ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
        cfg.ollamaTimeoutSec = std::clamp(ReadIntOr(root, "ollama_timeout_sec", cfg.ollamaTimeoutSec), 10, 120);
        cfg.geminiApiKey = ReadStrOr(root, "gemini_api_key", "");
        cfg.geminiModel = ReadStrOr(root, "gemini_model", cfg.geminiModel);
        if (cfg.geminiModel.empty()) cfg.geminiModel = "gemini-3.5-flash-lite";
        cfg.geminiTimeoutSec = std::clamp(ReadIntOr(root, "gemini_timeout_sec", cfg.geminiTimeoutSec), 10, 120);
        cfg.claudeApiKey = ReadStrOr(root, "claude_api_key", "");
        cfg.claudeModel = ReadStrOr(root, "claude_model", cfg.claudeModel);
        if (cfg.claudeModel.empty()) cfg.claudeModel = "claude-sonnet-4-20250514";
        cfg.claudeTimeoutSec = std::clamp(ReadIntOr(root, "claude_timeout_sec", cfg.claudeTimeoutSec), 10, 120);
        cfg.openaiApiKey = ReadStrOr(root, "openai_api_key", "");
        cfg.openaiModel = ReadStrOr(root, "openai_model", cfg.openaiModel);
        if (cfg.openaiModel.empty()) cfg.openaiModel = "gpt-4o-mini";
        cfg.openaiTimeoutSec = std::clamp(ReadIntOr(root, "openai_timeout_sec", cfg.openaiTimeoutSec), 10, 120);
        cfg.openrouterApiKey = ReadStrOr(root, "openrouter_api_key", "");
        cfg.openrouterModel = ReadStrOr(root, "openrouter_model", cfg.openrouterModel);
        if (cfg.openrouterModel.empty()) cfg.openrouterModel = "anthropic/claude-sonnet-4";
        cfg.openrouterTimeoutSec = std::clamp(ReadIntOr(root, "openrouter_timeout_sec", cfg.openrouterTimeoutSec), 10, 120);
        return cfg;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

Result<void> SaveAppSettingsFile(const std::filesystem::path& filePath,
                                 const AppSettings& settings) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(filePath.parent_path(), ec);
    }

    std::ostringstream ss;
    ss << "{\n"
       << "  \"version\": 1,\n"
       << "  \"toggle_hud\": " << SerializeBindingJson(settings.toggleHudBinding) << ",\n"
       << "  \"toggle_hud_edit\": " << SerializeBindingJson(settings.toggleHudEditBinding) << ",\n"
       << "  \"push_to_talk\": " << SerializeBindingJson(settings.pushToTalkBinding) << ",\n"
       << "  \"start_in_hud_mode\": " << (settings.startInHudMode ? "true" : "false") << ",\n"
       << "  \"language\": \"" << FormatAppLanguageCode(settings.language) << "\",\n"
       << "  \"unit_system\": \"" << FormatUnitSystemName(settings.unitSystem) << "\",\n"
       << "  \"log_level\": \"" << FormatLogLevelName(settings.logLevel) << "\",\n"
       << "  \"audio_ducking_enabled\": " << (settings.audioDuckingEnabled ? "true" : "false") << ",\n"
       << "  \"audio_ducking_attenuation\": " << std::clamp(settings.audioDuckingAttenuation, 0.1f, 1.0f) << ",\n"
       << "  \"prefer_piper_tts\": " << (settings.preferPiperTts ? "true" : "false") << ",\n"
       << "  \"prefer_whisper_stt\": " << (settings.preferWhisperStt ? "true" : "false") << ",\n"
       << "  \"ptt_audio_device_id\": \"" << JsonEscape(settings.pttAudioDeviceId) << "\",\n"
       << "  \"ptt_audio_device_name\": \"" << JsonEscape(settings.pttAudioDeviceName) << "\",\n"
       << "  \"tts_audio_output_device_id\": \"" << JsonEscape(settings.ttsAudioOutputDeviceId) << "\",\n"
       << "  \"tts_audio_output_device_name\": \"" << JsonEscape(settings.ttsAudioOutputDeviceName) << "\",\n"
       << "  \"ai_provider_index\": " << std::clamp(settings.aiProviderIndex, 0, 4) << ",\n"
       << "  \"ollama_model\": \"" << JsonEscape(settings.ollamaModel.empty() ? std::string("qwen2.5:7b") : settings.ollamaModel) << "\",\n"
       << "  \"ollama_endpoint\": \"" << JsonEscape(settings.ollamaEndpoint.empty() ? std::string("http://127.0.0.1:11434/api/chat") : settings.ollamaEndpoint) << "\",\n"
       << "  \"ollama_timeout_sec\": " << std::clamp(settings.ollamaTimeoutSec, 10, 120) << ",\n"
       << "  \"gemini_api_key\": \"" << JsonEscape(settings.geminiApiKey) << "\",\n"
       << "  \"gemini_model\": \"" << JsonEscape(settings.geminiModel.empty() ? std::string("gemini-3.5-flash-lite") : settings.geminiModel) << "\",\n"
       << "  \"gemini_timeout_sec\": " << std::clamp(settings.geminiTimeoutSec, 10, 120) << ",\n"
       << "  \"claude_api_key\": \"" << JsonEscape(settings.claudeApiKey) << "\",\n"
       << "  \"claude_model\": \"" << JsonEscape(settings.claudeModel.empty() ? std::string("claude-sonnet-4-20250514") : settings.claudeModel) << "\",\n"
       << "  \"claude_timeout_sec\": " << std::clamp(settings.claudeTimeoutSec, 10, 120) << ",\n"
       << "  \"openai_api_key\": \"" << JsonEscape(settings.openaiApiKey) << "\",\n"
       << "  \"openai_model\": \"" << JsonEscape(settings.openaiModel.empty() ? std::string("gpt-4o-mini") : settings.openaiModel) << "\",\n"
       << "  \"openai_timeout_sec\": " << std::clamp(settings.openaiTimeoutSec, 10, 120) << ",\n"
       << "  \"openrouter_api_key\": \"" << JsonEscape(settings.openrouterApiKey) << "\",\n"
       << "  \"openrouter_model\": \"" << JsonEscape(settings.openrouterModel.empty() ? std::string("anthropic/claude-sonnet-4") : settings.openrouterModel) << "\",\n"
       << "  \"openrouter_timeout_sec\": " << std::clamp(settings.openrouterTimeoutSec, 10, 120) << "\n"
       << "}\n";

    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
        return ErrorCode::IoError;
    }
    out << ss.str();
    return out ? Result<void>::Ok() : Result<void>(ErrorCode::IoError);
}

} // namespace rb
