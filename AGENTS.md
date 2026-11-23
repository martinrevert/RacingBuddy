# AGENTS.md: Especificación de Negocio, Arquitectura y Reglas para Agentes de Desarrollo AI (v3.0)

## 1. Misión del Sistema y Alcance
El objetivo es desarrollar una **Companion App nativa en C++20** para iRacing, diseñada para operar a 60 Hz en sincronía estricta con la memoria compartida del simulador. La aplicación asiste al piloto y al equipo en cuatro dimensiones operativas fundamentales:
1. **Coach en Cabina en Tiempo Real (En Pista):** Alineación espacial continua por distancia ($LapDistPct$, $LapDist$) contra una vuelta de referencia (*Ghost Lap*), emitiendo alertas visuales y sonoras instantáneas de baja latencia (`BRAKE_LATE`, `BRAKE_EARLY`, `TURN_IN_LATE`, `TURN_IN_EARLY`, `THROTTLE_LATE`, `THROTTLE_EARLY`), control de intrusión de ABS y asistencia de voz bidireccional (*Push-to-Talk*).
2. **Ingeniero de Setup Determinista e Híbrido AI (En Boxes/Detenido):** Diagnóstico dinámico exhaustivo del chasis del **Toyota GR86** tras tandas controladas (mínimo 3 vueltas limpias para clasificación, o análisis de degradación térmica y consumo de combustible en stints largos de resistencia), calculando presiones objetivo en frío y modificaciones de suspensión y aerodinámica reproducibles.
3. **Estación de Telemetría Visual Estilo MoTeC (En Boxes/Detenido):** Recreación nativa de análisis de datos avanzados mediante Dear ImGui (Docking) e ImPlot (trazas sincronizadas vs distancia, diagrama G-G / Círculo de Fricción, histogramas de amortiguador, canal matemático de topes de suspensión y mapa 2D del circuito).
4. **Motor de Interpretación Analítica y Pedagógica (Trackside Engineer & Educator):** Capacidad en la app de interpretar automáticamente lo que se observa en las gráficas, traduciendo curvas y anomalías matemáticas a lenguaje comprensible para que el piloto entienda exactamente *por qué* pierde tiempo y cómo ponerse al nivel de un ingeniero de pista profesional.
5. **Persistencia Relacional Indexada por Pista:** Base de datos SQLite3 (Modo WAL) para almacenar ghosts binarios (BLOB), setups, historiales de tandas y evaluaciones de coaching asociadas a `track_id` y temperatura de pista.

---

## 2. Arquitectura de Concurrencia y Flujo de Hilos (Lock-Free)

Para garantizar cero microtirones (*jitter* o *frame drops*) tanto en el simulador como en el renderizado, el sistema se estructura en hilos independientes comunicados mediante colas circulares lock-free SPSC con alineación de caché:

```
 ┌──────────────────────────────────────────────────────────────┐
 │                      iRacing Simulator                       │
 └──────────────────────────────┬───────────────────────────────┘
                                │ Memoria Compartida (60 Hz)
                                ▼
 ┌──────────────────────────────────────────────────────────────┐
 │ 1. Hilo iRSDK Producer                                       │
 │    - Espera en 'Local\IRSDKDataValidEvent'                   │
 │    - Lectura atómica de variables y SessionInfo YAML         │
 └──────────────────────────────┬───────────────────────────────┘
                                │ SPSC RingBuffer (Zero-Alloc, 60 Hz)
                                ▼
 ┌──────────────────────────────────────────────────────────────┐
 │ 2. Hilo Central de Telemetría & Coaching                     │
 │    - Normalización e interpolación espacial (LapDistPct)     │
 │    - Comparación contra Ghost Lap en RAM                     │
 │    - Detección de eventos cinemáticos y monitoreo de ABS     │
 │    - Generación de canales matemáticos (Bumpstop, Slip Angle)│
 │    - Acumulación de muestras de tanda en buffers circulares  │
 └──────┬───────────────────────┬──────────────────────┬────────┘
        │ Eventos Coach         │ Snapshot Atómico     │ Audio Request
        ▼                       ▼                      ▼
 ┌──────────────┐       ┌──────────────┐       ┌──────────────┐
 │ 3. Hilo TTS  │       │ 4. Hilo GUI  │       │ 6. Hilo PTT  │
 │    Worker    │       │  DX11/ImGui  │       │ Voice Assist │
 │ (Prioridad/  │       │ (HUD o Modo  │       │ (Ingeniero   │
 │   Debounce)  │       │  Dashboard)  │       │  en cabina)  │
 └──────────────┘       └───────┬──────┘       └──────┬───────┘
                                │ Fin de tanda        │ Query AI
                                ▼                     ▼
                        ┌─────────────────────────────────────┐
                        │ 5. Hilo Async AI & SQLite Worker    │
                        │    - Motor Determinista de Setup    │
                        │    - Motor de Interpretación MoTeC  │
                        │    - Inferencia LLM (Local / Nube)  │
                        │    - Persistencia WAL en SQLite3    │
                        └─────────────────────────────────────┘
```

