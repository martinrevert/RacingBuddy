# SKILL: Dinámica de Vehículos, Modelo de Neumáticos y Especificación Sistémica de Setup del Toyota GR86 en iRacing (v3 — Manual Oficial V2)

## 1. Visión General y Especificaciones Oficiales (`Toyota_GR86_Manual_V2.pdf`)
El **Toyota GR86 Cup** en iRacing es un deportivo de tracción trasera basado en el chasis de producción preparado por Toyota Gazoo Racing North America con caja secuencial de 6 marchas y suspensión delantera **McPherson Strut** + trasera **Double Wishbone**.

### Datos Técnicos Oficiales (Manual V2, Págs. 4–8)
* **Dimensiones:** Largo `4264 mm` (`167.9 in`), Ancho `1775 mm` (`69.9 in`), Batalla (*Wheelbase*) `2575 mm` (`106.7 in`).
* **Masas:** Peso en seco `1297 kg` (`2860 lbs`); peso húmedo con piloto `1358 kg` (`2996 lbs`).
* **Motor:** Bóxer 4 cilindros 2.4L atmosférico (`146.5 cid`), **220 bhp** (`164 kW`), **255 Nm** (`188 lb-ft`), límite de revoluciones **`7500 rpm`**.
* **Transmisión y Punto Óptimo de Cambio:** Caja secuencial de 6 velocidades (sin embrague para subir/bajar marchas) con **protección electrónica de rebaje** (*downshift protection* que ignora el comando si produciría sobrerégimen).
  * **Punto óptimo de cambio (*Upshift*):** **`7100 rpm`** (al iluminarse en rojo el último LED del tacómetro). A **`7200 rpm`** todos los LEDs parpadean en rojo indicando que ya se superó el punto óptimo.
* **Setups Oficiales Base de iRacing:** `baseline.sto`, `high_downforce.sto`, `medium_downforce.sto`, `low_downforce.sto`.
* **Dash y Caja Negra F8:** El tablero muestra `Best`, `Current Lap Delta`, `Current`, `Fuel Used`, `Predicted`, `Oil Temperature`, `Water Temperature`, `Tachometer`, `Gear`, `Speedometer`, `TC Mode`, `ABS Mode` y un **Warning Banner** superior + LEDs laterales ante presión baja de aceite/combustible o alta temperatura de agua/aceite. `ABS Setting` y `TC Setting` son ajustables en vivo desde la **caja negra F8** o controles mapeados al volante.

Dado que su potencia es moderada y la carga aerodinámica es reducida, la clave del tiempo por vuelta reside en:
1. **Conservación del momento cinético (*momentum*):** Evitar caídas innecesarias de velocidad en curva.
2. **Control sistémico de la transferencia de peso:** Administrar cabeceo (*pitch*), balanceo (*roll*) y guiñada (*yaw*) considerando el auto como un **sistema acoplado** (Barras ARB + Muelles + Alturas/Perch Offsets + Topes + Amortiguadores + Alineación + Aerodinámica).

---

## 2. Inventario Exhaustivo de las 6 Secciones Oficiales del Garaje en iRacing

El garaje oficial del Toyota GR86 se estructura en **6 secciones interdependientes**:

### Sección 1 — TIRES (Cuatro Ruedas — Pág. 10)
* **Starting Pressure (Presión en Frío Inicial):** `20.0 – 30.0 psi` (baseline `25.0 psi` / `172 kPa`). Presiones más altas reducen *rolling drag* y generación de calor pero disminuyen agarre mecánico; presiones más bajas aumentan la huella y el calor interno.
* **Last Hot Pressure (Presión en Caliente):** Meta óptima en caliente del GR86: **`30.0 psi` (`207 kPa`)**, aplicando:
  $$P_{cold\_target} = P_{cold\_actual} + (P_{hot\_target} - P_{hot\_actual})$$
