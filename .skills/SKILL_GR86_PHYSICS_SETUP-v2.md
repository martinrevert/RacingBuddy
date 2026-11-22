# SKILL: Dinámica de Vehículos y Especificación Exhaustiva de Setup del Toyota GR86 en iRacing (v2)

## 1. Visión General Técnica
El Toyota GR86 Cup en iRacing es un deportivo de tracción trasera con motor bóxer atmosférico de 2.4L (220 bhp) y suspensión delantera tipo McPherson Strut y trasera de Doble Horquilla (Double Wishbone). Su comportamiento dinámico está gobernado por una **suspensión relativamente blanda de producción**, lo que origina transferencias de masa pronunciadas en cabeceo (*pitch*), balanceo (*roll*) y guiñada (*yaw*). 

Dado que su potencia es moderada y la carga aerodinámica es reducida, la clave del tiempo por vuelta reside en:
1. **Conservación del momento cinético (*momentum*):** Evitar caídas innecesarias de velocidad en curva.
2. **Control milimétrico de la transferencia de peso:** Administrar los movimientos de masa mediante la modulación de pedales y la puesta a punto del chasis para no saturar los neumáticos delanteros.

---

## 2. Inventario Exhaustivo de Parámetros del Garaje en iRacing

A continuación se desglosa **cada variable modificable en el menú de Garage del Toyota GR86**, su naturaleza mecánica, sus unidades/rangos y la motivación física exacta para alterarla.

---

### A. NEUMÁTICOS (TIRES - CUATRO RUEDAS)

#### 1. Starting Pressure (Presión en Frío Inicial)
* **Unidades / Rango:** Medido en psi (o kPa). Típicamente configurable entre 20.0 y 30.0 psi (baseline ~25.0 psi).
* **Función Mecánica:** Determina el volumen y rigidez neumática de la carcasa antes de salir a pista. Al rodar, el rozamiento eleva la temperatura interna y la presión se incrementa (*Hot Pressure*).
* **Efecto de Aumentar Presión:**
  * Rigidiza los flancos del neumático, mejorando la inmediatez de respuesta al volante en el inicio de la maniobra (*turn-in*).
  * Reduce la resistencia al avance (*rolling drag*) en rectas largas.
  * Reduce el calentamiento excesivo de la carcasa.
  * *Compromiso:* Disminuye la huella de contacto máxima (*contact patch*) y reduce la absorción mecánica sobre baches y pianos.
* **Efecto de Reducir Presión:**
  * Incrementa la deformación de la carcasa, ampliando la huella de contacto y el agarre mecánico absoluto en curvas lentas.
  * *Compromiso:* Mayor generación de calor interno, respuesta más lenta al volante y riesgo de sobrecalentamiento en stints de más de 5 vueltas.
* **Motivación para el Motor de Setup:**
  * *Clasificación (3 vueltas):* Ajustar presiones ligeramente más bajas para alcanzar el pico óptimo de adherencia mecánica rápidamente en la vuelta 2-3.
  * *Carrera / Resistencia:* Elevar la presión inicial en 0.5 - 1.5 psi en el eje o rueda que sufra sobrecalentamiento térmico o degradación acelerada.

#### 2. Lecturas de Diagnóstico Térmico (Last Hot Pressure, Last Temps OMI, Tread Remaining)
* **Last Hot Pressure:** La meta es que las presiones en caliente se estabilicen simétricamente entre ruedas del mismo eje tras 3-5 vueltas.
* **Last Temps OMI (Outer, Middle, Inner):** 
  * $\Delta T_{presion} = T_M - \frac{T_O + T_I}{2}$: Si el centro está más caliente que los extremos ($> 2.5^\circ\text{C}$), el neumático está sobreinflado. Si los extremos están más calientes que el centro ($< -2.5^\circ\text{C}$), está subinflado.
  * $\Delta T_{camber} = T_I - T_O$: El interior debe operar aproximadamente entre 8 °C y 14 °C más caliente que el exterior en apoyos sostenidos.
