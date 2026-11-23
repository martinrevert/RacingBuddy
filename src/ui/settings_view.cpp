#include "ui/settings_view.hpp"
#include "ai/llm_advisor.hpp"
#include "core/i18n.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <filesystem>

namespace rb::ui {
namespace {

void OpenOrCreateDirectoryInExplorer(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const std::wstring wdir = dir.wstring();
    ShellExecuteW(nullptr, L"open", wdir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

} // namespace

void SettingsView::RenderShortcutRow(const char* label,
                                     const char* hint,
                                     ShortcutAction action,
                                     InputBinding& binding,
                                     InputManager* inputManager,
                                     bool& outChanged) {
    ImGui::PushID(static_cast<int>(action));
    ImGui::TableNextRow();

    ImGui::TableNextColumn();
    ImGui::TextUnformatted(label);
    if (hint && hint[0] != '\0') {
        ImGui::TextDisabled("%s", hint);
    }

    const AppLanguage lang = GetActiveLanguage();
    ImGui::TableNextColumn();
    const bool isCapturing = (capturingAction_.has_value() && *capturingAction_ == action);
    if (isCapturing) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "%s",
                           Tr(lang,
                              "Presiona tecla o boton del volante (ESC cancela)...",
                              "Press key or wheel button (ESC cancels)..."));
    } else {
        const std::string text = FormatBindingLabel(binding, lang);
        ImGui::TextColored(binding.IsBound() ? ImVec4(0.30f, 0.88f, 1.0f, 1.0f)
                                             : ImVec4(0.60f, 0.60f, 0.60f, 1.0f),
                           "%s", text.c_str());
    }

    ImGui::TableNextColumn();
    if (isCapturing) {
        if (ImGui::SmallButton(Tr(lang, "Cancelar", "Cancel"))) {
            capturingAction_.reset();
        }
    } else {
        if (ImGui::SmallButton(Tr(lang, "Asignar", "Bind"))) {
            capturingAction_ = action;
            statusBanner_.clear();
            if (inputManager) {
                inputManager->BeginCaptureSnapshot();
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(Tr(lang, "Limpiar", "Clear"))) {
            binding = InputBinding{};
            outChanged = true;
            statusBanner_ = Tr(lang, "Atajo limpiado.", "Shortcut cleared.");
        }
    }

    ImGui::PopID();
}

SettingsView::RenderResult SettingsView::Render(AppSettings& settings,
                                                InputManager* inputManager,
                                                bool* windowOpen) {
    RenderResult result{};
    AppLanguage lang = settings.language;
    SetActiveLanguage(lang);

    if (!ImGui::Begin(Tr(lang, "Settings / Configuracion###SettingsWindow", "Settings###SettingsWindow"),
                      windowOpen)) {
        ImGui::End();
        return result;
    }

    // Process live capture when listening for a keyboard key or joystick/wheel button
    if (capturingAction_.has_value() && inputManager) {
        InputBinding captured{};
        bool cancelled = false;
        if (inputManager->PollCaptureBinding(captured, cancelled)) {
            switch (*capturingAction_) {
                case ShortcutAction::ToggleHudMode:
                    settings.toggleHudBinding = captured;
                    break;
                case ShortcutAction::ToggleHudEditMode:
                    settings.toggleHudEditBinding = captured;
                    break;
                case ShortcutAction::PushToTalk:
                    settings.pushToTalkBinding = captured;
                    break;
            }
            capturingAction_.reset();
            result.settingsChanged = true;
            statusBanner_ = std::string(Tr(lang, "Atajo actualizado: ", "Shortcut updated: ")) +
                            FormatBindingLabel(captured, lang);
        } else if (cancelled) {
            capturingAction_.reset();
            statusBanner_ = Tr(lang, "Asignacion cancelada.", "Binding cancelled.");
        }
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "ATAJOS DE TECLADO Y VOLANTE / JOYSTICK", "KEYBOARD & WHEEL / JOYSTICK SHORTCUTS"));
    RenderSectionHelpButton("settings_panel");
    ImGui::TextDisabled("%s", Tr(lang,
                                 "Soporta teclado (con Ctrl/Alt/Shift) o cualquier boton de volantes y button boxes DirectInput.",
                                 "Supports keyboard (Ctrl/Alt/Shift) or any DirectInput steering wheel or button-box button."));
    ImGui::Separator();

