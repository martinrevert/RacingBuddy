#include "analysis/setup_diagnostics.hpp"
#include "analysis/empirical_lab.hpp"
#include "core/i18n.hpp"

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

[[nodiscard]] std::string FormatClicksVal(int clicks) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), IsEnglishActive() ? "%+d clicks" : "%+d clics", clicks);
  return buf;
}

[[nodiscard]] std::string FormatDegVal(float deg) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%.1f deg", deg);
  return buf;
}

[[nodiscard]] std::string FormatPerchVal(float mm, UnitSystem u) {
  char buf[48];
  if (u == UnitSystem::Imperial) {
    std::snprintf(buf, sizeof(buf), "%.3f in (L+R)", mm / 25.4f);
  } else {
    std::snprintf(buf, sizeof(buf), "%.1f mm (L+R)", mm);
  }
  return buf;
}

[[nodiscard]] std::string FormatPerchDelta(float deltaMm, UnitSystem u) {
  char buf[48];
  if (u == UnitSystem::Imperial) {
    std::snprintf(buf, sizeof(buf), "%+.3f in", deltaMm / 25.4f);
  } else {
    std::snprintf(buf, sizeof(buf), "%+.1f mm", deltaMm);
  }
  return buf;
}

// Effective relative roll-stiffness model for Toyota GR86 (Springs + ARBs + Bump Rubber engagement)
[[nodiscard]] float EstimateFrontArbRollK(gr86::FrontArbSize sz, uint8_t set) noexcept {
  if (sz == gr86::FrontArbSize::Disconnected) return 0.0f;
  const int s = std::clamp<int>(set, 1, 3);
  if (sz == gr86::FrontArbSize::Stiff) {
    // Setting 1 = stiffest, 3 = softest within Stiff bar
    return 46.0f - static_cast<float>(s - 1) * 6.0f; // 46, 40, 34
  }
  // Soft bar: Setting 1 = stiffest, 3 = softest
  return 26.0f - static_cast<float>(s - 1) * 5.0f; // 26, 21, 16
}

[[nodiscard]] float EstimateRearArbRollK(gr86::RearArbSize sz, uint8_t set) noexcept {
  if (sz == gr86::RearArbSize::Disconnected) return 0.0f;
  return (set >= 2) ? 24.0f : 15.0f; // Soft 2 stiffer than Soft 1
}

[[nodiscard]] float ComputeFrontRollStiffnessSharePct(const gr86::GarageSetup& s,
                                                      float bumpstopContactPct) noexcept {
  const float frontSpringK = std::max(20.0f, s.frontSpringRateNmm);
  const float rearSpringK = std::max(20.0f, s.rearSpringRateNmm);
  const float frontArbK = EstimateFrontArbRollK(s.frontArbSize, s.frontArbSetting);
  const float rearArbK = EstimateRearArbRollK(s.rearArbSize, s.rearArbSetting);
  // Non-linear bump rubber adds rapid front roll stiffness when contacting in corners
  const float bumpRubberK = std::clamp(bumpstopContactPct, 0.0f, 35.0f) * 0.9f;
  const float frontTotal = frontSpringK + frontArbK + bumpRubberK;
  const float rearTotal = rearSpringK + rearArbK;
  return SafeDivide(frontTotal * 100.0f, frontTotal + rearTotal, 55.0f);
}

[[nodiscard]] float EstimateStaticRakeMm(const gr86::GarageSetup& s,
                                         const gr86::GarageSetup& base) noexcept {
  const float baseFrontRh = 0.5f * (base.rideHeightMm[0] + base.rideHeightMm[1]);
  const float baseRearRh = 0.5f * (base.rideHeightMm[2] + base.rideHeightMm[3]);
  // Decreasing perch offset raises ride height; increasing perch offset lowers ride height
  const float dFrontPerch = s.frontSpringPerchOffsetMm - base.frontSpringPerchOffsetMm;
  const float dRearPerch = s.rearSpringPerchOffsetMm - base.rearSpringPerchOffsetMm;
  // Stiffer spring reduces static sag slightly (~0.18 mm per N/mm)
  const float dFrontSpringRh = (s.frontSpringRateNmm - base.frontSpringRateNmm) * 0.18f;
  const float dRearSpringRh = (s.rearSpringRateNmm - base.rearSpringRateNmm) * 0.18f;
  const float curFrontRh = baseFrontRh - dFrontPerch + dFrontSpringRh;
  const float curRearRh = baseRearRh - dRearPerch + dRearSpringRh;
  return curRearRh - curFrontRh;
}

[[nodiscard]] std::pair<float, float> EffectiveAxlePerchMinMaxMm(
    const gr86::GarageSetup& base,
    const gr86::GarageSetup& prop,
    bool front) noexcept {
  const float baseScalar =
      front ? base.frontSpringPerchOffsetMm : base.rearSpringPerchOffsetMm;
  const float propScalar =
      front ? prop.frontSpringPerchOffsetMm : prop.rearSpringPerchOffsetMm;
  const float c0 =
      front ? base.cornerSpringPerchOffsetMm[0] : base.cornerSpringPerchOffsetMm[2];
  const float c1 =
      front ? base.cornerSpringPerchOffsetMm[1] : base.cornerSpringPerchOffsetMm[3];
  const float dPerch = propScalar - baseScalar;
  float baseMin = std::min(c0, c1);
  float baseMax = std::max(c0, c1);
  if (baseScalar >= 10.0f) {
    if (std::fabs(c0 - baseScalar) < 0.05f && c1 >= 10.0f) {
      baseMin = std::min(c0, c1);
      baseMax = std::max(c0, c1);
    } else {
      baseMin = baseScalar;
      baseMax = baseScalar;
    }
  }
  return {baseMin + dPerch, baseMax + dPerch};
}

[[nodiscard]] float EstimateEffectiveMinFrontRideHeightMm(
    const gr86::GarageSetup& base,
    const gr86::GarageSetup& prop) noexcept {
  const float baseMin = std::min(base.rideHeightMm[0], base.rideHeightMm[1]);
  const float dPerch = prop.frontSpringPerchOffsetMm - base.frontSpringPerchOffsetMm;
  const float dSpring = (prop.frontSpringRateNmm - base.frontSpringRateNmm) * 0.18f;
  const float dCamber = prop.frontCamberDeg - base.frontCamberDeg;
  return baseMin - dPerch + dSpring + dCamber * gr86::kFrontCamberRideHeightDropMmPerDeg;
}

[[nodiscard]] float EstimateEffectiveMinRearRideHeightMm(
    const gr86::GarageSetup& base,
    const gr86::GarageSetup& prop) noexcept {
  const float baseMin = std::min(base.rideHeightMm[2], base.rideHeightMm[3]);
  const float dPerch = prop.rearSpringPerchOffsetMm - base.rearSpringPerchOffsetMm;
  const float dSpring = (prop.rearSpringRateNmm - base.rearSpringRateNmm) * 0.18f;
  return baseMin - dPerch + dSpring;
}

[[nodiscard]] SystemicBalanceAnalysis ComputeSystemicBalanceAnalysis(
    const gr86::GarageSetup& cur,
    const gr86::GarageSetup& prop,
    const ChassisBalanceMetrics& bal,
    UnitSystem unitSystem) {
  SystemicBalanceAnalysis sys{};
  const float propBumpContactEst =
      (prop.frontBumpRubberLengthMm < cur.frontBumpRubberLengthMm)
          ? bal.bumpstopContactPct * 0.35f
          : bal.bumpstopContactPct;

  sys.frontRollStiffnessShareCurrentPct = ComputeFrontRollStiffnessSharePct(cur, bal.bumpstopContactPct);
  sys.frontRollStiffnessShareProposedPct = ComputeFrontRollStiffnessSharePct(prop, propBumpContactEst);

  sys.staticRakeCurrentMm = EstimateStaticRakeMm(cur, cur);
  sys.staticRakeProposedMm = EstimateStaticRakeMm(prop, cur);
  sys.staticRakeDeltaMm = sys.staticRakeProposedMm - sys.staticRakeCurrentMm;

  sys.frontBumpstopClearanceCurrentMm = std::max(5.0f, 40.0f - cur.frontBumpRubberLengthMm);
  const float dFrontRhMm = -(prop.frontSpringPerchOffsetMm - cur.frontSpringPerchOffsetMm) +
                           (prop.frontSpringRateNmm - cur.frontSpringRateNmm) * 0.18f;
  sys.frontBumpstopClearanceProposedMm =
      std::max(5.0f, 40.0f - prop.frontBumpRubberLengthMm + dFrontRhMm);
  sys.frontBumpstopClearanceDeltaMm =
      sys.frontBumpstopClearanceProposedMm - sys.frontBumpstopClearanceCurrentMm;

  // Compute signed subsystem balance shifts (+ = more Understeer/Stability, - = more Oversteer/Rotation)
  const float dFrontArbK = EstimateFrontArbRollK(prop.frontArbSize, prop.frontArbSetting) -
                           EstimateFrontArbRollK(cur.frontArbSize, cur.frontArbSetting);
  const float dRearArbK = EstimateRearArbRollK(prop.rearArbSize, prop.rearArbSetting) -
                          EstimateRearArbRollK(cur.rearArbSize, cur.rearArbSetting);
  const float dFrontSpring = prop.frontSpringRateNmm - cur.frontSpringRateNmm;
  const float dRearSpring = prop.rearSpringRateNmm - cur.rearSpringRateNmm;
  const float dBumpRubber = prop.frontBumpRubberLengthMm - cur.frontBumpRubberLengthMm;
  const float dFrontBump = static_cast<float>(prop.frontBumpClicks - cur.frontBumpClicks);
  const float dFrontReb = static_cast<float>(prop.frontReboundClicks - cur.frontReboundClicks);
  const float dRearBump = static_cast<float>(prop.rearBumpClicks - cur.rearBumpClicks);
  const float dRearReb = static_cast<float>(prop.rearReboundClicks - cur.rearReboundClicks);
  const float dWingDeg = static_cast<float>(static_cast<int>(prop.rearWingAngle) - static_cast<int>(cur.rearWingAngle));
  const float dFrontCamber = prop.frontCamberDeg - cur.frontCamberDeg; // more negative (-) -> more front grip -> less understeer
  const float dRearCamber = prop.rearCamberDeg - cur.rearCamberDeg;   // more negative (-) -> more rear grip -> more understeer

  const bool en = IsEnglishActive();
  // Phase 0: Entry (Braking & Turn-in)
  auto& pEntry = sys.phases[0];
  pEntry.phaseName = en ? "Entry (Braking/Turn-in)" : "Entrada (Frenada/Turn-in)";
  pEntry.measuredUndersteerPct = bal.entryUndersteerPct;
  pEntry.measuredOversteerPct = bal.entryOversteerPct;
  pEntry.barsShiftPct = dFrontArbK * 0.25f - dRearArbK * 0.20f;
  pEntry.springsShiftPct = dFrontSpring * 0.35f - dRearSpring * 0.25f;
  pEntry.perchRakeShiftPct = -sys.staticRakeDeltaMm * 2.5f; // +rake -> more rotation (-)
  pEntry.bumpstopShiftPct = (bal.maxFrontBumpstopMm > 0.5f) ? (dBumpRubber * 1.4f) : 0.0f;
  // GR86 Manual V2: +FrontBump => more entry US (+); +RearRebound => less resistance => more entry OS (-)
  pEntry.dampersShiftPct = dFrontBump * 2.5f - dRearReb * 2.5f;
  pEntry.alignmentAeroShiftPct = dFrontCamber * 4.0f - dRearCamber * 3.0f + dWingDeg * 0.3f;
  pEntry.netCombinedShiftPct = pEntry.barsShiftPct + pEntry.springsShiftPct + pEntry.perchRakeShiftPct +
                               pEntry.bumpstopShiftPct + pEntry.dampersShiftPct + pEntry.alignmentAeroShiftPct;

  // Phase 1: Mid-Corner Roll / % RSD
  auto& pMid = sys.phases[1];
  pMid.phaseName = en ? "Mid-Corner (Apex)" : "Apoyo Medio (Vertice)";
  pMid.measuredUndersteerPct = bal.midCornerPushPct;
  pMid.measuredOversteerPct = bal.midCornerLoosePct;
  pMid.barsShiftPct = dFrontArbK * 0.55f - dRearArbK * 0.55f;
  pMid.springsShiftPct = dFrontSpring * 0.65f - dRearSpring * 0.65f;
  pMid.perchRakeShiftPct = -sys.staticRakeDeltaMm * 2.0f;
  pMid.bumpstopShiftPct = (bal.maxFrontBumpstopMm > 0.5f) ? (dBumpRubber * 2.2f) : 0.0f;
  pMid.dampersShiftPct = 0.0f;
  pMid.alignmentAeroShiftPct = dFrontCamber * 6.0f - dRearCamber * 6.0f + dWingDeg * 0.5f;
  pMid.netCombinedShiftPct = pMid.barsShiftPct + pMid.springsShiftPct + pMid.perchRakeShiftPct +
                             pMid.bumpstopShiftPct + pMid.dampersShiftPct + pMid.alignmentAeroShiftPct;

  // Phase 2: Corner Exit (On-Throttle)
  auto& pExit = sys.phases[2];
  pExit.phaseName = en ? "Exit (Throttle)" : "Salida (Aceleracion)";
  pExit.measuredUndersteerPct = bal.pushOnExitPct;
  pExit.measuredOversteerPct = bal.powerOversteerPct;
  pExit.barsShiftPct = dFrontArbK * 0.25f - dRearArbK * 0.45f;
  pExit.springsShiftPct = dFrontSpring * 0.30f - dRearSpring * 0.75f;
  pExit.perchRakeShiftPct = -sys.staticRakeDeltaMm * 2.2f;
  pExit.bumpstopShiftPct = 0.0f;
  // GR86 Manual V2: +FrontRebound => less exit US (-); +RearBump => more traction / more exit US (+)
  pExit.dampersShiftPct = -dFrontReb * 2.8f + dRearBump * 2.5f;
  pExit.alignmentAeroShiftPct = -dRearCamber * 4.0f + dWingDeg * 0.4f;
  pExit.netCombinedShiftPct = pExit.barsShiftPct + pExit.springsShiftPct + pExit.perchRakeShiftPct +
                              pExit.bumpstopShiftPct + pExit.dampersShiftPct + pExit.alignmentAeroShiftPct;

  // Phase 3: High-Speed Aero (>125 km/h)
  auto& pAero = sys.phases[3];
  pAero.phaseName = en ? "High-Speed (>125 km/h)" : "Alta Velocidad (>125 km/h)";
  pAero.measuredUndersteerPct = bal.aeroUndersteerPct;
  pAero.measuredOversteerPct = bal.aeroRearInstabilityPct;
  pAero.barsShiftPct = dFrontArbK * 0.30f - dRearArbK * 0.30f;
  pAero.springsShiftPct = dFrontSpring * 0.40f - dRearSpring * 0.40f;
  pAero.perchRakeShiftPct = -sys.staticRakeDeltaMm * 3.5f;
  pAero.bumpstopShiftPct = (bal.maxFrontBumpstopMm > 0.5f) ? (dBumpRubber * 1.2f) : 0.0f;
  pAero.dampersShiftPct = 0.0f;
  pAero.alignmentAeroShiftPct = dWingDeg * 1.6f; // +5 deg wing => +8% aero stability/understeer
  pAero.netCombinedShiftPct = pAero.barsShiftPct + pAero.springsShiftPct + pAero.perchRakeShiftPct +
                              pAero.bumpstopShiftPct + pAero.dampersShiftPct + pAero.alignmentAeroShiftPct;

  // Evaluate stacking alerts and coordination guidance for each phase
  for (auto& ph : sys.phases) {
    if (std::fabs(ph.netCombinedShiftPct) >= 12.0f) {
      ph.stackingAlert = true;
      sys.hasStackingRisk = true;
      ph.coordinationNote =
          (ph.netCombinedShiftPct < 0.0f)
              ? Tr("Acumulacion fuerte hacia ROTACION: aplicar Paso 1 (Barras/Tope) y probar antes de sumar Muelles/Perch.",
                   "Strong stacking toward ROTATION: apply Step 1 (ARBs/Bumpstop) and track-test before adding Springs/Perch.")
              : Tr("Acumulacion fuerte hacia ESTABILIDAD/SUBVIRAJE: aplicar Paso 1 y validar antes de sumar todos los cambios.",
                   "Strong stacking toward STABILITY/UNDERSTEER: apply Step 1 and validate before stacking all changes.");
    } else if (std::fabs(ph.netCombinedShiftPct) >= 2.0f) {
      ph.coordinationNote =
          (ph.netCombinedShiftPct < 0.0f)
              ? Tr("Cambio neto coordinado hacia mayor rotacion.", "Coordinated net shift toward stronger rotation.")
              : Tr("Cambio neto coordinado hacia mayor estabilidad.", "Coordinated net shift toward higher stability.");
    } else {
      ph.coordinationNote = Tr("Equilibrado (sin desplazamiento excesivo).", "Balanced (no excessive shift).");
    }
  }

  // Detect cross-subsystem conflicts in the current baseline setup
  if (cur.frontArbSize == gr86::FrontArbSize::Stiff && cur.frontArbSetting == 1 &&
      cur.rearArbSize == gr86::RearArbSize::Soft && cur.rearArbSetting == 2) {
    sys.hasCrossSubsystemConflict = true;
    sys.systemicNotes.push_back(Tr(
        "Compensacion cruzada en Barras actuales: Front ARB Stiff 1 (subviraje maximo) pelea contra Rear ARB Soft 2 (sobreviraje). Considera ablandar ambas en conjunto para ganar agarre mecanico total.",
        "Crossed ARB opposition: Front ARB Stiff 1 (max push) fights against Rear ARB Soft 2 (max loose). Consider softening both together for higher total mechanical grip."));
  }
  if (bal.maxFrontBumpstopMm > 1.5f && cur.frontSpringRateNmm <= 50.0f && cur.frontBumpRubberLengthMm >= 22.0f) {
    sys.hasCrossSubsystemConflict = true;
    sys.systemicNotes.push_back(Tr(
        "Conflicto Muelle-Tope delantero: Front Spring Rate blando combinado con Bump Rubber largo provoca apoyo brusco en goma y subviraje subito en mitad de curva.",
        "Front spring/bumpstop conflict: soft Front Spring Rate combined with long Bump Rubber triggers abrupt rubber contact and sudden mid-corner snap understeer."));
  }
  if (sys.hasStackingRisk) {
    sys.systemicNotes.push_back(Tr(
        "Guia de aplicacion gradual (Paso 1 -> Paso 2): varias secciones suman efecto en la misma direccion. Aplica primero los cambios primarios (Tope/Barras/Presiones), da 3 vueltas limpias y luego aplica amortiguadores/Perch Offset solo si aun falta ajuste.",
        "Staged test plan (Step 1 -> Step 2): multiple sections push in the same direction. Apply primary changes first (Bumpstop/ARBs/Pressures), run 3 clean laps, then apply dampers/Perch Offset only if needed."));
  }
  if (std::fabs(sys.staticRakeDeltaMm) >= 0.4f) {
    char buf[220];
    std::snprintf(buf, sizeof(buf),
                  en ? "Ride-Height / Rake Coupling: Springs and Perch Offsets shift static Rake by %s (%s) while keeping Cross Weight at 50.0%%."
                     : "Acoplamiento de Alturas/Rake: el conjunto de Muelles y Perch Offsets varia el Rake estatico en %s (%s) manteniendo Cross Weight en 50.0%%.",
                  FormatPerchDelta(sys.staticRakeDeltaMm, unitSystem).c_str(),
                  sys.staticRakeDeltaMm > 0.0f
                      ? Tr("mas rake positivo / mas rotacion", "more positive rake / more rotation")
                      : Tr("menos rake / mas estabilidad trasera", "less rake / more rear stability"));
    sys.systemicNotes.push_back(buf);
  }
  return sys;
}