* **Tread Remaining (Desgaste OMI %):** Permite cuantificar si el neumático está sufriendo desgaste abrasivo prematuro por derrape lateral excesivo o desalineación de convergencia/caída.

---

### B. IN-CAR DIALS & FRENOS (FRENOS Y AYUDAS ELECTRÓNICAS)

#### 1. Brake Pressure Bias (Reparto de Presión de Freno)
* **Estado en iRacing:** **BLOQUEADO ESTRUCTURALMENTE EN 50.0%**.
* **Motivación y Restricción para Agentes:** Es inalterable tanto en garaje como en carrera. No se puede solucionar la inestabilidad de frenada moviendo el bias atrás o adelante. La estabilización debe realizarse obligatoriamente mediante *Brake Pads*, *Front Bump Stiffness*, *Rear Rebound* o rigidez de muelles.

#### 2. Brake Pads (Compuesto de Pastillas de Freno)
* **Opciones:** `High Friction`, `Medium Friction`, `Low Friction`.
* **Función Mecánica:** Coeficiente de fricción ($\mu$) del material de fricción contra el disco.
* **Efecto de High Friction:** Proporciona la mordida inicial (*bite*) más potente y máxima deceleración con menor esfuerzo sobre el pedal. *Compromiso:* Muy sensible; induce micro-bloqueos con gran facilidad y activa constantemente el ABS en pilotos agresivos, sobrecalentando los neumáticos delanteros.
* **Efecto de Low Friction:** Menor fuerza de frenado absoluta para una misma presión de pedal, pero ofrece una ventana de modulación progresiva (*trail-braking*) extraordinariamente amplia.
* **Efecto de Medium Friction:** Configuración equilibrada recomendada como base.
* **Motivación para el Motor de Setup:** Si la telemetría revela que el piloto satura el freno activando ABS de forma continua en cada vértice, recomendar pasar de *High/Medium* a *Low Friction* para suavizar la transferencia de carga longitudinal.

#### 3. ABS Setting (Nivel de Asistencia Anti-bloqueo)
* **Opciones:** `0` (Desactivado), `1`, `2`, `3`.
* **Función Mecánica:** Frecuencia e intensidad con la que la centralita electrónica modula la presión hidráulica ante el bloqueo inminente.
* **Efecto:** El nivel 3 ofrece la mayor intrusión y estabilidad en línea recta mojada o superficies resbaladizas; el nivel 1 permite mayor deslizamiento longitudinal antes de cortar presión. El nivel 0 elimina toda asistencia.
* **Motivación para el Motor de Setup:** Para pilotos avanzados en pista seca, reducir a ABS 1 o 2 para evitar que el sistema libere excesiva presión de frenada al combinar frenada con inicio de giro.

#### 4. TC Setting (Nivel de Control de Tracción)
* **Opciones:** `0` (Desactivado), `1`, `2`, `3`.
* **Función Mecánica:** Corte electrónico de potencia mediante encendido/inyección ante la detección de patinamiento en las ruedas traseras.
* **Efecto:** Dado que el GR86 posee 220 bhp atmosféricos, los niveles 2 y 3 suelen cortar potencia de manera intrusiva y restar aceleración crucial a la salida de curvas lentas.
* **Motivación para el Motor de Setup:** En pista seca, recomendar TC 1 o TC 0 para maximizar la tracción y permitir un leve deslizamiento que ayude a redondear la salida de la curva sin cortes de motor.

---

### C. SUSPENSIÓN Y AMORTIGUACIÓN (DELANTERA Y TRASERA)

