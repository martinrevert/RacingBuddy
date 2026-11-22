# SKILL: Dear ImGui (Docking & Dual-Mode UI Architecture) e ImPlot (v2.0)

## 1. Visión General Técnica
La interfaz de usuario implementa **Dear ImGui (rama docking v1.90+)** junto con **ImPlot** para visualización avanzada de telemetría. La arquitectura se organiza alrededor de una **máquina de estados de UI** con dos modos mutuamente excluyentes:
* **Modo A (In-Car Minimalist HUD):** Overlays de alto contraste, renderizado en espacio de pantalla libre, sin bordes ni fondos opacos, optimizado para ser consultado con visión periférica mientras se pilota a 200 km/h. Incluye feedback de frenada umbral e indicador de Push-to-Talk.
* **Modo B (Pitlane & Garage Telemetry Dashboard):** Estación de ingeniería completa con paneles acoplables (*dockable windows*), suite gráfica MoTeC sincronizada por distancia, calculadora automática de presiones en frío y consola interactiva con el modelo de IA.

---

## 2. Máquina de Estados de la UI (Dual-Mode Controller)

```cpp
enum class UIMode {
    IN_CAR_HUD,
    GARAGE_DASHBOARD
};

class UIController {
public:
    void UpdateState(bool isInPitLane, float speedMps, HWND hwnd) {
        UIMode targetMode = (isInPitLane && speedMps < 0.2f) ? UIMode::GARAGE_DASHBOARD : UIMode::IN_CAR_HUD;
        
        if (targetMode != currentMode_) {
            currentMode_ = targetMode;
            OnModeChanged(hwnd);
        }
    }

    void Render(const TelemetrySnapshot& current, const GhostLapData& ghost, bool pttActive) {
        if (currentMode_ == UIMode::IN_CAR_HUD) {
            RenderHUD(current, ghost, pttActive);
        } else {
            RenderGarageDashboard(current, ghost);
        }
    }

private:
    void OnModeChanged(HWND hwnd) {
        if (currentMode_ == UIMode::IN_CAR_HUD) {
            SetClickThrough(hwnd, true); // Ratón atraviesa hacia iRacing
            ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouse;
        } else {
            SetClickThrough(hwnd, false); // Ratón interactúa con ImGui
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouse;
        }
    }

    UIMode currentMode_ = UIMode::IN_CAR_HUD;
};
```

---

## 3. Renderizado del Modo In-Car HUD (Direct ImDrawList)

El modo HUD no dibuja ventanas estándar de ImGui; utiliza la API de bajo nivel `ImDrawList` o ventanas sin decoración (`ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs`):

```cpp
void RenderHUD(const TelemetrySnapshot& current, const GhostLapData& ghost, bool pttActive) {
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();

    // 1. Barra de Delta Temporal en el centro superior
    float screenCenterX = io.DisplaySize.x * 0.5f;
    float delta = current.deltaToGhost; // Positivo = más lento (rojo), Negativo = más rápido (verde)
    ImU32 deltaColor = (delta <= 0.0f) ? IM_COL32(0, 230, 80, 240) : IM_COL32(230, 40, 40, 240);

    char deltaText[32];
    snprintf(deltaText, sizeof(deltaText), "%+.3f s", delta);
    ImVec2 textSize = ImGui::CalcTextSize(deltaText);
    drawList->AddText(ImVec2(screenCenterX - textSize.x * 0.5f, 40.0f), deltaColor, deltaText);

    // 2. Trazas Comparativas de Pedales con Alerta de Frenada Umbral
    float barX = screenCenterX - 100.0f;
    float barY = 80.0f;
    float barW = 20.0f;
    float barH = 120.0f;

    // Freno: se vuelve amarillo si supera el 80% (zona de riesgo ABS) y rojo brillante si ABS interviene
    ImU32 brakeColor = IM_COL32(220, 30, 30, 200);
    if (current.absIntervening) {
        brakeColor = IM_COL32(255, 200, 0, 255); // Alerta ABS
    } else if (current.brake > 0.80f) {
        brakeColor = IM_COL32(255, 120, 0, 220); // Frenada excesiva
    }

    drawList->AddRectFilled(ImVec2(barX, barY + barH * (1.0f - current.brake)), ImVec2(barX + barW, barY + barH), brakeColor);
    drawList->AddLine(ImVec2(barX, barY + barH * (1.0f - ghost.SampleBrake(current.lapDistPct))),
                      ImVec2(barX + barW, barY + barH * (1.0f - ghost.SampleBrake(current.lapDistPct))),
                      IM_COL32(255, 255, 255, 255), 2.5f);

    // Acelerador (Verde)
    drawList->AddRectFilled(ImVec2(barX + 30.0f, barY + barH * (1.0f - current.throttle)), ImVec2(barX + 30.0f + barW, barY + barH), IM_COL32(30, 220, 30, 200));

    // 3. Indicador de Push-to-Talk (Micrófono activo)
    if (pttActive) {
        drawList->AddCircleFilled(ImVec2(io.DisplaySize.x - 50.0f, 50.0f), 12.0f, IM_COL32(255, 50, 50, 255));
        drawList->AddText(ImVec2(io.DisplaySize.x - 90.0f, 42.0f), IM_COL32(255, 255, 255, 255), "PTT");
    }

    // 4. Tarjeta Flotante de Coaching con Animación de Fade-Out
    if (current.currentEventCode != 0) {
        RenderCoachingNotification(current.currentEventCode, drawList, screenCenterX, io.DisplaySize.y * 0.25f);
    }
}
```

