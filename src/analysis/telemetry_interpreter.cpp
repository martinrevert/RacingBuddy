#include "analysis/telemetry_interpreter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace rb {
namespace {

[[nodiscard]] float FormatDistDelta(float a, float b) noexcept {
    return std::max(0.0f, b - a);
}

void EvaluateAbsAbuseAndBrakePlateau(const LapTelemetryData& lap,
                                     const std::vector<float>& deltaCurve,
                                     TelemetryAnalysisResult& out) {
    const std::size_t n = lap.size();
    bool inPlateau = false;
    std::size_t plateauStartIdx = 0;
    float maxDurationSec = 0.0f;
    float bestStartDist = 0.0f;
    float bestEndDist = 0.0f;
    float bestDeltaJump = 0.0f;

    for (std::size_t i = 0; i < n; ++i) {
        const bool isMaxAbs = (lap.brakePct[i] >= 95.0f) && (lap.absActive[i] > 0.5f);
        if (isMaxAbs && !inPlateau) {
            inPlateau = true;
            plateauStartIdx = i;
        } else if ((!isMaxAbs || i + 1 == n) && inPlateau) {
            const std::size_t endIdx = isMaxAbs ? i : (i - 1);
            const float dur = lap.sampleTimeSec[endIdx] - lap.sampleTimeSec[plateauStartIdx];
            if (dur >= 0.25f && dur > maxDurationSec) {
                maxDurationSec = dur;
                bestStartDist = lap.lapDistMeters[plateauStartIdx];
                bestEndDist = lap.lapDistMeters[endIdx];
                if (endIdx < deltaCurve.size() && plateauStartIdx < deltaCurve.size()) {
                    bestDeltaJump = std::max(0.0f, deltaCurve[endIdx] - deltaCurve[plateauStartIdx]);
                }
            }
            inPlateau = false;
        }
    }

    if (maxDurationSec >= 0.25f) {
        out.hasBrakePlateau = true;
        out.absStartDist = bestStartDist;
        out.absEndDist = bestEndDist;

        const float lossEstimate = std::max(bestDeltaJump, 0.18f);
        char diagBuf[256];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      "Meseta de freno al 95-100%% con intervencion continua de ABS (%.2f s) entre %.0f m y %.0f m. "
                      "El ABS libera presion hidraulica, alarga la frenada y sobrecalienta los neumaticos delanteros.",
                      maxDurationSec, bestStartDist, bestEndDist);

        out.findings.push_back(TelemetryFinding{
            "ABS_PLATEAU",
            FindingCategory::DriverTechnique,
            FindingSeverity::Critical,
            "Abuso de ABS / Saturacion de Freno",
            diagBuf,
            "Modula el pedal entre 65% y 80% (umbral optimo del GR86) y considera pastillas Low/Medium Friction si persiste.",
            bestStartDist,
            bestEndDist,
            lossEstimate,
            lossEstimate > 0.15f
        });
    }
}

void EvaluateTwoStageBraking(const LapTelemetryData& lap,
                             const std::vector<float>& deltaCurve,
                             TelemetryAnalysisResult& out) {
    const std::size_t n = lap.size();
    for (std::size_t i = 5; i + 25 < n; ++i) {
        if (lap.brakePct[i] < 45.0f) continue;

        // Look ahead up to 1.5 seconds (~90 samples) for a significant dip followed by a re-application
        float minVal = lap.brakePct[i];
        std::size_t minIdx = i;
        const std::size_t windowEnd = std::min(n - 1, i + 90);
        bool foundDip = false;

        for (std::size_t j = i + 1; j < windowEnd; ++j) {
            if (lap.brakePct[j] < minVal) {
                minVal = lap.brakePct[j];
                minIdx = j;
            }
            if ((lap.brakePct[i] - minVal) >= 25.0f && minVal >= 8.0f && lap.brakePct[j] >= minVal + 20.0f) {
                foundDip = true;
                const float startD = lap.lapDistMeters[i];
                const float endD = lap.lapDistMeters[j];
                const float deltaJump = (j < deltaCurve.size()) ? std::max(0.0f, deltaCurve[j] - deltaCurve[i]) : 0.16f;
                const float lossEstimate = std::max(deltaJump, 0.16f);

                out.hasTwoStageBrake = true;
                out.twoStageBrakeDist = startD;

                char diagBuf[256];
                std::snprintf(diagBuf, sizeof(diagBuf),
                              "Frenada en dos tiempos detectada cerca de %.0f m (caida a %.0f%% y reaplicacion a %.0f%%). "
                              "Desestabiliza la transferencia de carga delantera antes del giro.",
                              startD, minVal, lap.brakePct[j]);

                out.findings.push_back(TelemetryFinding{
                    "TWO_STAGE_BRAKE",
                    FindingCategory::DriverTechnique,
                    FindingSeverity::Warning,
                    "Frenada en Escalon / Dos Tiempos",
                    diagBuf,
                    "Aplica un pico inicial firme de 70-75% y libera de forma lineal y continua (trail-braking) hacia el vertice.",
                    startD,
                    endD,
                    lossEstimate,
                    lossEstimate > 0.15f
                });
                return;
            }
            if (lap.brakePct[j] < 3.0f && minIdx > i) break;
        }
        if (foundDip) break;
    }
}