* **Lectura de Temperaturas `OMI` (Izquierda) / `IMO` (Derecha) y Gradiente Lineal:**
  * En las ruedas izquierdas (`LEFT FRONT`, `LEFT REAR`) el garaje muestra **`Last temps O M I`** (*Outer, Middle, Inner*).
  * En las ruedas derechas (`RIGHT FRONT`, `RIGHT REAR`) muestra **`Last temps I M O`** (*Inner, Middle, Outer*), espejado para que el borde interior quede siempre hacia el centro del vehículo.
  * **Gradiente Lineal Ideal:** Se busca un gradiente suave a lo ancho del neumático, **ligeramente más caliente en el borde interior** debido a la caída negativa ($T_I > T_M > T_O$), con la **temperatura central ($T_M$) aproximadamente a mitad de camino entre interior y exterior** ($T_{M,\text{ideal}} = \frac{T_O + T_I}{2}$):
    * **Centro vs Bordes ($\Delta T_{presion} = T_M - \frac{T_O + T_I}{2}$):**
      * **Centro más caliente que los bordes ($\Delta T_{presion} > +2.5^\circ\text{C}$):** presión demasiado alta $\to$ **bajar presión inicial en frío**.
      * **Centro más frío que los bordes ($\Delta T_{presion} < -2.5^\circ\text{C}$):** presión demasiado baja $\to$ **subir presión inicial en frío**.
    * **Interior vs Exterior ($\Delta T_{camber} = T_I - T_O$, Regla de los `7 °C`):**
      * La parte interior ($T_I$) debe ser la más caliente, pero **la diferencia $T_I - T_O$ no debe superar los `7 °C` (`12.6 °F`)** (ventana ideal: $1.5^\circ\text{C} \le T_I - T_O \le 7.0^\circ\text{C}$).
      * Si $T_I - T_O > 7.0^\circ\text{C}$: exceso de caída negativa $\to$ quitar caída negativa (`+0.2 deg`).
      * Si $T_I - T_O < 1.5^\circ\text{C}$ o $T_O \ge T_I$: falta caída negativa $\to$ sumar caída negativa (`-0.2 deg`).
  * **Ventana Térmica Promedio ($T_{avg} = \frac{T_O + T_M + T_I}{3}$):**
    * **Rango óptimo de operación en iRacing:** **`85 °C` a `105 °C`** (`185 °F` – `221 °F`), con punto dulce de carcasa del GR86 en **`85 °C – 100 °C`**.
    * **Clasificación (Qualifying):** el agarre máximo se alcanza alrededor de **`100 °C`** (`212 °F`).
    * **Carrera / Stint Largo:** **no conviene superar los `100 °C`** (`212 °F`) para preservar la durabilidad y evitar caída térmica de ritmo.
* **Tread Remaining (`O M I` / `I M O` %):** Identifica desgaste abrasivo asimétrico por caída, convergencia o derrape excesivo.

### Sección 2 — CHASSIS > FRONT (Chasis Delantero & Barra — Pág. 11)
* **ARB Size:** `Stiff` (mayor rigidez al rolido $\to$ induce subviraje), `Soft` (menor rigidez $\to$ reduce subviraje), `Disconnected` (anula barra $\to$ mucha rotación, riesgo de balanceo excesivo en chicanes).
* **ARB Setting (`1`, `2`, `3`):** Activo en `Stiff` y `Soft`. **Valores más bajos (`1`) endurecen la barra (más subviraje)**; **valores más altos (`3`) la ablandan (menos subviraje / más rotación)**. Sin efecto si está `Disconnected`.
* **Toe-in (Convergencia Delantera Total):** Positivo = *Toe-in* (estabilidad en recta, menor temperatura delantera, respuesta inicial más lenta). Negativo = *Toe-out* (p. ej. `-6/64"` / `-2.4 mm`; agiliza *turn-in* aumentando ángulo de deriva de la rueda interior, pero reduce estabilidad recta y puede sobre-deslizar el neumático con exceso de volante).
* **Bump Rubber Length (SOLO Eje Delantero):** Elastómero no lineal sobre el vástago delantero (baseline `1.181"` / `30 mm`). **Valores mayores** contactan antes $\to$ mejor control de plataforma aero y estabilidad en curva rápida, pero reducen agarre mecánico en curva lenta y sobre pianos. **Valores menores** contactan más tarde $\to$ mayor recorrido libre y agarre mecánico.
* **Cross Weight (Lectura, objetivo `50.0%`):** Porcentaje del peso total sobre **RF + LR**. `> 50%` induce subviraje a izquierda y sobreviraje a derecha; `< 50%` induce sobreviraje a izquierda y subviraje a derecha. Mantener en **`50.0%`** ajustando `Spring Perch Offset` siempre en pares simétricos (`L+R`).
* **Nose Weight (Lectura, p. ej. `53.2%`):** Porcentaje de peso sobre el eje delantero. No es ajustable directamente; varía con el nivel de combustible. Más *Nose Weight* = más subviraje; menos *Nose Weight* = más sobreviraje.