---

## 3. Lógica de Negocio: Ciclo de Vida Dual de la UI (Dual-Mode Lifecycle)

La interfaz gráfica opera bajo dos estados excluyentes determinados por la telemetría del auto:

### A. Modo Conducción / In-Car HUD (Vehículo en pista y en movimiento)
* **Condición de Activación:** `Speed > 1.0 m/s` Y `IsInPitLane == false`.
* **Comportamiento de la Ventana:**
  * Estilos Win32: `WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED`.
  * Click-through total habilitado (el mouse atraviesa hacia la simulación sin interferir).
  * Fondo transparente absoluto vía `DwmExtendFrameIntoClientArea` y limpieza de backbuffer en `(0, 0, 0, 0)` con alpha blending premultiplicado.
* **Componentes Renderizados en Pantalla:**
  1. *Barra Dinámica de Delta:* Diferencial en segundos contra el Ghost (+/-) con codificación de color (Verde = ganando tiempo; Rojo = perdiendo tiempo).
  2. *Traza Comparativa de Pedales:* Barras verticales de Freno y Acelerador del piloto superpuestas con líneas blancas que representan los inputs del Ghost.
  3. *Tarjeta Flotante de Coaching:* Alertas con temporizador y animación de desvanecimiento (*fade-out* de 1.2 s) al dispararse un evento de conducción.
  4. *Indicador de Umbral de Frenada / Alerta de ABS:* Resaltado visual cuando el pedal de freno supera el 80% o se detecta activación prolongada del ABS.
  5. *Icono de PTT Activo:* Indicador discreto en pantalla cuando el piloto mantiene presionado el botón de radio de consulta al ingeniero.

### B. Modo Detenido / Garage Telemetry Dashboard (En boxes o detenido)
* **Condición de Activación:** `Speed < 0.2 m/s` Y `IsInPitLane == true` (o comando de teclado de alternancia manual).
* **Comportamiento de la Ventana:**
  * Se retira `WS_EX_TRANSPARENT` vía `SetWindowLongPtr`, habilitando interactividad completa con mouse y teclado.
  * Se activa el espacio de trabajo acoplable (*ImGui Docking space*).
* **Espacios de Trabajo y Pestañas:**
  1. *Panel MoTeC Visual Analytics (ImPlot):* Trazas sincronizadas vs distancia, diagrama G-G, histogramas de amortiguadores, canal de topes y mapa 2D.
  2. *Panel Pedagógico de Interpretación de Gráficas:* Explicación guiada en lenguaje natural de cada gráfica visualizada (identificando curvas de dos tiempos, abuso de ABS, huecos de trail-braking y topes de amortiguador).
  3. *Panel de Recomendaciones de Setup del Toyota GR86:* Diagnóstico de balance por fases de curva y cálculo automático de presiones en frío.
  4. *Terminal de Consulta AI:* Chat interactivo con el ingeniero de pista virtual (soporte local vía Ollama/ONNX o remoto vía Claude/OpenAI/Gemini).
  5. *Gestor de Circuito y Pista:* Selector de vueltas Ghost guardadas, exportación/importación y guardado de configuraciones.

---

## 4. Reglas del Motor de Coaching y Sistema de Referencia (Ghost)

### A. Estrategia de Inicialización del Ghost (Bootstrapping)
Para operar sin exigir configuraciones manuales previas:
1. **Auto-Bootstrap por Primera Vuelta Limpia:** La primera vuelta completada en la sesión sin incidentes (`IncidentCount == 0`) y con tiempo representativo se establece automáticamente como el Ghost activo en memoria.
2. **Actualización Automática:** Si en la misma sesión el piloto marca una vuelta válida más rápida que el Ghost actual, el sistema actualiza el Ghost en memoria de manera inmediata y fluida.
3. **Carga desde Base de Datos:** Al conectarse a una pista (`WeekendInfo:TrackID`), la app consulta SQLite buscando la mejor vuelta registrada históricamente para ese circuito y auto.
4. **Importación de Telemetría Externa:** Capacidad de parsear e importar archivos `.ibt` oficiales de iRacing o archivos JSON de telemetría de Garage61.