void EvaluateTrailBrakingAndFrictionCircle(const LapTelemetryData& lap,
                                           TelemetryAnalysisResult& out) {
    const std::size_t n = lap.size();
    std::size_t brakingSamples = 0;
    std::size_t corneringSamples = 0;
    std::size_t activeCornerOrBrakeSamples = 0;
    std::size_t diagonalTrailSamples = 0;

    for (std::size_t i = 0; i < n; ++i) {
        const float longG = lap.longAccelG[i];
        const float absLatG = std::fabs(lap.latAccelG[i]);
        const bool braking = lap.brakePct[i] > 10.0f || longG < -0.35f;
        const bool cornering = absLatG > 0.45f;

        if (braking) ++brakingSamples;
        if (cornering) ++corneringSamples;
        if (braking || cornering) {
            ++activeCornerOrBrakeSamples;
            if (lap.brakePct[i] >= 5.0f && longG < -0.15f && absLatG >= 0.35f) {
                ++diagonalTrailSamples;
            }
        }
    }

    const float overlapPct = SafeDivide(static_cast<float>(diagonalTrailSamples) * 100.0f,
                                        static_cast<float>(activeCornerOrBrakeSamples), 0.0f);
    out.trailBrakingOverlapPct = overlapPct;

    if (brakingSamples >= 10 && corneringSamples >= 10 && overlapPct < 4.5f) {
        out.missingTrailBraking = true;
        out.findings.push_back(TelemetryFinding{
            "MISSING_TRAIL_BRAKE",
            FindingCategory::DriverTechnique,
            FindingSeverity::Critical,
            "Hueco Diagonal en Circulo de Friccion (Sin Trail-Braking)",
            "Separas completamente la frenada recta del giro (solo un " +
                std::to_string(static_cast<int>(std::lround(overlapPct))) +
                "% de solape). Al soltar el freno antes de girar, la suspension delantera del GR86 se descomprime y provoca subviraje de entrada.",
            "Manten un 10-15% de freno mientras inicias el giro para retener carga en los neumaticos delanteros hasta el vertice.",
            0.0f,
            lap.trackLengthMeters,
            0.22f,
            true
        });
    }
}

void EvaluateEarlyThrottleOnCornerEntry(const LapTelemetryData& lap,
                                        TelemetryAnalysisResult& out) {
    const std::size_t n = lap.size();
    for (std::size_t i = 6; i + 5 < n; ++i) {
        const float steerAbs = std::fabs(lap.steerAngleDeg[i]);
        const float prevSteerAbs = std::fabs(lap.steerAngleDeg[i - 6]);
        const bool steeringIncreasing = steerAbs > prevSteerAbs + 1.5f && steerAbs > 15.0f;
        const bool throttleApplied = lap.throttlePct[i] > 25.0f;
        const bool buildingLateral = std::fabs(lap.latAccelG[i]) > 0.40f;

        if (steeringIncreasing && throttleApplied && buildingLateral && lap.brakePct[i] < 2.0f) {
            // Confirm it's not a straight/fast sweeper exit by checking steer peaks later
            float maxSteerAhead = steerAbs;
            const std::size_t lookAhead = std::min(n, i + 45);
            for (std::size_t k = i + 1; k < lookAhead; ++k) {
                maxSteerAhead = std::max(maxSteerAhead, std::fabs(lap.steerAngleDeg[k]));
            }
            if (maxSteerAhead > steerAbs + 5.0f) {
                out.hasEarlyThrottle = true;
                out.earlyThrottleDist = lap.lapDistMeters[i];
                out.findings.push_back(TelemetryFinding{
                    "EARLY_THROTTLE_DRIVER",
                    FindingCategory::DriverTechnique,
                    FindingSeverity::Warning,
                    "Acelerador Prematuro antes del Vertice (Error de Tecnica)",
                    "Aplicas >25% de acelerador mientras aun giras el volante hacia el vertice. Esto descarga el eje delantero y genera subviraje inducido por el piloto (no por el setup).",
                    "Espera a alcanzar el angulo maximo de volante (vertice) antes de abrir gas; corrige esto antes de ablandar la barra delantera.",
                    std::max(0.0f, lap.lapDistMeters[i] - 15.0f),
                    lap.lapDistMeters[i] + 35.0f,
                    0.16f,
                    true
                });
                return;
            }
        }
    }
}