### Sección 3 — CHASSIS > IN-CAR DIALS (Frenos & Electrónica F8 — Pág. 12)
* **Brake Pressure Bias:** **BLOQUEADO ESTRUCTURALMENTE EN `50.0%`**. Prohibido sugerir modificarlo.
* **Brake Pads:** `High Friction` (máxima mordida, difícil de modular sin activar ABS), `Medium Friction` (equilibrada), `Low Friction` (ventana de modulación y *trail-braking* muy amplia cuando hay saturación de ABS).
* **ABS Setting (`0–3`):** `3` máxima asistencia, `1` mínima asistencia, `0` desactivado. Ajustable en vivo por **F8**.
* **TC Setting (`0–3`):** `3` máxima intervención, `1` mínima intervención, `0` desactivado. En seco suele recomendarse `1` o `0` para no cortar los 220 bhp en salidas lentas.

### Sección 4 — CHASSIS > FRONT CORNERS (`LEFT FRONT` / `RIGHT FRONT` — Pág. 13)
* **Lecturas estáticas:** `Corner weight` (base LF `816 lbs`, RF `778 lbs`), `Ride height` (base `4.443 in` / `4.442 in`), `Fender height` (`23.25 in`).
* **Spring Rate:** Base `300 lbs/in` (`52.5 N/mm`). Más rígido reduce cabeceo en frenada y apoya la plataforma aero, pero resta agarre mecánico en curva lenta y pianos; más blando aumenta agarre mecánico pero incrementa cabeceo y riesgo de contacto con `Bump Rubber`.
* **Spring Perch Offset:** Base asimétrica LF `3.445"` / RF `3.622"` para compensar peso del piloto manteniendo `Cross Weight = 50.0%`.
  * **Reducir el valor (`-`):** aumenta precarga, suma peso a la esquina y **SUBE la altura (*Ride Height*)**.
  * **Aumentar el valor (`+`):** reduce precarga, quita peso y **BAJA la altura (*Ride Height*)**.
  * Ajustar siempre en pares (`LF + RF` con idéntico $\Delta$).
* **Bump Stiffness (`+` / `-` clics):** Controla compresión delantera bajo frenada. **Valores más altos (`+ clics`)** endurecen compresión $\to$ **inducen subviraje en frenada y *turn-in***. **Valores más bajos (`- clics`)** ablandan $\to$ **reducen subviraje en frenada y entrada**.
* **Rebound Stiffness (`+` / `-` clics — Convención Oficial GR86 Pág. 13):** Controla expansión delantera al acelerar.
  * **Valores más bajos (`- clics`):** hacen al amortiguador **MÁS resistente a expandirse** $\to$ **pueden inducir subviraje al acelerar**.
  * **Valores más altos (`+ clics`):** hacen al amortiguador **MENOS resistente a expandirse** $\to$ **aumentan el agarre mecánico delantero y reducen el subviraje al acelerar**.
* **Camber:** Base `-3.2 deg`. Más caída negativa incrementa fuerza lateral en curva pero reduce frenada longitudinal y acorta la vida del neumático.

### Sección 5 — CHASSIS > REAR CORNERS (`LEFT REAR` / `RIGHT REAR` — Pág. 14)
* **Lecturas estáticas:** `Corner weight` (base LR `721 lbs`, RR `681 lbs`), `Ride height` (`4.556 in`), `Fender height` (`23.47 in`).
* **Spring Rate:** Base `250 lbs/in` (`43.8 N/mm`). Más rígido reduce sensibilidad al cabeceo aero en aceleración, pero reduce agarre mecánico trasero e **induce sobreviraje**; más blando incrementa agarre mecánico y tracción (tiende a subviraje) pero puede perder estabilidad aero bajo aceleración fuerte.
* **Spring Perch Offset:** Base LR `2.874"` / RR `3.091"`. Misma regla de signo que adelante (`-` sube altura, `+` baja altura), ajustado siempre en pares `LR + RR` para preservar `Cross Weight = 50.0%`.
* **Bump Stiffness (`+` / `-` clics — Convención Oficial GR86 Pág. 14):** Controla compresión trasera bajo aceleración.
  * **Valores más altos (`+ clics`):** amortiguador más duro en compresión $\to$ **aumenta tracción al acelerar**.
  * **Valores más bajos (`- clics`):** ablandan compresión trasera $\to$ **reducen el subviraje en la fase de aceleración**.