#### 1. Spring Rate (Constante o Dureza de Muelles)
* **Rango:** Ajustable en escalones discretos (e.g. 300 lbs/in delante, 250 lbs/in detrás; medible en N/mm o lbs/in).
* **Función Mecánica:** Resistencia elástica a la compresión ante la carga estática y dinámica.
* **Eje Delantero:**
  * *Más Rígido (Stiffer):* Reduce el hundimiento del morro (*pitch*) bajo frenada fuerte y estabiliza la plataforma aerodinámica. *Compromiso:* Disminuye la adherencia mecánica del eje delantero, induciendo subviraje en curva lenta y empeorando la absorción sobre pianos.
  * *Más Blando (Softer):* Permite mayor compresión delantera, aumentando el agarre mecánico en curvas lentas. *Compromiso:* Mayor cabeceo y oscilaciones dinámicas.
* **Eje Trasero:**
  * *Más Rígido (Stiffer):* Reduce el aplastamiento trasero en aceleración y combate el subviraje en aceleración, aumentando la rotación (*sobreviraje*). *Compromiso:* Tracción más delicada sobre firme bacheado o pianos de salida.
  * *Más Blando (Softer):* Maximiza el agarre mecánico y la tracción en aceleración a la salida de curvas lentas, a expensas de inducir subviraje en aceleración (*push understeer*).

#### 2. Bump Stiffness (Compresión de Amortiguador - Clics)
* **Rango:** Ajustable por clics discretos (`-X clicks` a `+X clicks`).
* **Función Mecánica:** Resistencia hidráulica del amortiguador mientras el vástago se introduce en el cuerpo (amortigua la velocidad de compresión).
* **Front Bump Stiffness:**
  * *Más Rígido (+ clics):* Frena la velocidad de transferencia de carga al morro durante la aplicación inicial del freno. Aumenta la estabilidad en frenada recta pero genera **subviraje en la entrada (*turn-in*)**.
  * *Más Blando (- clics):* Permite que el morro baje con mayor rapidez, cargando peso sobre los neumáticos directrices de inmediato y **eliminando el subviraje de entrada**.
* **Rear Bump Stiffness:**
  * *Más Rígido (+ clics):* Controla la compresión de la zaga en aceleración. Aumenta la respuesta de aceleración inicial pero puede restar tracción si el eje trasero rebota.
  * *Más Blando (- clics):* Permite que la zaga se asiente suavemente en tracción, mejorando el agarre longitudinal al abrir gas.

#### 3. Rebound Stiffness (Extensión de Amortiguador - Clics)
* **Rango:** Ajustable por clics discretos (`-X clicks` a `+X clicks`).
* **Función Mecánica:** Resistencia hidráulica del amortiguador mientras el vástago sale del cuerpo (amortigua la velocidad a la que el muelle se descomprime).
* **Front Rebound Stiffness:**
  * *Más Rígido (+ clics):* Retiene el morro abajo durante la fase de aceleración inicial (impide que el muelle delantero se descomprima rápidamente). Ayuda a mantener carga en los neumáticos delanteros al acelerar, combatiendo el subviraje de salida.
  * *Más Blando (- clics):* Permite que el morro suba rápidamente al soltar freno y dar gas, transfiriendo carga rápidamente hacia el eje trasero.
* **Rear Rebound Stiffness:**
  * *Más Rígido (+ clics):* Impide que la trasera se levante descontroladamente bajo frenadas intensas. Mantiene la zaga más asentada y pegada al suelo, **reduciendo el sobreviraje en frenada de entrada**.
  * *Más Blando (- clics):* Permite que el eje trasero se descomprima rápidamente al frenar, descargando las ruedas traseras e **induciendo sobreviraje de entrada** para ayudar a rotar el coche hacia el vértice.

#### 4. Spring Perch Offset (Desplazamiento del Asiento del Muelle / Alturas)
* **Unidades:** Pulgadas o milímetros de desplazamiento en la rosca del amortiguador.
* **Función Mecánica:** Modifica la precarga estática del muelle y la altura libre del chasis (*Ride Height*).
* **Dinámica de Alturas y Rake:**
  * Reducir el valor del *offset* expande el conjunto (eleva la altura en esa esquina).
  * Aumentar el valor del *offset* comprime el conjunto (baja la altura en esa esquina).
  * **Rake Positivo (Morro bajo, zaga alta):** Desplaza el centro de masas hacia adelante, aumentando el agarre delantero en curva y favoreciendo la rotación general (*menos subviraje*).
  * **Rake Negativo o Nivelado:** Asienta la zaga, aportando estabilidad en frenada y mayor tracción.