### B. Alineación Espacial Estricta por Distancia
* **Prohibición:** Queda prohibida la comparación de eventos o cálculo de deltas por tiempo transcurrido desde el inicio de la vuelta.
* **Algoritmo:** La referencia es la distancia métrica (`LapDist`) o el porcentaje de vuelta (`LapDistPct`). Para cualquier muestra actual $t$, se busca el intervalo en el Ghost $[s_k, s_{k+1}]$ tal que $s_k \le LapDistPct_t < s_{k+1}$ y se interpolan linealmente velocidad, acelerador, freno y ángulo de dirección.

### C. Detección de Eventos de Conducción
* `BRAKE_EARLY`: El piloto aplica >10% de pedal cuando el punto de frenada del Ghost se encuentra a más de 6 metros por delante.
* `BRAKE_LATE`: El punto del Ghost superó el 10% de freno y el piloto se encuentra más de 5 metros por detrás sin superar el 5% de freno.
* `TURN_IN_EARLY`: El piloto inicia giro brusco ($|d\delta/dt| > \text{umbral}$) sustancialmente antes del punto de rotación del Ghost.
* `TURN_IN_LATE`: El Ghost ya está en fase de rotación y el piloto mantiene la dirección centrada, retrasando el vértice.
* `THROTTLE_EARLY`: El piloto acelera (>20%) antes del vértice, descargando el tren delantero y provocando subviraje en salida.
* `THROTTLE_LATE`: El Ghost ya superó el 40% de tracción y el piloto retrasa la aplicación del acelerador.

### D. Monitoreo de Frenada Umbral e Intrusión de ABS
* El Toyota GR86 alcanza su máxima desaceleración con una presión de pedal entre el **65% y el 80%**.
* Si el canal de freno se mantiene al 100% durante más de 0.25 s y se detecta corte del ABS (`BrakeABSActive == true` o microbloqueo de ruedas directrices):
  * Se emite evento auditivo de baja prioridad: *"Suelta freno"* o *"Regula ABS"*.
  * Se marca la zona en amarillo/rojo en el overlay de telemetría para advertir de sobrecalentamiento prematuro de neumáticos delanteros.

---

## 5. Módulo de Análisis Visual Estilo MoTeC y Motor de Interpretación

En el modo detenido, el sistema renderiza análisis gráficos equivalentes a las hojas de trabajo de MoTeC i2 Pro y añade **interpretación analítica en tiempo real**:

1. **Trazas Principales Sincronizadas vs Distancia (Eje X: Metros):**
   * Gráfico 1: `Speed` (Piloto vs Ghost en km/h) y Traza de Delta Time ($\Delta t$ en segundos).
   * Gráfico 2: Pedales superpuestos: `Throttle` (0–100%) y `Brake` (0–100%) con zona coloreada de intervención de ABS.
   * Gráfico 3: `SteeringWheelAngle` (grados) y `YawRate` (rad/s).
   * Cursores verticales enlazados entre todas las gráficas para inspección punto a punto.
2. **Diagrama G-G / Círculo de Fricción (Friction Circle):**
   * Gráfico de dispersión bidimensional: Eje X = `LatAccel` (G lateral), Eje Y = `LongAccel` (G longitudinal).
   * Dibuja la envolvente teórica de adherencia máxima para identificar pérdidas de velocidad por falta de *trail-braking*.
3. **Histogramas de Velocidad de Amortiguador (Damper Velocity Histograms):**
   * Clasificación en contenedores discretos de velocidad de suspensión (-150 mm/s a +150 mm/s) divididos en baja velocidad (<25 mm/s) y alta velocidad (>25 mm/s).
   * Evaluación de simetría de campana Gaussiana entre compresión (*bump*) y extensión (*rebound*).
4. **Canal Matemático de Contacto con Topes (Bumpstop Engagement):**
   * Traza calculada: $BumpstopDeflection = DamperPos - BumpstopGap$.
   * Áreas sombreadas en rojo indican cuándo el chasis hizo tope con la goma delantera, provocando subviraje mecánico instantáneo.