[[nodiscard]] std::array<GarageSectionAssessment, 6> BuildSixSectionAssessments(
    const gr86::GarageSetup& cur,
    const gr86::GarageSetup& prop,
    const TireDiagnosticSummary& tires,
    const ChassisBalanceMetrics& bal,
    UnitSystem unitSystem) {
  const bool en = IsEnglishActive();
  std::array<GarageSectionAssessment, 6> out{};

  // 0. TIRES
  {
    auto& sec = out[0];
    sec.sectionName = en ? "1. TIRES (Pressures & OMI/IMO Gradient)"
                         : "1. TIRES (Presiones y Gradiente OMI/IMO)";
    int optimalCount = 0;
    int linearCount = 0;
    for (const auto& c : tires.corners) {
      if (c.pressureStatus == TirePressureStatus::Optimal) ++optimalCount;
      if (c.hasSmoothLinearGradient) ++linearCount;
    }
    if (!tires.anyThermalOverpressure && !tires.anyThermalUnderpressure &&
        !tires.anyCamberOutOfWindow && !tires.anyOverheated105C) {
      sec.status = tires.anyColdTire || tires.anyRaceOver100C ? GarageSectionStatus::Attention
                                                              : GarageSectionStatus::Optimal;
      if (en) {
        sec.whatWorksWell = tires.usingEmpiricalCalibration
                                ? ("Pressures on calibrated target (F " + FormatPressureValue(tires.targetHotPsiFront, unitSystem) +
                                   " / R " + FormatPressureValue(tires.targetHotPsiRear, unitSystem) +
                                   ") and " + std::to_string(linearCount) + "/4 tires with smooth OMI/IMO gradient (T_I-T_O <= 7 C).")
                                : ("Flat OMI/IMO crown (|dTp| <= 2 C) and " + std::to_string(linearCount) +
                                   "/4 tires with smooth linear gradient (T_I-T_O <= 7 C).");
        if (tires.anyRaceOver100C) {
          sec.whatNeedsAdjustment = "T_avg above race target (" +
                                    std::to_string(static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempPeakC, unitSystem)))) +
                                    TempUnitLabel(unitSystem) + "): monitor long-stint wear.";
        } else if (tires.anyColdTire) {
          sec.whatNeedsAdjustment = "T_avg below operating window (" +
                                    std::to_string(static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMinC, unitSystem)))) +
                                    TempUnitLabel(unitSystem) + "): run more clean laps or check cold psi.";
        } else {
          sec.whatNeedsAdjustment = "No urgent tire pressure adjustments required.";
        }
      } else {
        sec.whatWorksWell = tires.usingEmpiricalCalibration
                                ? ("Presiones en meta calibrada (Del " + FormatPressureValue(tires.targetHotPsiFront, unitSystem) +
                                   " / Tras " + FormatPressureValue(tires.targetHotPsiRear, unitSystem) +
                                   ") y " + std::to_string(linearCount) + "/4 ruedas con gradiente lineal OMI/IMO suave (T_I-T_O <= 7 C).")
                                : ("Corona OMI/IMO plana (|dTp| <= 2 C) y " + std::to_string(linearCount) +
                                   "/4 ruedas con gradiente lineal suave (T_I-T_O <= 7 C).");
        if (tires.anyRaceOver100C) {
          sec.whatNeedsAdjustment = "T_avg supera pico de carrera (" +
                                    std::to_string(static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempPeakC, unitSystem)))) +
                                    TempUnitLabel(unitSystem) + "): vigilar degradacion si es carrera.";
        } else if (tires.anyColdTire) {
          sec.whatNeedsAdjustment = "T_avg por debajo de ventana (" +
                                    std::to_string(static_cast<int>(std::lround(TempCToDisplay(tires.optimalTempMinC, unitSystem)))) +
                                    TempUnitLabel(unitSystem) + "): completar mas vueltas limpias o revisar presion.";
        } else {
          sec.whatNeedsAdjustment = "Ningun cambio urgente en presiones.";
        }
      }
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = std::to_string(optimalCount) + (en ? "/4 tires on target psi and " : "/4 ruedas en presion objetivo y ") +
                          std::to_string(linearCount) + (en ? "/4 with centered linear gradient." : "/4 con gradiente lineal centrado.");
      std::string act;
      if (en) {
        if (tires.anyThermalOverpressure) act += "Lower cold psi on over-inflated corners. ";
        if (tires.anyThermalUnderpressure) act += "Raise cold psi on under-inflated corners. ";
        if (tires.anyCamberOutOfWindow) act += "Adjust camber to keep T_I > T_O with T_I - T_O <= 7 C. ";
        if (tires.anyOverheated105C) act += "Carcass overheating: reduce slip or check pressure.";
      } else {
        if (tires.anyThermalOverpressure) act += "Bajar presion fria hacia meta calibrada en ruedas pasadas de presion. ";
        if (tires.anyThermalUnderpressure) act += "Subir presion fria hacia meta calibrada en ruedas bajas de presion. ";
        if (tires.anyCamberOutOfWindow) act += "Ajustar caida para mantener T_I > T_O con T_I - T_O <= 7 C. ";
        if (tires.anyOverheated105C) act += "Sobrecalentamiento de carcasa: reducir deslizamiento o revisar presion.";
      }
      sec.whatNeedsAdjustment = act;
    }
  }

  // 1. CHASSIS > FRONT
  {
    auto& sec = out[1];
    sec.sectionName = "2. CHASSIS > FRONT (Front ARB, Toe, Bump Rubber)";
    const bool arbChanged = (prop.frontArbSize != cur.frontArbSize || prop.frontArbSetting != cur.frontArbSetting);
    const bool bumpChanged = std::fabs(prop.frontBumpRubberLengthMm - cur.frontBumpRubberLengthMm) > 0.1f;
    const bool toeChanged = std::fabs(prop.frontToeInMm - cur.frontToeInMm) > 0.05f;
    if (!arbChanged && !bumpChanged && !toeChanged) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = "Front ARB (" + FormatFrontArb(cur.frontArbSize, cur.frontArbSetting) +
                          "), Front Toe-in (" + FormatToeValue(cur.frontToeInMm, unitSystem) +
                          ") & Bump Rubber (" + FormatLengthFineValue(cur.frontBumpRubberLengthMm, unitSystem) +
                          (en ? ") in window; Cross Weight 50.0%." : ") en ventana; Cross Weight 50.0%.");
      sec.whatNeedsAdjustment = Tr("Mantener Front ARB, Front Toe-in y Bump Rubber actuales.",
                                   "Keep current Front ARB, Front Toe-in, and Bump Rubber.");
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = Tr("Cross Weight balanceado en 50.0%.", "Cross Weight balanced at 50.0%.");
      std::string act;
      if (bumpChanged) {
        act += Tr("Reducir Front Bump Rubber (", "Reduce Front Bump Rubber (") +
               FormatLengthFineValue(cur.frontBumpRubberLengthMm, unitSystem) +
               " -> " + FormatLengthFineValue(prop.frontBumpRubberLengthMm, unitSystem) + "). ";
      }
      if (arbChanged) {
        act += Tr("Cambiar Front ARB (", "Change Front ARB (") +
               FormatFrontArb(cur.frontArbSize, cur.frontArbSetting) +
               " -> " + FormatFrontArb(prop.frontArbSize, prop.frontArbSetting) + "). ";
      }
      if (toeChanged) {
        act += Tr("Ajustar Front Toe-in (", "Adjust Front Toe-in (") +
               FormatToeValue(cur.frontToeInMm, unitSystem) +
               " -> " + FormatToeValue(prop.frontToeInMm, unitSystem) + ").";
      }
      sec.whatNeedsAdjustment = act;
    }
  }

  // 2. CHASSIS > IN-CAR DIALS
  {
    auto& sec = out[2];
    sec.sectionName = en ? "3. CHASSIS > IN-CAR DIALS (Brakes, ABS, TC - F8 Box)"
                         : "3. CHASSIS > IN-CAR DIALS (Frenos, ABS, TC - Caja F8)";
    const bool padsChanged = (prop.brakePads != cur.brakePads);
    const bool absChanged = (prop.absSetting != cur.absSetting);
    const bool tcChanged = (prop.tcSetting != cur.tcSetting);
    if (!padsChanged && !absChanged && !tcChanged &&
        bal.absActivePctOfBraking < 15.0f && bal.brakeOver80PctOfBraking < 25.0f &&
        bal.peakBrakingSlipRatio < 0.14f && bal.peakTractionSlipRatio < 0.12f) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = Tr("Frenada limpia (ABS activo ", "Clean braking (ABS active ") +
                          std::to_string(static_cast<int>(std::lround(bal.absActivePctOfBraking))) +
                          (en ? "%, peak decel " : "%, decel max ") + std::to_string(bal.peakDecelG).substr(0, 4) +
                          (en ? " G) with ABS " : " G) con ABS ") + std::to_string(cur.absSetting) +
                          " / TC " + std::to_string(cur.tcSetting) +
                          Tr(" (Brake Bias fijo 50.0%).", " (Brake Bias locked 50.0%).");
      sec.whatNeedsAdjustment = Tr("Mantener pastillas y diales F8 actuales.", "Keep current pads and F8 dials.");
    } else {
      sec.status = (padsChanged || absChanged || tcChanged) ? GarageSectionStatus::ActionNeeded : GarageSectionStatus::Attention;
      sec.whatWorksWell = Tr("Brake Bias bloqueado en 50.0% respetado.", "50.0% locked Brake Bias preserved.");
      std::string act;
      if (padsChanged) {
        const char* pName = (prop.brakePads == gr86::BrakePadCompound::LowFriction) ? "Low Friction"
                            : (prop.brakePads == gr86::BrakePadCompound::HighFriction ? "High Friction" : "Medium Friction");
        act += std::string(Tr("Cambiar Brake Pads a ", "Switch Brake Pads to ")) + pName + ". ";
      }
      if (absChanged) {
        act += Tr("Cambiar ABS Setting (", "Change ABS Setting (") + std::to_string(cur.absSetting) + " -> " + std::to_string(prop.absSetting) + (en ? ") on F8. " : ") en F8. ");
      }
      if (tcChanged) {
        act += Tr("Cambiar TC Setting (", "Change TC Setting (") + std::to_string(cur.tcSetting) + " -> " + std::to_string(prop.tcSetting) + (en ? ") on F8. " : ") en F8. ");
      }
      if (bal.brakeOver80PctOfBraking >= 25.0f) {
        act += Tr("Modular freno entre 65-80% (", "Modulate braking between 65-80% (") +
               std::to_string(static_cast<int>(std::lround(bal.brakeOver80PctOfBraking))) +
               Tr("% del frenado supera 80%).", "% of braking exceeds 80%).");
      }
      sec.whatNeedsAdjustment = act;
    }
  }

  // 3. CHASSIS > FRONT CORNERS
  {
    auto& sec = out[3];
    sec.sectionName = "4. CHASSIS > FRONT CORNERS (LF / RF)";
    const bool changed = std::fabs(prop.frontSpringRateNmm - cur.frontSpringRateNmm) > 0.1f ||
                         std::fabs(prop.frontSpringPerchOffsetMm - cur.frontSpringPerchOffsetMm) > 0.05f ||
                         prop.frontBumpClicks != cur.frontBumpClicks ||
                         prop.frontReboundClicks != cur.frontReboundClicks ||
                         std::fabs(prop.frontCamberDeg - cur.frontCamberDeg) > 0.05f;
    if (!changed) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = Tr("Muelles (", "Springs (") + FormatSpringValue(cur.frontSpringRateNmm, unitSystem) +
                          Tr("), amortiguadores y caida delantera (", "), dampers & front camber (") + FormatDegVal(cur.frontCamberDeg) +
                          Tr(") en ventana equilibrada en esta vuelta.", ") well balanced on this lap.");
      sec.whatNeedsAdjustment = Tr("Mantener esquinas delanteras sin cambios.", "Keep front corners unchanged.");
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = Tr("Simetria L+R preservada para Cross Weight 50.0%.", "L+R symmetry preserved for 50.0% Cross Weight.");
      std::string act;
      if (std::fabs(prop.frontSpringRateNmm - cur.frontSpringRateNmm) > 0.1f)
        act += "Front Spring " + FormatSpringValue(cur.frontSpringRateNmm, unitSystem) + "->" + FormatSpringValue(prop.frontSpringRateNmm, unitSystem) + ". ";
      if (std::fabs(prop.frontSpringPerchOffsetMm - cur.frontSpringPerchOffsetMm) > 0.05f)
        act += "Front Perch " + FormatPerchDelta(prop.frontSpringPerchOffsetMm - cur.frontSpringPerchOffsetMm, unitSystem) + " (L+R). ";
      if (prop.frontBumpClicks != cur.frontBumpClicks)
        act += "Front Bump " + FormatClicksVal(cur.frontBumpClicks) + "->" + FormatClicksVal(prop.frontBumpClicks) + ". ";
      if (prop.frontReboundClicks != cur.frontReboundClicks)
        act += "Front Rebound " + FormatClicksVal(cur.frontReboundClicks) + "->" + FormatClicksVal(prop.frontReboundClicks) + ". ";
      if (std::fabs(prop.frontCamberDeg - cur.frontCamberDeg) > 0.05f)
        act += "Front Camber " + FormatDegVal(cur.frontCamberDeg) + "->" + FormatDegVal(prop.frontCamberDeg) + ".";
      sec.whatNeedsAdjustment = act;
    }
  }

  // 4. CHASSIS > REAR CORNERS
  {
    auto& sec = out[4];
    sec.sectionName = "5. CHASSIS > REAR CORNERS (LR / RR)";
    const bool rearToeChanged = std::fabs(prop.rearToeInMm - cur.rearToeInMm) > 0.05f;
    const bool changed = std::fabs(prop.rearSpringRateNmm - cur.rearSpringRateNmm) > 0.1f ||
                         std::fabs(prop.rearSpringPerchOffsetMm - cur.rearSpringPerchOffsetMm) > 0.05f ||
                         prop.rearBumpClicks != cur.rearBumpClicks ||
                         prop.rearReboundClicks != cur.rearReboundClicks ||
                         std::fabs(prop.rearCamberDeg - cur.rearCamberDeg) > 0.05f ||
                         rearToeChanged;
    if (!changed) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = Tr("Muelles (", "Springs (") + FormatSpringValue(cur.rearSpringRateNmm, unitSystem) +
                          Tr("), amortiguadores traseros (simetria baja vel ", "), rear dampers (low-speed symmetry ") +
                          std::to_string(static_cast<int>(std::lround(bal.rearDamperAsymRatio * 100.0f))) +
                          "%) & Rear Toe-in (" + FormatToeValue(cur.rearToeInMm, unitSystem) +
                          Tr(") brindan traccion y estabilidad correctas.", ") deliver solid traction & stability.");
      sec.whatNeedsAdjustment = Tr("Mantener esquinas traseras sin cambios.", "Keep rear corners unchanged.");
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = Tr("Rear Toe-in positivo (>= 0 mm) respetado.", "Positive Rear Toe-in (>= 0 mm) respected.");
      std::string act;
      if (std::fabs(prop.rearSpringRateNmm - cur.rearSpringRateNmm) > 0.1f)
        act += "Rear Spring " + FormatSpringValue(cur.rearSpringRateNmm, unitSystem) + "->" + FormatSpringValue(prop.rearSpringRateNmm, unitSystem) + ". ";
      if (std::fabs(prop.rearSpringPerchOffsetMm - cur.rearSpringPerchOffsetMm) > 0.05f)
        act += "Rear Perch " + FormatPerchDelta(prop.rearSpringPerchOffsetMm - cur.rearSpringPerchOffsetMm, unitSystem) + " (L+R). ";
      if (prop.rearBumpClicks != cur.rearBumpClicks)
        act += "Rear Bump " + FormatClicksVal(cur.rearBumpClicks) + "->" + FormatClicksVal(prop.rearBumpClicks) + ". ";
      if (prop.rearReboundClicks != cur.rearReboundClicks)
        act += "Rear Rebound " + FormatClicksVal(cur.rearReboundClicks) + "->" + FormatClicksVal(prop.rearReboundClicks) + ". ";
      if (std::fabs(prop.rearCamberDeg - cur.rearCamberDeg) > 0.05f)
        act += "Rear Camber " + FormatDegVal(cur.rearCamberDeg) + "->" + FormatDegVal(prop.rearCamberDeg) + ". ";
      if (rearToeChanged)
        act += "Rear Toe-in " + FormatToeValue(cur.rearToeInMm, unitSystem) + "->" + FormatToeValue(prop.rearToeInMm, unitSystem) + ".";
      sec.whatNeedsAdjustment = act;
    }
  }

  // 5. CHASSIS > REAR
  {
    auto& sec = out[5];
    sec.sectionName = "6. CHASSIS > REAR (Rear ARB, Wing & Fuel)";
    const bool arbChanged = (prop.rearArbSize != cur.rearArbSize || prop.rearArbSetting != cur.rearArbSetting);
    const bool wingChanged = (prop.rearWingAngle != cur.rearWingAngle);
    if (!arbChanged && !wingChanged) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = "Rear ARB (" + FormatRearArb(cur.rearArbSize, cur.rearArbSetting) +
                          ") & Rear Wing (" + std::to_string(static_cast<int>(cur.rearWingAngle)) +
                          Tr(" deg) mantienen el balance aero y apoyo trasero dentro de objetivo.",
                             " deg) keep aero balance and rear support on target.");
      sec.whatNeedsAdjustment = Tr("Mantener barra trasera y aleron actuales.", "Keep current Rear ARB and Wing.");
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = Tr("Carga de combustible y Nose Weight (", "Fuel load and Nose Weight (") +
                          std::to_string(static_cast<int>(std::lround(cur.noseWeightPct))) +
                          Tr("%) monitorizados.", "%) tracked.");
      std::string act;
      if (arbChanged) {
        act += Tr("Cambiar Rear ARB (", "Change Rear ARB (") + FormatRearArb(cur.rearArbSize, cur.rearArbSetting) +
               " -> " + FormatRearArb(prop.rearArbSize, prop.rearArbSetting) + "). ";
      }
      if (wingChanged) {
        act += Tr("Cambiar Rear Wing (", "Change Rear Wing (") + std::to_string(static_cast<int>(cur.rearWingAngle)) +
               " deg -> " + std::to_string(static_cast<int>(prop.rearWingAngle)) + " deg).";
      }
      sec.whatNeedsAdjustment = act;
    }
  }

  return out;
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
    const float usGrad = (i < math.understeerGradientDeg.size())
                             ? math.understeerGradientDeg[i]
                             : 0.0f;

    // Transient kinematic yaw check (a_y = V*(yaw + dBeta/dt)) combined with steady-state
    // signed Ackermann understeer gradient (usGrad > 0 = understeer, usGrad < 0 = oversteer/countersteer)
    const float expectedYaw = SafeDivide(absLatG * 9.80665f, speedMs, 0.0f);
    const float yawRatio =
        SafeDivide(yawAbs, std::max(0.05f, expectedYaw), 1.0f);
    const bool isUndersteer = (yawRatio < 0.88f && slipAbs > 2.0f) || (usGrad > 2.0f);
    const bool isOversteer = (yawRatio > 1.20f) || (usGrad < -1.2f);

    // 1. Entry (trailing off brake while turning in)
    if (lap.brakePct[i] > 5.0f && steerAbs > 10.0f && longG < -0.15f) {
      ++entryCount;
      if (isUndersteer)
        m.entryUndersteerScore += 1.0f;
      if ((yawRatio > 1.22f && yawAbs > 0.30f) || (usGrad < -1.5f && yawAbs > 0.20f))
        m.entryOversteerScore += 1.0f;
    }
    // 2. Mid-corner (steady lateral load, low pedals)
    else if (absLatG > 0.55f && lap.brakePct[i] < 5.0f &&
             lap.throttlePct[i] < 30.0f && steerAbs > 12.0f) {
      ++midCount;
      if (isUndersteer)
        m.midCornerPushScore += 1.0f;
      if (isOversteer)
        m.midCornerLooseScore += 1.0f;
    }
    // 3. Corner exit (throttle applied while cornering)
    else if (lap.throttlePct[i] > 45.0f && absLatG > 0.50f && steerAbs > 8.0f) {
      ++exitCount;
      if ((yawRatio > 1.20f && yawAbs > 0.28f) || (usGrad < -1.2f && yawAbs > 0.20f))
        m.powerOversteerScore += 1.0f;
      if ((yawRatio < 0.87f && slipAbs > 2.0f) || (usGrad > 2.2f))
        m.pushOnExitScore += 1.0f;
    }

    // 4. High-speed aero (>125 km/h in loaded corner, >= 0.70 G to ignore straight-line kinks)
    // Filter out normal turn-in yaw lead (tire relaxation) and banked-corner Ackermann offset (~ -1.0..-1.5 deg):
    // require genuine high-speed rear over-rotation (yawRatio > 1.32 & yawAbs > 0.25), deep countersteer (usGrad < -2.2),
    // or sustained chassis slip angle (|beta| > 4.5 deg).
    if (lap.speedKmh[i] > 125.0f && absLatG > 0.70f && steerAbs > 5.0f) {
      ++aeroCount;
      if ((yawRatio < 0.86f && slipAbs > 2.0f) || (usGrad > 2.2f))
        m.aeroUndersteerScore += 1.0f;
      const float absBeta = (i < math.vehicleSlipAngleBetaDeg.size())
                                ? std::fabs(math.vehicleSlipAngleBetaDeg[i])
                                : 0.0f;
      if ((yawRatio > 1.32f && yawAbs > 0.25f) ||
          (usGrad < -2.2f && yawAbs > 0.20f) ||
          (absBeta > 4.5f && yawAbs > 0.22f))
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
  if (aeroCount >= 30) {
    m.aeroUndersteerScore /= static_cast<float>(aeroCount);
    m.aeroRearInstabilityScore /= static_cast<float>(aeroCount);
  } else {
    m.aeroUndersteerScore = 0.0f;
    m.aeroRearInstabilityScore = 0.0f;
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
      reasonLower.find("cambiar brake bias") != std::string::npos ||
      reasonLower.find("mover brake bias") != std::string::npos ||
      reasonLower.find("adjust brake bias") != std::string::npos ||
      reasonLower.find("move brake bias") != std::string::npos ||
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

  // Guardrail #7: Front & Rear Spring Perch Offset mechanical bounds (when absolute garage reading >= 10 mm)
  if (std::fabs(resultingSetup.frontSpringPerchOffsetMm) >= 10.0f &&
      (resultingSetup.frontSpringPerchOffsetMm < gr86::kMinFrontPerchOffsetMm - 0.1f ||
       resultingSetup.frontSpringPerchOffsetMm > gr86::kMaxFrontPerchOffsetMm + 0.1f)) {
    return ErrorCode::GuardrailViolation;
  }
  if (std::fabs(resultingSetup.rearSpringPerchOffsetMm) >= 10.0f &&
      (resultingSetup.rearSpringPerchOffsetMm < gr86::kMinRearPerchOffsetMm - 0.1f ||
       resultingSetup.rearSpringPerchOffsetMm > gr86::kMaxRearPerchOffsetMm + 0.1f)) {
    return ErrorCode::GuardrailViolation;
  }

  // Guardrail #8: Front & Rear minimum legal static ride heights (when populated)
  if ((resultingSetup.rideHeightMm[0] > 1.0f &&
       resultingSetup.rideHeightMm[0] < gr86::kMinFrontRideHeightMm - 0.1f) ||
      (resultingSetup.rideHeightMm[1] > 1.0f &&
       resultingSetup.rideHeightMm[1] < gr86::kMinFrontRideHeightMm - 0.1f) ||
      (resultingSetup.rideHeightMm[2] > 1.0f &&
       resultingSetup.rideHeightMm[2] < gr86::kMinRearRideHeightMm - 0.1f) ||
      (resultingSetup.rideHeightMm[3] > 1.0f &&
       resultingSetup.rideHeightMm[3] < gr86::kMinRearRideHeightMm - 0.1f)) {
    return ErrorCode::GuardrailViolation;
  }

  return Result<void>::Ok();
}

SetupDiagnosticReport
DiagnoseGr86Setup(const TelemetryRecording &recording,
                  const TelemetryAnalysisResult *lapAnalysis,
                  int selectedLapIndex,
                  UnitSystem unitSystem,
                  const TireCalibrationProfile *calibration) {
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

                                            // For tire pressures/temps/wear, ALWAYS use the stabilized end-of-stint lap
                                            // (last valid timed lap of the same stint, or final valid lap of the stint)
                                            // instead of an early record lap where tires have not reached thermal equilibrium.
                                            const LapTelemetryData *tireRefLap = chosenLap;
                                            if (chosenLap != nullptr && !report.stint.validLaps.empty()) {
                                              const LapTelemetryData *sameStintLast = nullptr;
                                              for (const LapTelemetryData *vl : report.stint.validLaps) {
                                                if (vl != nullptr && vl->stintIndex == chosenLap->stintIndex) {
                                                  sameStintLast = vl;
                                                }
                                              }
                                              tireRefLap = (sameStintLast != nullptr)
                                                               ? sameStintLast
                                                               : report.stint.validLaps.back();
                                            }

                                            report.tires =
                                                AnalyzeTireDiagnostics(
                                                    recording.metadata.setup,
                                                    report.stint, tireRefLap,
                                                    calibration);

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
                                              const bool en = IsEnglishActive();
                                              report.warnings.push_back(
                                                  report.stint.summaryMessage);
                                              report.warnings.push_back(
                                                  en ? ("Advisory deterministic analysis on lap #" +
                                                        std::to_string(chosenLap->lapNumber) +
                                                        " (complete >= 3 consecutive clean laps to validate a race setup).")
                                                     : ("Analisis determinista orientativo sobre la vuelta #" +
                                                        std::to_string(chosenLap->lapNumber) +
                                                        " (completa >= 3 vueltas limpias consecutivas para validar setup de carrera)."));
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

                                            // Unify damper velocity histograms with Chassis, Roll & Suspension Lab
                                            // across multi-lap stints so both views always agree on Bump/Rebound clicks.
                                            float frontDamperAsym =
                                                0.5f *
                                                (math.damperHistograms[0]
                                                     .lowSpeedAsymmetryRatio +
                                                 math.damperHistograms[1]
                                                     .lowSpeedAsymmetryRatio);
                                            float rearDamperAsym =
                                                0.5f *
                                                (math.damperHistograms[2]
                                                     .lowSpeedAsymmetryRatio +
                                                 math.damperHistograms[3]
                                                     .lowSpeedAsymmetryRatio);
                                            float frontLowPct =
                                                0.5f * ((math.damperHistograms[0].lowSpeedBumpPct +
                                                         math.damperHistograms[0].lowSpeedReboundPct) +
                                                        (math.damperHistograms[1].lowSpeedBumpPct +
                                                         math.damperHistograms[1].lowSpeedReboundPct));
                                            float frontHighPct =
                                                0.5f * ((math.damperHistograms[0].highSpeedBumpPct +
                                                         math.damperHistograms[0].highSpeedReboundPct) +
                                                        (math.damperHistograms[1].highSpeedBumpPct +
                                                         math.damperHistograms[1].highSpeedReboundPct));
                                            float rearLowPct =
                                                0.5f * ((math.damperHistograms[2].lowSpeedBumpPct +
                                                         math.damperHistograms[2].lowSpeedReboundPct) +
                                                        (math.damperHistograms[3].lowSpeedBumpPct +
                                                         math.damperHistograms[3].lowSpeedReboundPct));
                                            float rearHighPct =
                                                0.5f * ((math.damperHistograms[2].highSpeedBumpPct +
                                                         math.damperHistograms[2].highSpeedReboundPct) +
                                                        (math.damperHistograms[3].highSpeedBumpPct +
                                                         math.damperHistograms[3].highSpeedReboundPct));

                                            const auto stintSusp =
                                                AnalyzeStintChassisAndSuspension(recording, unitSystem);
                                            if (recording.laps.size() > 1 && stintSusp.valid &&
                                                stintSusp.lapsAggregated > 1) {
                                              const float fLowCheck =
                                                  0.5f * (stintSusp.corners[0].lowSpeedTimePct +
                                                          stintSusp.corners[1].lowSpeedTimePct);
                                              const float rLowCheck =
                                                  0.5f * (stintSusp.corners[2].lowSpeedTimePct +
                                                          stintSusp.corners[3].lowSpeedTimePct);
                                              if (fLowCheck > 1.0f && rLowCheck > 1.0f) {
                                                frontDamperAsym =
                                                    0.005f * (stintSusp.corners[0].lowSpeedSymmetryPct +
                                                              stintSusp.corners[1].lowSpeedSymmetryPct);
                                                rearDamperAsym =
                                                    0.005f * (stintSusp.corners[2].lowSpeedSymmetryPct +
                                                              stintSusp.corners[3].lowSpeedSymmetryPct);
                                                frontLowPct = fLowCheck;
                                                frontHighPct =
                                                    0.5f * (stintSusp.corners[0].highSpeedTimePct +
                                                            stintSusp.corners[1].highSpeedTimePct);
                                                rearLowPct = rLowCheck;
                                                rearHighPct =
                                                    0.5f * (stintSusp.corners[2].highSpeedTimePct +
                                                            stintSusp.corners[3].highSpeedTimePct);
                                              }
                                            }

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
                                            report.balance.frontLowSpeedTimePct = frontLowPct;
                                            report.balance.frontHighSpeedTimePct = frontHighPct;
                                            report.balance.rearLowSpeedTimePct = rearLowPct;
                                            report.balance.rearHighSpeedTimePct = rearHighPct;

                                            // Compute dedicated braking & ABS metrics directly from the analyzed lap
                                            {
                                              std::size_t brakeSamples = 0;
                                              std::size_t absOnBrakeSamples = 0;
                                              std::size_t over80Samples = 0;
                                              const std::size_t ln = refLap.size();
                                              for (std::size_t i = 0; i < ln; ++i) {
                                                const float brk = (i < refLap.brakePct.size()) ? refLap.brakePct[i] : 0.0f;
                                                const float decel = (i < refLap.longAccelG.size()) ? -refLap.longAccelG[i] : 0.0f;
                                                if (brk > report.balance.maxBrakePct) report.balance.maxBrakePct = brk;
                                                if (decel > report.balance.peakDecelG) report.balance.peakDecelG = decel;
                                                if (brk > 10.0f) {
                                                  ++brakeSamples;
                                                  if (brk > 80.0f) ++over80Samples;
                                                  if (i < refLap.absActive.size() && refLap.absActive[i] > 0.5f) {
                                                    ++absOnBrakeSamples;
                                                  }
                                                }
                                              }
                                              report.balance.absActivePctOfBraking =
                                                  SafeDivide(static_cast<float>(absOnBrakeSamples) * 100.0f,
                                                             static_cast<float>(brakeSamples), 0.0f);
                                              report.balance.brakeOver80PctOfBraking =
                                                  SafeDivide(static_cast<float>(over80Samples) * 100.0f,
                                                             static_cast<float>(brakeSamples), 0.0f);
                                            }
                                            report.balance.maxFrontBumpstopMm =
                                                math.maxFrontBumpstopPenetrationMm;
                                            report.balance.bumpstopContactPct =
                                                math.bumpstopContactPctOfLap;
                                            report.balance.optimalSlipAngleBetaDeg =
                                                math.optimalSlipAngleBetaDeg;
                                            report.balance.peakLateralGripG =
                                                math.peakLateralGripG;
                                            report.balance.overSlipDropoffPct =
                                                math.overSlipDropoffPct;
                                            report.balance.meanEntryUndersteerGradDeg =
                                                math.meanEntryUndersteerGradDeg;
                                            report.balance.meanMidUndersteerGradDeg =
                                                math.meanMidUndersteerGradDeg;
                                            report.balance.meanExitUndersteerGradDeg =
                                                math.meanExitUndersteerGradDeg;
                                            report.balance.maxFrontThermalRateCS =
                                                math.maxFrontThermalRateCS;
                                            report.balance.meanCorneringThermalRateCS =
                                                math.meanCorneringThermalRateCS;
                                            report.balance.thermalHotspotDistMeters =
                                                math.thermalHotspotDistMeters;
                                            report.balance.maxFrontSurfaceSpikeC =
                                                math.maxFrontSurfaceSpikeC;
                                            report.balance.peakBrakingSlipRatio =
                                                math.peakBrakingSlipRatio;
                                            report.balance.peakTractionSlipRatio =
                                                math.peakTractionSlipRatio;
                                            report.balance.peakGripHotPressurePsi =
                                                math.peakGripHotPressurePsi;
                                            report.balance.hasEmpiricalTireModelData =
                                                math.hasEmpiricalTireModelData;

                                            // Guardrail #5 (AGENTS.md Section
                                            // 10): If driver error (e.g. early
                                            // throttle or ABS abuse) dominates,
                                            // note technique correction first
                                            // before aggressive mechanical
                                            // changes.
                                            if (lapAnalysis != nullptr &&
                                                lapAnalysis->hasEarlyThrottle) {
                                              report.warnings.push_back(Tr(
                                                  "Aviso de tecnica: aceleracion prematura antes del vertice detectada; corrige el gas antes de ablandar barras delanteras.",
                                                  "Technique warning: premature throttle before apex detected; fix throttle timing before softening front ARBs."));
                                            }
                                            if (refLap.hasCarDamage) {
                                              report.warnings.push_back(Tr(
                                                  "ADVERTENCIA DE DANOS: la vuelta analizada registra reparaciones pendientes (PitRepairLeft > 0). No apliques cambios de setup hasta revisar una vuelta sin danos.",
                                                  "DAMAGE WARNING: the analyzed lap has active pit repairs pending (PitRepairLeft > 0). Do not tune setup until inspecting an undamaged lap."));
                                            }
                                            if (math.hasTcCutMetrics && math.tcCutActivePctOfThrottle > 5.0f) {
                                              report.warnings.push_back(
                                                  IsEnglishActive()
                                                      ? ("Active TC cut on exit (" + std::to_string(static_cast<int>(math.tcCutActivePctOfThrottle)) +
                                                         "% of throttle, peak " + std::to_string(static_cast<int>(math.maxTcCutPct)) +
                                                         "%): check steering unwind or rear traction (Rear Bump / Rear ARB).")
                                                      : ("Corte de TC activo en salida (" + std::to_string(static_cast<int>(math.tcCutActivePctOfThrottle)) +
                                                         "% del gas, pico " + std::to_string(static_cast<int>(math.maxTcCutPct)) +
                                                         "%): revisa apertura de volante o traccion trasera (Rear Bump / Rear ARB)."));
                                            }
                                            if (math.hasFfbClippingMetrics && math.ffbClippingPct > 8.0f) {
                                              report.warnings.push_back(
                                                  IsEnglishActive()
                                                      ? ("FFB clipping detected (" + std::to_string(static_cast<int>(math.ffbClippingPct)) +
                                                         "% in corners): reduce iRacing FFB strength (F9 Auto) to feel front tire saturation clearly.")
                                                      : ("Clipping de FFB detectado (" + std::to_string(static_cast<int>(math.ffbClippingPct)) +
                                                         "% en curva): baja la fuerza FFB en iRacing (F9 Auto) para sentir mejor el limite delantero."));
                                            }

                                            const bool en = IsEnglishActive();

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
                                              const int minClick = (curClicks >= 1) ? static_cast<int>(gr86::kMinDamperClicks) : -10;
                                              const int8_t nextClicks =
                                                  static_cast<int8_t>(
                                                      std::max<int>(curClicks -
                                                                        step,
                                                                    minClick));
                                              report.proposedSetup
                                                  .frontBumpClicks = nextClicks;
                                              const std::string clicksDeltaStr =
                                                  std::to_string(nextClicks - curClicks) + (en ? " clicks" : " clics");
                                              const std::string reason =
                                                  (m.entryUndersteerScore > 0.12f)
                                                      ? (en ? ("Entry understeer: lowering Front Bump Stiffness (" + clicksDeltaStr +
                                                               ") softens compression and speeds up front weight transfer under braking.")
                                                            : ("Subviraje en entrada: bajar Front Bump Stiffness (" +
                                                               std::to_string(nextClicks - curClicks) +
                                                               " clics) ablanda la compresion y acelera la transferencia de peso al morro en frenada."))
                                                      : Tr("Asimetria en amortiguador delantero (exceso de compresion en baja velocidad): bajar Front Bump mejora absorcion en frenada y baches.",
                                                           "Front damper asymmetry (excess low-speed compression): softening Front Bump improves braking & bump compliance.");
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Bump Stiffness",
                                                      FormatClicksVal(curClicks),
                                                      FormatClicksVal(nextClicks),
                                                      Tr("Subir Rear Rebound (+2 clics) o ablandar Front ARB si persiste subviraje en entrada.",
                                                         "Raise Rear Rebound (+2 clicks) or soften Front ARB if entry understeer persists."),
                                                      reason,
                                                      SetupScenarioId::EntryUndersteer,
                                                      true});

                                              if (m.entryUndersteerScore > 0.18f) {
                                                const int8_t curRearReb =
                                                    report.proposedSetup.rearReboundClicks;
                                                const int8_t nextRearReb = static_cast<int8_t>(
                                                    std::min<int>(curRearReb + 2, gr86::kMaxDamperClicks));
                                                if (nextRearReb != curRearReb) {
                                                  report.proposedSetup.rearReboundClicks = nextRearReb;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Rebound Stiffness",
                                                          FormatClicksVal(curRearReb),
                                                          FormatClicksVal(nextRearReb),
                                                          Tr("Verificar estabilidad en frenada fuerte.",
                                                             "Verify stability under heavy braking."),
                                                          Tr("En el GR86, subir Rear Rebound (+2 clics) reduce la resistencia a la extension trasera al frenar y ayuda a rotar en entrada.",
                                                             "On GR86, raising Rear Rebound (+2 clicks) reduces rear extension resistance under braking and helps turn-in rotation."),
                                                          SetupScenarioId::EntryUndersteer,
                                                          false});
                                                }
                                              }
                                            }

                                            // Scenario 2: Entry Oversteer
                                            // (Brake Bias is LOCKED at 50.0% -> per official GR86 manual,
                                            // LOWER Rear Rebound clicks = MORE resistant to expanding under braking)
                                            if (m.entryOversteerScore > 0.12f ||
                                                rearDamperAsym < -0.18f) {
                                              const int8_t curClicks =
                                                  report.proposedSetup.rearReboundClicks;
                                              const int step =
                                                  (m.entryOversteerScore > 0.12f) ? 2 : 1;
                                              const int minRebClick = (curClicks >= 1) ? static_cast<int>(gr86::kMinDamperClicks) : -10;
                                              const int8_t nextClicks = static_cast<int8_t>(
                                                  std::max<int>(curClicks - step, minRebClick));
                                              report.proposedSetup.rearReboundClicks = nextClicks;
                                              const std::string reason =
                                                  (m.entryOversteerScore > 0.12f)
                                                      ? (en ? ("Entry oversteer: on GR86, lowering Rear Rebound (" +
                                                               std::to_string(nextClicks - curClicks) +
                                                               " clicks) increases extension resistance and stabilizes the rear under braking.")
                                                            : ("Sobreviraje en entrada: en el GR86, bajar Rear Rebound (" +
                                                               std::to_string(nextClicks - curClicks) +
                                                               " clics) aumenta la resistencia a la extension trasera y estabiliza la zaga al frenar."))
                                                      : Tr("Extension trasera demasiado rapida en baja velocidad (histograma): bajar Rear Rebound controla el cabeceo al frenar.",
                                                           "Rear low-speed rebound too fast (histogram): lowering Rear Rebound controls pitch under braking.");
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Rebound Stiffness",
                                                      FormatClicksVal(curClicks),
                                                      FormatClicksVal(nextClicks),
                                                      Tr("Aumentar Rear Spring Perch Offset (+1.0 mm L+R) para bajar zaga o subir Rear Toe-in (+). (Brake Bias fijo 50%).",
                                                         "Raise Rear Spring Perch Offset (+1.0 mm L+R) to lower rear or add Rear Toe-in (+). (Brake Bias locked 50%)."),
                                                      reason,
                                                      SetupScenarioId::EntryOversteer,
                                                      true});

                                              if (m.entryOversteerScore > 0.18f) {
                                                const auto &baseSetup = recording.metadata.setup;
                                                const float estRearRhAfter =
                                                    EstimateEffectiveMinRearRideHeightMm(baseSetup, report.proposedSetup) - 1.0f;
                                                const auto [rearPerchMin, rearPerchMax] =
                                                    EffectiveAxlePerchMinMaxMm(baseSetup, report.proposedSetup, false);
                                                if (estRearRhAfter >= gr86::kMinRearRideHeightMm &&
                                                    rearPerchMax + 1.0f <= gr86::kMaxRearPerchOffsetMm) {
                                                  const float curPerch =
                                                      report.proposedSetup.rearSpringPerchOffsetMm;
                                                  const float nextPerch = curPerch + 1.0f;
                                                  report.proposedSetup.rearSpringPerchOffsetMm = nextPerch;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Spring Perch Offset",
                                                          FormatPerchVal(curPerch, unitSystem),
                                                          FormatPerchVal(nextPerch, unitSystem),
                                                          Tr("Ajustar LR y RR juntos para mantener Cross Weight en 50.0%.",
                                                             "Adjust LR and RR equally to hold Cross Weight at 50.0%."),
                                                          (en ? ("Increasing Rear Spring Perch Offset (" + FormatPerchDelta(+1.0f, unitSystem) +
                                                                 ") lowers rear ride height, cuts rake, and calms corner entry.")
                                                              : ("Aumentar Rear Spring Perch Offset (" + FormatPerchDelta(+1.0f, unitSystem) +
                                                                 ") baja la altura trasera, reduce rake y calma la entrada.")),
                                                          SetupScenarioId::EntryOversteer,
                                                          false});
                                                } else {
                                                  report.warnings.push_back(Tr(
                                                      "No se propuso bajar la zaga (+1.0 mm Rear Spring Perch Offset) porque la altura trasera ya esta en el limite legal de iRacing (>= 114.0 mm / 4.49 in) o el perch alcanzo su tope (125 mm).",
                                                      "Skipped lowering the rear (+1.0 mm Rear Spring Perch Offset) because Rear Ride Height is already at the iRacing legal floor (>= 114.0 mm / 4.49 in) or perch is at its mechanical limit (125 mm)."));
                                                }
                                              }
                                            }

                                            // Scenario 3: Mid-Corner Push (plus Bumpstop engagement check)
                                            if (math.maxFrontBumpstopPenetrationMm > 0.5f) {
                                              const float curGap =
                                                  report.proposedSetup.frontBumpRubberLengthMm;
                                              if (curGap > 0.5f) {
                                                // Step along real discrete iRacing GR86 BumpRubberLength options: 0.030 -> 0.025 -> 0.020 -> 0.000
                                                const float nextGap = (curGap > 27.5f) ? 25.0f : ((curGap > 22.5f) ? 20.0f : 0.0f);
                                                report.proposedSetup.frontBumpRubberLengthMm = nextGap;
                                                auto fmtGarageBump = [unitSystem](float mm) {
                                                  char b[64]{};
                                                  std::snprintf(b, sizeof(b), "%.3f (%s)", mm / 1000.0f,
                                                                FormatLengthFineValue(mm, unitSystem).c_str());
                                                  return std::string(b);
                                                };

                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Front Bump Rubber",
                                                        fmtGarageBump(curGap),
                                                        fmtGarageBump(nextGap),
                                                        Tr("Subir Front Spring Rate o reducir Front Perch Offset (-1.0 mm L+R) si persiste tope.",
                                                           "Raise Front Spring Rate or lower Front Perch Offset (-1.0 mm L+R) if bottoming persists."),
                                                        (en ? ("Front bump-rubber contact detected: reducing Front Bump Rubber Length (" +
                                                               FormatPerchDelta(nextGap - curGap, unitSystem) +
                                                               ") restores free suspension travel.")
                                                            : ("Contacto con tope de goma delantero detectado: reducir Front Bump Rubber Length (" +
                                                               FormatPerchDelta(nextGap - curGap, unitSystem) +
                                                               ") recupera recorrido libre de suspension.")),
                                                        SetupScenarioId::MidCornerPush,
                                                        true});
                                              }

                                              if (math.maxFrontBumpstopPenetrationMm > 2.0f) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = gr86::StepFrontSpringRateNmm(curFS, +1);
                                                if (nextFS > curFS + 0.1f) {
                                                  report.proposedSetup.frontSpringRateNmm = nextFS;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Rate",
                                                          FormatSpringValue(curFS, unitSystem),
                                                          FormatSpringValue(nextFS, unitSystem),
                                                          Tr("Compensar altura con Front Spring Perch Offset en pares L+R.",
                                                             "Compensate ride height via symmetrical L+R Front Spring Perch Offset."),
                                                          Tr("Penetracion severa de tope delantero (>2 mm): endurecer Front Spring Rate sostiene el morro en frenada y evita apoyar sobre el bump rubber.",
                                                             "Severe front bumpstop penetration (>2 mm): stiffening Front Spring Rate supports the nose under braking and keeps off the bump rubber."),
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }

                                                const auto &baseSetup = recording.metadata.setup;
                                                const auto [frontPerchMin, frontPerchMax] =
                                                    EffectiveAxlePerchMinMaxMm(baseSetup, report.proposedSetup, true);
                                                if (frontPerchMin - 1.0f >= gr86::kMinFrontPerchOffsetMm) {
                                                  const float curFPerch =
                                                      report.proposedSetup.frontSpringPerchOffsetMm;
                                                  const float nextFPerch = curFPerch - 1.0f;
                                                  report.proposedSetup.frontSpringPerchOffsetMm = nextFPerch;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Perch Offset",
                                                          FormatPerchVal(curFPerch, unitSystem),
                                                          FormatPerchVal(nextFPerch, unitSystem),
                                                          Tr("Modificar LF y RF identicos para mantener Cross Weight 50.0%.",
                                                             "Match LF and RF changes to keep Cross Weight at 50.0%."),
                                                          (en ? ("Lowering Front Spring Perch Offset (" + FormatPerchDelta(-1.0f, unitSystem) +
                                                                 ") adds preload and raises front ride height for extra bump travel.")
                                                              : ("Reducir Front Spring Perch Offset (" + FormatPerchDelta(-1.0f, unitSystem) +
                                                                 ") aumenta precarga y sube altura delantera dando mas recorrido libre.")),
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                } else {
                                                  report.warnings.push_back(Tr(
                                                      "Front Spring Perch Offset ya alcanzo su limite minimo mecanico (70.0 mm / 2.76 in); no es posible subir mas el morro por perch.",
                                                      "Front Spring Perch Offset is already at its minimum mechanical limit (70.0 mm / 2.76 in); cannot raise front ride height further via perch."));
                                                }
                                              }
                                            } else if (m.midCornerPushScore > 0.12f &&
                                                       !(lapAnalysis && lapAnalysis->hasEarlyThrottle)) {
                                              const auto curSize = report.proposedSetup.frontArbSize;
                                              const uint8_t curSet = report.proposedSetup.frontArbSetting;
                                              if (curSize == gr86::FrontArbSize::Stiff) {
                                                report.proposedSetup.frontArbSize = gr86::FrontArbSize::Soft;
                                                report.proposedSetup.frontArbSetting = 2;
                                              } else if (curSize == gr86::FrontArbSize::Soft && curSet < 3) {
                                                report.proposedSetup.frontArbSetting =
                                                    static_cast<uint8_t>(curSet + 1);
                                              }
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front ARB",
                                                      FormatFrontArb(curSize, curSet),
                                                      FormatFrontArb(report.proposedSetup.frontArbSize,
                                                                     report.proposedSetup.frontArbSetting),
                                                      Tr("Ablandar Front Spring Rate o reducir Rear Perch Offset (-1.0 mm L+R).",
                                                         "Soften Front Spring Rate or reduce Rear Perch Offset (-1.0 mm L+R)."),
                                                      Tr("Subviraje en apoyo (mid-corner push): ablandar la barra delantera aumenta el agarre mecanico del eje directriz.",
                                                         "Mid-corner push: softening the front ARB increases mechanical front axle grip."),
                                                      SetupScenarioId::MidCornerPush,
                                                      true});

                                              if (!stintSusp.splitterBottomingDetected) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = gr86::StepFrontSpringRateNmm(curFS, -1);
                                                if (nextFS < curFS - 0.1f) {
                                                  report.proposedSetup.frontSpringRateNmm = nextFS;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Rate",
                                                          FormatSpringValue(curFS, unitSystem),
                                                          FormatSpringValue(nextFS, unitSystem),
                                                          Tr("Vigilar contacto con Front Bump Rubber tras ablandar.",
                                                             "Watch Front Bump Rubber contact after softening."),
                                                          Tr("Subviraje sostenido en apoyo: ablandar Front Spring Rate al siguiente escalon discreto del GR86 mejora el agarre mecanico delantero en mitad de curva.",
                                                             "Sustained mid-corner understeer: softening Front Spring Rate to the next discrete GR86 option adds front mechanical grip."),
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }
                                              }
                                            }

                                            // Scenario 4: Mid-Corner Loose
                                            if (m.midCornerLooseScore > 0.12f) {
                                              const auto curSize = report.proposedSetup.rearArbSize;
                                              const uint8_t curSet = report.proposedSetup.rearArbSetting;
                                              if (curSize == gr86::RearArbSize::Soft && curSet == 2) {
                                                report.proposedSetup.rearArbSetting = 1;
                                              } else {
                                                report.proposedSetup.rearArbSize =
                                                    gr86::RearArbSize::Disconnected;
                                                report.proposedSetup.rearArbSetting = 1;
                                              }
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear ARB",
                                                      FormatRearArb(curSize, curSet),
                                                      FormatRearArb(report.proposedSetup.rearArbSize,
                                                                    report.proposedSetup.rearArbSetting),
                                                      Tr("Ablandar Rear Spring Rate o aumentar Rear Toe-in (+).",
                                                         "Soften Rear Spring Rate or add Rear Toe-in (+)."),
                                                      Tr("Sobreviraje en apoyo: ablandar o desconectar la Rear ARB estabiliza la transferencia lateral trasera.",
                                                         "Mid-corner loose: softening or disconnecting the Rear ARB stabilizes rear lateral load transfer."),
                                                      SetupScenarioId::MidCornerLoose,
                                                      true});
                                            }

                                            // Scenario 5: Power Oversteer on Exit
                                            if (m.powerOversteerScore > 0.12f) {
                                              const float curSpring =
                                                  report.proposedSetup.rearSpringRateNmm;
                                              const float nextSpring = gr86::StepRearSpringRateNmm(curSpring, -1);
                                              if (nextSpring < curSpring - 0.1f) {
                                                report.proposedSetup.rearSpringRateNmm = nextSpring;

                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Spring Rate",
                                                        FormatSpringValue(curSpring, unitSystem),
                                                        FormatSpringValue(nextSpring, unitSystem),
                                                        Tr("Subir Rear Bump (+2 clics) para traccion o desconectar Rear ARB.",
                                                           "Raise Rear Bump (+2 clicks) for traction or disconnect Rear ARB."),
                                                        Tr("Sobreviraje en aceleracion: bajar Rear Spring Rate al siguiente escalon discreto del GR86 maximiza el agarre mecanico trasero en salida.",
                                                           "Power oversteer: stepping Rear Spring Rate down to the next discrete GR86 option maximizes rear mechanical grip on corner exit."),
                                                        SetupScenarioId::PowerOversteer,
                                                        true});
                                              }

                                              const int8_t curRBump = report.proposedSetup.rearBumpClicks;
                                              const int8_t nextRBump =
                                                  static_cast<int8_t>(std::min<int>(curRBump + 2, gr86::kMaxDamperClicks));
                                              if (nextRBump != curRBump) {
                                                report.proposedSetup.rearBumpClicks = nextRBump;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Bump Stiffness",
                                                        FormatClicksVal(curRBump),
                                                        FormatClicksVal(nextRBump),
                                                        Tr("En pistas muy bacheadas usar solo +1 clic.",
                                                           "On very bumpy tracks use +1 click only."),
                                                        Tr("Segun manual GR86, subir Rear Bump Stiffness (+2 clics) controla la compresion trasera y aumenta la traccion al acelerar.",
                                                           "Per GR86 manual, stiffening Rear Bump (+2 clicks) controls rear squat and boosts corner-exit traction."),
                                                        SetupScenarioId::PowerOversteer,
                                                        false});
                                              }
                                            }

                                            // Scenario 6: Push on Exit
                                            if (m.pushOnExitScore > 0.12f) {
                                              const int8_t curReb =
                                                  report.proposedSetup.frontReboundClicks;
                                              const int8_t nextReb =
                                                  static_cast<int8_t>(std::min<int>(curReb + 2, gr86::kMaxDamperClicks));
                                              report.proposedSetup.frontReboundClicks = nextReb;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Rebound Stiffness",
                                                      FormatClicksVal(curReb),
                                                      FormatClicksVal(nextReb),
                                                      Tr("Bajar Rear Bump (-2 clics) y reducir Rear Perch Offset (-1.0 mm L+R).",
                                                         "Soften Rear Bump (-2 clicks) and reduce Rear Perch Offset (-1.0 mm L+R)."),
                                                      Tr("Subviraje en aceleracion: en el GR86, subir Front Rebound (+2 clics) reduce resistencia a la extension delantera, aumentando agarre mecanico del morro al acelerar.",
                                                         "Push on exit: on GR86, raising Front Rebound (+2 clicks) eases front extension resistance, adding front mechanical grip on throttle."),
                                                      SetupScenarioId::PushOnExit,
                                                      true});

                                              const int8_t curRBump = report.proposedSetup.rearBumpClicks;
                                              const int minRBump = (curRBump >= 1) ? static_cast<int>(gr86::kMinDamperClicks) : -10;
                                              const int8_t nextRBump =
                                                  static_cast<int8_t>(std::max<int>(curRBump - 2, minRBump));
                                              if (nextRBump != curRBump) {
                                                report.proposedSetup.rearBumpClicks = nextRBump;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Bump Stiffness",
                                                        FormatClicksVal(curRBump),
                                                        FormatClicksVal(nextRBump),
                                                        Tr("Mantener Perch Offset en pares L+R.",
                                                           "Keep Perch Offset matched L+R."),
                                                        Tr("Segun manual GR86, bajar Rear Bump Stiffness (-2 clics) ablanda la compresion trasera y reduce el subviraje en aceleracion.",
                                                           "Per GR86 manual, softening Rear Bump (-2 clicks) reduces exit understeer."),
                                                        SetupScenarioId::PushOnExit,
                                                        false});
                                              }

                                              const auto &baseSetup = recording.metadata.setup;
                                              const auto [rearPerchMin, rearPerchMax] =
                                                  EffectiveAxlePerchMinMaxMm(baseSetup, report.proposedSetup, false);
                                              if (rearPerchMin - 1.0f >= gr86::kMinRearPerchOffsetMm) {
                                                const float curRPerch =
                                                    report.proposedSetup.rearSpringPerchOffsetMm;
                                                const float nextRPerch = curRPerch - 1.0f;
                                                report.proposedSetup.rearSpringPerchOffsetMm = nextRPerch;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Spring Perch Offset",
                                                        FormatPerchVal(curRPerch, unitSystem),
                                                        FormatPerchVal(nextRPerch, unitSystem),
                                                        Tr("Ajustar LR y RR identicos (Cross Weight 50.0%).",
                                                           "Adjust LR and RR equally (50.0% Cross Weight)."),
                                                        (en ? ("Lowering Rear Spring Perch Offset (" + FormatPerchDelta(-1.0f, unitSystem) +
                                                               ") adds preload and raises the rear (positive rake), loading the front axle on throttle.")
                                                            : ("Reducir Rear Spring Perch Offset (" + FormatPerchDelta(-1.0f, unitSystem) +
                                                               ") aumenta precarga y eleva la zaga (rake positivo), cargando el eje delantero al abrir gas.")),
                                                        SetupScenarioId::PushOnExit,
                                                        false});
                                              } else {
                                                report.warnings.push_back(Tr(
                                                    "Rear Spring Perch Offset ya alcanzo su limite minimo mecanico (65.0 mm / 2.56 in); no es posible elevar mas la zaga por perch.",
                                                    "Rear Spring Perch Offset is already at its minimum mechanical limit (65.0 mm / 2.56 in); cannot raise rear ride height further via perch."));
                                              }
                                            }

                                            // Scenarios 7 & 8: High-Speed Aero Balance & GR86 Drag Awareness (>125 km/h)
                                            // Mutually exclusive net-balance check + fast-track drag guard (>=195 km/h, e.g. Watkins Glen, Spa, Monza).
                                            float lapTopSpeedKmh = 0.0f;
                                            for (float spd : refLap.speedKmh) {
                                              if (spd > lapTopSpeedKmh) lapTopSpeedKmh = spd;
                                            }
                                            if (report.stintAggregate.valid && report.stintAggregate.topSpeedKmh > lapTopSpeedKmh) {
                                              lapTopSpeedKmh = report.stintAggregate.topSpeedKmh;
                                            }
                                            const bool isHighSpeedDragTrack = (lapTopSpeedKmh >= 195.0f);
                                            const auto curWing = report.proposedSetup.rearWingAngle;
                                            const float instabilityTrigger =
                                                (isHighSpeedDragTrack && curWing == gr86::RearWingAngle::Deg10)
                                                    ? 0.38f
                                                    : (isHighSpeedDragTrack ? 0.28f : 0.22f);

                                            const bool needLessWingForPush =
                                                (m.aeroUndersteerScore > 0.16f &&
                                                 m.aeroUndersteerScore > m.aeroRearInstabilityScore + 0.05f);
                                            const bool needLessWingForDrag =
                                                (isHighSpeedDragTrack &&
                                                 curWing != gr86::RearWingAngle::Deg5 &&
                                                 m.aeroRearInstabilityScore < 0.08f);
                                            const bool needMoreWingForStability =
                                                (m.aeroRearInstabilityScore > instabilityTrigger &&
                                                 m.aeroRearInstabilityScore > m.aeroUndersteerScore + 0.08f);

                                            if ((needLessWingForPush || needLessWingForDrag) &&
                                                curWing != gr86::RearWingAngle::Deg5) {
                                              const auto nextWing =
                                                  (curWing == gr86::RearWingAngle::Deg15)
                                                      ? gr86::RearWingAngle::Deg10
                                                      : gr86::RearWingAngle::Deg5;
                                              report.proposedSetup.rearWingAngle = nextWing;
                                              const std::string wingReason =
                                                  needLessWingForPush
                                                      ? std::string(Tr("Subviraje aerodinamico (>125 km/h): reducir un paso el aleron trasero desplaza el balance aero hacia adelante y reduce drag.",
                                                                       "High-speed aero understeer (>125 km/h): stepping Rear Wing down one notch shifts aero balance forward and cuts drag."))
                                                      : (IsEnglish(GetActiveLanguage())
                                                             ? ("High-speed drag track (top speed " + std::to_string(static_cast<int>(lapTopSpeedKmh)) +
                                                                " km/h) with stable rear (<8% high-speed instability): stepping Rear Wing down cuts GR86 aero drag for straight-line speed.")
                                                             : ("Circuito rapido sensible al drag (punta " + std::to_string(static_cast<int>(lapTopSpeedKmh)) +
                                                                " km/h) con trasera estable (<8% inestabilidad rapida): bajar un paso el aleron reduce drag y gana velocidad punta en el GR86."));
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Wing Angle",
                                                      std::to_string(static_cast<int>(curWing)) + " deg",
                                                      std::to_string(static_cast<int>(nextWing)) + " deg",
                                                      Tr("Si notas la trasera algo suelta en curvas rapidas, compensa con +0.5 mm de Rear Toe-in antes de volver a subir ala.",
                                                         "If the rear feels slightly light in fast corners, add +0.5 mm Rear Toe-in before adding wing back."),
                                                      wingReason,
                                                      SetupScenarioId::AeroUndersteerHighSpeed,
                                                      true});
                                            } else if (needMoreWingForStability &&
                                                       curWing != gr86::RearWingAngle::Deg15) {
                                              const auto nextWing =
                                                  (curWing == gr86::RearWingAngle::Deg5)
                                                      ? gr86::RearWingAngle::Deg10
                                                      : gr86::RearWingAngle::Deg15;
                                              report.proposedSetup.rearWingAngle = nextWing;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Wing Angle",
                                                      std::to_string(static_cast<int>(curWing)) + " deg",
                                                      std::to_string(static_cast<int>(nextWing)) + " deg",
                                                      Tr("Endurecer Rear Spring Rate o reducir Rake ligeramente.",
                                                         "Stiffen Rear Spring Rate or lower Rake slightly."),
                                                      Tr("Inestabilidad trasera sostenida de alta velocidad (>125 km/h): aumentar carga del aleron posterior fija el eje trasero.",
                                                         "Sustained high-speed rear instability (>125 km/h): increasing Rear Wing angle stabilizes the rear axle."),
                                                      SetupScenarioId::AeroRearInstabilityHighSpeed,
                                                      true});
                                            }

                                            // Scenario 9: Endurance / Long Stint Thermal Overpressure & Fuel Nose Weight Drift
                                            if (report.tires.anyThermalOverpressure ||
                                                report.tires.anyThermalUnderpressure) {
                                              const char *cornerLabels[4] = {"FL", "FR", "RL", "RR"};
                                              for (std::size_t c = 0; c < 4; ++c) {
                                                const auto &tc = report.tires.corners[c];
                                                const std::string hotTargetTxt =
                                                    FormatPressureValue(tc.targetHotPsi, unitSystem);
                                                if (tc.pressureStatus != TirePressureStatus::Optimal ||
                                                    std::fabs(tc.coldDeltaPsi) >= 0.35f) {
                                                  report.proposedSetup.startingColdPsi[c] = tc.recommendedColdPsi;
                                                  const std::string curStr =
                                                      std::string(cornerLabels[c]) + " " +
                                                      FormatPressureValue(tc.startingColdPsi, unitSystem);
                                                  const std::string nextStr =
                                                      std::string(cornerLabels[c]) + " " +
                                                      FormatPressureValue(tc.recommendedColdPsi, unitSystem);

                                                  std::string pReason;
                                                  if (report.tires.usingEmpiricalCalibration) {
                                                    pReason = (tc.recommendedColdPsi < tc.startingColdPsi)
                                                                  ? (Tr("Presion caliente por encima de meta calibrada (", "Hot pressure above calibrated target (") + hotTargetTxt + Tr("): bajar presion en frio.", "): lower cold pressure."))
                                                                  : (Tr("Presion caliente por debajo de meta calibrada (", "Hot pressure below calibrated target (") + hotTargetTxt + Tr("): subir presion en frio.", "): raise cold pressure."));
                                                  } else {
                                                    pReason = (tc.recommendedColdPsi < tc.startingColdPsi)
                                                                  ? (Tr("Igualacion L/R por eje y/o corona abombada hacia ", "L/R axle equalization and/or domed crown toward ") + hotTargetTxt + Tr(": bajar presion en frio para maximizar grip simetrico.", ": lower cold psi to maximize symmetric grip."))
                                                                  : (Tr("Igualacion L/R por eje y/o corona concava hacia ", "L/R axle equalization and/or cupped crown toward ") + hotTargetTxt + Tr(": subir presion en frio para apoyar centro.", ": raise cold psi to support center."));
                                                  }
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Cold Tire Pressure",
                                                          curStr, nextStr,
                                                          (tc.camberStatus == TireCamberStatus::ExcessiveNegative)
                                                              ? Tr("Reducir caida negativa para mantener T_I - T_O <= 7 C.",
                                                                   "Reduce negative camber to keep T_I - T_O <= 7 C.")
                                                              : Tr("Mantener alineacion y monitorear tras 4 vueltas.",
                                                                   "Keep alignment and re-check after 4 laps."),
                                                          pReason,
                                                          SetupScenarioId::EnduranceThermalOverpressure,
                                                          true});
                                                }
                                              }
                                            }

                                            // Thermal Camber Diagnostics
                                            {
                                              const auto &fl = report.tires.corners[0];
                                              const auto &fr = report.tires.corners[1];
                                              if (fl.tempsOmiC[1] > 30.0f && fr.tempsOmiC[1] > 30.0f) {
                                                const float avgFrontDtc = 0.5f * (fl.camberTempDeltaC + fr.camberTempDeltaC);
                                                const float curFCamber = report.proposedSetup.frontCamberDeg;
                                                if (avgFrontDtc > gr86::kMaxCamberTempSpreadC && curFCamber < -1.5f) {
                                                  const float nextFCamber = std::min(-1.5f, curFCamber + 0.2f);
                                                  report.proposedSetup.frontCamberDeg = nextFCamber;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Camber",
                                                          FormatDegVal(curFCamber),
                                                          FormatDegVal(nextFCamber),
                                                          Tr("Recalibrar presiones en frio tras variar caida.",
                                                             "Recalibrate cold pressures after camber change."),
                                                          Tr("Diferencial interior-exterior delantero excede los 7 C (regla OMI/IMO): reducir 0.2 deg de caida negativa mejora frenada y vida util.",
                                                             "Front inner-to-outer spread exceeds 7 C (OMI/IMO rule): reducing 0.2 deg negative camber improves braking and tire life."),
                                                          SetupScenarioId::EnduranceThermalOverpressure,
                                                          false});
                                                } else if (avgFrontDtc < 1.5f && curFCamber > -4.5f) {
                                                  const auto &baseSetup = recording.metadata.setup;
                                                  const float nextFCamber = std::max(-4.5f, curFCamber - 0.2f);
                                                  const float camberRhDropMm =
                                                      std::fabs(nextFCamber - curFCamber) * gr86::kFrontCamberRideHeightDropMmPerDeg;
                                                  const float estFrontRhNow =
                                                      EstimateEffectiveMinFrontRideHeightMm(baseSetup, report.proposedSetup);
                                                  const float estFrontRhAfter = estFrontRhNow - camberRhDropMm;
                                                  const auto [frontPerchMin, frontPerchMax] =
                                                      EffectiveAxlePerchMinMaxMm(baseSetup, report.proposedSetup, true);

                                                  const bool needsPerchComp =
                                                      (estFrontRhAfter < gr86::kMinFrontRideHeightMm + 0.5f);
                                                  const float neededRaiseMm = needsPerchComp
                                                      ? std::max(1.5f, std::ceil((gr86::kMinFrontRideHeightMm + 0.8f - estFrontRhAfter) * 2.0f) * 0.5f)
                                                      : 0.0f;

                                                  if (needsPerchComp &&
                                                      (frontPerchMin - neededRaiseMm < gr86::kMinFrontPerchOffsetMm)) {
                                                    report.warnings.push_back(Tr(
                                                        "No se propuso mas caida negativa delantera (-0.2 deg Front Camber): bajaria la altura delantera por debajo del minimo legal de iRacing (111.0 mm / 4.37 in) y el Front Spring Perch Offset ya esta en su limite minimo (70.0 mm / 2.76 in).",
                                                        "Blocked adding more negative Front Camber (-0.2 deg): it would drop static Front Ride Height below the iRacing legal floor (111.0 mm / 4.37 in) and Front Spring Perch Offset is already at its minimum mechanical limit (70.0 mm / 2.76 in)."));
                                                  } else {
                                                    if (needsPerchComp) {
                                                      const float curFPerch = report.proposedSetup.frontSpringPerchOffsetMm;
                                                      const float nextFPerch = curFPerch - neededRaiseMm;
                                                      report.proposedSetup.frontSpringPerchOffsetMm = nextFPerch;
                                                      AppendProposalIfValid(
                                                          report,
                                                          SetupChangeProposal{
                                                              "Front Spring Perch Offset",
                                                              FormatPerchVal(curFPerch, unitSystem),
                                                              FormatPerchVal(nextFPerch, unitSystem),
                                                              Tr("Aplicar ANTES de sumar caida negativa delantera (LF y RF iguales, Cross Weight 50.0%).",
                                                                 "Apply BEFORE adding negative Front Camber (match LF and RF, Cross Weight 50.0%)."),
                                                              (en ? ("Compensating Front Spring Perch Offset (" + FormatPerchDelta(-neededRaiseMm, unitSystem) +
                                                                     ") raises static Front Ride Height so the -0.2 deg camber step stays above the iRacing 111.0 mm (4.37 in) tech floor.")
                                                                  : ("Compensacion de Front Spring Perch Offset (" + FormatPerchDelta(-neededRaiseMm, unitSystem) +
                                                                     ") eleva la altura delantera estatica para que sumar -0.2 deg de caida no viole el minimo legal de 111.0 mm (4.37 in) en iRacing.")),
                                                              SetupScenarioId::MidCornerPush,
                                                              false});
                                                    }

                                                    report.proposedSetup.frontCamberDeg = nextFCamber;
                                                    AppendProposalIfValid(
                                                        report,
                                                        SetupChangeProposal{
                                                            "Front Camber",
                                                            FormatDegVal(curFCamber),
                                                            FormatDegVal(nextFCamber),
                                                            needsPerchComp
                                                                ? Tr("Requiere bajar Front Spring Perch Offset (arriba) para evitar error de altura minima en iRacing; vigilar T_I - T_O <= 7 C.",
                                                                     "Requires lowering Front Spring Perch Offset (above) to avoid iRacing Low Ride Height tech fail; keep T_I - T_O <= 7 C.")
                                                                : Tr("Verificar altura delantera >= 111.0 mm (4.37 in) y vigilar que T_I - T_O no supere los 7 C tras 5 vueltas.",
                                                                     "Verify Front Ride Height stays >= 111.0 mm (4.37 in) and ensure T_I - T_O stays <= 7 C after 5 laps."),
                                                            Tr("Hombro exterior delantero demasiado caliente frente al interior (T_I - T_O < 1.5 C): sumar -0.2 deg de caida negativa aumenta agarre lateral.",
                                                               "Front outside shoulder running too hot vs inside (T_I - T_O < 1.5 C): adding -0.2 deg camber boosts lateral grip."),
                                                            SetupScenarioId::MidCornerPush,
                                                            false});
                                                  }
                                                }
                                              }

                                              const auto &rl = report.tires.corners[2];
                                              const auto &rr = report.tires.corners[3];
                                              if (rl.tempsOmiC[1] > 30.0f && rr.tempsOmiC[1] > 30.0f) {
                                                const float avgRearDtc = 0.5f * (rl.camberTempDeltaC + rr.camberTempDeltaC);
                                                // Rear Camber is NOT adjustable in the iRacing Toyota GR86 Cup garage;
                                                // emit an informational warning instead of an invalid setup proposal.
                                                if (avgRearDtc > gr86::kMaxCamberTempSpreadC) {
                                                  report.warnings.push_back(Tr(
                                                      "Diferencial termico interior-exterior trasero > 7 C (OMI/IMO): el Toyota GR86 en iRacing no tiene ajuste de Rear Camber; gestiona la carga trasera con presion en frio, Rear ARB o Rear Spring Rate.",
                                                      "Rear inner-to-outer thermal spread > 7 C (OMI/IMO): Rear Camber is fixed on the iRacing Toyota GR86; manage rear load via cold pressure, Rear ARB, or Rear Spring Rate."));
                                                }
                                              }
                                            }

                                            // Active operating window & dT/dt alerts
                                            {
                                              const char* tU = TempUnitLabel(unitSystem);
                                              const float tMin = TempCToDisplay(report.tires.optimalTempMinC, unitSystem);
                                              const float tPeak = TempCToDisplay(report.tires.optimalTempPeakC, unitSystem);
                                              const float tMax = TempCToDisplay(report.tires.optimalTempMaxC, unitSystem);
                                              char wBuf[240]{};
                                              if (report.tires.anyOverheated105C) {
                                                std::snprintf(wBuf, sizeof(wBuf),
                                                              en ? "Carcass overheating (> %.0f %s): above active window (%.0f-%.0f %s). Reduce slip angle or check pressure."
                                                                 : "Sobrecalentamiento de carcasa (> %.0f %s): por encima de la ventana activa (%.0f-%.0f %s). Reduce sobre-deslizamiento o revisa presion.",
                                                              tMax, tU, tMin, tMax, tU);
                                                report.warnings.emplace_back(wBuf);
                                              } else if (report.tires.anyRaceOver100C) {
                                                std::snprintf(wBuf, sizeof(wBuf),
                                                              en ? "Average temp %.0f-%.0f %s: ideal for qualifying peak, monitor long-stint race degradation."
                                                                 : "Temperatura promedio entre %.0f y %.0f %s: ideal para pico de clasificacion, vigila degradacion en tandas largas de carrera.",
                                                              tPeak, tMax, tU);
                                                report.warnings.emplace_back(wBuf);
                                              } else if (report.tires.anyColdTire) {
                                                std::snprintf(wBuf, sizeof(wBuf),
                                                              en ? "Tires below active window (< %.0f %s): need more carcass temp before evaluating peak grip."
                                                                 : "Neumatico por debajo de ventana activa (< %.0f %s): requiere mas temperatura de carcasa antes de evaluar adherencia maxima.",
                                                              tMin, tU);
                                                report.warnings.emplace_back(wBuf);
                                              }
                                            }
                                            if (math.maxFrontThermalRateCS > 0.35f) {
                                              char hotBuf[220];
                                              std::snprintf(hotBuf, sizeof(hotBuf),
                                                            en ? "Front thermal degradation (dT/dt): %.2f C/s spike in corner near %.0f m (check steering scrub or ABS braking)."
                                                               : "Degradacion termica delantera (dT/dt): pico de %.2f C/s en curva cerca del metro %.0f (revisa sobre-giro de volante o frenada con ABS).",
                                                            math.maxFrontThermalRateCS,
                                                            math.thermalHotspotDistMeters);
                                              report.warnings.push_back(hotBuf);
                                            }

                                            if (report.stint.classification == StintClassification::RaceStint &&
                                                report.stint.fuelUsedLiters > 10.0f) {
                                              char fuelNote[220];
                                              std::snprintf(
                                                  fuelNote, sizeof(fuelNote),
                                                  en ? "Endurance Nose Weight shift: burning %.2f %s lightens the rear and shifts late-stint balance toward understeer."
                                                     : "Efecto Nose Weight en resistencia: consumo de %.2f %s aligera la zaga y desplaza el balance hacia subviraje al final del stint.",
                                                  FuelLitersToDisplay(report.stint.fuelUsedLiters, unitSystem),
                                                  FuelUnitLabel(unitSystem));
                                              report.warnings.push_back(fuelNote);
                                            }

                                            // Damper Velocity Histogram Fine-Tuning
                                            {
                                              const auto& baseSetup = recording.metadata.setup;
                                              const bool frontBumpTouched =
                                                  (report.proposedSetup.frontBumpClicks != baseSetup.frontBumpClicks);
                                              const bool frontRebTouched =
                                                  (report.proposedSetup.frontReboundClicks != baseSetup.frontReboundClicks);
                                              const bool rearBumpTouched =
                                                  (report.proposedSetup.rearBumpClicks != baseSetup.rearBumpClicks);
                                              const bool rearRebTouched =
                                                  (report.proposedSetup.rearReboundClicks != baseSetup.rearReboundClicks);

                                              if (frontDamperAsym < -0.025f && !frontRebTouched) {
                                                const int8_t curReb = report.proposedSetup.frontReboundClicks;
                                                const int8_t nextReb = static_cast<int8_t>(std::min<int>(curReb + 1, gr86::kMaxDamperClicks));
                                                if (nextReb != curReb) {
                                                  report.proposedSetup.frontReboundClicks = nextReb;
                                                  char buf[260];
                                                  std::snprintf(buf, sizeof(buf),
                                                                en ? "Front damper histogram asymmetric (Low-Speed Sym %+.1f%% < -2.5%%): excess slow rebound time. Per GR86 manual, +1 click Front Rebound reduces extension resistance and centers toward 0%%."
                                                                   : "Histograma de amortiguador delantero asimetrico (Simetria Baja Vel %+.1f%% < -2.5%%): pasa mas tiempo en extension lenta. Segun manual GR86, subir Front Rebound (+1 clic) reduce resistencia a expandirse y centra la campana hacia 0%%.",
                                                                frontDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Rebound Stiffness",
                                                          FormatClicksVal(curReb),
                                                          FormatClicksVal(nextReb),
                                                          Tr("Verificar que la simetria baja velocidad delantera quede dentro de +/-2.0%.",
                                                             "Check front low-speed symmetry stays within +/-2.0%."),
                                                          buf,
                                                          SetupScenarioId::PushOnExit,
                                                          false});
                                                }
                                              } else if (frontDamperAsym > 0.025f && !frontBumpTouched) {
                                                const int8_t curBump = report.proposedSetup.frontBumpClicks;
                                                const int minFBump = (curBump >= 1) ? static_cast<int>(gr86::kMinDamperClicks) : -10;
                                                const int8_t nextBump = static_cast<int8_t>(std::max<int>(curBump - 1, minFBump));
                                                if (nextBump != curBump) {
                                                  report.proposedSetup.frontBumpClicks = nextBump;
                                                  char buf[260];
                                                  std::snprintf(buf, sizeof(buf),
                                                                en ? "Front damper histogram asymmetric (Low-Speed Sym %+.1f%% > +2.5%%): excess slow compression time. Lowering Front Bump (-1 click) softens bump and centers toward 0%%."
                                                                   : "Histograma de amortiguador delantero asimetrico (Simetria Baja Vel %+.1f%% > +2.5%%): pasa mas tiempo en compresion lenta. Bajar Front Bump (-1 clic) ablanda la compresion y centra la campana hacia 0%%.",
                                                                frontDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Bump Stiffness",
                                                          FormatClicksVal(curBump),
                                                          FormatClicksVal(nextBump),
                                                          Tr("Confirmar que no aumente el contacto con Front Bump Rubber.",
                                                             "Verify Front Bump Rubber contact does not increase."),
                                                          buf,
                                                          SetupScenarioId::EntryUndersteer,
                                                          false});
                                                }
                                              }

                                              if (rearDamperAsym > 0.025f && !rearBumpTouched) {
                                                const int8_t curBump = report.proposedSetup.rearBumpClicks;
                                                const int minRBump = (curBump >= 1) ? static_cast<int>(gr86::kMinDamperClicks) : -10;
                                                const int8_t nextBump = static_cast<int8_t>(std::max<int>(curBump - 1, minRBump));
                                                if (nextBump != curBump) {
                                                  report.proposedSetup.rearBumpClicks = nextBump;
                                                  char buf[260];
                                                  std::snprintf(buf, sizeof(buf),
                                                                en ? "Rear damper histogram asymmetric (Low-Speed Sym %+.1f%% > +2.5%%): slow compression stiffer than rebound. Lowering Rear Bump (-1 click) centers bell toward 0%%."
                                                                   : "Histograma de amortiguador trasero asimetrico (Simetria Baja Vel %+.1f%% > +2.5%%): compresion lenta mas frenada que extension. Bajar Rear Bump (-1 clic) equilibra la campana hacia 0%%.",
                                                                rearDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Bump Stiffness",
                                                          FormatClicksVal(curBump),
                                                          FormatClicksVal(nextBump),
                                                          Tr("Vigilar traccion en salida de curva lenta.",
                                                             "Monitor low-speed corner exit traction."),
                                                          buf,
                                                          SetupScenarioId::PushOnExit,
                                                          false});
                                                }
                                              } else if (rearDamperAsym < -0.025f && !rearRebTouched && m.entryOversteerScore <= 0.12f) {
                                                const int8_t curReb = report.proposedSetup.rearReboundClicks;
                                                const int8_t nextReb = static_cast<int8_t>(std::min<int>(curReb + 1, gr86::kMaxDamperClicks));
                                                if (nextReb != curReb) {
                                                  report.proposedSetup.rearReboundClicks = nextReb;
                                                  char buf[260];
                                                  std::snprintf(buf, sizeof(buf),
                                                                en ? "Rear damper histogram asymmetric (Low-Speed Sym %+.1f%% < -2.5%%): excess slow rear rebound. Raising Rear Rebound (+1 click) eases extension and centers bell toward 0%%."
                                                                   : "Histograma de amortiguador trasero asimetrico (Simetria Baja Vel %+.1f%% < -2.5%%): extension trasera lenta excesiva. Subir Rear Rebound (+1 clic) acelera la extension y centra la campana hacia 0%%.",
                                                                rearDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Rebound Stiffness",
                                                          FormatClicksVal(curReb),
                                                          FormatClicksVal(nextReb),
                                                          Tr("Si aparece sobreviraje al frenar, revertir el clic.",
                                                             "If braking oversteer appears, revert the click."),
                                                          buf,
                                                          SetupScenarioId::EntryUndersteer,
                                                          false});
                                                }
                                              }

                                              if (report.balance.frontLowSpeedTimePct > 1.0f && report.balance.frontLowSpeedTimePct < 45.0f) {
                                                report.warnings.push_back(Tr(
                                                    "Histograma delantero demasiado plano (<45% en baja velocidad): amortiguadores delanteros blandos en exceso sobre baches/transiciones; considera +1 clic Bump o -1 clic Rebound.",
                                                    "Front damper histogram too flat (<45% low-speed): front shocks too soft over bumps/transitions; consider +1 click Bump or -1 click Rebound."));
                                              } else if (report.balance.frontLowSpeedTimePct > 82.0f) {
                                                report.warnings.push_back(Tr(
                                                    "Histograma delantero muy picudo (>82% en baja velocidad): eje delantero sobreamortiguado; ablandar Bump/Rebound mejora agarre mecanico sobre baches.",
                                                    "Front damper histogram overly peaked (>82% low-speed): front axle overdamped; softening Bump/Rebound boosts mechanical grip over bumps."));
                                              }
                                              if (report.balance.rearLowSpeedTimePct > 1.0f && report.balance.rearLowSpeedTimePct < 45.0f) {
                                                report.warnings.push_back(Tr(
                                                    "Histograma trasero demasiado plano (<45% en baja velocidad): zaga oscilando rapido; endurecer Rear Bump (+1) o bajar Rear Rebound (-1) estabiliza la plataforma.",
                                                    "Rear damper histogram too flat (<45% low-speed): rear platform oscillating rapidly; adding Rear Bump (+1) or lowering Rear Rebound (-1) stabilizes it."));
                                              }
                                            }

                                            // Platform & Spring Rate Tuning (Roll Gradient, Braking Dive, Accel Squat, Splitter Clearance)
                                            // Uses discrete GR86 spring ladders: 53/61/70/78 N/mm Front, 53/61/70/98 N/mm Rear.
                                            if (stintSusp.valid) {
                                              const auto& baseSetup = recording.metadata.setup;
                                              const bool frontSpringTouched =
                                                  std::fabs(report.proposedSetup.frontSpringRateNmm - baseSetup.frontSpringRateNmm) > 0.5f;
                                              const bool rearSpringTouched =
                                                  std::fabs(report.proposedSetup.rearSpringRateNmm - baseSetup.rearSpringRateNmm) > 0.5f;

                                              const bool needStifferFront =
                                                  stintSusp.splitterBottomingDetected ||
                                                  stintSusp.brakingDiveMm > 26.0f ||
                                                  stintSusp.rollGradientDegPerG > 2.8f;
                                              const bool overStiffPlatform =
                                                  (stintSusp.rollGradientDegPerG > 0.25f && stintSusp.rollGradientDegPerG < 1.3f);

                                              if (!frontSpringTouched && needStifferFront) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = gr86::StepFrontSpringRateNmm(curFS, +1);
                                                if (nextFS > curFS + 0.5f) {
                                                  report.proposedSetup.frontSpringRateNmm = nextFS;
                                                  const std::string reason =
                                                      stintSusp.splitterBottomingDetected
                                                          ? Tr("Splitter delantero roza el asfalto (CFSRrideHeight < 5 mm): subir Front Spring Rate al siguiente escalon discreto del GR86 sostiene el morro bajo carga.",
                                                               "Front splitter bottoming (CFSRrideHeight < 5 mm): stepping Front Spring Rate up to the next discrete GR86 option supports the nose under load.")
                                                          : (stintSusp.brakingDiveMm > 26.0f
                                                                 ? Tr("Braking dive delantero elevado (> 26 mm): subir Front Spring Rate controla el cabeceo en frenada y estabiliza la plataforma aero.",
                                                                      "High front braking dive (> 26 mm): stiffening Front Spring Rate controls braking pitch and stabilizes the aero platform.")
                                                                 : Tr("Rolido excesivo (> 2.8 deg/G): subir Front Spring Rate controla la inclinacion del chasis y protege el camber dinamico.",
                                                                      "Excessive body roll (> 2.8 deg/G): stiffening Front Spring Rate controls chassis roll and preserves dynamic camber."));
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Rate",
                                                          FormatSpringValue(curFS, unitSystem),
                                                          FormatSpringValue(nextFS, unitSystem),
                                                          Tr("Reajustar Front Spring Perch Offset en pares L+R para mantener altura y Cross Weight 50.0%.",
                                                             "Re-level Front Spring Perch Offset in L+R pairs to maintain ride height and 50.0% Cross Weight."),
                                                          reason,
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }
                                              } else if (!frontSpringTouched && overStiffPlatform &&
                                                         !stintSusp.splitterBottomingDetected &&
                                                         math.maxFrontBumpstopPenetrationMm <= 0.5f) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = gr86::StepFrontSpringRateNmm(curFS, -1);
                                                if (nextFS < curFS - 0.5f) {
                                                  report.proposedSetup.frontSpringRateNmm = nextFS;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Rate",
                                                          FormatSpringValue(curFS, unitSystem),
                                                          FormatSpringValue(nextFS, unitSystem),
                                                          Tr("Compensar altura con Front Spring Perch Offset L+R y vigilar contacto con topes.",
                                                             "Re-level ride height via L+R Front Spring Perch Offset and monitor bumpstop margin."),
                                                          Tr("Chasis excesivamente rigido (rolido < 1.3 deg/G): bajar Front Spring Rate un escalon mejora la absorcion de baches/pianos y el agarre mecanico delantero.",
                                                             "Overly stiff chassis platform (roll < 1.3 deg/G): stepping Front Spring Rate down improves bump/curb compliance and front mechanical grip."),
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }
                                              }

                                              const float curRS = report.proposedSetup.rearSpringRateNmm;
                                              const bool needStifferRear =
                                                  stintSusp.rollGradientDegPerG > 2.8f ||
                                                  stintSusp.accelSquatMm > 22.0f ||
                                                  (m.pushOnExitScore > 0.14f && curRS < 65.0f);
                                              const bool needSofterRear =
                                                  (m.midCornerLooseScore > 0.12f && curRS >= 70.0f) ||
                                                  (overStiffPlatform && curRS >= 70.0f);

                                              if (!rearSpringTouched && needStifferRear) {
                                                const float nextRS = gr86::StepRearSpringRateNmm(curRS, +1);
                                                if (nextRS > curRS + 0.5f) {
                                                  report.proposedSetup.rearSpringRateNmm = nextRS;
                                                  const std::string reason =
                                                      (stintSusp.accelSquatMm > 22.0f)
                                                          ? Tr("Squat trasero elevado al acelerar (> 22 mm): subir Rear Spring Rate controla el hundimiento trasero y evita descargar el tren delantero.",
                                                               "High rear acceleration squat (> 22 mm): stiffening Rear Spring Rate controls rear squat and keeps front axle loaded.")
                                                          : (stintSusp.rollGradientDegPerG > 2.8f
                                                                 ? Tr("Rolido excesivo (> 2.8 deg/G): subir Rear Spring Rate estabiliza la plataforma trasera en curvas rapidas.",
                                                                      "Excessive body roll (> 2.8 deg/G): stiffening Rear Spring Rate stabilizes the rear platform in fast corners.")
                                                                 : Tr("Subviraje sostenido al acelerar con muelle trasero blando: subir Rear Spring Rate un escalon ayuda a rotar el auto en salida.",
                                                                      "Sustained exit push with soft rear springs: stepping Rear Spring Rate up aids corner-exit rotation."));
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Spring Rate",
                                                          FormatSpringValue(curRS, unitSystem),
                                                          FormatSpringValue(nextRS, unitSystem),
                                                          Tr("Reajustar Rear Spring Perch Offset en pares L+R para mantener rake y Cross Weight 50.0%.",
                                                             "Re-level Rear Spring Perch Offset in L+R pairs to maintain rake and 50.0% Cross Weight."),
                                                          reason,
                                                          SetupScenarioId::PushOnExit,
                                                          false});
                                                }
                                              } else if (!rearSpringTouched && needSofterRear) {
                                                const float nextRS = gr86::StepRearSpringRateNmm(curRS, -1);
                                                if (nextRS < curRS - 0.5f) {
                                                  report.proposedSetup.rearSpringRateNmm = nextRS;
                                                  const std::string reason =
                                                      (m.midCornerLooseScore > 0.12f)
                                                          ? Tr("Sobreviraje en apoyo con muelle trasero duro: bajar Rear Spring Rate un escalon aumenta el agarre mecanico trasero en mitad de curva.",
                                                               "Mid-corner loose on stiff rear springs: stepping Rear Spring Rate down increases rear mechanical grip mid-corner.")
                                                          : Tr("Plataforma excesivamente rigida (rolido < 1.3 deg/G): bajar Rear Spring Rate mejora traccion sobre baches y pianos.",
                                                               "Overly stiff rear platform (roll < 1.3 deg/G): stepping Rear Spring Rate down improves traction over bumps and curbs.");
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Spring Rate",
                                                          FormatSpringValue(curRS, unitSystem),
                                                          FormatSpringValue(nextRS, unitSystem),
                                                          Tr("Reajustar Rear Spring Perch Offset en pares L+R para mantener altura trasera.",
                                                             "Re-level Rear Spring Perch Offset in L+R pairs to preserve rear ride height."),
                                                          reason,
                                                          SetupScenarioId::MidCornerLoose,
                                                          false});
                                                }
                                              }
                                            }

                                            // Front & Rear TOE Alignment Diagnostics
                                            {
                                              const float curFToe = report.proposedSetup.frontToeInMm;
                                              if ((m.entryUndersteerScore > 0.10f || math.meanEntryUndersteerGradDeg > 1.5f) &&
                                                  !report.tires.anyOverheated105C && curFToe > -2.5f) {
                                                const float nextFToe = std::max(-3.0f, curFToe - 0.5f);
                                                report.proposedSetup.frontToeInMm = nextFToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Front Toe-in",
                                                        FormatToeValue(curFToe, unitSystem),
                                                        FormatToeValue(nextFToe, unitSystem),
                                                        Tr("Vigilar temperatura delantera en rectas largas.",
                                                           "Monitor front tire temps on long straights."),
                                                        Tr("Subviraje en entrada / respuesta lenta de turn-in: sumar -0.5 mm de divergencia delantera (Toe-out) aumenta el angulo de deriva inicial en la rueda interior y agiliza la entrada.",
                                                           "Entry understeer / sluggish turn-in: adding -0.5 mm front toe-out sharpens inside wheel slip angle and turn-in response."),
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              } else if ((report.tires.anyRaceOver100C || math.maxFrontThermalRateCS > 0.35f ||
                                                          m.aeroRearInstabilityScore > 0.22f) &&
                                                         curFToe < -0.5f) {
                                                const float nextFToe = std::min(0.0f, curFToe + 0.5f);
                                                report.proposedSetup.frontToeInMm = nextFToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Front Toe-in",
                                                        FormatToeValue(curFToe, unitSystem),
                                                        FormatToeValue(nextFToe, unitSystem),
                                                        Tr("Revisar presiones frias si baja la temperatura de carcasa.",
                                                           "Check cold pressures if carcass temps drop."),
                                                        Tr("Alta temperatura delantera o nerviosismo en recta: cerrar Front Toe-in (+0.5 mm hacia 0) mejora la estabilidad direccional y reduce la acumulacion de calor en los neumaticos delanteros (Manual GR86).",
                                                           "High front tire temp or straight-line wander: reducing toe-out (+0.5 mm toward 0) improves stability and cuts front heat buildup (GR86 Manual)."),
                                                        SetupScenarioId::EnduranceThermalOverpressure,
                                                        false});
                                              }

                                              const float curRToe = report.proposedSetup.rearToeInMm;
                                              const bool anyOversteer = (m.entryOversteerScore > 0.10f ||
                                                                         m.midCornerLooseScore > 0.10f ||
                                                                         m.powerOversteerScore > 0.10f ||
                                                                         m.aeroRearInstabilityScore > 0.20f);
                                              if (anyOversteer && curRToe < 3.5f) {
                                                const float nextRToe = std::min(4.0f, curRToe + 0.5f);
                                                report.proposedSetup.rearToeInMm = nextRToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Toe-in",
                                                        FormatToeValue(curRToe, unitSystem),
                                                        FormatToeValue(nextRToe, unitSystem),
                                                        Tr("Aplicar simetricamente en LR y RR (nunca Rear Toe-out).",
                                                           "Apply symmetrically LR+RR (never Rear Toe-out)."),
                                                        Tr("Inestabilidad o sobreviraje trasero detectado: aumentar Rear Toe-in (+0.5 mm en LR y RR) fija el eje trasero en frenada, apoyo y aceleracion (Manual GR86).",
                                                           "Rear instability / oversteer detected: raising Rear Toe-in (+0.5 mm LR & RR) stabilizes the rear under braking, mid-corner, and throttle (GR86 Manual)."),
                                                        SetupScenarioId::EntryOversteer,
                                                        false});
                                              } else if (!anyOversteer &&
                                                         (m.midCornerPushScore > 0.12f || m.entryUndersteerScore > 0.12f) &&
                                                         curRToe > 1.0f) {
                                                const float nextRToe = std::max(0.5f, curRToe - 0.5f);
                                                report.proposedSetup.rearToeInMm = nextRToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Toe-in",
                                                        FormatToeValue(curRToe, unitSystem),
                                                        FormatToeValue(nextRToe, unitSystem),
                                                        Tr("Mantener siempre positivo (>= +0.5 mm); nunca usar Toe-out trasero.",
                                                           "Always stay positive (>= +0.5 mm); never run rear toe-out."),
                                                        Tr("Subviraje sostenido sin signos de sobreviraje trasero: reducir ligeramente Rear Toe-in (-0.5 mm manteniendolo positivo) libera la rotacion del eje trasero y reduce arrastre.",
                                                           "Sustained understeer with zero oversteer signs: slightly reducing Rear Toe-in (-0.5 mm while staying positive) frees rear rotation and cuts drag."),
                                                        SetupScenarioId::MidCornerPush,
                                                        false});
                                              }
                                            }

                                            // Brakes & In-Car Dials (F8) Diagnostics
                                            {
                                              const bool heavyAbs = (report.balance.absActivePctOfBraking > 20.0f) ||
                                                                    (report.balance.brakeOver80PctOfBraking > 28.0f) ||
                                                                    (lapAnalysis != nullptr && lapAnalysis->hasBrakePlateau);
                                              if (heavyAbs && report.proposedSetup.brakePads != gr86::BrakePadCompound::LowFriction) {
                                                const auto curPads = report.proposedSetup.brakePads;
                                                report.proposedSetup.brakePads = gr86::BrakePadCompound::LowFriction;
                                                char buf[280];
                                                std::snprintf(buf, sizeof(buf),
                                                              en ? "ABS active in %.0f%% of braking (%.0f%% over 80%% pedal): switching to Low Friction pads widens modulation in GR86's optimal 65-80%% range (Brake Bias structurally locked at 50.0%%)."
                                                                 : "Intrusiones de ABS en %.0f%% del frenado (y %.0f%% del frenado sobre 80%% de pedal): pasar a pastillas Low Friction amplia la ventana de modulacion en el rango optimo 65-80%% del GR86 (reparto estructuralmente fijo al 50.0%%).",
                                                              report.balance.absActivePctOfBraking,
                                                              report.balance.brakeOver80PctOfBraking);
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Brake Pads",
                                                        curPads == gr86::BrakePadCompound::HighFriction ? "High Friction" : "Medium Friction",
                                                        "Low Friction",
                                                        Tr("Modular pedal entre 65% y 80% evitando activar ABS prolongado.",
                                                           "Modulate pedal between 65-80% avoiding sustained ABS."),
                                                        buf,
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              } else if (report.balance.maxBrakePct > 75.0f &&
                                                         report.balance.absActivePctOfBraking < 2.0f &&
                                                         report.balance.peakDecelG > 0.3f &&
                                                         report.balance.peakDecelG < 0.95f &&
                                                         report.proposedSetup.brakePads == gr86::BrakePadCompound::LowFriction) {
                                                report.proposedSetup.brakePads = gr86::BrakePadCompound::MediumFriction;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Brake Pads",
                                                        "Low Friction",
                                                        "Medium Friction",
                                                        Tr("Vigilar que no aparezca activacion prolongada de ABS.",
                                                           "Watch for any prolonged ABS triggering."),
                                                        Tr("Frenada limpia sin ABS (<2%) pero baja desaceleracion maxima (<0.95 G): subir pastillas a Medium Friction mejora la mordida inicial y acorta distancias de frenado.",
                                                           "Clean braking without ABS (<2%) but low peak deceleration (<0.95 G): stepping up to Medium Friction pads sharpens initial bite."),
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              }

                                              if (report.balance.absActivePctOfBraking > 30.0f && report.proposedSetup.absSetting > 1) {
                                                const uint8_t curAbs = report.proposedSetup.absSetting;
                                                const uint8_t nextAbs = static_cast<uint8_t>(curAbs - 1);
                                                report.proposedSetup.absSetting = nextAbs;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "ABS Setting",
                                                        std::to_string(curAbs) + " (ABS)",
                                                        std::to_string(nextAbs) + " (ABS)",
                                                        Tr("Ajustable en vivo desde la caja negra F8.",
                                                           "Adjustable live from F8 in-car black box."),
                                                        Tr("ABS interviniendo en >30% de la frenada: reducir 1 punto el nivel de ABS en seco permite mejor modulacion en trail-braking evitando cortes excesivos de presion.",
                                                           "ABS intervening >30% of braking: lowering dry ABS by 1 click allows finer trail-brake modulation without excess pressure cuts."),
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              } else if (math.peakBrakingSlipRatio > 0.16f && report.proposedSetup.absSetting < 2) {
                                                const uint8_t curAbs = report.proposedSetup.absSetting;
                                                report.proposedSetup.absSetting = 2;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "ABS Setting",
                                                        std::to_string(curAbs) + " (ABS)",
                                                        "2 (ABS)",
                                                        Tr("Ajustable en vivo desde F8.", "Adjustable live on F8."),
                                                        Tr("Alto slip longitudinal en frenada (>16%): subir ABS a 2 protege los neumaticos delanteros contra micro-bloqueos y planos.",
                                                           "High braking slip ratio (>16%): raising ABS to 2 protects front tires against micro-lockups and flat-spotting."),
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              }

                                              if ((m.powerOversteerScore > 0.12f || math.peakTractionSlipRatio > 0.14f) &&
                                                  report.proposedSetup.tcSetting < 2) {
                                                const uint8_t curTc = report.proposedSetup.tcSetting;
                                                const uint8_t nextTc = static_cast<uint8_t>(curTc + 1);
                                                report.proposedSetup.tcSetting = nextTc;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "TC Setting",
                                                        std::to_string(curTc) + " (TC)",
                                                        std::to_string(nextTc) + " (TC)",
                                                        Tr("Ajustable en pista desde la caja negra F8.",
                                                           "Adjustable on track via F8 black box."),
                                                        Tr("Patinamiento o sobreviraje en aceleracion detectado: subir 1 punto el TC en F8 controla la salida mientras validas cambios mecanicos traseros.",
                                                           "Wheelspin or exit oversteer detected: raising TC by 1 on F8 tames exits while validating rear mechanical changes."),
                                                        SetupScenarioId::PowerOversteer,
                                                        false});
                                              } else if (report.proposedSetup.tcSetting >= 2 &&
                                                         m.powerOversteerScore < 0.04f &&
                                                         math.peakTractionSlipRatio < 0.06f) {
                                                const uint8_t curTc = report.proposedSetup.tcSetting;
                                                report.proposedSetup.tcSetting = 1;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "TC Setting",
                                                        std::to_string(curTc) + " (TC)",
                                                        "1 (TC)",
                                                        Tr("En pista seca TC 1 evita cortes de potencia innecesarios en el 2.4L.",
                                                           "On dry track TC 1 avoids unnecessary power cuts on the 2.4L engine."),
                                                        Tr("Sin perdida de traccion trasera: bajar TC a 1 en seco maximiza la aceleracion a la salida de curvas lentas (Manual GR86).",
                                                           "No traction loss detected: lowering TC to 1 in the dry maximizes slow-corner exit acceleration (GR86 Manual)."),
                                                        SetupScenarioId::PushOnExit,
                                                        false});
                                              }
                                            }

                                            // Aggregate full-stint 60 Hz fuel/weight/variable-rake, chassis roll, and aero balance metrics
                                            {
                                              const auto chassisLab = AnalyzeStintChassisAndSuspension(recording, unitSystem);
                                              const auto aeroLab = AnalyzeStintAerodynamics(recording, unitSystem);
                                              if (chassisLab.valid) {
                                                auto& sa = report.stintAggregate;
                                                const auto& fp = chassisLab.fuelAndPlatform;
                                                sa.valid = true;
                                                sa.totalRecordingLaps = fp.totalRecordingLaps;
                                                sa.lapsAggregated = chassisLab.lapsAggregated;
                                                sa.refuelStops = fp.refuelStops;
                                                sa.fuelBurnPerLapL = fp.fuelBurnPerLapL;
                                                sa.totalFuelUsedL = fp.totalFuelUsedL;
                                                sa.weightLossKg = fp.weightLossKg;
                                                sa.estimatedLapsRemaining = fp.estimatedLapsRemaining;
                                                sa.noseWeightStartPct = fp.noseWeightStartPct;
                                                sa.noseWeightEndPct = fp.noseWeightEndPct;
                                                sa.noseWeightDriftPct = fp.noseWeightDriftPct;
                                                sa.rakeStartMm = fp.rakeStartMm;
                                                sa.rakeEndMm = fp.rakeEndMm;
                                                sa.rakeDriftMm = fp.rakeDriftMm;
                                                sa.frontRhRiseMm = fp.frontRhRiseMm;
                                                sa.rearRhRiseMm = fp.rearRhRiseMm;
                                                sa.rollGradientDegPerG = chassisLab.rollGradientDegPerG;
                                                sa.measuredFrontRollSharePct = chassisLab.measuredFrontRollSharePct;
                                                sa.brakingDiveMm = chassisLab.brakingDiveMm;
                                                if (aeroLab.valid) {
                                                  sa.lowSpeedUndersteerDeg = aeroLab.lowSpeedUndersteerDeg;
                                                  sa.highSpeedUndersteerDeg = aeroLab.highSpeedUndersteerDeg;
                                                  sa.aeroBalanceShiftDeg = aeroLab.aeroBalanceShiftDeg;
                                                  sa.topSpeedKmh = aeroLab.topSpeedKmh;
                                                  sa.rearAeroSquatMm = aeroLab.rearAeroSquatMm;
                                                }
                                                if (sa.rakeDriftMm >= 0.45f) {
                                                  char rkBuf[220]{};
                                                  std::snprintf(rkBuf, sizeof(rkBuf),
                                                                IsEnglishActive()
                                                                    ? "Fuel-driven variable Rake: burning -%.1f kg (-%.1f %s) lifts the rear %+.2f %s and increases Rake by %+.2f %s (Nose Weight %+.2f%%)."
                                                                    : "Rake variable por consumo de combustible: -%.1f kg (-%.1f %s) elevan la zaga %+.2f %s y aumentan el Rake en %+.2f %s (Nose Weight %+.2f%%).",
                                                                sa.weightLossKg,
                                                                FuelLitersToDisplay(sa.totalFuelUsedL, unitSystem), FuelUnitLabel(unitSystem),
                                                                LengthMmToDisplay(sa.rearRhRiseMm, unitSystem), LengthFineUnitLabel(unitSystem),
                                                                LengthMmToDisplay(sa.rakeDriftMm, unitSystem), LengthFineUnitLabel(unitSystem),
                                                                sa.noseWeightDriftPct);
                                                  report.warnings.emplace_back(rkBuf);
                                                }
                                              }
                                            }

                                            report.systemic = ComputeSystemicBalanceAnalysis(
                                                recording.metadata.setup,
                                                report.proposedSetup,
                                                report.balance,
                                                unitSystem);
                                            report.sectionAssessments = BuildSixSectionAssessments(
                                                recording.metadata.setup,
                                                report.proposedSetup,
                                                report.tires,
                                                report.balance,
                                                unitSystem);

                                            report.recommendationsJson =
                                                SerializeProposalsJson(
                                                    report.proposals);
                                            return report;
                                          }

} // namespace rb