---

## 4. Renderizado del Modo Garage Dashboard (ImPlot & Docking)

Cuando el auto se detiene, se habilita el espacio de trabajo acoplable con pestañas profesionales:

```cpp
void RenderGarageDashboard(const TelemetrySnapshot& current, const GhostLapData& ghost) {
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::SetNextWindowViewport(viewport->ID);

    ImGuiWindowFlags windowFlags = ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking |
                                   ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("MainDockSpace", nullptr, windowFlags);
    ImGui::PopStyleVar(2);

    ImGuiID dockspaceId = ImGui::GetID("CompanionDockspace");
    ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);

    // Paneles Dockables
    RenderMoTecTelemetryPanel();    // Ver SKILL_IMPLOT_MOTEC_ANALYTICS.md
    RenderGR86SetupPanel();         // Matriz determinista de cambios y calculador de presiones
    RenderAIAssistantTerminal();    // Terminal de chat con LLM local/remoto
    RenderTrackSessionManager();    // Selector de ghosts y guardado SQLite

    ImGui::End();
}

void RenderTirePressureCalculator(const TireDiagnosticData& tires) {
    ImGui::Begin("Calculador de Presión en Frío Objetivo");
    ImGui::Text("Objetivo en Caliente: 30.0 psi (207 kPa)");
    ImGui::Separator();

    ImGui::Columns(4, "TireColumns", true);
    const char* tireNames[4] = {"Front Left", "Front Right", "Rear Left", "Rear Right"};
    for (int i = 0; i < 4; ++i) {
        ImGui::Text("%s", tireNames[i]);
        ImGui::Text("Actual Caliente: %.1f psi", tires.lastHotPsi[i]);
        ImGui::Text("Partida Actual: %.1f psi", tires.startingColdPsi[i]);
        
        float delta = 30.0f - tires.lastHotPsi[i];
        float recommendedCold = tires.startingColdPsi[i] + delta;
        
        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.3f, 1.0f), "Sugerida Frío: %.1f psi", recommendedCold);
        ImGui::NextColumn();
    }
    ImGui::Columns(1);
    ImGui::End();
}
```

---

## 5. Guardrails Técnicos de UI y Rendimiento
1. **Prioridad Absoluta al Click-Through:** Cuando `UIMode == IN_CAR_HUD`, asegurarse de que la ventana nunca intercepte `WM_NCHITTEST` ni `WM_LBUTTONDOWN`, evitando que el piloto pierda el control del simulador.
2. **Reutilización de Buffers Gráficos:** Nunca instanciar contenedores dinámicos en los métodos `Render()`. Las curvas de ImPlot deben leer directamente de estructuras preasignadas.
3. **Decimación Visual Obligatoria:** Cuando se visualizan tandas completas en ImPlot, aplicar decimación min-max para que el número de vértices no supere el número de píxeles horizontales de la pantalla.
