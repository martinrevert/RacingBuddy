> **Idioma / Language:** [Leer en Espanol](GUIA_BARRIDO_PRESIONES_GR86.md) | **English**

# Scientific Pressure Sweep Guide — Toyota GR86 (iRacing)

When **no Pressure Sweep calibration** has been saved in **GR86 Empirical Lab**, RacingBuddy uses a **pure OMI/IMO + Left/Right Equalization heuristic without any hardcoded pressure target** — equalizing Left and Right hot tire pressures on each axle toward the more responsive/effective-grip tire while flattening crowned (`M > avg(I,O)`) or cupped (`M < avg(I,O)`) contact patches.

However, if you want to discover with physical precision the **exact hot pressure (`psi` / `kPa`)** and **carcass temperature window (`C` / `F`)** where the iRacing Toyota GR86 cup tire delivers maximum **P95 lateral & combined grip (G)** on track, perform this **4-step sweep protocol** in **Test Drive**:

---

## Step 1: Controlled Conditions in Test Drive
1. Open iRacing **Test Drive** on your reference circuit with the Toyota GR86.
2. Disable dynamic weather (**Static Sky / Constant Track Temp**): e.g. `28 C - 32 C` track temp without sun shifts, so track conditions remain nearly constant across all stints.
3. Keep **Fuel, Camber, ARBs, Springs, Bumpstops, and Rear Wing (`5 / 10 / 15 deg`) fixed**. During a pressure sweep you change **ONLY** cold pressures.
4. Make sure iRacing `.ibt` telemetry recording is enabled (**Options -> Misc -> Telemetry** or `Alt+L`).

---

## Step 2: Run 3 or 4 Stints Varying Cold Pressure
Divide your test into **3 to 4 clean runs** of **4 to 5 green laps each** (excluding the out-lap):

1. **Stint 1 (Baseline Minimum):** Set starting cold pressures on all 4 corners to the minimum legal value (`~20.0 - 22.0 psi` / `138 - 152 kPa`). Drive 4-5 clean laps at steady pace.
2. **Stint 2 (Low-Medium):** Exit to pits (`ESC`), raise all 4 cold pressures by **`+1.5 psi` (`+10 kPa`)**, reset to track with fresh tires, and run another 4-5 clean laps.
3. **Stint 3 (Medium-High):** Raise another **`+1.5 psi` (`+10 kPa`)** and run 4-5 clean laps.
4. **Stint 4 (High Check, recommended):** Raise another **`+1.5 psi` (`+10 kPa`)** so you confirm the grip roll-off beyond peak pressure.

---

## Step 3: Critical Step to Save Real End-of-Run Box Readings
- **ALWAYS enter the pit lane or hold `ESC` before ending the session.**
- Why? In iRacing, the Toyota GR86 writes final carcass OMI temps (`LastTempsOMI`) and final hot pressure (`LastHotPressure`) at the end of a stint/pit stop cleanly into the `.ibt` header & samples.
- Stop telemetry (`Alt+L`) or return cleanly to garage/UI so each `.ibt` file is flushed cleanly onto disk (`Documents/iRacing/telemetry/`).

---

## Step 4: Analyze and Calibrate in RacingBuddy
1. Open **GR86 Empirical Lab** (`Laboratorio Empirico GR86` in Spanish mode) -> **`Pressure Sweep (.ibt)`** tab.
2. Click **`Add .ibt to Sweep...`** and load the 3-4 `.ibt` files you just saved.
3. RacingBuddy automatically computes for each run:
   - **P95 Combined Grip (`sqrt(LatG^2 + LongG^2)`)** and **P95 Lateral Grip** at **60 Hz** (peak cornering capability independent of minor traffic/straight variance).
   - **Hot Pressure read at stint end** (`psi` / `kPa`) and **Front Crown `dTp = M - (I+O)/2`**.
   - **Steering Sensitivity (`deg / G`)** to spot sluggish/under-inflated sidewalls vs over-pressurized snap.
4. Click **`Apply & Save Global GR86 Calibration`** (or **`Save for This Track Only`**).
5. Instantly:
   - The mode banner switches to green: **`[ACTIVE MODE: CALIBRATED BY .IBT SWEEP]`**.
   - Both the Setup Calculator and Trackside/AI Engineer switch from L/R Equalization mode to your measured hot target and carcass thermal window.
   - To revert anytime back to **No-Sweep L/R Equalization + OMI/IMO Crown Mode**, click **`Clear Calibration`** inside the **`Tires & Stint Evolution`** tab.