void EvaluateCornerOverSlowingAgainstGhost(const LapTelemetryData& lap,
                                           const GhostManager* ghost,
                                           const std::vector<float>& deltaCurve,
                                           TelemetryAnalysisResult& out) {
    if (!ghost || !ghost->HasActiveGhost() || lap.size() < 40) return;

    const std::size_t n = lap.size();
    float worstLoss = 0.0f;
    float worstSpeedDiff = 0.0f;
    float worstDist = 0.0f;

    for (std::size_t i = 10; i + 10 < n; ++i) {
        const float v = lap.speedKmh[i];
        // Local speed minimum in a corner (<= 115 km/h)
        if (v < 115.0f && v <= lap.speedKmh[i - 3] && v <= lap.speedKmh[i + 3]) {
            const auto gs = ghost->SampleAtLapDistPct(lap.lapDistPct[i]);
            if (!gs.has_value()) continue;
            const float ghostKmh = gs->speedMs * 3.6f;
            const float speedDeficit = ghostKmh - v;
            if (speedDeficit > 4.0f && speedDeficit > worstSpeedDiff) {
                worstSpeedDiff = speedDeficit;
                worstDist = lap.lapDistMeters[i];
                const std::size_t exitIdx = std::min(n - 1, i + 40);
                worstLoss = std::max(0.15f, deltaCurve[exitIdx] - deltaCurve[i]);
            }
        }
    }

    if (worstSpeedDiff > 4.0f) {
        out.hasOverSlowing = true;
        out.overSlowingDist = worstDist;
        out.overSlowingSpeedDeltaKmh = worstSpeedDiff;

        char diagBuf[256];
        std::snprintf(diagBuf, sizeof(diagBuf),
                      "Velocidad minima en vertice %.1f km/h por debajo de la vuelta de referencia en %.0f m (over-slowing). "
                      "En el Toyota GR86 (220 bhp) perder momento cinético penaliza toda la recta siguiente.",
                      worstSpeedDiff, worstDist);

        out.findings.push_back(TelemetryFinding{
            "APEX_OVER_SLOWING",
            FindingCategory::DriverTechnique,
            FindingSeverity::Warning,
            "Caida de Velocidad Minima en Vertice",
            diagBuf,
            "Suelta el freno progresivamente antes del vertice para llevar 3-5 km/h adicionales de velocidad minima sin perder la linea.",
            std::max(0.0f, worstDist - 35.0f),
            worstDist + 45.0f,
            worstLoss,
            worstLoss > 0.15f
        });
    }
}

void EvaluateFrontBumpstops(const LapTelemetryData& lap,
                            const MathChannelsData& math,
                            const gr86::GarageSetup& setup,
                            TelemetryAnalysisResult& out) {
    out.frontBumpstopPenetrationMm = math.maxFrontBumpstopPenetrationMm;
    if (math.maxFrontBumpstopPenetrationMm <= 0.5f) return;

    float contactDist = 0.0f;
    float endDist = 0.0f;
    for (std::size_t i = 0; i < lap.size(); ++i) {
        const float pen = std::max(math.frontLeftBumpstopDeflMm[i], math.frontRightBumpstopDeflMm[i]);
        if (pen > 0.5f) {
            if (contactDist == 0.0f) contactDist = lap.lapDistMeters[i];
            endDist = lap.lapDistMeters[i];
        }
    }
    out.bumpstopContactDist = contactDist;

    char diagBuf[256];
    std::snprintf(diagBuf, sizeof(diagBuf),
                  "Contacto fisico con topes de goma delanteros (+%.1f mm sobre el recorrido libre, %.1f%% de la vuelta) cerca de %.0f m. "
                  "La rigidez delantera se dispara subitamente, saturando el neumatico exterior (snap understeer).",
                  math.maxFrontBumpstopPenetrationMm, math.bumpstopContactPctOfLap, contactDist);

    char recBuf[200];
    std::snprintf(recBuf, sizeof(recBuf),
                  "Reduce Front Bump Rubber Length en el garaje de %.1f mm a %.1f mm (-3 mm) para recuperar recorrido libre.",
                  setup.frontBumpRubberLengthMm, std::max(5.0f, setup.frontBumpRubberLengthMm - 3.0f));

    out.findings.push_back(TelemetryFinding{
        "FRONT_BUMPSTOP_HIT",
        FindingCategory::ChassisSetup,
        FindingSeverity::Critical,
        "Contacto con Topes de Suspension Delanteros",
        diagBuf,
        recBuf,
        contactDist,
        std::max(contactDist + 20.0f, endDist),
        0.19f,
        true
    });
}