* **Regla Crítica:** Para circuitos de carretera (*road courses*), el *Spring Perch Offset* debe ajustarse en pares simétricos (ambas ruedas del mismo eje) para mantener el **Cross Weight exactamente en el 50.0%**.

#### 5. Bump Rubber Length (Longitud de Topes de Suspensión Delanteros)
* **Ubicación:** Solo disponible y ajustable en la suspensión delantera del GR86.
* **Función Mecánica:** Longitud de los elastómeros progresivos colocados sobre el vástago del amortiguador. Actúan como muelles secundarios con una curva de rigidez no lineal extremadamente alta.
* **Efecto de Mayor Longitud:**
  * El vástago contacta antes con la goma, deteniendo prematuramente el recorrido de suspensión.
  * Proporciona un control excelente de la plataforma aerodinámica y estabilidad en curvas rápidas y peraltadas.
  * *Compromiso Severo:* Al golpear la goma en mitad de una curva lenta/media, la rigidez delantera se dispara súbitamente, saturando el neumático y causando un **subviraje violento en apoyo**, además de un comportamiento brusco al atacar bordillos.
* **Efecto de Menor Longitud:**
  * Permite mayor recorrido libre del muelle antes del contacto, maximizando la absorción mecánica y el agarre en curvas lentas y pianos.

---

### D. BARRAS ESTABILIZADORAS (ANTI-ROLL BARS - ARB)

#### 1. Front ARB (Barra Delantera)
* **Opciones de Tamaño (Size):** `Stiff`, `Soft`, `Disconnected`.
* **Opciones de Ajuste (Setting):** `1`, `2`, `3`.
* **Función Mecánica:** Transfiere carga lateralmente entre las ruedas del eje delantero durante el balanceo de la carrocería.
* **Efectos:**
  * Tamaño `Stiff`: Máxima rigidez al balanceo delantero; reduce el rolido de la carrocería pero quita agarre al tren delantero, provocando **subviraje en el vértice de curva**.
  * Tamaño `Soft`: Permite mayor balanceo delantero, otorgando más agarre mecánico a las ruedas delanteras y facilitando el giro.
  * `Disconnected`: Anula la barra por completo; genera un balanceo excesivo que puede desestabilizar el chasis en cambios de apoyo rápidos (chicanes).
  * *Setting numérico:* Valores bajos (1) endurecen la barra (más subviraje); valores altos (3) la ablandan (más rotación).

#### 2. Rear ARB (Barra Trasera)
* **Opciones de Tamaño (Size):** `Soft` (Conectada) o `Disconnected`.
* **Opciones de Ajuste (Setting):** `1` o `2` (activo únicamente cuando está en `Soft`).
* **Función Mecánica:** Modula la rigidez al balanceo del eje posterior.
* **Efectos:**
  * `Disconnected`: El eje trasero trabaja sin conexión lateral de barra; aporta la máxima tracción longitudinal y elimina el sobreviraje súbito (óptimo en lluvia o circuitos bacheados).
  * `Soft` (Conectada): Incrementa la rigidez del tren trasero, obligando a las ruedas motrices a transferir carga lateralmente y provocando **rotación y sobreviraje en mitad y salida de curva**.
  * *Setting numérico:* `Setting 1` es más suave (menor rotación); `Setting 2` es más rígido (mayor rotación y vivacidad en la zaga).

---

### E. ALINEACIÓN (ALIGNMENT)