    if (ImGui::BeginTable("ShortcutsTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn(Tr(lang, "Accion", "Action"), ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn(Tr(lang, "Asignacion Actual", "Current Binding"), ImGuiTableColumnFlags_WidthStretch, 0.36f);
        ImGui::TableSetupColumn(Tr(lang, "Controles", "Controls"), ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableHeadersRow();

        RenderShortcutRow(Tr(lang, "Alternar HUD / Dashboard", "Toggle HUD / Dashboard"),
                          Tr(lang, "Cambia entre modo boxes y overlay en pista", "Switches between Garage Dashboard and Track HUD"),
                          ShortcutAction::ToggleHudMode,
                          settings.toggleHudBinding,
                          inputManager,
                          result.settingsChanged);

        RenderShortcutRow(Tr(lang, "Editar Posicion Overlays HUD", "Edit HUD Overlay Layout"),
                          Tr(lang, "Activa/bloquea el arrastre de widgets del HUD (evita conflictos con iRacing)",
                                   "Toggles/locks dragging of HUD overlay widgets (avoids iRacing focus conflicts)"),
                          ShortcutAction::ToggleHudEditMode,
                          settings.toggleHudEditBinding,
                          inputManager,
                          result.settingsChanged);

        RenderShortcutRow(Tr(lang, "Push-to-Talk (Ingeniero AI)", "Push-to-Talk (AI Engineer)"),
                          Tr(lang, "Mantener pulsado para consultar por voz en cabina",
                                   "Hold to ask the AI engineer by voice from the cockpit"),
                          ShortcutAction::PushToTalk,
                          settings.pushToTalkBinding,
                          inputManager,
                          result.settingsChanged);

        ImGui::EndTable();
    }

    if (ImGui::SmallButton(Tr(lang, "Limpiar Todos los Atajos", "Clear All Shortcuts"))) {
        settings.ResetShortcutDefaults();
        capturingAction_.reset();
        result.settingsChanged = true;
        statusBanner_ = Tr(lang,
                           "Todos los atajos quedaron libres (sin asignar).",
                           "All shortcuts have been cleared (unassigned).");
    }

    if (!statusBanner_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.48f, 1.0f), "%s", statusBanner_.c_str());
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "VOLANTES Y JOYSTICKS CONECTADOS (DirectInput8)", "CONNECTED WHEELS & JOYSTICKS (DirectInput8)"));
    if (ImGui::SmallButton(Tr(lang, "Refrescar Dispositivos", "Refresh Devices")) && inputManager) {
        inputManager->RefreshDevices();
    }
    if (inputManager) {
        const auto devices = inputManager->GetConnectedJoysticks();
        if (devices.empty()) {
            ImGui::TextDisabled("%s", Tr(lang,
                                         "No se detectaron volantes o joysticks conectados.",
                                         "No connected wheels or joysticks detected."));
        } else {
            for (const auto& d : devices) {
                ImGui::BulletText("%s", d.productName.c_str());
            }
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s", Tr(lang, "IDIOMA / LANGUAGE", "LANGUAGE / IDIOMA"));
    static constexpr const char* kLanguageLabels[] = {
        "Espanol",
        "English"
    };
    int langIdx = (settings.language == AppLanguage::English) ? 1 : 0;
    if (ImGui::Combo(Tr(lang, "Idioma de la Aplicacion", "Application Language"),
                     &langIdx, kLanguageLabels, IM_ARRAYSIZE(kLanguageLabels))) {
        const AppLanguage newLang = (langIdx == 1) ? AppLanguage::English : AppLanguage::Spanish;
        if (newLang != settings.language) {
            settings.language = newLang;
            SetActiveLanguage(settings.language);
            lang = settings.language;
            statusBanner_ = Tr(lang, "Idioma cambiado a Espanol.", "Language switched to English.");
            RB_LOG_INFO("Application language changed via Settings UI to '{}'",
                        FormatAppLanguageCode(settings.language));
            result.settingsChanged = true;
            result.reloadVoiceBackends = true;
            result.languageChanged = true;
        }
    }
    ImGui::TextDisabled("%s", Tr(lang,
                                 "Cambia textos de interfaz, diagnosticos, glosario de ayuda, prompts AI y voz (Whisper/TTS).",
                                 "Switches UI labels, diagnostics, help glossary, AI prompts and voice (Whisper/TTS)."));

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "SISTEMA DE UNIDADES (Estilo iRacing)", "UNIT SYSTEM (iRacing Style)"));
    static constexpr const char* kUnitSystemLabelsEs[] = {
        "Metrico (kPa, C, km/h, mm, N/mm, L)",
        "Imperial / English (psi, F, mph, in, lbs/in, gal)"
    };
    static constexpr const char* kUnitSystemLabelsEn[] = {
        "Metric (kPa, C, km/h, mm, N/mm, L)",
        "Imperial / English (psi, F, mph, in, lbs/in, gal)"
    };
    int unitIdx = (settings.unitSystem == UnitSystem::Imperial) ? 1 : 0;
    const char* const* unitLabels = IsEnglish(lang) ? kUnitSystemLabelsEn : kUnitSystemLabelsEs;
    if (ImGui::Combo(Tr(lang, "Unidades de Telemetria y Setup", "Telemetry & Setup Units"),
                     &unitIdx, unitLabels, 2)) {
        settings.unitSystem = (unitIdx == 1) ? UnitSystem::Imperial : UnitSystem::Metric;
        RB_LOG_INFO("Unit system changed via Settings UI to '{}'", FormatUnitSystemName(settings.unitSystem));
        result.settingsChanged = true;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "INICIO DE LA APLICACION", "APPLICATION STARTUP"));
    if (ImGui::Checkbox(Tr(lang, "Iniciar directamente en modo Overlays (HUD)", "Start directly in Overlays (HUD) mode"),
                        &settings.startInHudMode)) {
        result.settingsChanged = true;
    }
    ImGui::TextDisabled("%s", Tr(lang,
                                 "Tambien puedes iniciar directo a Overlays pasando --overlays o --hud por linea de comandos.",
                                 "You can also launch directly into Overlays by passing --overlays or --hud on the command line."));

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "DIAGNOSTICO Y LOGS ASINCRONOS (spdlog)", "DIAGNOSTICS & ASYNC LOGS (spdlog)"));
    static constexpr const char* kLogLevelNamesEs[] = {
        "trace", "debug", "info (Defecto)", "warn", "error", "critical", "off"
    };
    static constexpr const char* kLogLevelNamesEn[] = {
        "trace", "debug", "info (Default)", "warn", "error", "critical", "off"
    };
    int logIdx = static_cast<int>(settings.logLevel);
    const char* const* logNames = IsEnglish(lang) ? kLogLevelNamesEn : kLogLevelNamesEs;
    if (ImGui::Combo(Tr(lang, "Nivel de Log en Disco", "Disk Log Level"), &logIdx, logNames, 7)) {
        settings.logLevel = static_cast<LogLevel>(logIdx);
        SetLogLevel(settings.logLevel);
        RB_LOG_INFO("Runtime log level changed via Settings UI to '{}'", FormatLogLevelName(settings.logLevel));
        result.settingsChanged = true;
    }
    const auto logPath = ActiveLogFilePath();
    if (!logPath.empty()) {
        ImGui::TextDisabled(Tr(lang, "Archivo: %s", "File: %s"), logPath.string().c_str());
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s", Tr(lang, "AUDIO Y VOZ", "AUDIO & VOICE"));

    // PTT Microphone (Input) & Voice/Coach Output Device selectors (WASAPI)
    if (!audioDevicesEnumerated_) {
        audioCaptureDevices_ = audio::EnumerateAudioCaptureDevices();
        audioRenderDevices_ = audio::EnumerateAudioRenderDevices();
        audioDevicesEnumerated_ = true;
    }

    auto renderAudioDeviceCombo = [&](const char* comboLabel,
                                      const char* refreshId,
                                      const std::vector<audio::AudioInputDeviceInfo>& list,
                                      std::string& selectedId,
                                      std::string& selectedName,
                                      const char* logRole) {
        std::string currentLabel = Tr(lang, "Predeterminado del sistema (Windows)", "System Default (Windows)");
        if (!selectedId.empty()) {
            bool found = false;
            for (const auto& dev : list) {
                if (dev.deviceId == selectedId) {
                    currentLabel = dev.friendlyName;
                    if (dev.isDefault) {
                        currentLabel += Tr(lang, " [Predeterminado]", " [Default]");
                    }
                    found = true;
                    break;
                }
            }
            if (!found) {
                currentLabel = (selectedName.empty() ? selectedId : selectedName) +
                               Tr(lang, " [Desconectado]", " [Disconnected]");
            }
        }
        ImGui::SetNextItemWidth(340.0f);
        if (ImGui::BeginCombo(comboLabel, currentLabel.c_str())) {
            const bool isDefaultSel = selectedId.empty();
            if (ImGui::Selectable(Tr(lang, "Predeterminado del sistema (Windows)", "System Default (Windows)"), isDefaultSel)) {
                if (!selectedId.empty()) {
                    selectedId.clear();
                    selectedName.clear();
                    result.settingsChanged = true;
                    RB_LOG_INFO("{} audio device set to system default via Settings UI", logRole);
                }
            }
            if (isDefaultSel) ImGui::SetItemDefaultFocus();

            for (std::size_t i = 0; i < list.size(); ++i) {
                const auto& dev = list[i];
                std::string label = dev.friendlyName;
                if (dev.isDefault) {
                    label += Tr(lang, " [Predeterminado]", " [Default]");
                }
                const bool selected = (selectedId == dev.deviceId);
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(label.c_str(), selected)) {
                    if (selectedId != dev.deviceId) {
                        selectedId = dev.deviceId;
                        selectedName = dev.friendlyName;
                        result.settingsChanged = true;
                        RB_LOG_INFO("{} audio device changed via Settings UI to '{}'", logRole, dev.friendlyName);
                    }
                }
                if (selected) ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        if (refreshId) {
            ImGui::SameLine();
            if (ImGui::SmallButton(refreshId)) {
                audioCaptureDevices_ = audio::EnumerateAudioCaptureDevices();
                audioRenderDevices_ = audio::EnumerateAudioRenderDevices();
                audioDevicesEnumerated_ = true;
            }
        }
    };

    renderAudioDeviceCombo(Tr(lang, "Microfono para PTT (Entrada)", "PTT Microphone (Input)"),
                           Tr(lang, "Refrescar##AudioDevs", "Refresh##AudioDevs"),
                           audioCaptureDevices_,
                           settings.pttAudioDeviceId,
                           settings.pttAudioDeviceName,
                           "PTT input");
    renderAudioDeviceCombo(Tr(lang, "Dispositivo de Salida (Coach / Radio)", "Audio Output Device (Coach / Radio)"),
                           nullptr,
                           audioRenderDevices_,
                           settings.ttsAudioOutputDeviceId,
                           settings.ttsAudioOutputDeviceName,
                           "TTS output");

    if (ImGui::Checkbox(Tr(lang,
                           "Atenuacion automatica de iRacing al hablar (Ducking)",
                           "Automatic iRacing volume ducking during voice playback"),
                        &settings.audioDuckingEnabled)) {
        result.settingsChanged = true;
    }
    if (settings.audioDuckingEnabled) {
        if (ImGui::SliderFloat(Tr(lang,
                                  "Volumen del simulador durante locucion",
                                  "Simulator volume while speaking"),
                               &settings.audioDuckingAttenuation, 0.10f, 1.00f, "%.2f")) {
            result.settingsChanged = true;
        }
    }
    if (ImGui::Checkbox(Tr(lang,
                           "Usar Piper ONNX local para TTS si hay modelo en assets/audio/piper",
                           "Use local Piper ONNX for TTS when a voice model exists in assets/audio/piper"),
                        &settings.preferPiperTts)) {
        result.settingsChanged = true;
        result.reloadVoiceBackends = true;
    }
    if (ImGui::Checkbox(Tr(lang,
                           "Usar whisper.cpp local para STT si hay modelo en assets/audio/whisper",
                           "Use local whisper.cpp for STT when a model exists in assets/audio/whisper"),
                        &settings.preferWhisperStt)) {
        result.settingsChanged = true;
        result.reloadVoiceBackends = true;
    }

    const bool piperActive = activeTtsBackend_.find("Piper") != std::string::npos;
    const bool whisperActive = activeSttBackend_.find("whisper") != std::string::npos;
    ImGui::TextColored(piperActive ? ImVec4(0.30f, 0.90f, 0.45f, 1.0f) : ImVec4(0.75f, 0.78f, 0.82f, 1.0f),
                       Tr(lang, "TTS activo: %s", "Active TTS: %s"), activeTtsBackend_.c_str());
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::TextColored(whisperActive ? ImVec4(0.30f, 0.90f, 0.45f, 1.0f) : ImVec4(0.75f, 0.78f, 0.82f, 1.0f),
                       Tr(lang, "STT activo: %s", "Active STT: %s"), activeSttBackend_.c_str());
    if (settings.preferPiperTts && !piperActive) {
        ImGui::TextDisabled("%s", Tr(lang,
                                     "Nota: agrega una voz es_*.onnx en piper/ para activar Piper en Espanol (usando Windows SAPI5).",
                                     "Note: add an en_*.onnx voice inside piper/ for English Piper TTS (using Windows SAPI5 meanwhile)."));
    }

    const std::filesystem::path baseAudioDir =
        assetsAudioDir_.empty() ? (std::filesystem::current_path() / "assets" / "audio") : assetsAudioDir_;
    if (ImGui::SmallButton(Tr(lang, "Abrir carpeta Piper", "Open Piper folder"))) {
        OpenOrCreateDirectoryInExplorer(baseAudioDir / "piper");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Abrir carpeta Whisper", "Open Whisper folder"))) {
        OpenOrCreateDirectoryInExplorer(baseAudioDir / "whisper");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Recargar modelos", "Reload models"))) {
        result.reloadVoiceBackends = true;
    }
    ImGui::TextDisabled(Tr(lang, "Carpeta modelos: %s", "Models folder: %s"), baseAudioDir.string().c_str());

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "ASISTENTE AI (CLAVES API: GEMINI / CLAUDE / OPENAI / OPENROUTER)",
                                "AI ASSISTANT (API KEYS: GEMINI / CLAUDE / OPENAI / OPENROUTER)"));
    if (!aiKeysSynced_) {
        std::snprintf(geminiKeyBuf_, sizeof(geminiKeyBuf_), "%s", settings.geminiApiKey.c_str());
        std::snprintf(claudeKeyBuf_, sizeof(claudeKeyBuf_), "%s", settings.claudeApiKey.c_str());
        std::snprintf(openaiKeyBuf_, sizeof(openaiKeyBuf_), "%s", settings.openaiApiKey.c_str());
        std::snprintf(openrouterKeyBuf_, sizeof(openrouterKeyBuf_), "%s", settings.openrouterApiKey.c_str());
        aiKeysSynced_ = true;
    }
    ImGui::Checkbox(Tr(lang, "Mostrar claves API", "Show API keys"), &showApiKeys_);
    const ImGuiInputTextFlags keyFlags = showApiKeys_ ? ImGuiInputTextFlags_None : ImGuiInputTextFlags_Password;

    auto renderApiKeyField = [&](const char* label, const char* clearId, const char* envName,
                                 char* buf, std::size_t bufSz, std::string& targetKey,
                                 const std::string& resolvedKey) {
        ImGui::SetNextItemWidth(340.0f);
        if (ImGui::InputText(label, buf, bufSz, keyFlags)) {
            std::string trimmed(buf);
            while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t' || trimmed.front() == '\r' || trimmed.front() == '\n')) {
                trimmed.erase(trimmed.begin());
            }
            while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t' || trimmed.back() == '\r' || trimmed.back() == '\n')) {
                trimmed.pop_back();
            }
            if (trimmed != targetKey) {
                targetKey = trimmed;
                result.settingsChanged = true;
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(clearId)) {
            buf[0] = '\0';
            if (!targetKey.empty()) {
                targetKey.clear();
                result.settingsChanged = true;
            }
        }
        if (!targetKey.empty()) {
            ImGui::TextColored(ImVec4(0.30f, 0.90f, 0.45f, 1.0f),
                               Tr(lang, "Guardada en settings.json (prioridad sobre %s).",
                                        "Saved in settings.json (takes precedence over %s)."),
                               envName);
        } else if (!resolvedKey.empty()) {
            ImGui::TextColored(ImVec4(0.30f, 0.90f, 0.45f, 1.0f),
                               Tr(lang, "Usando variable de entorno %s.", "Using %s environment variable."),
                               envName);
        } else {
            ImGui::TextDisabled(Tr(lang, "Sin clave (pegala aqui o define %s).", "No key (paste here or set %s)."),
                                envName);
        }
    };

    renderApiKeyField("Gemini API Key", Tr(lang, "Limpiar##GeminiKey", "Clear##GeminiKey"), "GEMINI_API_KEY",
                      geminiKeyBuf_, sizeof(geminiKeyBuf_), settings.geminiApiKey,
                      ai::LlmAdvisor::ResolveGeminiApiKey(ai::LlmConfig{}));
    renderApiKeyField("Claude API Key (Anthropic)", Tr(lang, "Limpiar##ClaudeKey", "Clear##ClaudeKey"), "ANTHROPIC_API_KEY",
                      claudeKeyBuf_, sizeof(claudeKeyBuf_), settings.claudeApiKey,
                      ai::LlmAdvisor::ResolveClaudeApiKey(ai::LlmConfig{}));
    renderApiKeyField("OpenAI API Key", Tr(lang, "Limpiar##OpenAiKey", "Clear##OpenAiKey"), "OPENAI_API_KEY",
                      openaiKeyBuf_, sizeof(openaiKeyBuf_), settings.openaiApiKey,
                      ai::LlmAdvisor::ResolveOpenAiApiKey(ai::LlmConfig{}));
    renderApiKeyField("OpenRouter API Key", Tr(lang, "Limpiar##OpenRouterKey", "Clear##OpenRouterKey"), "OPENROUTER_API_KEY",
                      openrouterKeyBuf_, sizeof(openrouterKeyBuf_), settings.openrouterApiKey,
                      ai::LlmAdvisor::ResolveOpenRouterApiKey(ai::LlmConfig{}));

    ImGui::End();
    return result;
}

} // namespace rb::ui