void EvaluateDamperHistograms(const MathChannelsData& math, TelemetryAnalysisResult& out) {
    const float frontAsym = 0.5f * (math.damperHistograms[0].lowSpeedAsymmetryRatio +
                                    math.damperHistograms[1].lowSpeedAsymmetryRatio);
    const float rearAsym = 0.5f * (math.damperHistograms[2].lowSpeedAsymmetryRatio +
                                   math.damperHistograms[3].lowSpeedAsymmetryRatio);

    out.frontDamperAsymmetryRatio = frontAsym;
    out.rearDamperAsymmetryRatio = rearAsym;

    if (frontAsym > 0.22f) {
        out.hasDamperAsymmetry = true;
        out.findings.push_back(TelemetryFinding{
            "DAMPER_FRONT_BUMP_ASYM",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            "Asimetria de Amortiguador Delantero (Baja Velocidad)",
            "El histograma delantero muestra mayor resistencia relativa en compresion (Front Bump) frente a extension. Puede provocar subviraje inicial en frenada.",
            "Ablandar Front Bump Stiffness (-1 a -2 clics) para permitir transferencia de carga mas progresiva.",
            0.0f,
            0.0f,
            0.10f,
            false
        });
    } else if (rearAsym < -0.22f) {
        out.hasDamperAsymmetry = true;
        out.findings.push_back(TelemetryFinding{
            "DAMPER_REAR_REBOUND_ASYM",
            FindingCategory::ChassisSetup,
            FindingSeverity::Info,
            "Asimetria de Amortiguador Trasero (Extension Rapida)",
            "El eje trasero se descomprime rapido en baja velocidad respecto a compresion, descargando el tren posterior al frenar.",
            "Endurecer Rear Rebound Stiffness (+1 a +2 clics) si percibes nerviosismo en frenada de entrada.",
            0.0f,
            0.0f,
            0.10f,
            false
        });
    }
}

} // namespace

TelemetryAnalysisResult AnalyzeLapTelemetry(const LapTelemetryData& lap,
                                              const MathChannelsData& math,
                                              const gr86::GarageSetup& setup,
                                              const GhostManager* ghost) {
    TelemetryAnalysisResult out{};
    if (lap.empty()) return out;
    out.hasValidData = true;

    const std::vector<float> deltaCurve = (ghost && ghost->HasActiveGhost())
                                              ? ghost->ComputeLapDeltaCurve(lap)
                                              : std::vector<float>(lap.size(), 0.0f);

    EvaluateAbsAbuseAndBrakePlateau(lap, deltaCurve, out);
    EvaluateTwoStageBraking(lap, deltaCurve, out);
    EvaluateTrailBrakingAndFrictionCircle(lap, out);
    EvaluateEarlyThrottleOnCornerEntry(lap, out);
    EvaluateCornerOverSlowingAgainstGhost(lap, ghost, deltaCurve, out);
    EvaluateFrontBumpstops(lap, math, setup, out);
    EvaluateDamperHistograms(math, out);

    // Guardrail: Driver technique comes before chassis setup adjustments, then sorted by time impact descending.
    std::sort(out.findings.begin(), out.findings.end(), [](const TelemetryFinding& a, const TelemetryFinding& b) {
        if (a.category != b.category) {
            return a.category == FindingCategory::DriverTechnique;
        }
        if (std::fabs(a.estimatedTimeLossSec - b.estimatedTimeLossSec) > 0.01f) {
            return a.estimatedTimeLossSec > b.estimatedTimeLossSec;
        }
        return static_cast<uint8_t>(a.severity) > static_cast<uint8_t>(b.severity);
    });

    if (out.findings.empty()) {
        out.findings.push_back(TelemetryFinding{
            "CLEAN_EXECUTION",
            FindingCategory::DriverTechnique,
            FindingSeverity::Info,
            "Tecnica y Plataforma Estables",
            "Transiciones suaves de freno a giro (trail-braking consistente), sin saturacion de ABS ni contacto perjudicial con topes delanteros.",
            "Usa la comparativa de velocidad contra tu vuelta de referencia para raspar decimas en velocidad minima de vertice.",
            0.0f,
            lap.trackLengthMeters,
            0.0f,
            false
        });
    }

    (void)FormatDistDelta(0.0f, 0.0f);
    return out;
}