#### 1. Front Camber (Caída Delantera)
* **Rango:** Valores negativos (e.g. -3.0° a -3.5°).
* **Función Mecánica:** Inclinación hacia adentro de la parte superior del neumático respecto al chasis.
* **Efecto:** Compensa el ángulo de caída inducido por el balanceo de la suspensión McPherson en curva. Más caída negativa incrementa el agarre lateral en mitad de curva (*mid-corner*). *Compromiso:* Disminuye la huella de neumático en línea recta, reduciendo la eficacia de la frenada y sobrecalentando el hombro interior del neumático.

#### 2. Rear Camber (Caída Trasera)
* **Rango:** Valores negativos (e.g. -2.5° a -3.2°).
* **Función Mecánica:** Maximiza la huella en curvas largas de apoyo.
* **Efecto:** Más caída negativa asienta la zaga en apoyos laterales fuertes. *Compromiso:* Reduce la tracción longitudinal en aceleración recta y puede generar desgaste irregular prematuro.

#### 3. Front Toe-in (Convergencia Delantera)
* **Rango:** Positivo (Toe-in / Convergencia) o Negativo (Toe-out / Divergencia).
* **Efecto de Toe-out (-):** Ruedas abiertas por delante. Crea un ángulo de deriva instantáneo en la rueda interior al iniciar el giro, generando una **respuesta de dirección y entrada en curva (*turn-in*) inmediata**. *Compromiso:* Menor estabilidad en rectas de alta velocidad y mayor arrastre (*drag*).
* **Efecto de Toe-in (+):** Ruedas cerradas. Gran estabilidad en frenada recta pero respuesta de giro inicial lenta y pesada.

#### 4. Rear Toe-in (Convergencia Trasera)
* **Rango:** Positivo (Toe-in / Convergencia) o Negativo (Toe-out / Divergencia).
* **Efecto de Toe-in (+):** Ruedas traseras orientadas hacia el centro. Fundamentales para mantener la zaga estable y asentada al frenar y acelerar. Reduce drásticamente el sobreviraje.
* **Efecto de Toe-out (-):** Ruedas traseras abiertas hacia afuera. Hace que el coche sea extremadamente sensible a la rotación, pero eleva enormemente el riesgo de trompos incontrolables. *Regla de guardrail:* **Nunca utilizar Toe-out en el eje trasero en el Toyota GR86**.

---

### F. AERODINÁMICA Y COMBUSTIBLE

#### 1. Rear Wing Setting (Alerón Trasero)
* **Opciones:** Discretas en `5°`, `10°`, `15°`.
* **Función Mecánica:** Ángulo de ataque del plano aerodinámico trasero.
* **Efectos:**
  * `5°`: Mínima resistencia al avance (*drag*) y menor carga vertical trasera. Desplaza el balance aerodinámico hacia el morro. Indispensable en circuitos de velocidad punta extrema (Spa, Monza).
  * `10°`: Compromiso medio para circuitos equilibrados (Watkins Glen, Sebring).
  * `15°`: Máxima sustentación negativa (*downforce*) trasera y máximo arrastre aerodinámico. Fija la zaga en curvas de alta velocidad (>130 km/h) e induce subviraje a alta velocidad. Recomendado en trazados técnicos de apoyo continuo (Rudskogen, Oulton Park, VIR).

#### 2. Fuel Level (Nivel de Combustible)
* **Rango:** Litros o galones hasta el límite del depósito.
* **Efecto Dinámico en el Chasis:** El depósito de combustible se encuentra ubicado sobre el eje posterior.
  * *Tanque lleno (inicio de carrera/resistencia):* Mayor masa en el eje trasero, menor porcentaje de *Nose Weight* (~53%), lo que aporta gran tracción y estabilidad inicial.
  * *Tanque vacío (final de carrera/clasificación):* La zaga pierde peso y el *Nose Weight* aumenta proporcionalmente, desplazando el equilibrio general hacia el **subviraje progresivo**.

---

## 3. Matriz de Síntomas de Telemetría y Acciones Deterministas de Setup

