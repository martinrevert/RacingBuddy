> **Idioma / Language:** **Espanol** | [English Guide](GR86_PRESSURE_SWEEP_GUIDE.en.md)

# Guía Práctica: Barrido de Presiones (Pressure Sweep) — Toyota GR86 en iRacing

## ¿Por qué hacer un Barrido de Presiones?

En el automovilismo real, el fabricante del neumático entrega una hoja técnica con la presión en caliente y el rango de temperatura óptimos. En **iRacing**, esa hoja no se publica y, además, el Toyota GR86 no exporta sensores de presión/temperatura en vivo mientras rodás: **iRacing solo actualiza `LastHotPressure`, `LastTempsOMI` y `TreadRemaining` cuando volvés a boxes / garaje**.

Sin embargo, el archivo `.ibt` sí registra a **60 Hz en cada metro de pista** el agarre real del auto (`LatAccel`, `LongAccel`, velocidad, ángulo de dirección, `YawRate`, amortiguadores).

El **Barrido de Presiones** cruza ambos mundos: hacés 3 o 4 tandas cortas variando solo la presión en frío en condiciones idénticas, y **RacingBuddy** mide objetivamente **a qué presión en caliente tu GR86 genera el mayor agarre combinado (P95) y el mejor ritmo de vuelta limpio**. Solo necesitás hacerlo **una vez por temporada** (o si iRacing actualiza el modelo de neumáticos).

---

## Paso 1: Configurar iRacing Test Drive (Condiciones Controladas)

1. Abrí **Test Drive** con el **Toyota GR86**.
2. Elegí un circuito que conozcas bien y combine frenadas fuertes, curvas lentas y apoyos rápidos (ej. **Hockenheimring**, **Okayama Full** o **Tsukuba**).
3. En **Weather & Track State** (fundamental para no contaminar la medición):
   - Desactivá el clima dinámico y seleccioná **Static Sky / Static Weather** (temperatura de pista fija, por ejemplo `28 °C`).
   - Fijá el estado de goma de pista (por ejemplo `35–50%` de uso, sin *carry-over* de sesiones previas).
   - *Motivo:* si el asfalto varía `> 3 °C` entre tandas, RacingBuddy te mostrará una advertencia porque el agarre cambia por el asfalto y no por la presión.
4. Cargá tu setup base (el que usás normalmente) y **no modifiques ningún otro parámetro** (ni barras ARB, ni muelles, ni camber, ni alerón, ni combustible) durante todo el barrido.

---

## Paso 2: Ejecutar 3 o 4 Tandas Cortas (1 Archivo `.ibt` por Presión)

> **Regla de oro:** cada presión debe quedar grabada en su **propio archivo `.ibt`**, y **siempre debés volver al garaje (`ESC` o entrar a boxes) ANTES de cortar la grabación con `Alt + L`** para que iRacing registre las presiones y temperaturas finales del neumático.

### Tanda 1 — Presión mínima legal
1. En `Garage → Tires`, colocá las **4 ruedas al mínimo legal** permitido por el garaje (ej. `152 kPa` / `22.0 psi`).
2. Presioná **`Alt + L`** para iniciar la grabación de telemetría (verás el indicador verde `TELEM` en pantalla).
3. Salí a pista y completá **1 vuelta de salida (`outlap`) + 4 vueltas rápidas limpias** (sin incidentes `1x`, sin bloqueos fuertes de ABS y con ritmo constante).
4. Al cruzar meta en la vuelta 4, **entrá a boxes o presioná `ESC`** para volver al garaje.
5. Esperá 2 segundos en el garaje (para que iRacing actualice `LastHotPressure` y `LastTempsOMI`) y presioná **`Alt + L`** nuevamente para **cerrar** el archivo `.ibt` #1.