* **Rebound Stiffness (`+` / `-` clics — Convención Oficial GR86 Pág. 14):** Controla expansión trasera bajo frenada.
  * **Valores más bajos (`- clics`):** amortiguador **MÁS resistente a expandirse** $\to$ **induce subviraje / mayor estabilidad al frenar y entrar en curva**.
  * **Valores más altos (`+ clics`):** amortiguador **MENOS resistente a expandirse** $\to$ **reduce agarre mecánico trasero e induce sobreviraje al frenar**.
* **Camber:** Más caída negativa incrementa agarre lateral trasero a costa de tracción longitudinal en recta.
* **Toe-in (Individual `LR` y `RR`):** Base `+1/64"` por rueda. Positivo (*Toe-in*) aumenta estabilidad en recta y al frenar/acelerar; negativo (*Toe-out*) vuelve la zaga propensa al trompo. **Guardrail:** Nunca usar *Rear Toe-out* (`< 0 mm`).

### Sección 6 — CHASSIS > REAR (Combustible, Barra Trasera & Alerón — Pág. 15)
* **Fuel Level:** Depósito sobre el eje trasero; vaciar combustible aumenta el `% Nose Weight` y desplaza el balance hacia **subviraje progresivo** al final de un stint largo.
* **ARB Size:** `Soft` (conectada: incrementa rigidez al rolido trasero $\to$ **induce sobreviraje**) o `Disconnected` (reduce fuertemente rigidez trasera $\to$ **induce subviraje / máxima tracción**).
* **ARB Setting (`1`, `2`, solo con `Soft`):** `1` más blanda (más subviraje/estabilidad) vs `2` más rígida (más sobreviraje/rotación).
* **Wing Setting (`5°`, `10°`, `15°`):** Valores mayores aumentan carga trasera y *drag*, desplazando el balance aero hacia atrás (**subviraje en curva media/rápida**); valores menores reducen *drag* y desplazan el balance aero hacia adelante.

---

## 3. Canales Telemétricos `.ibt` del Modelo de Neumáticos y 3 Canales Matemáticos Esenciales

iRacing restringe ciertos canales en memoria compartida en vivo para evitar exploits de control de tracción y los graba únicamente en el archivo `.ibt` al bajar del auto:
* **Carcass Temperatures (`LFtempCL`, `LFtempCM`, `LFtempCR`, y `RF`, `LR`, `RR`):** Temperatura interna de carcasa (la métrica más confiable para la ventana `85 °C – 100 °C`, sin las fluctuaciones bruscas de la superficie).
* **Surface Temperatures (`LFtempL`, `LFtempM`, `LFtempR`, y `RF`, `LR`, `RR`):** Detectan micro-deslizamientos agudos y bloqueos de frenada en entrada.
* **Hot Pressures (`LFpress`/`LFpressure`, `RFpress`, `LRpress`, `RRpress`):** En `kPa`. Cruzar presión instantánea contra `|LatAccel|` identifica la presión exacta donde el agarre lateral hace pico.
* **Wheel Speeds (`LFspeed`, `RFspeed`, `LRspeed`, `RRspeed`):** Comparadas contra `Speed` permiten calcular el *Longitudinal Slip Ratio* ($\kappa = \frac{V_{\text{wheel}} - V_{\text{ground}}}{\max(V_{\text{ground}}, 1.0)}$) en frenada y aceleración.
* **Suspension & Load (`LFshockDefl`, `LFshockVel`, etc.):** Estiman transferencia dinámica de peso, asimetría de amortiguadores y contacto con el `Front Bump Rubber`.

### Los 3 Canales Matemáticos Derivados
1. **Vehicle Slip Angle ($\beta$) y Curva de Agarre (`|LatAccel|` vs $|\beta|$):**
   $$\beta = \arctan\left(\frac{V_y}{V_x}\right)$$
   Permite identificar el ángulo $\beta$ exacto donde el neumático del GR86 alcanza su pico de G lateral y a partir del cual el agarre cae por sobre-deslizamiento.
