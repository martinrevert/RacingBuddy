# RacingBuddy

Native **C++20 / DirectX 11** iRacing companion application engineered specifically for the **Toyota GR86**, featuring a lock-free 60 Hz telemetry pipeline, an adaptive multi-column Telemetry & Setup Workbench, transparent click-through in-car HUD overlays, and deterministic/AI trackside engineering assistance.

---

## Features

- **Lock-Free 60 Hz Core:** SPSC ring buffers and aligned atomic triple-buffered snapshots ensure zero simulation jitter or frame drops.
- **Dual Windows GUI Architecture:**
  - **Garage Telemetry Workbench (Desktop Window):** Native maximized Windows titlebar, synchronized distance-aligned telemetry plots (`ImPlot`), friction circle (G-G), damper velocity histograms, bumpstop channel, 2D track map, pedagogical diagnostics, deterministic GR86 setup matrix (respecting fixed 50.0% brake bias and front-only bump rubbers), and AI engineering terminal (local Ollama or Gemini/OpenAI/Claude).
  - **In-Car HUD Overlays (Transparent Window):** Hardware-composited (`DirectComposition` + `DWM`) click-through transparent overlays (`Delta Bar`, `Pedals & ABS`, `Coaching Card`, `PTT Indicator`) with persistent drag-and-drop layout editing.
- **Zero Pre-Bound Shortcut Conflicts:** All keyboard combos and **DirectInput8** steering wheel / button-box shortcuts start **unbound** so nothing collides with iRacing (`Alt+K` is never reserved). Configure your own controls in **Settings**.
- **Spatial Ghost & Audio Coaching:** Strict distance-based (`LapDistPct`) ghost comparison, 6 kinematic coaching events, >0.25s ABS intrusion warnings, 40 m audio cue expiration, Windows Core Audio simulator ducking, and Push-to-Talk voice queries.
- **SQLite3 WAL Persistence:** Stores track profiles, binary compressed Ghost laps (`.ibt` and Garage61 JSON import supported), setup stints, HUD overlay positions, and input bindings under `%LOCALAPPDATA%\RacingBuddy\`.

---

## Running RacingBuddy (Windows x64)

`RacingBuddy.exe` is built as a native **Windows GUI** application (`/SUBSYSTEM:WINDOWS`). Double-clicking the desktop shortcut or executable never spawns an extra console window.

### 1. Windows GUI Launch Modes

| Launch Command / Method | Behavior |
| :--- | :--- |
| `RacingBuddy.exe` *(or Desktop / Start Menu shortcut)* | Opens the **Garage Telemetry Workbench** and automatically listens for live iRacing shared memory telemetry (`--live` is enabled by default). Once connected, it automatically switches between HUD overlays on track and Garage Workbench in pit lane. |
| `RacingBuddy.exe --overlays` *(or `--hud`)* | **Direct-to-Overlays Mode:** Starts immediately with the Garage window hidden and renders only the transparent click-through **In-Car HUD Overlays** on top of iRacing. |
| `RacingBuddy.exe --offline` *(or `--no-live`)* | Opens the **Garage Telemetry Workbench** without polling iRacing shared memory (useful for pure `.ibt` / Garage61 JSON telemetry analysis). |
| `RacingBuddy.exe --log-level <level>` | Overrides the runtime async log level (`trace`, `debug`, `info`, `warn`, `error`, `critical`, `off`). Defaults to `info`. |

> **Asynchronous Disk Logs:** RacingBuddy writes non-blocking rotating logs via `spdlog` to `%LOCALAPPDATA%\RacingBuddy\logs\racingbuddy.log` (5 MB x 5 files). Default runtime severity is `INFO`, while all 6 severity levels (`trace`, `debug`, `info`, `warn`, `error`, `critical`) can be toggled anytime via `--log-level` or **Settings**.

> **Persistent Direct-to-Overlays Startup:** Inside the app, open **Settings**, enable **`Iniciar directamente en modo Overlays (HUD)`**, and RacingBuddy will launch straight into transparent HUD overlays on every future start without needing command-line flags.

### 2. CLI Diagnostics & Console Output

Even though `RacingBuddy.exe` uses the Windows GUI subsystem (so normal GUI launches have no console window), diagnostic flags automatically attach to your parent terminal (`AttachConsole`) or write to redirected pipes (`Out-String`, `>`, CI runners):

```powershell
# Show CLI options and GUI launch modes
.\RacingBuddy.exe --help | Out-String

# Print application version (SemVer)
.\RacingBuddy.exe --version | Out-String

# Verify embedded third-party library versions & runtime initialization
.\RacingBuddy.exe --self-check | Out-String
```

> **PowerShell note:** Because PowerShell treats GUI subsystem binaries asynchronously by default when stdout isn't piped, append `| Out-String` (or run from `cmd.exe`) if you want PowerShell to wait and display the CLI output inline.

Example `--self-check` output:
```text
RacingBuddy v0.1.0 (Self-Check)
  ImGui:    1.93.1 WIP
  ImPlot:   1.2 WIP
  SQLite3:  3.38.2
  zlib:     1.4.0.1-motley
  yaml-cpp: OK
  simdjson: OK
```

---

## Configuring Shortcuts & Steering Wheel Buttons

1. Click **`Settings`** in the top menu bar of the Garage Dashboard.
2. Under **`ATAJOS DE TECLADO Y VOLANTE / JOYSTICK`**, click **`Asignar`** next to any action:
   - **Alternar HUD / Dashboard**
   - **Editar Posicion Overlays HUD**
   - **Push-to-Talk (Ingeniero AI)**
3. Press any keyboard combination (`Ctrl`/`Alt`/`Shift` + key) or any button on a connected DirectInput8 steering wheel / button box (`ESC` cancels capture).
4. Preferences and overlay coordinates are saved automatically to `%LOCALAPPDATA%\RacingBuddy\settings.json` and `%LOCALAPPDATA%\RacingBuddy\hud_layout.json`.

---

## Building from Source (Git Submodules)

All third-party dependencies live in [`third_party/`](third_party/) as independent **Git submodules** (no `vcpkg` installation required):

- `third_party/imgui` (`docking` branch)
- `third_party/implot`
- `third_party/sqlite3`
- `third_party/simdjson`
- `third_party/yaml-cpp`
- `third_party/zlib`
- `third_party/Catch2`
- `third_party/irsdk`
- `third_party/spdlog`

### Prerequisites
- Visual Studio 2022 / BuildTools (`MSVC v143+`, Windows 10/11 SDK)
- CMake 3.28+ & Ninja
- NSIS 3.x *(optional, for building the Windows x64 installer)*

### Clone, Build, Test & Package

```powershell
# 1. Clone with all third-party submodules
git clone --recursive <repository-url>
cd RacingBuddy

# 2. Configure & build Release x64 (from VS x64 Developer Prompt)
cmake --preset windows-release
cmake --build --preset windows-release

# 3. Run Catch2 unit test suite (41 tests)
ctest --preset windows-release --output-on-failure

# 4. Run CLI self-check
.\build\windows-release\RacingBuddy.exe --self-check | Out-String

# 5. Generate NSIS Windows x64 installer and portable ZIP
cpack --config build\windows-release\CPackConfig.cmake -G NSIS -B dist
cpack --config build\windows-release\CPackConfig.cmake -G ZIP -D CPACK_PACKAGE_FILE_NAME=RacingBuddy-v0.1.0-win64-portable -B dist
```

### Updating a Single Third-Party Dependency

```powershell
git submodule update --remote third_party/<library>
```
