#include "analysis/setup_diagnostics.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace rb {
namespace {

constexpr float kDegToRad = 0.0174532925f;
constexpr float kRadToDeg = 57.2957795f;

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
  std::string s(sv);
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

[[nodiscard]] std::string FormatFrontArb(gr86::FrontArbSize sz,
                                         uint8_t setting) {
  if (sz == gr86::FrontArbSize::Disconnected)
    return "Disconnected";
  return std::string(sz == gr86::FrontArbSize::Stiff ? "Stiff " : "Soft ") +
         std::to_string(setting);
}

[[nodiscard]] std::string FormatRearArb(gr86::RearArbSize sz, uint8_t setting) {
  if (sz == gr86::RearArbSize::Disconnected)
    return "Disconnected";
  return "Soft " + std::to_string(setting);
}

[[nodiscard]] std::string JsonEscape(std::string_view sv) {
  std::string out;
  out.reserve(sv.size() + 8);
  for (char c : sv) {
    if (c == '"' || c == '\\') {
      out.push_back('\\');
      out.push_back(c);
    } else if (c == '\n') {
      out += "\\n";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

struct CornerPhaseMetrics {
  float entryUndersteerScore = 0.0f;
  float entryOversteerScore = 0.0f;
  float midCornerPushScore = 0.0f;
  float midCornerLooseScore = 0.0f;
  float powerOversteerScore = 0.0f;
  float pushOnExitScore = 0.0f;
  float aeroUndersteerScore = 0.0f;
  float aeroRearInstabilityScore = 0.0f;
};

[[nodiscard]] CornerPhaseMetrics
ExtractPhaseMetrics(const LapTelemetryData &lap, const MathChannelsData &math) {
  CornerPhaseMetrics m{};
  const std::size_t n = lap.size();
  if (n == 0)
    return m;

  std::size_t entryCount = 0;
  std::size_t midCount = 0;
  std::size_t exitCount = 0;
  std::size_t aeroCount = 0;

  for (std::size_t i = 0; i < n; ++i) {
    const float speedMs = std::max(1.0f, lap.speedKmh[i] / 3.6f);
    const float latG = lap.latAccelG[i];
    const float absLatG = std::fabs(latG);
    const float longG = lap.longAccelG[i];
    const float steerAbs = std::fabs(lap.steerAngleDeg[i]);
    const float yawAbs = std::fabs(lap.yawRateRadS[i]);
    const float slipAbs =
        (i < math.slipAngleDeg.size()) ? std::fabs(math.slipAngleDeg[i]) : 0.0f;

    // Kinematic expected yaw rate ~= |LatAccel| / Speed
    const float expectedYaw = SafeDivide(absLatG * 9.80665f, speedMs, 0.0f);
    const float yawRatio =
        SafeDivide(yawAbs, std::max(0.05f, expectedYaw), 1.0f);

    // 1. Entry (trailing off brake while turning in)
    if (lap.brakePct[i] > 5.0f && steerAbs > 10.0f && longG < -0.15f) {
      ++entryCount;
      if (slipAbs > 2.0f && yawRatio < 0.88f)
        m.entryUndersteerScore += 1.0f;
      if (yawRatio > 1.22f && yawAbs > 0.30f)
        m.entryOversteerScore += 1.0f;
    }
    // 2. Mid-corner (steady lateral load, low pedals)
    else if (absLatG > 0.55f && lap.brakePct[i] < 5.0f &&
             lap.throttlePct[i] < 30.0f && steerAbs > 12.0f) {
      ++midCount;
      if (yawRatio < 0.88f && slipAbs > 2.0f)
        m.midCornerPushScore += 1.0f;
      if (yawRatio > 1.20f)
        m.midCornerLooseScore += 1.0f;
    }
    // 3. Corner exit (throttle applied while cornering)
    else if (lap.throttlePct[i] > 45.0f && absLatG > 0.50f && steerAbs > 8.0f) {
      ++exitCount;
      if (yawRatio > 1.20f && yawAbs > 0.28f)
        m.powerOversteerScore += 1.0f;
      if (yawRatio < 0.87f && slipAbs > 2.0f)
        m.pushOnExitScore += 1.0f;
    }

    // 4. High-speed aero (>125 km/h in corner)
    if (lap.speedKmh[i] > 125.0f && absLatG > 0.60f && steerAbs > 5.0f) {
      ++aeroCount;
      if (yawRatio < 0.88f && slipAbs > 1.8f)
        m.aeroUndersteerScore += 1.0f;
      if (yawRatio > 1.18f)
        m.aeroRearInstabilityScore += 1.0f;
    }
  }

  if (entryCount > 0) {
    m.entryUndersteerScore /= static_cast<float>(entryCount);
    m.entryOversteerScore /= static_cast<float>(entryCount);
  }
  if (midCount > 0) {
    m.midCornerPushScore /= static_cast<float>(midCount);
    m.midCornerLooseScore /= static_cast<float>(midCount);
  }
  if (exitCount > 0) {
    m.powerOversteerScore /= static_cast<float>(exitCount);
    m.pushOnExitScore /= static_cast<float>(exitCount);
  }
  if (aeroCount > 0) {
    m.aeroUndersteerScore /= static_cast<float>(aeroCount);
    m.aeroRearInstabilityScore /= static_cast<float>(aeroCount);
  }

  return m;
}

void AppendProposalIfValid(SetupDiagnosticReport &report,
                           const SetupChangeProposal &proposal) {
  if (ValidateGr86SetupProposal(proposal, report.proposedSetup).has_value()) {
    report.proposals.push_back(proposal);
  }
}

std::string
SerializeProposalsJson(const std::vector<SetupChangeProposal> &proposals) {
  std::string json = "[";
  for (std::size_t i = 0; i < proposals.size(); ++i) {
    const auto &p = proposals[i];
    if (i > 0)
      json += ",";
    json += "{\"component\":\"" + JsonEscape(p.component) +
            "\","
            "\"current_val\":\"" +
            JsonEscape(p.currentValue) +
            "\","
            "\"proposed_val\":\"" +
            JsonEscape(p.proposedValue) +
            "\","
            "\"secondary_action\":\"" +
            JsonEscape(p.secondaryAction) +
            "\","
            "\"engineering_reasoning\":\"" +
            JsonEscape(p.engineeringReasoning) + "\"}";
  }
  json += "]";
  return json;
}

} // namespace

Result<void>
ValidateGr86SetupProposal(const SetupChangeProposal &proposal,
                          const gr86::GarageSetup &resultingSetup) {
  const std::string compLower = ToLowerAscii(proposal.component);
  const std::string propLower = ToLowerAscii(proposal.proposedValue);
  const std::string reasonLower = ToLowerAscii(proposal.engineeringReasoning);

  // Guardrail #1: Brake bias is locked at 50.0% on Toyota GR86
  if (compLower.find("bias") != std::string::npos ||
      propLower.find("brake bias") != std::string::npos ||
      reasonLower.find("brake bias") != std::string::npos ||
      std::fabs(resultingSetup.brakeBiasPct - gr86::kLockedBrakeBiasPct) >
          0.01f) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #2: Bump Rubber Length exists ONLY on the front axle
  if ((compLower.find("rear") != std::string::npos &&
       compLower.find("bump rubber") != std::string::npos) ||
      propLower.find("rear bump rubber") != std::string::npos) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #3: Never use Rear Toe-out (< 0.0 mm)
  if (resultingSetup.rearToeInMm < 0.0f) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #4: Cross Weight must remain 50.0%
  if (std::fabs(resultingSetup.crossWeightPct - gr86::kTargetCrossWeightPct) >
      0.2f) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #5: Rear Wing must be discrete 5, 10, or 15 deg
  if (!gr86::IsValidRearWingAngle(
          static_cast<int>(resultingSetup.rearWingAngle))) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #6: ARB valid ranges
  if (resultingSetup.frontArbSetting < 1 ||
      resultingSetup.frontArbSetting > 3 || resultingSetup.rearArbSetting < 1 ||
      resultingSetup.rearArbSetting > 2) {
    return ErrorCode::GuardrailViolation;
  }

  return Result<void>::Ok();
}

SetupDiagnosticReport
DiagnoseGr86Setup(const TelemetryRecording &recording,
                  const TelemetryAnalysisResult *lapAnalysis,
                                          int selectedLapIndex,
                                          UnitSystem unitSystem) {
                                            SetupDiagnosticReport report{};
                                            report.proposedSetup =
                                                recording.metadata.setup;
                                            report.proposedSetup.brakeBiasPct =
                                                gr86::kLockedBrakeBiasPct;
                                            report.proposedSetup
                                                .crossWeightPct =
                                                gr86::kTargetCrossWeightPct;
                                            report.proposedSetup.rearToeInMm =
                                                std::max(0.0f,
                                                         report.proposedSetup
                                                             .rearToeInMm);

                                            report.stint = ValidateStintLaps(
                                                recording.laps);

                                            const LapTelemetryData *chosenLap =
                                                nullptr;
                                            if (selectedLapIndex >= 0 &&
                                                selectedLapIndex <
                                                    static_cast<int>(
                                                        recording.laps
                                                            .size()) &&
                                                !recording
                                                     .laps[static_cast<
                                                         std::size_t>(
                                                         selectedLapIndex)]
                                                     .empty()) {
                                              chosenLap =
                                                  &recording.laps[static_cast<
                                                      std::size_t>(
                                                      selectedLapIndex)];
                                            } else if (!report.stint.validLaps
                                                            .empty()) {
                                              chosenLap =
                                                  report.stint.validLaps.back();
                                            } else {
                                              // Fallback for
                                              // short/practice/incident .ibt
                                              // files so user still gets
                                              // deterministic suspension
                                              // diagnostics
                                              std::size_t bestSamples = 0;
                                              for (const auto &lap :
                                                   recording.laps) {
                                                if (!lap.empty() &&
                                                    lap.size() > bestSamples) {
                                                  chosenLap = &lap;
                                                  bestSamples = lap.size();
                                                }
                                              }
                                            }

                                            report.tires =
                                                AnalyzeTireDiagnostics(
                                                    recording.metadata.setup,
                                                    report.stint, chosenLap);

                                            if (chosenLap == nullptr) {
                                              report.validForSetupWork = false;
                                              report.hasAnalyzedLap = false;
                                              report.warnings.push_back(
                                                  report.stint.summaryMessage);
                                              report.recommendationsJson = "[]";
                                              return report;
                                            }

                                            report.hasAnalyzedLap = true;
                                            report.analyzedLapNumber =
                                                chosenLap->lapNumber;

                                            if (report.stint.classification ==
                                                StintClassification::
                                                    InsufficientData) {
                                              report.validForSetupWork = false;
                                              report.warnings.push_back(
                                                  report.stint.summaryMessage);
                                              report.warnings.push_back(
                                                  "Analisis determinista "
                                                  "orientativo sobre la vuelta "
                                                  "#" +
                                                  std::to_string(
                                                      chosenLap->lapNumber) +
                                                  " (completa >= 3 vueltas "
                                                  "limpias consecutivas para "
                                                  "validar setup de carrera).");
                                            } else {
                                              report.validForSetupWork = true;
                                            }

                                            const LapTelemetryData &refLap =
                                                *chosenLap;
                                            const MathChannelsData math =
                                                ComputeMathChannels(
                                                    refLap,
                                                    recording.metadata.setup);
                                            const CornerPhaseMetrics m =
                                                ExtractPhaseMetrics(refLap,
                                                                    math);

                                            const float frontDamperAsym =
                                                0.5f *
                                                (math.damperHistograms[0]
                                                     .lowSpeedAsymmetryRatio +
                                                 math.damperHistograms[1]
                                                     .lowSpeedAsymmetryRatio);
                                            const float rearDamperAsym =
                                                0.5f *
                                                (math.damperHistograms[2]
                                                     .lowSpeedAsymmetryRatio +
                                                 math.damperHistograms[3]
                                                     .lowSpeedAsymmetryRatio);

                                            report.balance.entryUndersteerPct =
                                                m.entryUndersteerScore * 100.0f;
                                            report.balance.entryOversteerPct =
                                                m.entryOversteerScore * 100.0f;
                                            report.balance.midCornerPushPct =
                                                m.midCornerPushScore * 100.0f;
                                            report.balance.midCornerLoosePct =
                                                m.midCornerLooseScore * 100.0f;
                                            report.balance.powerOversteerPct =
                                                m.powerOversteerScore * 100.0f;
                                            report.balance.pushOnExitPct =
                                                m.pushOnExitScore * 100.0f;
                                            report.balance.aeroUndersteerPct =
                                                m.aeroUndersteerScore * 100.0f;
                                            report.balance
                                                .aeroRearInstabilityPct =
                                                m.aeroRearInstabilityScore *
                                                100.0f;
                                            report.balance
                                                .frontDamperAsymRatio =
                                                frontDamperAsym;
                                            report.balance.rearDamperAsymRatio =
                                                rearDamperAsym;
                                            report.balance.maxFrontBumpstopMm =
                                                math.maxFrontBumpstopPenetrationMm;
                                            report.balance.bumpstopContactPct =
                                                math.bumpstopContactPctOfLap;

                                            // Guardrail #5 (AGENTS.md Section
                                            // 10): If driver error (e.g. early
                                            // throttle or ABS abuse) dominates,
                                            // note technique correction first
                                            // before aggressive mechanical
                                            // changes.
                                            if (lapAnalysis != nullptr &&
                                                lapAnalysis->hasEarlyThrottle) {
                                              report.warnings.push_back(
                                                  "Aviso de tecnica: "
                                                  "aceleracion prematura antes "
                                                  "del vertice detectada; "
                                                  "corrige el gas antes de "
                                                  "ablandar barras "
                                                  "delanteras.");
                                            }

                                            // Scenario 1: Entry Understeer
                                            // (dynamic balance OR excessive
                                            // low-speed front compression
                                            // damping)
                                            if (m.entryUndersteerScore >
                                                    0.12f ||
                                                frontDamperAsym > 0.18f) {
                                              const int8_t curClicks =
                                                  report.proposedSetup
                                                      .frontBumpClicks;
                                              const int step =
                                                  (m.entryUndersteerScore >
                                                   0.12f)
                                                      ? 2
                                                      : 1;
                                              const int8_t nextClicks =
                                                  static_cast<int8_t>(
                                                      std::max<int>(curClicks -
                                                                        step,
                                                                    -10));
                                              report.proposedSetup
                                                  .frontBumpClicks = nextClicks;
                                              const std::string reason =
                                                  (m.entryUndersteerScore >
                                                   0.12f)
                                                      ? "Subviraje en entrada: "
                                                        "ablandar Front Bump "
                                                        "acelera la "
                                                        "transferencia de peso "
                                                        "al tren delantero "
                                                        "durante la frenada."
                                                      : "Asimetria en "
                                                        "amortiguador "
                                                        "delantero (mayor "
                                                        "resistencia en "
                                                        "compresion de baja "
                                                        "velocidad): ablandar "
                                                        "Front Bump mejora "
                                                        "absorcion en frenada "
                                                        "y baches.";
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Bump Stiffness",
                                                      std::to_string(
                                                          curClicks) +
                                                          " clics",
                                                      std::to_string(
                                                          nextClicks) +
                                                          " clics",
                                                      "Ablandar Front ARB o "
                                                      "verificar Toe-in "
                                                      "delantero.",
                                                      reason,
                                                      SetupScenarioId::
                                                          EntryUndersteer,
                                                      true});
                                            }

                                            // Scenario 2: Entry Oversteer
                                            // (Brake Bias is LOCKED at 50.0% ->
                                            // must use Rear Rebound / Front ARB
                                            // / Rear Toe)
                                            if (m.entryOversteerScore > 0.12f ||
                                                rearDamperAsym < -0.18f) {
                                              const int8_t curClicks =
                                                  report.proposedSetup
                                                      .rearReboundClicks;
                                              const int step =
                                                  (m.entryOversteerScore >
                                                   0.12f)
                                                      ? 2
                                                      : 1;
                                              const int8_t nextClicks =
                                                  static_cast<int8_t>(
                                                      std::min<int>(curClicks +
                                                                        step,
                                                                    10));
                                              report.proposedSetup
                                                  .rearReboundClicks =
                                                  nextClicks;
                                              const std::string reason =
                                                  (m.entryOversteerScore >
                                                   0.12f)
                                                      ? "Sobreviraje en "
                                                        "entrada: endurecer "
                                                        "Rear Rebound retiene "
                                                        "la zaga asentada al "
                                                        "transferir carga "
                                                        "hacia adelante."
                                                      : "Extension trasera "
                                                        "demasiado rapida en "
                                                        "baja velocidad "
                                                        "(histograma de "
                                                        "amortiguador): "
                                                        "endurecer Rear "
                                                        "Rebound controla el "
                                                        "cabeceo al frenar.";
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Rebound Stiffness",
                                                      std::to_string(
                                                          curClicks) +
                                                          " clics",
                                                      std::to_string(
                                                          nextClicks) +
                                                          " clics",
                                                      "Endurecer Front ARB o "
                                                      "aumentar Rear Toe-in "
                                                      "(+). (Brake Bias fijo "
                                                      "en 50.0%).",
                                                      reason,
                                                      SetupScenarioId::
                                                          EntryOversteer,
                                                      true});
                                            }

                                            // Scenario 3: Mid-Corner Push (plus
                                            // Bumpstop engagement check)
                                            if (math.maxFrontBumpstopPenetrationMm >
                                                0.5f) {
                                              const float curGap =
                                                  report.proposedSetup
                                                      .frontBumpRubberLengthMm;
                                              const float nextGap =
                                                  std::max(5.0f, curGap - 3.0f);
                                              report.proposedSetup
                                                  .frontBumpRubberLengthMm =
                                                  nextGap;

                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Bump Rubber",
                                                      FormatLengthFineValue(
                                                          curGap, unitSystem),
                                                      FormatLengthFineValue(
                                                          nextGap, unitSystem),
                                                      "Ablandar Front ARB "
                                                      "(Stiff -> Soft) si "
                                                      "persiste subviraje en "
                                                      "apoyo.",
                                                      "Contacto con tope de "
                                                      "goma delantero "
                                                      "detectado: reducir "
                                                      "Front Bump Rubber "
                                                      "Length recupera "
                                                      "recorrido libre de "
                                                      "suspension.",
                                                      SetupScenarioId::
                                                          MidCornerPush,
                                                      true});
                                            } else if (
                                                m.midCornerPushScore > 0.12f &&
                                                !(lapAnalysis &&
                                                  lapAnalysis
                                                      ->hasEarlyThrottle)) {
                                              const auto curSize =
                                                  report.proposedSetup
                                                      .frontArbSize;
                                              const uint8_t curSet =
                                                  report.proposedSetup
                                                      .frontArbSetting;
                                              if (curSize ==
                                                  gr86::FrontArbSize::Stiff) {
                                                report.proposedSetup
                                                    .frontArbSize =
                                                    gr86::FrontArbSize::Soft;
                                                report.proposedSetup
                                                    .frontArbSetting = 2;
                                              } else if (curSize ==
                                                             gr86::
                                                                 FrontArbSize::
                                                                     Soft &&
                                                         curSet < 3) {
                                                report.proposedSetup
                                                    .frontArbSetting =
                                                    static_cast<uint8_t>(
                                                        curSet + 1);
                                              }
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front ARB",
                                                      FormatFrontArb(curSize,
                                                                     curSet),
                                                      FormatFrontArb(
                                                          report.proposedSetup
                                                              .frontArbSize,
                                                          report.proposedSetup
                                                              .frontArbSetting),
                                                      "Conectar o endurecer "
                                                      "Rear ARB (Setting 1 -> "
                                                      "2).",
                                                      "Subviraje en apoyo "
                                                      "(mid-corner push): "
                                                      "ablandar la barra "
                                                      "delantera aumenta el "
                                                      "agarre mecanico del eje "
                                                      "directriz.",
                                                      SetupScenarioId::
                                                          MidCornerPush,
                                                      true});
                                            }

                                            // Scenario 4: Mid-Corner Loose
                                            if (m.midCornerLooseScore > 0.12f) {
                                              const auto curSize =
                                                  report.proposedSetup
                                                      .rearArbSize;
                                              const uint8_t curSet =
                                                  report.proposedSetup
                                                      .rearArbSetting;
                                              if (curSize ==
                                                      gr86::RearArbSize::Soft &&
                                                  curSet == 2) {
                                                report.proposedSetup
                                                    .rearArbSetting = 1;
                                              } else {
                                                report.proposedSetup
                                                    .rearArbSize = gr86::
                                                    RearArbSize::Disconnected;
                                                report.proposedSetup
                                                    .rearArbSetting = 1;
                                              }
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear ARB",
                                                      FormatRearArb(curSize,
                                                                    curSet),
                                                      FormatRearArb(
                                                          report.proposedSetup
                                                              .rearArbSize,
                                                          report.proposedSetup
                                                              .rearArbSetting),
                                                      "Aumentar caida negativa "
                                                      "trasera o Rear Toe-in "
                                                      "(+).",
                                                      "Sobreviraje en apoyo: "
                                                      "ablandar o desconectar "
                                                      "la Rear ARB estabiliza "
                                                      "la transferencia "
                                                      "lateral trasera.",
                                                      SetupScenarioId::
                                                          MidCornerLoose,
                                                      true});
                                            }

                                            // Scenario 5: Power Oversteer on
                                            // Exit
                                            if (m.powerOversteerScore > 0.12f) {
                                              const float curSpring =
                                                  report.proposedSetup
                                                      .rearSpringRateNmm;
                                              const float nextSpring = std::max(
                                                  30.0f, curSpring - 4.0f);
                                              report.proposedSetup
                                                  .rearSpringRateNmm =
                                                  nextSpring;

                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Spring Rate",
                                                      FormatSpringValue(
                                                          curSpring,
                                                          unitSystem),
                                                      FormatSpringValue(
                                                          nextSpring,
                                                          unitSystem),
                                                      "Ablandar Rear Bump "
                                                      "Stiffness (- clics) o "
                                                      "reducir Rear ARB.",
                                                      "Sobreviraje en "
                                                      "aceleracion: muelles "
                                                      "traseros mas blandos "
                                                      "maximizan la traccion "
                                                      "longitudinal en salida.",
                                                      SetupScenarioId::
                                                          PowerOversteer,
                                                      true});
                                            }

                                            // Scenario 6: Push on Exit
                                            if (m.pushOnExitScore > 0.12f) {
                                              const int8_t curReb =
                                                  report.proposedSetup
                                                      .frontReboundClicks;
                                              const int8_t nextReb =
                                                  static_cast<int8_t>(
                                                      std::min<int>(curReb + 2,
                                                                    10));
                                              report.proposedSetup
                                                  .frontReboundClicks = nextReb;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Rebound Stiffness",
                                                      std::to_string(curReb) +
                                                          " clics",
                                                      std::to_string(nextReb) +
                                                          " clics",
                                                      "Endurecer Rear Spring "
                                                      "Rate o subir zaga (Rake "
                                                      "positivo simetrico).",
                                                      "Subviraje en "
                                                      "aceleracion: endurecer "
                                                      "Front Rebound retiene "
                                                      "carga sobre el morro al "
                                                      "abrir gas.",
                                                      SetupScenarioId::
                                                          PushOnExit,
                                                      true});
                                            }

                                            // Scenario 7: High-Speed Aero
                                            // Understeer (>125 km/h)
                                            if (m.aeroUndersteerScore > 0.12f &&
                                                report.proposedSetup
                                                        .rearWingAngle !=
                                                    gr86::RearWingAngle::Deg5) {
                                              const auto curWing =
                                                  report.proposedSetup
                                                      .rearWingAngle;
                                              const auto nextWing =
                                                  (curWing ==
                                                   gr86::RearWingAngle::Deg15)
                                                      ? gr86::RearWingAngle::
                                                            Deg10
                                                      : gr86::RearWingAngle::
                                                            Deg5;
                                              report.proposedSetup
                                                  .rearWingAngle = nextWing;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Wing Angle",
                                                      std::to_string(
                                                          static_cast<int>(
                                                              curWing)) +
                                                          " deg",
                                                      std::to_string(
                                                          static_cast<int>(
                                                              nextWing)) +
                                                          " deg",
                                                      "Comprimir ligeramente "
                                                      "Front Spring Perch "
                                                      "Offset simetricamente "
                                                      "(+1 mm).",
                                                      "Subviraje aerodinamico "
                                                      "(>125 km/h): reducir un "
                                                      "paso el aleron trasero "
                                                      "desplaza el balance "
                                                      "aero hacia adelante.",
                                                      SetupScenarioId::
                                                          AeroUndersteerHighSpeed,
                                                      true});
                                            }

                                            // Scenario 8: High-Speed Aero Rear
                                            // Instability (>125 km/h)
                                            if (m.aeroRearInstabilityScore >
                                                    0.12f &&
                                                report.proposedSetup
                                                        .rearWingAngle !=
                                                    gr86::RearWingAngle::
                                                        Deg15) {
                                              const auto curWing =
                                                  report.proposedSetup
                                                      .rearWingAngle;
                                              const auto nextWing =
                                                  (curWing ==
                                                   gr86::RearWingAngle::Deg5)
                                                      ? gr86::RearWingAngle::
                                                            Deg10
                                                      : gr86::RearWingAngle::
                                                            Deg15;
                                              report.proposedSetup
                                                  .rearWingAngle = nextWing;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Wing Angle",
                                                      std::to_string(
                                                          static_cast<int>(
                                                              curWing)) +
                                                          " deg",
                                                      std::to_string(
                                                          static_cast<int>(
                                                              nextWing)) +
                                                          " deg",
                                                      "Endurecer Rear Spring "
                                                      "Rate o reducir Rake "
                                                      "ligeramente.",
                                                      "Inestabilidad trasera "
                                                      "de alta velocidad (>125 "
                                                      "km/h): aumentar carga "
                                                      "del aleron posterior "
                                                      "fija el eje trasero.",
                                                      SetupScenarioId::
                                                          AeroRearInstabilityHighSpeed,
                                                      true});
                                            }

                                            // Scenario 9: Endurance / Long
                                            // Stint Thermal Overpressure & Fuel
                                            // Nose Weight Drift
                                            if (report.tires
                                                    .anyThermalOverpressure ||
                                                report.tires
                                                    .anyThermalUnderpressure) {
                                              const char *cornerLabels[4] = {
                                                  "FL", "FR", "RL", "RR"};
                                              const std::string hotTargetTxt =
                                                  FormatPressureValue(
                                                      gr86::
                                                          kTargetHotTirePressurePsi,
                                                      unitSystem);
                                              for (std::size_t c = 0; c < 4;
                                                   ++c) {
                                                const auto &tc =
                                                    report.tires.corners[c];
                                                if (tc.pressureStatus !=
                                                        TirePressureStatus::
                                                            Optimal ||
                                                    std::fabs(
                                                        tc.coldDeltaPsi) >=
                                                        0.35f) {
                                                  report.proposedSetup
                                                      .startingColdPsi[c] =
                                                      tc.recommendedColdPsi;
                                                  const std::string curStr =
                                                      std::string(
                                                          cornerLabels[c]) +
                                                      " " +
                                                      FormatPressureValue(
                                                          tc.startingColdPsi,
                                                          unitSystem);
                                                  const std::string nextStr =
                                                      std::string(
                                                          cornerLabels[c]) +
                                                      " " +
                                                      FormatPressureValue(
                                                          tc.recommendedColdPsi,
                                                          unitSystem);

                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Cold Tire Pressure",
                                                          curStr, nextStr,
                                                          (tc.camberStatus ==
                                                           TireCamberStatus::
                                                               ExcessiveNegative)
                                                                ? (unitSystem ==
                                                                           UnitSystem::
                                                                               Metric
                                                                       ? "Reduc"
                                                                         "ir "
                                                                         "caida"
                                                                         " nega"
                                                                         "tiva "
                                                                         "si "
                                                                         "T_I "
                                                                         "- "
                                                                         "T_O "
                                                                         "> 15 "
                                                                         "C."
                                                                       : "Reduc"
                                                                         "ir "
                                                                         "caida"
                                                                         " nega"
                                                                         "tiva "
                                                                         "si "
                                                                         "T_I "
                                                                         "- "
                                                                         "T_O "
                                                                         "> 27 "
                                                                         "F.")
                                                                : "Mantener "
                                                                  "alineacion "
                                                                  "y "
                                                                  "monitorear "
                                                                  "tras 4 "
                                                                  "vueltas.",
                                                          (tc.pressureStatus ==
                                                           TirePressureStatus::
                                                               OverInflated)
                                                          ? ("Sobrepresion "
                                                             "termica en "
                                                             "tanda: ajustar "
                                                             "presion en frio "
                                                             "hacia objetivo "
                                                             "optimo de " +
                                                             hotTargetTxt +
                                                             " en caliente.")
                                                          : ("Subpresion "
                                                             "respecto al "
                                                             "objetivo de " +
                                                             hotTargetTxt +
                                                             " en caliente."),
                                                          SetupScenarioId::
                                                              EnduranceThermalOverpressure,
                                                          true});
                                                }
                                              }
                                            }

                                            if (report.stint.classification ==
                                                    StintClassification::
                                                        RaceStint &&
                                                report.stint.fuelUsedLiters >
                                                    10.0f) {
                                              char fuelNote[192];
                                              std::snprintf(
                                                  fuelNote, sizeof(fuelNote),
                      "Efecto Nose Weight en resistencia: consumo de %.2f %s aligera la zaga y desplaza el balance hacia subviraje al final del stint.",
                      FuelLitersToDisplay(report.stint.fuelUsedLiters, unitSystem),
                      FuelUnitLabel(unitSystem));
                      report.warnings.push_back(fuelNote);
                                            }

                                            if (lapAnalysis != nullptr &&
                                                lapAnalysis->hasBrakePlateau &&
                                                report.proposedSetup
                                                        .brakePads !=
                                                    gr86::BrakePadCompound::
                                                        LowFriction) {
                                              const auto curPads =
                                                  report.proposedSetup
                                                      .brakePads;
                                              report.proposedSetup.brakePads =
                                                  gr86::BrakePadCompound::
                                                      LowFriction;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Brake Pads",
                                                      curPads ==
                                                              gr86::
                                                                  BrakePadCompound::
                                                                      HighFriction
                                                          ? "High Friction"
                                                          : "Medium Friction",
                                                      "Low Friction",
                                                      "Modular pedal entre 65% "
                                                      "y 80%.",
                                                      "Saturacion continua de "
                                                      "ABS detectada: "
                                                      "pastillas Low Friction "
                                                      "amplian la ventana de "
                                                      "modulacion sin alterar "
                                                      "el Brake Bias fijo "
                                                      "(50.0%).",
                                                      SetupScenarioId::
                                                          EntryUndersteer,
                                                      false});
                                            }

                                            report.recommendationsJson =
                                                SerializeProposalsJson(
                                                    report.proposals);
                                            return report;
                                          }

} // namespace rb