5. **Interpretación y Glosario Didáctico para el Piloto:**
   * La app evalúa las anomalías gráficas y las explica en paneles de texto claros:
     * *Diagnóstico de frenada en dos tiempos:* Explicación de pérdida de transferencia de carga.
     * *Diagnóstico de huecos en el círculo G-G:* Alerta de separación incorrecta entre frenada recta y viraje.
     * *Diagnóstico de contacto con bumpstop:* Alerta de suspensión bloqueada por tope físico y sugerencia de rebajar longitud de goma en el garaje.
     * *Tooltips formativos:* Botones `(?)` en cada gráfica con glosarios de conceptos de dinámica vehicular.

---

## 6. Motor Determinista de Setup del Toyota GR86

El motor evalúa las tandas del piloto y calcula ajustes concretos de acuerdo a las limitaciones del auto:

### Reglas Físicas y Mecánicas Inmutables:
* **Brake Bias:** Bloqueado en **50.0%** en iRacing. Cualquier mención a cambiar el reparto de frenada constituye una violación crítica.
* **Topes de Suspensión (Bump Rubbers):** Solo ajustables en el eje delantero.
* **Barras Estabilizadoras (ARB):** Delantera (`Stiff 1-3`, `Soft 1-3`, `Disconnected`), Trasera (`Soft 1-2`, `Disconnected`).
* **Alerón Trasero:** Ángulos discretos de `5°` (Spa/Monza), `10°` (equilibrado), `15°` (técnicos/alta carga).

### Criterios de Selección de Vueltas:
* **Tanda Corta (Clasificación):** Requiere un mínimo de **3 vueltas limpias** consecutivas con dispersión de tiempo menor a 1.0 s. Descarta *outlaps* y vueltas con incidentes.
* **Tanda Larga (Resistencia):** Analiza la variación térmica OMI tras 8–15 vueltas, el incremento de presiones en caliente y la pérdida de agarre trasero por vaciado de combustible (*Nose Weight drift*).

### Calculador Automático de Presión en Frío Objetivo:
Basado en la lectura de presiones finales en caliente ($P_{hot}$) tras completar el stint:
$$P_{cold\_target} = P_{cold\_actual} + (P_{hot\_target} - P_{hot\_actual})$$
Donde la presión caliente óptima para el neumático de la copa GR86 en iRacing se sitúa en **30.0 psi (207 kPa)**.

---

## 7. Módulo de Asistente de Voz y Push-to-Talk (PTT)

* **Activación por Botón:** El piloto configura un botón en el volante (detectado vía DirectInput o iRSDK).
* **Mecanismo de Consulta:** Al mantener pulsado el botón, se captura audio del micrófono y se procesa localmente con un modelo Whisper ligero (o transcripción WinRT nativa).
* **Respuestas Breves de Ingeniería:** El sistema responde mediante TTS local (Piper C++, latencia <100 ms) con mensajes concisos:
  * *Piloto:* *"¿Cómo voy en frenada curva 1?"*
  * *Ingeniero:* *"Estás frenando 8 metros tarde y activando ABS. Adelanta el punto y frena al 75%."*

---

## 8. Estructura de Directorios del Proyecto y Toolchain

El proyecto se compila con **MSVC v143 / Clang-cl** en modo **C++20** con gestión de librerías mediante **vcpkg** en modo manifiesto:

```
iracing-gr86-companion/
├── CMakeLists.txt                # Configuración global y compilación modular
├── vcpkg.json                    # Manifiesto de dependencias vcpkg
├── vcpkg-configuration.json      # Registro de dependencias
├── assets/
│   ├── fonts/                    # Fuentes TTF (Roboto, FontAwesome)
│   └── audio/                    # Modelos ONNX de Piper TTS
├── db/
│   └── migrations/               # Scripts de esquema SQLite3
├── src/
│   ├── main.cpp                  # Punto de entrada y orquestador de hilos
│   ├── core/
│   │   ├── irsdk_client.cpp      # Wrapper cliente de memoria compartida
│   │   ├── spsc_queue.hpp        # Ring Buffer Lock-Free C++20
│   │   └── atomic_snapshot.hpp   # Double-buffering de estado de telemetría
│   ├── ui/
│   │   ├── dx11_overlay.cpp      # SwapChain, ventana borderless y DWM
│   │   ├── ui_controller.cpp     # Máquina de estados (HUD vs Dashboard)
│   │   ├── hud_renderer.cpp      # Overlays en pista (Delta, Pedales, Popups)
│   │   ├── motec_views.cpp       # Visualizaciones ImPlot (G-G, Histograms, etc.)
│   │   └── interpretation_view.cpp # Panel pedagógico de diagnóstico visual
│   ├── analysis/
│   │   ├── ghost_manager.cpp     # Muestreo e interpolación por distancia
│   │   ├── coaching_engine.cpp   # Reglas deterministas de eventos
│   │   ├── telemetry_interpreter.cpp # Motor de reglas pedagógicas MoTeC
│   │   ├── setup_diagnostics.cpp # Matriz de setup del GR86
│   │   └── tire_calculator.cpp   # Cálculo de presiones en frío objetivo
│   ├── audio/
│   │   ├── tts_engine.cpp        # Wrapper de Piper C++ / WASAPI
│   │   └── audio_priority_queue.hpp # Cola con descarte por caducidad
│   ├── ai/
│   │   └── llm_advisor.cpp       # Integración con Ollama (local) o APIs remotas
│   └── db/
│       └── storage_repository.cpp# Enlace SQLite3 WAL para perfiles y ghosts
```

