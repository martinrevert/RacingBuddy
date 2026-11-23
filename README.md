# RacingBuddy

> **Language / Idioma:** **English & Espanol** — Bilingual live-selectable inside **Settings (`Espanol` / `English`)** (`settings.json`: `"language": "es" | "en"`).

Native **C++20 / DirectX 11** iRacing Companion App built specifically for the **Toyota GR86 Cup**, delivering a transparent click-through **In-Car HUD** (60 Hz), a **Garage Telemetry Workbench** (ImPlot), a **Trackside Engineer Interpretation & Glossary Engine**, a **GR86 Empirical Lab** (Tires, 4-Corner Suspension & Fuel/Variable Rake, Aerodynamics Wing Sweep, A/B Comparator), and a **Bilingual Voice + AI Engineer** (Whisper STT + Piper TTS + Ollama / Google Gemini).

---

## English Overview

### Key Capabilities
1. **In-Car HUD & Live Coaching (`WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED`):**
   - Distance-aligned Ghost delta bar (`LapDistPct`) with zero-lock SPSC 60 Hz pipeline.
   - Live Throttle/Brake traces vs Ghost, >80% brake threshold & ABS intervention alert.
   - Drag-and-drop **HUD Edit Mode** layout saved cleanly across sessions.
2. **Telemetry Workbench & Trackside Interpretation:**
   - Synchronized plots vs distance (`Speed & Delta`, `Pedals & ABS`, `Steering & Yaw Rate`, `Front Bumpstop Deflection`), linked vertical cursor, `G-G Friction Circle`, `Damper Velocity Histograms`, and `2D Track Map`.
   - Pedagogical diagnostic separating **Driver Technique** (two-stage braking, missing trail-braking, ABS over-intrusion) from **GR86 Chassis Mechanics** (front bumpstop contact) with an interactive `(?)` engineering glossary.
3. **Deterministic GR86 Setup Engine & Empirical Lab (`Laboratorio Empirico GR86`):**
   - **Tire Laboratory:** Operates in two unmistakable modes — **`NO SWEEP` (L/R Axle Equalization + OMI/IMO Crown)** without any hardcoded pressure reference, or **`WITH .IBT SWEEP`** calibrated via Test Drive pressure sweeps (`P95 Grip vs Hot Pressure`). See [Scientific Pressure Sweep Guide (EN)](docs/GR86_PRESSURE_SWEEP_GUIDE.en.md).
   - **Chassis, Roll, Suspension & Fuel/Variable Rake Lab:** Multi-stint technical aggregation (including clean, launch, in-lap, and incident laps with pitlane & crash-spike filtering) tracking fuel burn, mass loss, dynamic nose-weight drift, 4-corner damper histograms, front bumpstop clearance, and variable rake.
   - **Aerodynamics Lab & A/B Setup Comparator:** Analyzes high-speed vs low-speed Ackermann balance shift, rear aero squat, `5° / 10° / 15°` wing sweeps, and YAML diff + distance-aligned delta comparison.
4. **Full Bilingual Support (`English` / `Espanol`):**
   - Instant runtime toggle in **Settings**: switches UI panels, HUD banners, audio phrases, Whisper `-l es|en` recognition, Piper TTS language matching (with SAPI5 fallback), Empirical Labs, Setup reports, Help Glossary, and AI prompts (`Ollama` / `Google Gemini`).

---

## Resumen en Espanol

### Capacidades Principales
1. **HUD Transparente en Cabina y Coach 60 Hz:**
   - Barra de delta alineada estrictamente por distancia (`LapDistPct`), trazas comparativas de pedales vs Ghost, alerta de ABS (>80%) y tarjetas flotantes de coaching sin bloqueos en el hot path.
   - **Modo Edicion HUD** interactivo con arrastrar y soltar.
2. **Estacion de Telemetria e Interpretacion de Ingeniero de Pista:**
   - Graficas sincronizadas vs distancia, diagrama `G-G`, histogramas de amortiguador, canal matematico de topes delanteros (`Front Bump Rubber`) y mapa 2D del circuito.
   - Diagnostico didactico que separa errores de **Tecnica del Piloto** de limites de **Chasis GR86**, mas glosario `(?)` interactivo.
3. **Motor Determinista de Setup GR86 y Laboratorio Empirico:**
   - **Laboratorio de Neumaticos:** Dos modos claros — **`SIN BARRIDO` (Igualacion L/R por eje + corona OMI/IMO)** sin meta fija artificial, o **`CON BARRIDO .IBT`** tras calibrar presiones en Test Drive midiendo agarre P95 real. Ver [Guia de Barrido de Presiones GR86 (ES)](docs/GUIA_BARRIDO_PRESIONES_GR86.md).
   - **Laboratorio de Chasis, Rolido, Suspension y Rake Variable:** Analisis tecnico multi-stint (combustible, peso perdido, nose weight dinamico, histogramas de las 4 esquinas y rake variable por consumo).
   - **Laboratorio de Aerodinamia (`5° / 10° / 15°`) y Comparador A/B:** Shift de balance entre curva lenta y rapida, squat trasero y comparacion A/B alineada por distancia con diff de garaje.
4. **Internacionalizacion Completa (`Espanol` / `English`):**
   - Configurable en vivo desde **Settings**: adapta interfaz, HUD, Whisper (`-l es|en`), voces Piper (`es_*.onnx` / `en_*.onnx` con fallback SAPI5), reportes tecnicos, glosario y prompts para **Ollama / Google Gemini**.

---

## Build & Setup / Compilacion y Audio

```powershell
# Configure, build tests, run CTest, build GUI app (vcpkg manifest + MSVC 2022)
cmake --preset windows-release
cmake --build --preset windows-release --target racingbuddy_tests RacingBuddy
ctest --preset windows-release --output-on-failure
```

- **Audio / Voice Models (`assets/audio/`):** See [`assets/audio/README.txt`](assets/audio/README.txt) for `whisper-cli.exe` (`ggml-small.bin` / `ggml-base.bin` multilingual) and `piper.exe` (`es_*.onnx` / `en_*.onnx`).
- **GR86 Constraints (`AGENTS.md`):** Brake Bias locked `50.0%`, Front-only bump rubber, Cross Weight `50.0%`, Rear Toe-in >= `0.0`, Rear Wing `5° / 10° / 15°`.
