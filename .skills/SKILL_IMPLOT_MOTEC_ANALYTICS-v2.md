# SKILL: Telemetría Visual Avanzada Estilo MoTeC con Dear ImGui, ImPlot y Motor de Interpretación para el Piloto (v2.0)

## 1. Visión General Técnica
Esta guía técnica define los estándares para construir la suite de análisis visual de datos dentro del **Garage Dashboard** en el modo detenido. El objetivo es emular las hojas de trabajo más utilizadas de **MoTeC i2 Pro** dentro de Dear ImGui utilizando la librería nativa **ImPlot**, garantizando renderizado en GPU sin interrupciones y, fundamentalmente, **incorporar un motor de interpretación analítica y pedagógica en tiempo real** que explique al piloto qué significa cada gráfica, dónde pierde tiempo y cómo ponerse al nivel de un ingeniero de pista profesional.

---

## 2. Trazas Principales Sincronizadas vs Distancia y Tooltip de Ingeniería

En las aplicaciones de automovilismo profesional, la telemetría se evalúa en el dominio de la **distancia recorrida** (metros en el eje X), nunca en el dominio del tiempo, ya que dos vueltas con diferentes velocidades no coinciden espacialmente en las mismas curvas si se representan por segundos.

### Configuración de Gráficas Vinculadas (Linked X-Axis) con Cursor y Glosario en Vivo
ImPlot permite enlazar el eje horizontal de múltiples gráficos mediante `ImPlot::LinkNextPlotLimits`:

```cpp
#include "implot.h"
#include <string>
#include <vector>

struct LapTelemetryBuffers {
    std::vector<float> distanceMeters;
    std::vector<float> speedKmh;
    std::vector<float> throttlePct;
    std::vector<float> brakePct;
    std::vector<float> steerAngleDeg;
    std::vector<float> deltaToGhostSec;
    std::vector<float> absActive; // 0.0f o 1.0f
};

// Renderizado de la suite principal sincronizada con cursor interactivo
void RenderSynchronizedTelemetry(const LapTelemetryBuffers& run, const LapTelemetryBuffers& ghost) {
    static ImPlotRect sharedLimits;
    static double cursorDistX = -1.0;
    float totalLapDistance = run.distanceMeters.empty() ? 4000.0f : run.distanceMeters.back();

    ImVec2 plotSize(-1, 160);

    // 1. Gráfico de Velocidad y Delta Time
    ImPlot::LinkNextPlotLimits(&sharedLimits.X.Min, &sharedLimits.X.Max, nullptr, nullptr);
    if (ImPlot::BeginPlot("##SpeedAndDelta", plotSize, ImPlotFlags_NoTitle)) {
        ImPlot::SetupAxes("Distancia (m)", "Velocidad (km/h)", 0, ImPlotAxisFlags_None);
        ImPlot::SetupAxisLimits(ImAxis_X1, 0, totalLapDistance, ImGuiCond_FirstUseEver);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0, 240);

        // Curva del Run actual vs Ghost
        ImPlot::SetNextLineStyle(ImVec4(0.2f, 0.8f, 1.0f, 1.0f), 2.0f);
        ImPlot::PlotLine("Run Speed", run.distanceMeters.data(), run.speedKmh.data(), (int)run.distanceMeters.size());
        
        ImPlot::SetNextLineStyle(ImVec4(1.0f, 1.0f, 1.0f, 0.6f), 1.5f);
        ImPlot::PlotLine("Ghost Speed", ghost.distanceMeters.data(), ghost.speedKmh.data(), (int)ghost.distanceMeters.size());

        // Manejo del cursor de ingeniería sincronizado
        if (ImPlot::IsPlotHovered()) {
            cursorDistX = ImPlot::GetPlotMousePos().x;
        }
        if (cursorDistX >= 0.0) {
            ImPlot::SetNextLineStyle(ImVec4(1.0f, 0.9f, 0.2f, 0.8f), 1.5f);
            ImPlot::PlotVLines("Cursor", &cursorDistX, 1);
        }

        ImPlot::EndPlot();
    }

    // 2. Gráfico de Pedales (Acelerador y Freno) con Intervención de ABS
    ImPlot::LinkNextPlotLimits(&sharedLimits.X.Min, &sharedLimits.X.Max, nullptr, nullptr);
    if (ImPlot::BeginPlot("##Pedals", plotSize, ImPlotFlags_NoTitle)) {
        ImPlot::SetupAxes("Distancia (m)", "Pedal (%)", 0, ImPlotAxisFlags_None);
        ImPlot::SetupAxisLimits(ImAxis_Y1, 0, 105);

        // Acelerador (Verde)
        ImPlot::SetNextLineStyle(ImVec4(0.1f, 0.9f, 0.2f, 1.0f), 2.0f);
        ImPlot::PlotLine("Acelerador", run.distanceMeters.data(), run.throttlePct.data(), (int)run.distanceMeters.size());

        // Freno (Rojo)
        ImPlot::SetNextLineStyle(ImVec4(0.9f, 0.1f, 0.1f, 1.0f), 2.0f);
        ImPlot::PlotLine("Freno", run.distanceMeters.data(), run.brakePct.data(), (int)run.distanceMeters.size());

        // Región sombreada cuando el ABS interviene
        ImPlot::SetNextFillStyle(ImVec4(1.0f, 0.8f, 0.0f, 0.35f));
        ImPlot::PlotShaded("ABS Activo", run.distanceMeters.data(), run.absActive.data(), (int)run.distanceMeters.size());

        if (cursorDistX >= 0.0) {
            ImPlot::SetNextLineStyle(ImVec4(1.0f, 0.9f, 0.2f, 0.8f), 1.5f);
            ImPlot::PlotVLines("Cursor", &cursorDistX, 1);
        }

        ImPlot::EndPlot();
    }
}
```