2. **Front vs. Rear Slip Angle (Gradiente Ackermann de Subviraje/Sobreviraje $\Delta\delta_{\text{US/OS}}$):**
   $$\Delta\delta_{\text{US/OS}} = \frac{|\text{SteeringWheelAngle}|}{i_{\text{steer}}} - \left|\arctan\left(\frac{L \cdot \text{YawRate}}{V}\right)\right|$$
   Delta **positivo (`> 0°`)** = saturación delantera (**Subviraje**); delta **negativo (`< 0°`)** = deslizamiento trasero (**Sobreviraje**).
3. **Thermal Degradation Rate ($\Delta T / \Delta t$):**
   Primera derivada temporal de `LFtempCM` / `RFtempCM` filtrada en zonas de curva ($|\text{LatAccel}| > 0.5\text{ G}$). Revela exactamente en qué curva (metro de pista) y con qué inputs se están cocinando los neumáticos delanteros.

---

## 4. Dinámica Sistémica Acoplada (El Auto como un Todo) y Reglas de Validación de Vueltas

### A. Regla de Exclusión de la Primera Vuelta Lanzada No-Outlap
En grabaciones `.ibt` y tandas reales, además de descartar los *outlaps* (vueltas que pisan boxes o arrancan con cobertura incompleta), **la primera vuelta lanzada no-outlap (`isFirstLaunchLap = true`) queda excluida del cálculo de vuelta rápida (Ghost) y del ritmo de stint**, porque en largadas en movimiento o inicios de sesión puede recorrer distancias o velocidades iniciales diferentes. Sigue disponible para inspección puntual si el piloto la selecciona manualmente.

### B. Modelo Sistémico de Acoplamiento entre Secciones del Garaje
Ningún parámetro del GR86 actúa de forma aislada. Todo diagnóstico debe evaluar simultáneamente:
1. **Distribución de Rigidez al Balanceo (`% RSD Delantero` = Muelles + Barras ARB + Bump Rubber):**
   $$\text{RSD}_{\text{front}} = \frac{K_{\phi,\text{front\_springs}} + K_{\phi,\text{front\_ARB}} + K_{\phi,\text{bump\_rubber}}}{K_{\phi,\text{front\_total}} + K_{\phi,\text{rear\_springs}} + K_{\phi,\text{rear\_ARB}}} \times 100\%$$
   Un cambio en `Front ARB` se suma directamente a los cambios en `Front/Rear Spring Rate` y `Front Bump Rubber`. Si dos subsistemas empujan en la misma dirección, se debe reportar el **efecto neto acumulado** y guiar la aplicación gradual (**Paso 1 prioritario vs Paso 2 opcional**) para no sobrecorregir de subviraje a sobreviraje. Si dos subsistemas del setup base se contradicen (p. ej. `Front ARB Stiff 1` peleando contra `Rear ARB Soft 2` o muelle delantero blando apoyado sobre un tope largo), debe señalarse como **Compensación Cruzada**.
2. **Acoplamiento Estático `Spring Rate <-> Spring Perch Offset <-> Rake <-> Bumpstop Clearance`:**
   Modificar muelles altera la altura estática y el margen libre antes del `Front Bump Rubber`; el `Spring Perch Offset` (siempre en pares `L+R`) coordina altura y rake preservando `Cross Weight = 50.0%`.
3. **Evaluación Integral en Vuelta Única y en Stint:**
   En cualquier vuelta seleccionada (incluso con 1 sola vuelta cargada), el ingeniero debe auditar las **6 secciones del garaje** indicando qué funciona bien (`OK`) y qué variar, conservando además la lectura global del stint cuando existen múltiples vueltas limpias.
4. **Dossier Sistémico para LLM (Ollama / Gemini):**
   El LLM recibe la radiografía completa de las 6 secciones del setup actual, los 3 canales matemáticos derivados, las temperaturas `OMI`/`IMO` de las 4 esquinas, `% RSD`, Rake/Bumpstop y el diagnóstico Nivel 1 para entregar **síntesis causal cruzada, análisis de compromisos (*trade-offs*) y estrategia de prueba en pista** por encima del motor determinista.

---

## 5. Matriz de Síntomas de Telemetría y Acciones Deterministas (Alineada al Manual Oficial V2)