A continuación se define la matriz lógica con la que el motor de evaluación diagnóstica de la companion app debe vincular los canales telemétricos a los ajustes del garaje:

| Fase de la Curva | Síntoma Telemétrico | Diagnóstico Dinámico | Acción de Setup Prioritaria | Acción Secundaria / Compensatoria |
| :--- | :--- | :--- | :--- | :--- |
| **Entrada (Braking & Turn-in)** | Ángulo de deriva delantero elevado, coche no apunta al ápex mientras se suelta freno. | Subviraje en Entrada (*Entry Understeer*) | **Ablandar Front Bump Stiffness (- clics)** para acelerar transferencia de carga al morro. | Reducir Front ARB (de Stiff a Soft, o subir setting numérico). Comprobar que no haya Toe-in delantero excesivo. |
| **Entrada (Braking & Turn-in)** | Zaga inestable, guiñada rápida inesperada antes de tocar el acelerador. | Sobreviraje en Entrada (*Entry Oversteer*) | **Endurecer Rear Rebound (+ clics)** para retener la zaga asentada. | Endurecer Front ARB o aumentar ligeramente Rear Toe-in (+). |
| **Mitad de Curva (Vértice / Apex)** | Coche se abre con volante a ángulo constante y sin pedales accionados. | Subviraje en Apoyo (*Mid-Corner Push*) | **Ablandar Front ARB** (Stiff $\to$ Soft). | Si la telemetría revela contacto con topes, **reducir Bump Rubber Length**. Conectar o endurecer Rear ARB (Setting 1 $\to$ 2). |
| **Mitad de Curva (Vértice / Apex)** | Cola desliza con volante neutro; $YawRate$ supera ampliamente el valor cinemático ideal. | Sobreviraje en Apoyo (*Mid-Corner Loose*) | **Desconectar Rear ARB** o bajar a Setting 1. | Incrementar caída negativa trasera (*Rear Camber*) o aumentar Rear Toe-in (+). |
| **Salida (Corner Exit / On-Throttle)** | Pérdida de tracción al abrir gas; trompo inminente al enderezar dirección. | Sobreviraje en Aceleración (*Power Oversteer*) | **Ablandar Rear Spring Rate** (aumenta agarre mecánico trasero) o ablandar Rear Bump Stiffness. | Reducir rigidez de Rear ARB o suavizar la rampa de pedal de acelerador mediante coaching. |
| **Salida (Corner Exit / On-Throttle)** | Coche no mantiene la trayectoria cerrada al acelerar; se abre hacia el exterior. | Subviraje en Aceleración (*Push on Exit*) | **Endurecer Front Rebound (+ clics)** para evitar que el morro suba rápidamente. | Endurecer Rear Spring Rate o aumentar la altura trasera (*Rake Positivo*). |
| **Curvas Rápidas (>125 km/h)** | Subviraje creciente a medida que se incrementa la velocidad del coche. | Subviraje Aerodinámico | **Reducir ángulo de alerón trasero** (15° $\to$ 10° o 5°) para desplazar el centro aerodinámico al frente. | Bajar la altura delantera aumentando el *Spring Perch Offset* delantero. |
| **Curvas Rápidas (>125 km/h)** | Zaga nerviosa o flotante en curvas de alta velocidad (e.g. Blanchimont o The Esses). | Inestabilidad Aerodinámica Trasera | **Aumentar ángulo de alerón trasero** (5°/10° $\to$ 15°). | Endurecer muelles traseros o reducir ligeramente el Rake. |
| **Stints Largos / Resistencia** | Caída de ritmo a partir de vuelta 8-10; $T_M$ supera en $>4^\circ\text{C}$ los hombros $T_O/T_I$. | Sobrepresión Térmica en Neumáticos | **Reducir la Starting Pressure en 0.5 - 1.0 psi** en frío en las ruedas afectadas. | En ruedas delanteras con OMI desfasado ($T_I - T_O > 15^\circ\text{C}$), reducir caída negativa para estabilizar desgaste. |