---

## 3. Motor de Interpretación Automática de Gráficas para el Piloto

Para que el piloto comprenda de inmediato lo que está observando y actúe como su propio ingeniero de pista, el sistema evalúa heurísticas directas sobre las curvas de datos y presenta **paneles de diagnóstico en lenguaje natural**.

### A. Diagnóstico de la Traza de Freno y Velocidad Mínima (Apex Speed)
* **Heurística:** Evaluar la forma de la curva de freno y la pendiente del delta en la aproximación a curva.
* **Patrones Detectados:**
  1. **Frenada en Escalón / Dos Tiempos:** El piloto frena, suelta un 30% y vuelve a frenar.
     * *Diagnóstico:* *"Frenaste con dudas o demasiado pronto. Pierdes presión inicial y desestabilizas la transferencia de peso."*
     * *Recomendación:* *"Aplica un pico inicial firme del 70-75% y suelta de forma lineal y suave (trail-braking) conforme metes volante."*
  2. **Meseta Plana al 100% con ABS Activo:** El canal de freno está saturado en el tope.
     * *Diagnóstico:* *"Dependencia excesiva del ABS. El sistema está liberando presión automáticamente, lo que alarga la frenada y sobrecalienta los neumáticos delanteros."*
     * *Recomendación:* *"Modula la fuerza entre el 65% y el 80% para mantener la frenada en el umbral óptimo de agarre."*
  3. **Caída de Velocidad Mínima en Vértice (Over-slowing):** La velocidad en el punto más lento de la curva es significativamente inferior a la del Ghost.
     * *Diagnóstico:* *"Frenaste de más antes del vértice. Entraste lento por miedo a subvirar."*
     * *Recomendación:* *"Lleva 3 a 5 km/h más de velocidad al vértice soltando el freno progresivamente para mantener el morro cargado."*

### B. Diagnóstico del Círculo de Fricción (G-G Diagram)
* **Heurística:** Analizar la distribución de puntos en los cuatro cuadrantes del diagrama.
* **Patrones Detectados:**
  1. **Hueco en las Diagonales (Falta de Trail-Braking):** Los puntos se acumulan únicamente sobre el eje vertical (frenada en recta pura) y sobre el eje horizontal (giro puro), con un vacío en las esquinas inferiores (freno + giro combinado).
     * *Diagnóstico para el piloto:* *"Estás separando completamente la frenada del giro. Sueltas el pedal antes de empezar a doblar la dirección."*
     * *Efecto en el GR86:* *"Al soltar el freno antes de tiempo, la suspensión delantera se descomprime, el morro se levanta y el coche entra en subviraje."*
     * *Cómo corregirlo:* *"Mantén un 10-15% de pedal de freno mientras inicias el giro para retener el peso sobre las ruedas directrices."*
  2. **Puntos Fuera de la Elipse Teórica con Desaceleración Lateral:** Derrapes incontrolados o bloqueos.

### C. Diagnóstico del Histograma de Velocidades de Amortiguador
* **Heurística:** Comparar la integral del área positiva (compresión / *bump*) frente al área negativa (extensión / *rebound*) en el rango de baja velocidad (\\(\pm 25\text{ mm/s}\\)).
* **Interpretación para el Piloto:**
  * Si la campana no es simétrica:
    * *Asimetría hacia compresión:* *"La suspensión delantera resiste demasiado el hundimiento. El amortiguador está duro en 'Front Bump', lo que produce rebotes en frenada y subviraje."*
    * *Asimetría hacia extensión:* *"La zaga se descomprime demasiado rápido al frenar. Falta retención en 'Rear Rebound', lo que suelta la trasera y genera sobreviraje de entrada."*