| Fase de la Curva | Síntoma Telemétrico | Diagnóstico Dinámico | Acción Prioritaria | Acción Secundaria / Sistémica |
| :--- | :--- | :--- | :--- | :--- |
| **Entrada (Braking & Turn-in)** | Gradiente Ackermann $\Delta\delta > 0$, ángulo de deriva delantero alto bajo frenada. | Subviraje en Entrada (*Entry Understeer*) | **Bajar Front Bump Stiffness (`-2 clics`)**. | Subir Rear Rebound (`+2 clics`, menor resistencia a extensión trasera) o ablandar Front ARB. |
| **Entrada (Braking & Turn-in)** | Gradiente Ackermann $\Delta\delta < 0$, guiñada brusca al frenar antes de dar gas. | Sobreviraje en Entrada (*Entry Oversteer*) | **Bajar Rear Rebound Stiffness (`-2 clics`)** (más resistente a expandirse al frenar). | Subir Rear Spring Perch Offset (`+1.0 mm L+R`, baja zaga / reduce rake) o aumentar Rear Toe-in (`+`). (*Brake Bias fijo 50.0%*). |
| **Mitad de Curva (Apoyo)** | Penetración de `Front Bump Rubber > 0.5 mm` o subviraje sostenido en apoyo ($\Delta\delta > 0$). | Subviraje en Apoyo (*Mid-Corner Push*) | Si toca tope: **Reducir Front Bump Rubber (`-3 mm`)** (+ subir Front Spring Rate / bajar Front Perch si `>2 mm`). Si no: **Ablandar Front ARB**. | Revisar `% RSD` combinado (Barras + Muelles) para no sobreacumular rotación. |
| **Mitad de Curva (Apoyo)** | Zaga suelta con volante neutro ($\Delta\delta < 0$, $YawRate$ excesivo). | Sobreviraje en Apoyo (*Mid-Corner Loose*) | **Desconectar Rear ARB** o bajar a `Soft 1`. | Ablandar Rear Spring Rate o sumar caída negativa trasera (si $T_I - T_O < 7^\circ\text{C}$). |
| **Salida (On-Throttle)** | Pérdida de tracción / patinamiento trasero ($\kappa_{\text{rear}}$ alto, $\Delta\delta < 0$). | Sobreviraje en Aceleración (*Power Oversteer*) | **Ablandar Rear Spring Rate (`-4.4 N/mm` / `-25 lbs/in`)** y **Subir Rear Bump Stiffness (`+2 clics`)** (más tracción al acelerar). | Reducir Rear ARB o ajustar `TC Setting` en F8. |
| **Salida (On-Throttle)** | Morro se abre al dar gas ($\Delta\delta > 0$). | Subviraje en Aceleración (*Push on Exit*) | **Subir Front Rebound Stiffness (`+2 clics`)** (menor resistencia a expandirse $\to$ más agarre delantero al acelerar). | **Bajar Rear Bump Stiffness (`-2 clics`)** y reducir Rear Perch Offset (`-1.0 mm L+R`, más rake). |
| **Alta Velocidad (`>125 km/h`)** | Subviraje creciente con la velocidad. | Subviraje Aerodinámico | **Reducir Rear Wing (`15° -> 10° -> 5°`)**. | Aumentar Front Perch Offset (`+1.0 mm L+R`, baja morro). |
| **Alta Velocidad (`>125 km/h`)** | Zaga nerviosa o flotante a alta velocidad. | Inestabilidad Aero Trasera | **Aumentar Rear Wing (`5° -> 10° -> 15°`)**. | Aumentar Rear Perch Offset (`+1.0 mm L+R`, baja zaga) o endurecer Rear Spring Rate. |
| **Térmico / Neumáticos (OMI/IMO)** | $T_M > \frac{T_O+T_I}{2} + 2.5^\circ\text{C}$, $T_{avg} > 100^\circ\text{C}$ en carrera, o $T_I - T_O > 7^\circ\text{C}$. | Desbalance de Presión / Caída / Sobrecalentamiento | Ajustar presión en frío hacia `30.0 psi` (`207 kPa`) y $T_M \approx \frac{T_O+T_I}{2}$; ajustar **Camber (`±0.2 deg`)** para mantener $1.5^\circ\text{C} \le T_I - T_O \le 7.0^\circ\text{C}$. | Usar $\Delta T / \Delta t$ (`LFtempCM` con $|a_y|>0.5\text{ G}$) para ubicar la curva que sobrecalienta la carcasa (`> 100 °C`). |