### Tanda 2 — `+10 kPa` (`+1.5 psi`)
1. En `Garage → Tires`, subí las 4 ruedas en frío **`+10 kPa` (`+1.5 psi`)** respecto a la Tanda 1 (ej. `162 kPa` / `23.5 psi`).
2. Presioná **`Alt + L`** (empieza un nuevo archivo `.ibt` #2).
3. Hacé **1 outlap + 4 vueltas limpias** → **`ESC` al garaje** → esperá 2 segundos → **`Alt + L`** para cerrar.

### Tanda 3 — `+20 kPa` (`+3.0 psi`)
1. Subí las 4 ruedas otros **`+10 kPa` (`+1.5 psi`)** (ej. `172 kPa` / `25.0 psi`).
2. **`Alt + L`** → **1 outlap + 4 vueltas limpias** → **`ESC` al garaje** → **`Alt + L`** para cerrar (`.ibt` #3).

### Tanda 4 *(Opcional pero recomendada)* — `+30 kPa` (`+4.5 psi`)
1. Subí otros **`+10 kPa`** (ej. `182 kPa` / `26.5 psi`).
2. **`Alt + L`** → **1 outlap + 4 vueltas limpias** → **`ESC` al garaje** → **`Alt + L`** para cerrar (`.ibt` #4).
3. Esta tanda alta suele mostrar claramente la caída de grip por sobrepresión, confirmando el pico óptimo en la gráfica.

---

## Paso 3: Cargar y Calibrar en RacingBuddy

1. Abrí **RacingBuddy** y entrá en la pestaña **Laboratorio Empirico GR86 → Barrido de Presion (.ibt)**.
2. Presioná **`Agregar .ibt al Barrido...`** y seleccioná los 3 o 4 archivos `.ibt` generados en `Documentos\iRacing\telemetry\`.
3. RacingBuddy calculará automáticamente:
   - **Agarre Combinado y Lateral P95 (G)** vs. **Presión Caliente real medida**.
   - **Mejor vuelta limpia** (descartando outlaps, primera vuelta de largada e incidentes).
   - **Forma de la corona ($\Delta T_p$)** y **Sensibilidad de dirección (`deg/G`)**.
4. La fila ganadora aparecerá resaltada en verde. Presioná:
   - **`Aplicar y Guardar Calibracion Global GR86`**: guarda esa meta en SQLite para **todos los circuitos** del GR86.
   - **`Guardar Solo para Este Circuito`**: guarda un ajuste específico para la pista probada.

---

## ¿Qué cambia en RacingBuddy una vez calibrado?

- **Con Barrido calibrado (badge VERDE `[CON BARRIDO .IBT]`):**
  - El gráfico de 4 neumáticos, el **Motor de Setup** y el **Ingeniero AI (Ollama/Gemini)** ajustan tus presiones en frío hacia la **presión en caliente de máximo grip P95** que mediste en tu barrido, igualando Izquierda/Derecha en cada eje.
- **Sin Barrido calibrado (badge ÁMBAR `[SIN BARRIDO]`):**
  - RacingBuddy **no inventa ni fuerza una presión fija arbitraria** (como 207 kPa).
  - En su lugar, iguala automáticamente **Izquierda vs Derecha en caliente por eje** apuntando al lado más eficiente (menor presión no cóncava = mayor huella efectiva) y corrige cualquier corona abombada ($\Delta T_p > +2^\circ\text{C}$) o cóncava ($\Delta T_p < -2^\circ\text{C}$).

---

## Checklist Rápido Antes de Empezar

- [ ] Static Weather / temperatura de pista fija
- [ ] Mismo setup y mismo combustible en todas las tandas
- [ ] Solo cambiar presiones en frío (`Min`, `+10 kPa`, `+20 kPa`, `+30 kPa`)
- [ ] 1 outlap + 4 vueltas limpias por tanda
- [ ] Volver al garaje (`ESC`/boxes) **antes** de apagar `Alt + L`
- [ ] Cargar los 3–4 `.ibt` en **Laboratorio Empirico GR86 → Barrido de Presion (.ibt)** y guardar calibración