### D. Diagnóstico del Canal de Topes (Bumpstop Engagement)
* **Heurística:** Detectar si la deflexión supera el umbral `0.0 mm` durante la fase de máximo apoyo lateral.
* **Interpretación para el Piloto:**
  * *Diagnóstico:* *"Hiciste tope de suspensión delantera en el apoyo de la curva. La goma del amortiguador se comprimió al máximo."*
  * *Efecto Dinámico:* *"La suspensión se convirtió en una barra sólida, saturando instantáneamente el neumático exterior e induciendo subviraje súbito (*snap understeer*)."*
  * *Acción de Setup:* *"Reducir en el garaje el 'Bump Rubber Length' o elevar ligeramente la altura delantera."*

---

## 4. Implementación del Panel Didáctico e Interactivo en Dear ImGui

```cpp
void RenderTelemetryInterpretationCard(const TelemetryAnalysisResult& analysis) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.14f, 0.18f, 0.95f));
    ImGui::BeginChild("TelemetryInterpretation", ImVec2(-1, 180), true, ImGuiWindowFlags_None);

    ImGui::TextColored(ImVec4(0.2f, 0.8f, 1.0f, 1.0f), "ANÁLISIS DINÁMICO DEL INGENIERO DE PISTA:");
    ImGui::Separator();

    // 1. Diagnóstico de Técnica de Manejo (Driver Inputs)
    if (analysis.hasBrakePlateau) {
        ImGui::BulletText("Técnica de Frenada: Abuso de ABS detectado en metros %.0f-%.0f.", analysis.absStartDist, analysis.absEndDist);
        ImGui::TextWrapped("  -> Estás presionando el pedal al 100%%. En el GR86 esto activa el ABS continuo, recalienta la goma y estira la frenada. Modula al 70%%.");
    } else if (analysis.missingTrailBraking) {
        ImGui::BulletText("Transición Frenada-Giro: Círculo de Fricción con huecos diagonales.");
        ImGui::TextWrapped("  -> Sueltas el freno antes de girar. Mantén un 10%% de freno hasta el vértice para que el morro no se levante ni subvire.");
    } else {
        ImGui::BulletText("Técnica de Frenada: Transición y Trail-Braking óptimos.");
    }

    ImGui::Spacing();

    // 2. Diagnóstico Mecánico del Auto (Vehicle Chassis)
    if (analysis.frontBumpstopPenetrationMm > 1.0f) {
        ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "ALERTA DE SUSPENSIÓN: Contacto con Topes de Goma (+%.1f mm)", analysis.frontBumpstopPenetrationMm);
        ImGui::TextWrapped("  -> El amortiguador delantero llegó al tope de goma en pleno viraje. El auto se vuelve rígido y subvira. Reduce 2-4 mm de Bump Rubber Length.");
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}
```

---

## 5. Tooltips Contextuales de Aprendizaje (Glosario de Ingeniería al Pasar el Ratón)

Cada gráfica en el dashboard incluye un botón de ayuda contextual `(?)` que despliega tooltips formativos:

| Gráfica | Tooltip Educativo al Piloto |
| :--- | :--- |
| **Delta Time** | *"Muestra en qué metro exacto ganas o pierdes tiempo respecto a tu mejor vuelta. Una pendiente hacia arriba indica que estás perdiendo tiempo; una pendiente descendente indica que eres más rápido."* |
| **Velocidad vs Ghost** | *"Compara la velocidad de entrada, la velocidad mínima en el vértice y la velocidad de salida. Si sales con menor velocidad, penalizas toda la recta siguiente."* |
| **Círculo de Fricción** | *"Representa el 100% del agarre del neumático. Si pasas de frenar a girar sin trazar la curva exterior, no estás aprovechando la adherencia total del auto."* |
| **Histograma Amortiguador** | *"Muestra cómo absorbe el coche los movimientos del chasis. Debe formar una campana simétrica. La parte izquierda es extensión (rebound) y la derecha compresión (bump)."* |
| **Bumpstop Trace** | *"Indica cuándo el chasis se apoya sobre el elastómero de tope. Si supera 0 mm antes de salir de la curva, el morro perderá agarre bruscamente."* |

---

## 6. Guardrails de Interpretación
1. **Diferenciar Conducción de Setup:** Si el coche subvira porque el piloto aplicó acelerador antes del vértice, el diagnóstico debe señalar el error de manejo antes de sugerir ablandar barras estabilizadoras.
2. **Priorizar la Pérdida de Tiempo:** Ordenar las sugerencias por impacto cronométrico: corregir primero las curvas donde el delta subió más de 0.15 s.
3. **Lenguaje Claro y Directo:** Evitar jerga confusa sin explicar su impacto en el cronómetro y en las manos del piloto.
