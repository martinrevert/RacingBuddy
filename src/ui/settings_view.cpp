#include "ui/settings_view.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

namespace rb::ui {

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

    ImGui::TableNextColumn();
    const bool isCapturing = (capturingAction_.has_value() && *capturingAction_ == action);
    if (isCapturing) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f),
                           "Presiona tecla o boton del volante (ESC cancela)...");
    } else {
        const std::string text = FormatBindingLabel(binding);
        ImGui::TextColored(binding.IsBound() ? ImVec4(0.30f, 0.88f, 1.0f, 1.0f)
                                             : ImVec4(0.60f, 0.60f, 0.60f, 1.0f),
                           "%s", text.c_str());
    }

    ImGui::TableNextColumn();
    if (isCapturing) {
        if (ImGui::SmallButton("Cancelar")) {
            capturingAction_.reset();
        }
    } else {
        if (ImGui::SmallButton("Asignar")) {
            capturingAction_ = action;
            statusBanner_.clear();
            if (inputManager) {
                inputManager->BeginCaptureSnapshot();
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Limpiar")) {
            binding = InputBinding{};
            outChanged = true;
            statusBanner_ = "Atajo limpiado.";
        }
    }

    ImGui::PopID();
}

SettingsView::RenderResult SettingsView::Render(AppSettings& settings,
                                                InputManager* inputManager,
                                                bool* windowOpen) {
    RenderResult result{};

    if (!ImGui::Begin("Settings / Configuracion", windowOpen)) {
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
            statusBanner_ = "Atajo actualizado: " + FormatBindingLabel(captured);
        } else if (cancelled) {
            capturingAction_.reset();
            statusBanner_ = "Asignacion cancelada.";
        }
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "ATAJOS DE TECLADO Y VOLANTE / JOYSTICK");
    RenderSectionHelpButton("settings_panel");
    ImGui::TextDisabled("Soporta teclado (con Ctrl/Alt/Shift) o cualquier boton de volantes y button boxes DirectInput.");
    ImGui::Separator();

    if (ImGui::BeginTable("ShortcutsTable", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Accion", ImGuiTableColumnFlags_WidthStretch, 0.42f);
        ImGui::TableSetupColumn("Asignacion Actual", ImGuiTableColumnFlags_WidthStretch, 0.36f);
        ImGui::TableSetupColumn("Controles", ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableHeadersRow();

        RenderShortcutRow("Alternar HUD / Dashboard",
                          "Cambia entre modo boxes y overlay en pista",
                          ShortcutAction::ToggleHudMode,
                          settings.toggleHudBinding,
                          inputManager,
                          result.settingsChanged);

        RenderShortcutRow("Editar Posicion Overlays HUD",
                          "Activa/bloquea el arrastre de widgets del HUD (evita conflictos con iRacing)",
                          ShortcutAction::ToggleHudEditMode,
                          settings.toggleHudEditBinding,
                          inputManager,
                          result.settingsChanged);

        RenderShortcutRow("Push-to-Talk (Ingeniero AI)",
                          "Mantener pulsado para consultar por voz en cabina",
                          ShortcutAction::PushToTalk,
                          settings.pushToTalkBinding,
                          inputManager,
                          result.settingsChanged);

        ImGui::EndTable();
    }

    if (ImGui::SmallButton("Limpiar Todos los Atajos")) {
        settings.ResetShortcutDefaults();
        capturingAction_.reset();
        result.settingsChanged = true;
        statusBanner_ = "Todos los atajos quedaron libres (sin asignar).";
    }

    if (!statusBanner_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.48f, 1.0f), "%s", statusBanner_.c_str());
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "VOLANTES Y JOYSTICKS CONECTADOS (DirectInput8)");
    if (ImGui::SmallButton("Refrescar Dispositivos") && inputManager) {
        inputManager->RefreshDevices();
    }
    if (inputManager) {
        const auto devices = inputManager->GetConnectedJoysticks();
        if (devices.empty()) {
            ImGui::TextDisabled("No se detectaron volantes o joysticks conectados.");
        } else {
            for (const auto& d : devices) {
                ImGui::BulletText("%s", d.productName.c_str());
            }
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "SISTEMA DE UNIDADES (Estilo iRacing)");
    static constexpr const char* kUnitSystemLabels[] = {
        "Metrico (kPa, C, km/h, mm, N/mm, L)",
        "Imperial / English (psi, F, mph, in, lbs/in, gal)"
    };
    int unitIdx = (settings.unitSystem == UnitSystem::Imperial) ? 1 : 0;
    if (ImGui::Combo("Unidades de Telemetria y Setup", &unitIdx, kUnitSystemLabels, IM_ARRAYSIZE(kUnitSystemLabels))) {
        settings.unitSystem = (unitIdx == 1) ? UnitSystem::Imperial : UnitSystem::Metric;
        RB_LOG_INFO("Unit system changed via Settings UI to '{}'", FormatUnitSystemName(settings.unitSystem));
        result.settingsChanged = true;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "INICIO DE LA APLICACION");
    if (ImGui::Checkbox("Iniciar directamente en modo Overlays (HUD)", &settings.startInHudMode)) {
        result.settingsChanged = true;
    }
    ImGui::TextDisabled("Tambien puedes iniciar directo a Overlays pasando --overlays o --hud por linea de comandos.");

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "DIAGNOSTICO Y LOGS ASINCRONOS (spdlog)");
    static constexpr const char* kLogLevelNames[] = {
        "trace", "debug", "info (Defecto)", "warn", "error", "critical", "off"
    };
    int logIdx = static_cast<int>(settings.logLevel);
    if (ImGui::Combo("Nivel de Log en Disco", &logIdx, kLogLevelNames, IM_ARRAYSIZE(kLogLevelNames))) {
        settings.logLevel = static_cast<LogLevel>(logIdx);
        SetLogLevel(settings.logLevel);
        RB_LOG_INFO("Runtime log level changed via Settings UI to '{}'", FormatLogLevelName(settings.logLevel));
        result.settingsChanged = true;
    }
    const auto logPath = ActiveLogFilePath();
    if (!logPath.empty()) {
        ImGui::TextDisabled("Archivo: %s", logPath.string().c_str());
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "AUDIO Y VOZ");
    if (ImGui::Checkbox("Atenuacion automatica de iRacing al hablar (Ducking)", &settings.audioDuckingEnabled)) {
        result.settingsChanged = true;
    }
    if (settings.audioDuckingEnabled) {
        if (ImGui::SliderFloat("Volumen del simulador durante locucion", &settings.audioDuckingAttenuation, 0.10f, 1.00f, "%.2f")) {
            result.settingsChanged = true;
        }
    }
    if (ImGui::Checkbox("Usar Piper ONNX local para TTS si hay modelo en assets/audio/piper", &settings.preferPiperTts)) {
        result.settingsChanged = true;
    }
    if (ImGui::Checkbox("Usar whisper.cpp local para STT si hay modelo en assets/audio/whisper", &settings.preferWhisperStt)) {
        result.settingsChanged = true;
    }

    ImGui::End();
    return result;
}

} // namespace rb::ui