const std::vector<ChartGlossaryEntry>& GetTelemetryChartGlossary() noexcept {
    static const std::vector<ChartGlossaryEntry> kGlossary = {
        {
            "session_manager",
            "Gestor de Sesion, Circuito y Archivos (.ibt / Garage61)",
            "Centro de carga de telemetria real y selector de vueltas de la sesion.",
            "1) Pulsa 'Abrir .ibt...' para explorar tu carpeta Documentos\\iRacing\\telemetry y cargar una sesion grabada (recuerda activar telemetria en iRacing con Alt+L). "
            "2) Tambien puedes abrir exportaciones JSON de Garage61 o conducir en vivo para que las vueltas completadas aparezcan aqui automaticamente. "
            "3) Haz clic en cualquier vuelta de la lista inferior para recalcular graficas, diagnostico de pista y reporte de suspension.",
            "OUTLAP indica vuelta de salida de boxes; INCIDENTE indica que hubo al menos 1x (off-track o toque); LIMPIA indica vuelta valida sin incidentes. "
            "La 'Referencia Activa' muestra la mejor vuelta limpia que actua como Ghost espacial contra la cual se calculan todos los deltas de tiempo.",
            "Para validar un setup de clasificacion o carrera en el GR86 procura grabar tandas de al menos 3 vueltas limpias seguidas con el mismo combustible y neumaticos en temperatura."
        },
        {
            "workbench_overview",
            "Estacion de Telemetria Sincronizada (Telemetry Workbench)",
            "Visor nativo de canales fisicos alineados estrictamente por distancia recorrida en metros (nunca por tiempo).",
            "1) Arrastra con clic derecho o usa la rueda del mouse sobre cualquier grafica superior para hacer zoom en una frenada o curva: las 4 trazas superiores comparten el eje X en metros automaticamente. "
            "2) Haz doble clic en una grafica o pulsa 'Reset Zoom' para volver a ver la vuelta completa. "
            "3) Mueve el cursor sobre cualquier curva y observa la linea vertical amarilla sincronizada y el punto en el Mapa 2D.",
            "Las graficas superiores te muestran QUE hiciste metro a metro (Velocidad, Pedales, Volante, Topes). "
            "Las 3 inferiores resumen EL COMPORTAMIENTO GLOBAL del auto en la vuelta: adherencia combinada (Circulo G-G), trabajo hidraulico de amortiguadores (Histograma) y sectores donde ganas o pierdes tiempo (Mapa 2D).",
            "Empieza siempre mirando donde sube la curva naranja de Delta Time en Grafica 1, baja a Pedales (Grafica 2) y Volante (Grafica 3) en ese mismo metro para descubrir si el origen es frenada tardia, abuso de ABS o falta de rotacion del chasis."
        },
        {
            "delta_speed",
            "1. Delta Time y Velocidad vs Referencia",
            "Compara tu velocidad instantanea (azul) frente a tu vuelta de referencia Ghost (blanca) y grafica la diferencia acumulada de tiempo (naranja).",
            "Inspecciona donde la linea naranja de Delta sufre un salto ascendente pronunciado. Haz zoom en ese rango de metros (por ejemplo, 150 m antes y despues del vertice) o usa 'Inspeccionar Zona' desde el panel derecho.",
            "- Pendiente naranja HACIA ABAJO: estas ganando tiempo respecto al Ghost.\n"
            "- Pendiente naranja HACIA ARRIBA: estas perdiendo tiempo en ese sector.\n"
            "- Si tu curva azul cae por debajo de la blanca en el fondo de la curva (V-min mas baja), frenaste de mas o estrangulaste el vertice (over-slowing).\n"
            "- Si pierdes progresivamente en toda la recta siguiente, saliste lento de la curva anterior.",
            "El Toyota GR86 tiene 220 hp y poca carga aerodinamica: prioriza velocidad minima en vertice (momentum) y traccion limpia en la salida por encima de frenar 3 metros mas tarde."
        },
        {
            "pedals_abs",
            "2. Pedales (Acelerador / Freno) e Intervencion de ABS",
            "Superpone acelerador (verde), presion de freno (rojo) y zonas sombreadas amarillas donde intervino el ABS de iRacing.",
            "Observa la forma de las montanas rojas de freno: pico inicial firme al entrar en la frenada seguido de una rampa descendente suave (trail-braking) mientras giras hacia el vertice.",
            "- Meseta plana roja en 95-100% + sombreado amarillo ABS: estas saturando el hidraulico; el ABS suelta presion de pinza, alarga la distancia de frenado y recalienta las gomas delanteras.\n"
            "- Doble pico rojo (bajar a 20% y volver a subir): frenada en dos tiempos por calcular mal el punto de frenado.\n"
            "- Pico verde abrupto seguido de soltar acelerador en medio de la curva: gas prematuro antes del vertice.",
            "Modula el freno del GR86 entre 65% y 80% de presion maxima para lograr la maxima desaceleracion sin despertar el ABS. Si aun rozando 75% salta demasiado, evalua pastillas Medium o Low Friction en el garaje."
        },
        {
            "steering_yaw",
            "3. Angulo de Direccion y Yaw Rate",
            "Compara el angulo que aplicas con el volante (cian) frente a la velocidad angular real con que rota el chasis (violeta, Yaw Rate en rad/s).",
            "Revisa la relacion entre ambas curvas desde que sueltas el freno en la entrada hasta la mitad de la curva.",
            "- Volante muy girado (>45-60 deg) mientras el Yaw Rate se queda plano o cae: SUBVIRAJE mecanico (el tren delantero patina y el auto sigue recto).\n"
            "- Picos bruscos de Yaw Rate con poco volante o contraviraje: SOBREVIRAJE (la zaga desliza).\n"
            "- Dos o tres correcciones de volante dentro de un mismo apoyo lento indican inestabilidad de plataforma.",
            "Antes de tocar la barra delantera para corregir subviraje, comprueba en Pedales que no estes aplicando gas antes del vertice ni soltando el freno de golpe antes de girar."
        },
        {
            "bumpstop",
            "4. Canal Matematico: Contacto con Topes Delanteros (Bumpstop)",
            "Calcula la penetracion fisica de la suspension delantera sobre la goma progresiva (Bump Rubber), causa directa de subviraje brusco.",
            "Observa los picos positivos por encima de la linea horizontal de 0 mm durante frenadas fuertes o curvas rapidas con baches/compresion.",
            "- Valores por debajo de 0 mm: suspension trabajando libre sobre el muelle y el amortiguador.\n"
            "- Picos positivos (> +0.5 mm): la horquilla delantera hizo tope fisico contra la goma. En ese instante la rigidez del eje delantero se dispara abruptamente y el neumatico exterior se satura (subviraje subito).",
            "Si haces tope frecuente en plena curva o frenada, ve al garaje del GR86 y REDUCE 'Front Bump Rubber Length' (por ejemplo de 20 mm a 17 mm) o aumenta ligeramente el Front Spring Rate (recuerda que el GR86 NO tiene topes ajustables atras)."
        },
        {
            "friction_circle",
            "5A. Diagrama G-G (Circulo de Friccion)",
            "Grafica de dispersion bidimensional entre G lateral y G longitudinal que revela la eficiencia de tu trail-braking respecto al limite de agarre.",
            "Analiza la forma general de la nube de puntos azul respecto a la circunferencia gris exterior.",
            "- Un piloto avanzado llena los cuadrantes inferiores (diagonales entre -long G y +/-lat G), mostrando que combina frenada con giro (trail-braking).\n"
            "- Una forma de 'cruz +' con huecos vacios en las diagonales inferiores indica que terminas de frenar recto, sueltas el freno y recien despues giras.",
            "Aprovecha el circulo completo manteniendo 10-15% de freno hasta el vertice para cargar el eje delantero y rotar el Toyota GR86 sin arrastrar las ruedas."
        },
        {
            "damper_histogram",
            "5B. Histograma de Velocidad de Amortiguador",
            "Distribucion porcentual del tiempo que pasan los amortiguadores moviendose entre -150 mm/s (extension/rebound) y +150 mm/s (compresion/bump).",
            "Compara las barras del eje delantero (azul) con la traza trasera (naranja) y revisa la simetria en baja velocidad (entre las dos lineas amarillas de +/-25 mm/s).",
            "- Campana centrada cerca de 0 mm/s y simetrica izquierda/derecha (< +/-18%): amortiguacion equilibrada.\n"
            "- Asimetria positiva fuerte adelante (> +18%): compresion lenta demasiado dura (cuesta transferir peso al frenar o absorbe mal pianos).\n"
            "- Asimetria negativa atras (< -18%): extension trasera demasiado rapida (la zaga sube veloz al frenar y pierde estabilidad).",
            "Baja velocidad (+/-25 mm/s) controla balanceo del chasis (freno, acelerador, giro) con Bump/Rebound Stiffness. Alta velocidad (>25 mm/s) refleja baches y pianos donde mandan los muelles."
        },
        {
            "track_map",
            "5C. Mapa 2D del Circuito",
            "Reconstruccion geometrica cerrada del circuito integrando velocidad y Yaw Rate, coloreada por sectores de ganancia o perdida respecto al Ghost.",
            "Al mover el mouse sobre cualquiera de las graficas de telemetria superiores, el rombo amarillo en el Mapa 2D te situa exactamente en el punto de la pista correspondiente.",
            "- Puntos verdes: sectores donde ganas tiempo contra la vuelta de referencia.\n"
            "- Puntos rojos: curvas o rectas donde cedes tiempo al Ghost.",
            "Usa el mapa para identificar visualmente que curva exacta corresponde a una zona roja de perdida o a un pico de contacto con topes."
        },
        {
            "interpretation_panel",
            "Interpretacion del Ingeniero de Pista (Diagnostico Pedagogico)",
            "Motor analitico que traduce las anomalias matematicas de las curvas en lenguaje claro y accionable, priorizando la tecnica del piloto antes que el setup.",
            "1) Lee las tarjetas de arriba hacia abajo: siempre estan ordenadas por categoria ([PILOTO] primero, [CHASIS GR86] despues) y por impacto estimado en segundos.\n"
            "2) Pulsa 'Inspeccionar Zona' en cualquier tarjeta para hacer zoom automatico en la Estacion de Telemetria justo en los metros del problema.",
            "Si aparece una tarjeta critica de [PILOTO] (por ejemplo 'Abuso de ABS', 'Sin Trail-Braking' o 'Acelerador Prematuro'), ese error esta generando subviraje o sobrecalentamiento artificial.\n"
            "Cuando las tarjetas de [PILOTO] estan limpias pero persisten hallazgos de [CHASIS GR86], los ajustes de suspension seran realmente efectivos.",
            "Corrige primero los avisos de tecnica en cabina con el HUD activo, y solo despues aplica los ajustes de garaje sugeridos."
        },
        {
            "setup_panel",
            "Setup Toyota GR86 & Calculador de Presiones",
            "Motor determinista especifico del Toyota GR86 que evalua la tanda, calcula presiones optimas en frio y propone cambios legales de suspension.",
            "1) Revisa el encabezado para saber si la tanda tiene validacion completa (>=3 vueltas limpias sin incidentes) o analisis orientativo (1-2 vueltas / con 1x).\n"
            "2) Consulta tu setup actual leido del .ibt, los porcentajes medidos por fase y la tabla inferior de modificaciones propuestas.\n"
            "3) Opcionalmente guarda el perfil resultante en tu base SQLite local.",
            "El motor respeta estrictamente las limitaciones fisicas del GR86 en iRacing: Brake Bias fijo al 50.0%, topes ajustables SOLO en el eje delantero, Cross Weight equilibrado al 50.0%, sin Toe-out trasero (<0 mm) y aleron trasero discreto de 5, 10 o 15 grados.",
            "Aplica un cambio principal por tanda (maximo dos si son de distinto eje o presion de gomas) para verificar en pista que la sensacion mejora sin efectos secundarios."
        },
        {
            "setup_balance",
            "Diagnostico Determinista, Vision Sistemica (% RSD) y 6 Secciones del Garaje",
            "Evalua el auto como un sistema acoplado combinando Barras ARB, Muelles, Perch Offsets/Rake, Topes Delanteros, Amortiguadores, Alineacion, Aleron y Diales F8.",
            "1) Revisa '% RSD Delantero' (porcentaje de rigidez al rolido delante vs atras sumando Barras + Muelles + Topes) y la Matriz Sistemica por Fase para comprobar que no se sobreacumule subviraje o sobreviraje.\n"
            "2) Revisa los 3 canales matematicos empiricos (Beta optimo vs Pico G, Gradiente Ackermann +Sub/-Sob y degradacion termica dT/dt).\n"
            "3) Revisa la Auditoria de las 6 Secciones del Garaje para saber exactamente que funciona bien y que variar en esa vuelta.",
            "- Subviraje en Entrada: bajar Front Bump Stiffness (-2 clics) o subir Rear Rebound (+2 clics).\n"
            "- Sobreviraje en Entrada (Manual GR86 V2): bajar Rear Rebound (-2 clics, mayor resistencia a expandirse al frenar) y subir Rear Perch Offset (+1.0 mm L+R).\n"
            "- Sobreviraje en Salida: ablandar Rear Spring Rate y subir Rear Bump (+2 clics para traccion).\n"
            "- Subviraje en Salida: subir Front Rebound (+2 clics, menor resistencia a expandirse = mas agarre delantero) y bajar Rear Bump (-2 clics).",
            "Si el panel sistemico marca alerta de acumulacion (>12% neto en una fase), aplica primero Paso 1 (Tope/Barras/Presiones), da 3 vueltas limpias y luego aplica Paso 2 (Muelles/Amortiguadores/Perch) solo si aun falta ajuste."
        },
        {
            "setup_tires",
            "Calculador de Presion en Frio (Meta 30.0 psi) y Gradiente Lineal OMI / IMO",
            "Evalua presiones en frio hacia 30.0 psi (207 kPa), ventana termica optima de iRacing (85-105 C) y gradiente lineal de las 3 zonas OMI (izquierda) / IMO (derecha).",
            "En las ruedas izquierdas (LF/LR) se lee O M I (Exterior/Centro/Interior) y en las derechas (RF/RR) I M O (Interior/Centro/Exterior), igual que en el garaje de iRacing.",
            "- Ventana termica ideal T_avg: 85 C a 105 C (185-221 F). En clasificacion el agarre maximo llega cerca de 100 C; en carrera evita superar los 100 C para conservar vida util.\n"
            "- Gradiente lineal suave: el centro T_M debe quedar a mitad de camino entre Exterior e Interior (T_M ~= (T_O + T_I)/2). Centro mas caliente que bordes = bajar presion inicial; centro mas frio = subir presion inicial.\n"
            "- Regla de caida (7 C): la parte interior debe ser la mas caliente (T_I > T_O), pero la diferencia T_I - T_O no debe superar los 7 C.",
            "Usa siempre las temperaturas de carcasa (CL/CM/CR) y vigila la tasa dT/dt en curva (>0.5 G) para detectar que curva especifica esta cocinando tus neumaticos delanteros."
        },
        {
            "ai_terminal",
            "Ingeniero de Pista AI (Ollama Local / Google Gemini con Dossier Sistemico)",
            "Asistente de ingenieria senior que recibe el Dossier Sistemico completo (6 secciones del garaje, % RSD, 3 canales matematicos derivados, OMI/IMO y evolucion del stint) bajo Guardrail mecanico GR86.",
            "1) Elige 'Ollama (Local Loopback)' o 'Google Gemini API' (puedes cargar tu clave y modelo en Settings / panel AI).\n"
            "2) Pregunta por causas raiz cruzadas, compromisos entre curva lenta y rapida, estrategia Paso 1 vs Paso 2 o ajustes F8 (ABS/TC).",
            "Si el LLM no responde en 10 segundos, entra el Fallback Determinista Nivel 1 sin congelar la app. Toda propuesta ilegal (Brake Bias, Rear Bump Rubber, Rear Toe-out) es bloqueada automaticamente.",
            "Pidele al ingeniero AI que contraste tus metricas de Beta, Gradiente Ackermann y dT/dt para decidir si el limite actual es tecnica de conduccion o balance mecanico."
        },
        {
            "settings_panel",
            "Settings / Configuracion de Teclado, Volante, Overlays y Logs",
            "Panel de configuracion persistente en %LOCALAPPDATA%\\RacingBuddy\\settings.json sin atajos predefinidos para evitar choques con iRacing.",
            "1) Pulsa 'Asignar' junto a cada accion (Alternar HUD, Editar HUD o Push-to-Talk) y presiona tu tecla/combinacion o cualquier boton de tu volante/botonera DirectInput8.\n"
            "2) Activa 'Iniciar directamente en modo Overlays' si quieres abrir directamente los overlays transparentes sobre iRacing.\n"
            "3) Ajusta el nivel de log asincrono en disco (por defecto 'info') y las opciones de audio/ducking.",
            "Todos los atajos nacen 'Sin asignar' a proposito para nunca pisar Ctrl/Alt+K ni teclas nativas de iRacing.\n"
            "Los logs se escriben asincronamente en disco dentro de %LOCALAPPDATA%\\RacingBuddy\\logs\\racingbuddy.log sin bloquear el hilo de 60 Hz.",
            "Te recomendamos asignar botones del volante para 'Push-to-Talk' y 'Alternar HUD / Dashboard', y dejar 'Editar HUD' asignado a una combinacion de teclado comoda cuando ajustas tu layout."
        }
    };
    return kGlossary;
}

const ChartGlossaryEntry* LookupGlossaryEntry(std::string_view key) noexcept {
    for (const auto& entry : GetTelemetryChartGlossary()) {
        if (entry.key == key) return &entry;
    }
    return nullptr;
}

std::string_view LookupGlossaryTooltip(std::string_view key) noexcept {
    if (const auto* entry = LookupGlossaryEntry(key)) {
        return entry->explanation;
    }
    return "Sin descripcion disponible.";
}

} // namespace rb