---

## 9. Esquema de Base de Datos Relacional (SQLite3 WAL)

```sql
-- Tabla de Circuitos
CREATE TABLE IF NOT EXISTS tracks (
    track_id INTEGER PRIMARY KEY,
    track_name TEXT NOT NULL,
    track_config TEXT,
    track_length_meters REAL NOT NULL
);

-- Tabla de Vueltas Ghost de Referencia
CREATE TABLE IF NOT EXISTS ghost_laps (
    ghost_id INTEGER PRIMARY KEY AUTOINCREMENT,
    track_id INTEGER NOT NULL,
    lap_time_seconds REAL NOT NULL,
    created_at TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    is_session_best BOOLEAN DEFAULT 0,
    telemetry_blob BLOB NOT NULL, -- Muestras comprimidas de distancia/pedales
    FOREIGN KEY(track_id) REFERENCES tracks(track_id)
);

-- Tabla de Sesiones y Tandas de Setup
CREATE TABLE IF NOT EXISTS setup_stints (
    stint_id INTEGER PRIMARY KEY AUTOINCREMENT,
    track_id INTEGER NOT NULL,
    timestamp TIMESTAMP DEFAULT CURRENT_TIMESTAMP,
    stint_type TEXT CHECK(stint_type IN ('QUALIFYING', 'RACE_STINT')),
    laps_completed INTEGER NOT NULL,
    best_lap_time REAL NOT NULL,
    setup_yaml TEXT NOT NULL,
    engine_recommendations_json TEXT NOT NULL,
    FOREIGN KEY(track_id) REFERENCES tracks(track_id)
);
```

---

## 10. Guardrails No Negociables para Agentes de Desarrollo AI

1. **Prohibición de Bloqueos en el Hot Path:** No introducir `std::mutex`, esperas activas con `Sleep()` o asignaciones de memoria en los hilos 1 y 2.
2. **Respeto Absoluto al Límite Mecánico del GR86:** Nunca sugerir modificaciones de reparto de frenada (*Brake Bias*), altura trasera directa desacoplada del perch offset, o barras estabilizadoras inexistentes.
3. **Validación de Vueltas:** No alimentar el motor de setup con datos de vueltas con incidentes (1x/2x), vueltas de salida de boxes (*outlaps*) o con tiempos atípicos (>1.0 s sobre el ritmo de la tanda).
4. **Caducidad de Mensajes de Audio:** Descartar cualquier audio generado si el vehículo ya recorrió más de 40 metros desde el punto de disparo del evento para no confundir al piloto.
5. **Diferenciación Estricta Piloto vs Auto en la Interpretación:** Si un déficit cronométrico proviene de la técnica del piloto (por ejemplo, soltar el freno antes de tiempo o pisar a fondo el ABS), la interpretación debe educar la técnica antes de sugerir un cambio de setup mecánico.
6. **Internacionalización Bilingüe Obligatoria (Español e Inglés):** Ante cualquier cambio o agregado de textos en la interfaz de usuario (UI, HUD, ImGui/ImPlot), diagnósticos y reportes de análisis, glosario/tooltips, mensajes de audio (TTS/Whisper STT), prompts o dossiers para AI (Ollama/Gemini) o documentación (`README.md`, `docs/`, `assets/audio/README.txt`), es obligatorio mantener actualizados ambos idiomas (**Español e Inglés**) mediante `src/core/i18n.hpp` (`Tr(...)` / `AppLanguage`), usando IDs estables `###` en ventanas, pestañas y gráficas para no romper el layout al alternar el idioma en **Settings**.
