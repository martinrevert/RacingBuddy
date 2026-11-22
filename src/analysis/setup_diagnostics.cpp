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

[[nodiscard]] std::string FormatClicksVal(int clicks) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%+d clics", clicks);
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

  // Phase 0: Entrada (Braking & Turn-in)
  auto& pEntry = sys.phases[0];
  pEntry.phaseName = "Entrada (Frenada/Turn-in)";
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

  // Phase 1: Apoyo Medio (Mid-Corner Roll / % RSD)
  auto& pMid = sys.phases[1];
  pMid.phaseName = "Apoyo Medio (Vertice)";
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

  // Phase 2: Salida (On-Throttle Exit)
  auto& pExit = sys.phases[2];
  pExit.phaseName = "Salida (Aceleracion)";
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

  // Phase 3: Alta Velocidad Aero (>125 km/h)
  auto& pAero = sys.phases[3];
  pAero.phaseName = "Alta Velocidad (>125 km/h)";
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
              ? "Acumulacion fuerte hacia ROTACION: aplicar Paso 1 (Barras/Tope) y probar antes de sumar Muelles/Perch."
              : "Acumulacion fuerte hacia ESTABILIDAD/SUBVIRAJE: aplicar Paso 1 y validar antes de sumar todos los cambios.";
    } else if (std::fabs(ph.netCombinedShiftPct) >= 2.0f) {
      ph.coordinationNote =
          (ph.netCombinedShiftPct < 0.0f)
              ? "Cambio neto coordinado hacia mayor rotacion."
              : "Cambio neto coordinado hacia mayor estabilidad.";
    } else {
      ph.coordinationNote = "Equilibrado (sin desplazamiento excesivo).";
    }
  }

  // Detect cross-subsystem conflicts in the current baseline setup
  if (cur.frontArbSize == gr86::FrontArbSize::Stiff && cur.frontArbSetting == 1 &&
      cur.rearArbSize == gr86::RearArbSize::Soft && cur.rearArbSetting == 2) {
    sys.hasCrossSubsystemConflict = true;
    sys.systemicNotes.push_back(
        "Compensacion cruzada en Barras actuales: Front ARB Stiff 1 (subviraje maximo) pelea contra Rear ARB Soft 2 (sobreviraje). Considera ablandar ambas en conjunto para ganar agarre mecanico total.");
  }
  if (bal.maxFrontBumpstopMm > 1.5f && cur.frontSpringRateNmm <= 50.0f && cur.frontBumpRubberLengthMm >= 22.0f) {
    sys.hasCrossSubsystemConflict = true;
    sys.systemicNotes.push_back(
        "Conflicto Muelle-Tope delantero: Front Spring Rate blando combinado con Bump Rubber largo provoca apoyo brusco en goma y subviraje subito en mitad de curva.");
  }
  if (sys.hasStackingRisk) {
    sys.systemicNotes.push_back(
        "Guia de aplicacion gradual (Paso 1 -> Paso 2): varias secciones suman efecto en la misma direccion. Aplica primero los cambios primarios (Tope/Barras/Presiones), da 3 vueltas limpias y luego aplica amortiguadores/Perch Offset solo si aun falta ajuste.");
  }
  if (std::fabs(sys.staticRakeDeltaMm) >= 0.4f) {
    char buf[192];
    std::snprintf(buf, sizeof(buf),
                  "Acoplamiento de Alturas/Rake: el conjunto de Muelles y Perch Offsets varia el Rake estatico en %s (%s) manteniendo Cross Weight en 50.0%%.",
                  FormatPerchDelta(sys.staticRakeDeltaMm, unitSystem).c_str(),
                  sys.staticRakeDeltaMm > 0.0f ? "mas rake positivo / mas rotacion" : "menos rake / mas estabilidad trasera");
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
  std::array<GarageSectionAssessment, 6> out{};

  // 0. TIRES
  {
    auto& sec = out[0];
    sec.sectionName = "1. TIRES (Presiones y Gradiente OMI/IMO)";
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
      sec.whatWorksWell = "Presiones en ventana (~" + FormatPressureValue(gr86::kTargetHotTirePressurePsi, unitSystem) +
                          ") y " + std::to_string(linearCount) + "/4 ruedas con gradiente lineal OMI/IMO suave (T_I-T_O <= 7 C).";
      if (tires.anyRaceOver100C) {
        sec.whatNeedsAdjustment = "T_avg > 100 C: optimo para pico de clasificacion, pero vigilar degradacion si es carrera.";
      } else if (tires.anyColdTire) {
        sec.whatNeedsAdjustment = "T_avg < 85 C en alguna rueda: dar mas temperatura en vuelta de calentamiento o revisar presion.";
      } else {
        sec.whatNeedsAdjustment = "Ningun cambio urgente en presiones.";
      }
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = std::to_string(optimalCount) + "/4 ruedas en presion objetivo y " +
                          std::to_string(linearCount) + "/4 con gradiente lineal centrado.";
      std::string act;
      if (tires.anyThermalOverpressure) act += "Bajar presion fria en ruedas con centro mas caliente que bordes. ";
      if (tires.anyThermalUnderpressure) act += "Subir presion fria en ruedas con centro mas frio que bordes. ";
      if (tires.anyCamberOutOfWindow) act += "Ajustar caida para mantener T_I > T_O con T_I - T_O <= 7 C. ";
      if (tires.anyOverheated105C) act += "Carcasa > 105 C: reducir deslizamiento o subir presion ligeramente.";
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
                          ") y Bump Rubber (" + FormatLengthFineValue(cur.frontBumpRubberLengthMm, unitSystem) +
                          ") en ventana; Cross Weight 50.0%.";
      sec.whatNeedsAdjustment = "Mantener Front ARB, Front Toe-in y Bump Rubber actuales.";
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = "Cross Weight balanceado en 50.0%.";
      std::string act;
      if (bumpChanged) {
        act += "Reducir Front Bump Rubber (" + FormatLengthFineValue(cur.frontBumpRubberLengthMm, unitSystem) +
               " -> " + FormatLengthFineValue(prop.frontBumpRubberLengthMm, unitSystem) + "). ";
      }
      if (arbChanged) {
        act += "Cambiar Front ARB (" + FormatFrontArb(cur.frontArbSize, cur.frontArbSetting) +
               " -> " + FormatFrontArb(prop.frontArbSize, prop.frontArbSetting) + "). ";
      }
      if (toeChanged) {
        act += "Ajustar Front Toe-in (" + FormatToeValue(cur.frontToeInMm, unitSystem) +
               " -> " + FormatToeValue(prop.frontToeInMm, unitSystem) + ").";
      }
      sec.whatNeedsAdjustment = act;
    }
  }

  // 2. CHASSIS > IN-CAR DIALS
  {
    auto& sec = out[2];
    sec.sectionName = "3. CHASSIS > IN-CAR DIALS (Frenos, ABS, TC - Caja F8)";
    const bool padsChanged = (prop.brakePads != cur.brakePads);
    const bool absChanged = (prop.absSetting != cur.absSetting);
    const bool tcChanged = (prop.tcSetting != cur.tcSetting);
    if (!padsChanged && !absChanged && !tcChanged &&
        bal.absActivePctOfBraking < 15.0f && bal.brakeOver80PctOfBraking < 25.0f &&
        bal.peakBrakingSlipRatio < 0.14f && bal.peakTractionSlipRatio < 0.12f) {
      sec.status = GarageSectionStatus::Optimal;
      sec.whatWorksWell = "Frenada limpia (ABS activo " + std::to_string(static_cast<int>(std::lround(bal.absActivePctOfBraking))) +
                          "%, decel max " + std::to_string(bal.peakDecelG).substr(0, 4) +
                          " G) con ABS " + std::to_string(cur.absSetting) +
                          " / TC " + std::to_string(cur.tcSetting) + " (Brake Bias fijo 50.0%).";
      sec.whatNeedsAdjustment = "Mantener pastillas y diales F8 actuales.";
    } else {
      sec.status = (padsChanged || absChanged || tcChanged) ? GarageSectionStatus::ActionNeeded : GarageSectionStatus::Attention;
      sec.whatWorksWell = "Brake Bias bloqueado en 50.0% respetado.";
      std::string act;
      if (padsChanged) {
        const char* pName = (prop.brakePads == gr86::BrakePadCompound::LowFriction) ? "Low Friction"
                            : (prop.brakePads == gr86::BrakePadCompound::HighFriction ? "High Friction" : "Medium Friction");
        act += std::string("Cambiar Brake Pads a ") + pName + ". ";
      }
      if (absChanged) {
        act += "Cambiar ABS Setting (" + std::to_string(cur.absSetting) + " -> " + std::to_string(prop.absSetting) + ") en F8. ";
      }
      if (tcChanged) {
        act += "Cambiar TC Setting (" + std::to_string(cur.tcSetting) + " -> " + std::to_string(prop.tcSetting) + ") en F8. ";
      }
      if (bal.brakeOver80PctOfBraking >= 25.0f) {
        act += "Modular freno entre 65-80% (" + std::to_string(static_cast<int>(std::lround(bal.brakeOver80PctOfBraking))) + "% del frenado supera 80%).";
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
      sec.whatWorksWell = "Muelles (" + FormatSpringValue(cur.frontSpringRateNmm, unitSystem) +
                          "), amortiguadores y caida delantera (" + FormatDegVal(cur.frontCamberDeg) +
                          ") en ventana equilibrada en esta vuelta.";
      sec.whatNeedsAdjustment = "Mantener esquinas delanteras sin cambios.";
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = "Simetria L+R preservada para Cross Weight 50.0%.";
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
      sec.whatWorksWell = "Muelles (" + FormatSpringValue(cur.rearSpringRateNmm, unitSystem) +
                          "), amortiguadores traseros (simetria baja vel " +
                          std::to_string(static_cast<int>(std::lround(bal.rearDamperAsymRatio * 100.0f))) +
                          "%) y Rear Toe-in (" + FormatToeValue(cur.rearToeInMm, unitSystem) +
                          ") brindan traccion y estabilidad correctas.";
      sec.whatNeedsAdjustment = "Mantener esquinas traseras sin cambios.";
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = "Rear Toe-in positivo (>= 0 mm) respetado.";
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
                          ") y Rear Wing (" + std::to_string(static_cast<int>(cur.rearWingAngle)) +
                          " deg) mantienen el balance aero y apoyo trasero dentro de objetivo.";
      sec.whatNeedsAdjustment = "Mantener barra trasera y aleron actuales.";
    } else {
      sec.status = GarageSectionStatus::ActionNeeded;
      sec.whatWorksWell = "Carga de combustible y Nose Weight (" + std::to_string(static_cast<int>(std::lround(cur.noseWeightPct))) + "%) monitorizados.";
      std::string act;
      if (arbChanged) {
        act += "Cambiar Rear ARB (" + FormatRearArb(cur.rearArbSize, cur.rearArbSetting) +
               " -> " + FormatRearArb(prop.rearArbSize, prop.rearArbSetting) + "). ";
      }
      if (wingChanged) {
        act += "Cambiar Rear Wing (" + std::to_string(static_cast<int>(cur.rearWingAngle)) +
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
                                            report.balance.frontLowSpeedTimePct =
                                                0.5f * ((math.damperHistograms[0].lowSpeedBumpPct +
                                                         math.damperHistograms[0].lowSpeedReboundPct) +
                                                        (math.damperHistograms[1].lowSpeedBumpPct +
                                                         math.damperHistograms[1].lowSpeedReboundPct));
                                            report.balance.frontHighSpeedTimePct =
                                                0.5f * ((math.damperHistograms[0].highSpeedBumpPct +
                                                         math.damperHistograms[0].highSpeedReboundPct) +
                                                        (math.damperHistograms[1].highSpeedBumpPct +
                                                         math.damperHistograms[1].highSpeedReboundPct));
                                            report.balance.rearLowSpeedTimePct =
                                                0.5f * ((math.damperHistograms[2].lowSpeedBumpPct +
                                                         math.damperHistograms[2].lowSpeedReboundPct) +
                                                        (math.damperHistograms[3].lowSpeedBumpPct +
                                                         math.damperHistograms[3].lowSpeedReboundPct));
                                            report.balance.rearHighSpeedTimePct =
                                                0.5f * ((math.damperHistograms[2].highSpeedBumpPct +
                                                         math.damperHistograms[2].highSpeedReboundPct) +
                                                        (math.damperHistograms[3].highSpeedBumpPct +
                                                         math.damperHistograms[3].highSpeedReboundPct));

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
                                                      ? "Subviraje en entrada: bajar Front Bump Stiffness (" +
                                                            std::to_string(nextClicks - curClicks) +
                                                            " clics) ablanda la compresion y acelera la transferencia de peso al morro en frenada."
                                                      : "Asimetria en amortiguador delantero (exceso de compresion en baja velocidad): bajar Front Bump mejora absorcion en frenada y baches.";
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Bump Stiffness",
                                                      FormatClicksVal(curClicks),
                                                      FormatClicksVal(nextClicks),
                                                      "Subir Rear Rebound (+2 clics) o ablandar Front ARB si persiste subviraje en entrada.",
                                                      reason,
                                                      SetupScenarioId::EntryUndersteer,
                                                      true});

                                              if (m.entryUndersteerScore > 0.18f) {
                                                const int8_t curRearReb =
                                                    report.proposedSetup.rearReboundClicks;
                                                const int8_t nextRearReb = static_cast<int8_t>(
                                                    std::min<int>(curRearReb + 2, 10));
                                                if (nextRearReb != curRearReb) {
                                                  report.proposedSetup.rearReboundClicks = nextRearReb;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Rebound Stiffness",
                                                          FormatClicksVal(curRearReb),
                                                          FormatClicksVal(nextRearReb),
                                                          "Verificar estabilidad en frenada fuerte.",
                                                          "En el GR86, subir Rear Rebound (+2 clics) reduce la resistencia a la extension trasera al frenar y ayuda a rotar en entrada.",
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
                                              const int8_t nextClicks = static_cast<int8_t>(
                                                  std::max<int>(curClicks - step, -10));
                                              report.proposedSetup.rearReboundClicks = nextClicks;
                                              const std::string reason =
                                                  (m.entryOversteerScore > 0.12f)
                                                      ? "Sobreviraje en entrada: en el GR86, bajar Rear Rebound (" +
                                                            std::to_string(nextClicks - curClicks) +
                                                            " clics) aumenta la resistencia a la extension trasera y estabiliza la zaga al frenar."
                                                      : "Extension trasera demasiado rapida en baja velocidad (histograma): bajar Rear Rebound controla el cabeceo al frenar.";
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Rebound Stiffness",
                                                      FormatClicksVal(curClicks),
                                                      FormatClicksVal(nextClicks),
                                                      "Aumentar Rear Spring Perch Offset (+1.0 mm L+R) para bajar zaga o subir Rear Toe-in (+). (Brake Bias fijo 50%).",
                                                      reason,
                                                      SetupScenarioId::EntryOversteer,
                                                      true});

                                              if (m.entryOversteerScore > 0.18f) {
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
                                                        "Ajustar LR y RR juntos para mantener Cross Weight en 50.0%.",
                                                        "Aumentar Rear Spring Perch Offset (" +
                                                            FormatPerchDelta(+1.0f, unitSystem) +
                                                            ") baja la altura trasera, reduce rake y calma la entrada.",
                                                        SetupScenarioId::EntryOversteer,
                                                        false});
                                              }
                                            }

                                            // Scenario 3: Mid-Corner Push (plus Bumpstop engagement check)
                                            if (math.maxFrontBumpstopPenetrationMm > 0.5f) {
                                              const float curGap =
                                                  report.proposedSetup.frontBumpRubberLengthMm;
                                              const float nextGap = std::max(5.0f, curGap - 3.0f);
                                              report.proposedSetup.frontBumpRubberLengthMm = nextGap;

                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Bump Rubber",
                                                      FormatLengthFineValue(curGap, unitSystem),
                                                      FormatLengthFineValue(nextGap, unitSystem),
                                                      "Subir Front Spring Rate o reducir Front Perch Offset (-1.0 mm L+R) si persiste tope.",
                                                      "Contacto con tope de goma delantero detectado: reducir Front Bump Rubber Length (" +
                                                          FormatPerchDelta(nextGap - curGap, unitSystem) +
                                                          ") recupera recorrido libre de suspension.",
                                                      SetupScenarioId::MidCornerPush,
                                                      true});

                                              if (math.maxFrontBumpstopPenetrationMm > 2.0f) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = std::min(70.0f, curFS + 4.4f);
                                                if (nextFS > curFS + 0.1f) {
                                                  report.proposedSetup.frontSpringRateNmm = nextFS;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Spring Rate",
                                                          FormatSpringValue(curFS, unitSystem),
                                                          FormatSpringValue(nextFS, unitSystem),
                                                          "Compensar altura con Front Spring Perch Offset en pares L+R.",
                                                          "Penetracion severa de tope delantero (>2 mm): endurecer Front Spring Rate sostiene el morro en frenada y evita apoyar sobre el bump rubber.",
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }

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
                                                        "Modificar LF y RF identicos para mantener Cross Weight 50.0%.",
                                                        "Reducir Front Spring Perch Offset (" +
                                                            FormatPerchDelta(-1.0f, unitSystem) +
                                                            ") aumenta precarga y sube altura delantera dando mas recorrido libre.",
                                                        SetupScenarioId::MidCornerPush,
                                                        false});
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
                                                      "Ablandar Front Spring Rate o reducir Rear Perch Offset (-1.0 mm L+R).",
                                                      "Subviraje en apoyo (mid-corner push): ablandar la barra delantera aumenta el agarre mecanico del eje directriz.",
                                                      SetupScenarioId::MidCornerPush,
                                                      true});

                                              if (report.proposedSetup.frontSpringRateNmm > 39.4f) {
                                                const float curFS = report.proposedSetup.frontSpringRateNmm;
                                                const float nextFS = std::max(35.0f, curFS - 4.4f);
                                                report.proposedSetup.frontSpringRateNmm = nextFS;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Front Spring Rate",
                                                        FormatSpringValue(curFS, unitSystem),
                                                        FormatSpringValue(nextFS, unitSystem),
                                                        "Vigilar contacto con Front Bump Rubber tras ablandar.",
                                                        "Subviraje sostenido en apoyo: ablandar Front Spring Rate mejora el agarre mecanico delantero en mitad de curva.",
                                                        SetupScenarioId::MidCornerPush,
                                                        false});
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
                                                      "Ablandar Rear Spring Rate o aumentar Rear Toe-in (+).",
                                                      "Sobreviraje en apoyo: ablandar o desconectar la Rear ARB estabiliza la transferencia lateral trasera.",
                                                      SetupScenarioId::MidCornerLoose,
                                                      true});
                                            }

                                            // Scenario 5: Power Oversteer on Exit
                                            if (m.powerOversteerScore > 0.12f) {
                                              const float curSpring =
                                                  report.proposedSetup.rearSpringRateNmm;
                                              const float nextSpring = std::max(30.0f, curSpring - 4.4f);
                                              report.proposedSetup.rearSpringRateNmm = nextSpring;

                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Rear Spring Rate",
                                                      FormatSpringValue(curSpring, unitSystem),
                                                      FormatSpringValue(nextSpring, unitSystem),
                                                      "Subir Rear Bump (+2 clics) para traccion o desconectar Rear ARB.",
                                                      "Sobreviraje en aceleracion: muelles traseros mas blandos maximizan el agarre mecanico trasero en salida.",
                                                      SetupScenarioId::PowerOversteer,
                                                      true});

                                              const int8_t curRBump = report.proposedSetup.rearBumpClicks;
                                              const int8_t nextRBump =
                                                  static_cast<int8_t>(std::min<int>(curRBump + 2, 10));
                                              if (nextRBump != curRBump) {
                                                report.proposedSetup.rearBumpClicks = nextRBump;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Bump Stiffness",
                                                        FormatClicksVal(curRBump),
                                                        FormatClicksVal(nextRBump),
                                                        "En pistas muy bacheadas usar solo +1 clic.",
                                                        "Segun manual GR86, subir Rear Bump Stiffness (+2 clics) controla la compresion trasera y aumenta la traccion al acelerar.",
                                                        SetupScenarioId::PowerOversteer,
                                                        false});
                                              }
                                            }

                                            // Scenario 6: Push on Exit
                                            if (m.pushOnExitScore > 0.12f) {
                                              const int8_t curReb =
                                                  report.proposedSetup.frontReboundClicks;
                                              const int8_t nextReb =
                                                  static_cast<int8_t>(std::min<int>(curReb + 2, 10));
                                              report.proposedSetup.frontReboundClicks = nextReb;
                                              AppendProposalIfValid(
                                                  report,
                                                  SetupChangeProposal{
                                                      "Front Rebound Stiffness",
                                                      FormatClicksVal(curReb),
                                                      FormatClicksVal(nextReb),
                                                      "Bajar Rear Bump (-2 clics) y reducir Rear Perch Offset (-1.0 mm L+R).",
                                                      "Subviraje en aceleracion: en el GR86, subir Front Rebound (+2 clics) reduce resistencia a la extension delantera, aumentando agarre mecanico del morro al acelerar.",
                                                      SetupScenarioId::PushOnExit,
                                                      true});

                                              const int8_t curRBump = report.proposedSetup.rearBumpClicks;
                                              const int8_t nextRBump =
                                                  static_cast<int8_t>(std::max<int>(curRBump - 2, -10));
                                              if (nextRBump != curRBump) {
                                                report.proposedSetup.rearBumpClicks = nextRBump;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Bump Stiffness",
                                                        FormatClicksVal(curRBump),
                                                        FormatClicksVal(nextRBump),
                                                        "Mantener Perch Offset en pares L+R.",
                                                        "Segun manual GR86, bajar Rear Bump Stiffness (-2 clics) ablanda la compresion trasera y reduce el subviraje en aceleracion.",
                                                        SetupScenarioId::PushOnExit,
                                                        false});
                                              }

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
                                                      "Ajustar LR y RR identicos (Cross Weight 50.0%).",
                                                      "Reducir Rear Spring Perch Offset (" +
                                                          FormatPerchDelta(-1.0f, unitSystem) +
                                                          ") aumenta precarga y eleva la zaga (rake positivo), cargando el eje delantero al abrir gas.",
                                                      SetupScenarioId::PushOnExit,
                                                      false});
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

                                            // Thermal Camber Diagnostics (Front & Rear OMI/IMO rule: Inner hottest, T_I - T_O <= 7.0 C)
                                            {
                                              const auto &fl = report.tires.corners[0];
                                              const auto &fr = report.tires.corners[1];
                                              if (fl.tempsOmiC[1] > 30.0f && fr.tempsOmiC[1] > 30.0f) {
                                                const float avgFrontDtc =
                                                    0.5f * (fl.camberTempDeltaC + fr.camberTempDeltaC);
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
                                                          "Recalibrar presiones en frio tras variar caida.",
                                                          "Diferencial interior-exterior delantero excede los 7 C (regla OMI/IMO): reducir 0.2 deg de caida negativa mejora frenada y vida util.",
                                                          SetupScenarioId::EnduranceThermalOverpressure,
                                                          false});
                                                } else if (avgFrontDtc < 1.5f && curFCamber > -4.5f) {
                                                  const float nextFCamber = std::max(-4.5f, curFCamber - 0.2f);
                                                  report.proposedSetup.frontCamberDeg = nextFCamber;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Camber",
                                                          FormatDegVal(curFCamber),
                                                          FormatDegVal(nextFCamber),
                                                          "Vigilar que T_I - T_O no supere los 7 C tras 5 vueltas.",
                                                          "Hombro exterior delantero demasiado caliente frente al interior (T_I - T_O < 1.5 C): sumar -0.2 deg de caida negativa aumenta agarre lateral.",
                                                          SetupScenarioId::MidCornerPush,
                                                          false});
                                                }
                                              }

                                              const auto &rl = report.tires.corners[2];
                                              const auto &rr = report.tires.corners[3];
                                              if (rl.tempsOmiC[1] > 30.0f && rr.tempsOmiC[1] > 30.0f) {
                                                const float avgRearDtc =
                                                    0.5f * (rl.camberTempDeltaC + rr.camberTempDeltaC);
                                                const float curRCamber = report.proposedSetup.rearCamberDeg;
                                                if (avgRearDtc > gr86::kMaxCamberTempSpreadC && curRCamber < -1.0f) {
                                                  const float nextRCamber = std::min(-1.0f, curRCamber + 0.2f);
                                                  report.proposedSetup.rearCamberDeg = nextRCamber;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Camber",
                                                          FormatDegVal(curRCamber),
                                                          FormatDegVal(nextRCamber),
                                                          "Mantener Rear Toe-in >= 0 mm.",
                                                          "Diferencial interior-exterior trasero excede los 7 C (regla OMI/IMO): quitar 0.2 deg de caida negativa mejora traccion longitudinal.",
                                                          SetupScenarioId::PowerOversteer,
                                                          false});
                                                } else if (avgRearDtc < 1.5f && curRCamber > -4.0f) {
                                                  const float nextRCamber = std::max(-4.0f, curRCamber - 0.2f);
                                                  report.proposedSetup.rearCamberDeg = nextRCamber;
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Camber",
                                                          FormatDegVal(curRCamber),
                                                          FormatDegVal(nextRCamber),
                                                          "Vigilar que T_I - T_O no supere los 7 C.",
                                                          "Baja caida efectiva trasera (T_I - T_O < 1.5 C): sumar -0.2 deg de caida negativa aumenta estabilidad lateral en apoyo.",
                                                          SetupScenarioId::MidCornerLoose,
                                                          false});
                                                }
                                              }
                                            }

                                            // Operating window (85-105 C, <= 100 C for race longevity) & dT/dt thermal degradation alerts
                                            if (report.tires.anyOverheated105C) {
                                              report.warnings.push_back(
                                                  "Sobrecalentamiento de carcasa (> 105 C / 221 F): por encima de la ventana optima de iRacing (85-105 C). Reduce sobre-deslizamiento o sube presion inicial.");
                                            } else if (report.tires.anyRaceOver100C) {
                                              report.warnings.push_back(
                                                  "Temperatura promedio entre 100 C y 105 C: excelente para pico de clasificacion, pero evita superar 100 C en carrera para preservar vida util.");
                                            } else if (report.tires.anyColdTire) {
                                              report.warnings.push_back(
                                                  "Neumatico por debajo de ventana optima (< 85 C / 185 F): requiere mas temperatura de carcasa antes de evaluar adherencia maxima.");
                                            }
                                            if (math.maxFrontThermalRateCS > 0.35f) {
                                              char hotBuf[192];
                                              std::snprintf(hotBuf, sizeof(hotBuf),
                                                            "Degradacion termica delantera (dT/dt): pico de %.2f C/s en curva cerca del metro %.0f (revisa sobre-giro de volante o frenada con ABS).",
                                                            math.maxFrontThermalRateCS,
                                                            math.thermalHotspotDistMeters);
                                              report.warnings.push_back(hotBuf);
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

                                            // Damper Velocity Histogram Fine-Tuning (Gaussian Symmetry target: 0% +/- 2.5%, Low-Speed band: 45-80%)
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

                                              // Front histogram asymmetry (e.g., FL -3.1% -> more time in slow rebound -> Front Rebound too resistant!)
                                              if (frontDamperAsym < -0.025f && !frontRebTouched) {
                                                const int8_t curReb = report.proposedSetup.frontReboundClicks;
                                                const int8_t nextReb = static_cast<int8_t>(std::min<int>(curReb + 1, 10));
                                                if (nextReb != curReb) {
                                                  report.proposedSetup.frontReboundClicks = nextReb;
                                                  char buf[240];
                                                  std::snprintf(buf, sizeof(buf),
                                                                "Histograma de amortiguador delantero asimetrico (Simetria Baja Vel %+.1f%% < -2.5%%): pasa mas tiempo en extension lenta. Segun manual GR86, subir Front Rebound (+1 clic) reduce resistencia a expandirse y centra la campana hacia 0%%.",
                                                                frontDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Rebound Stiffness",
                                                          FormatClicksVal(curReb),
                                                          FormatClicksVal(nextReb),
                                                          "Verificar que la simetria baja velocidad delantera quede dentro de +/-2.0%.",
                                                          buf,
                                                          SetupScenarioId::PushOnExit,
                                                          false});
                                                }
                                              } else if (frontDamperAsym > 0.025f && !frontBumpTouched) {
                                                const int8_t curBump = report.proposedSetup.frontBumpClicks;
                                                const int8_t nextBump = static_cast<int8_t>(std::max<int>(curBump - 1, -10));
                                                if (nextBump != curBump) {
                                                  report.proposedSetup.frontBumpClicks = nextBump;
                                                  char buf[240];
                                                  std::snprintf(buf, sizeof(buf),
                                                                "Histograma de amortiguador delantero asimetrico (Simetria Baja Vel %+.1f%% > +2.5%%): pasa mas tiempo en compresion lenta. Bajar Front Bump (-1 clic) ablanda la compresion y centra la campana hacia 0%%.",
                                                                frontDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Front Bump Stiffness",
                                                          FormatClicksVal(curBump),
                                                          FormatClicksVal(nextBump),
                                                          "Confirmar que no aumente el contacto con Front Bump Rubber.",
                                                          buf,
                                                          SetupScenarioId::EntryUndersteer,
                                                          false});
                                                }
                                              }

                                              // Rear histogram asymmetry (target +/-2.5%)
                                              if (rearDamperAsym > 0.025f && !rearBumpTouched) {
                                                const int8_t curBump = report.proposedSetup.rearBumpClicks;
                                                const int8_t nextBump = static_cast<int8_t>(std::max<int>(curBump - 1, -10));
                                                if (nextBump != curBump) {
                                                  report.proposedSetup.rearBumpClicks = nextBump;
                                                  char buf[240];
                                                  std::snprintf(buf, sizeof(buf),
                                                                "Histograma de amortiguador trasero asimetrico (Simetria Baja Vel %+.1f%% > +2.5%%): compresion lenta mas frenada que extension. Bajar Rear Bump (-1 clic) equilibra la campana hacia 0%%.",
                                                                rearDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Bump Stiffness",
                                                          FormatClicksVal(curBump),
                                                          FormatClicksVal(nextBump),
                                                          "Vigilar traccion en salida de curva lenta.",
                                                          buf,
                                                          SetupScenarioId::PushOnExit,
                                                          false});
                                                }
                                              } else if (rearDamperAsym < -0.025f && !rearRebTouched && m.entryOversteerScore <= 0.12f) {
                                                const int8_t curReb = report.proposedSetup.rearReboundClicks;
                                                const int8_t nextReb = static_cast<int8_t>(std::min<int>(curReb + 1, 10));
                                                if (nextReb != curReb) {
                                                  report.proposedSetup.rearReboundClicks = nextReb;
                                                  char buf[240];
                                                  std::snprintf(buf, sizeof(buf),
                                                                "Histograma de amortiguador trasero asimetrico (Simetria Baja Vel %+.1f%% < -2.5%%): extension trasera lenta excesiva. Subir Rear Rebound (+1 clic) acelera la extension y centra la campana hacia 0%%.",
                                                                rearDamperAsym * 100.0f);
                                                  AppendProposalIfValid(
                                                      report,
                                                      SetupChangeProposal{
                                                          "Rear Rebound Stiffness",
                                                          FormatClicksVal(curReb),
                                                          FormatClicksVal(nextReb),
                                                          "Si aparece sobreviraje al frenar, revertir el clic.",
                                                          buf,
                                                          SetupScenarioId::EntryUndersteer,
                                                          false});
                                                }
                                              }

                                              // Low-speed vs High-speed Gaussian band check (healthy ~45-80% low speed)
                                              if (report.balance.frontLowSpeedTimePct > 1.0f && report.balance.frontLowSpeedTimePct < 45.0f) {
                                                report.warnings.push_back(
                                                    "Histograma delantero demasiado plano (<45% en baja velocidad): amortiguadores delanteros blandos en exceso sobre baches/transiciones; considera +1 clic Bump o -1 clic Rebound.");
                                              } else if (report.balance.frontLowSpeedTimePct > 82.0f) {
                                                report.warnings.push_back(
                                                    "Histograma delantero muy picudo (>82% en baja velocidad): eje delantero sobreamortiguado; ablandar Bump/Rebound mejora agarre mecanico sobre baches.");
                                              }
                                              if (report.balance.rearLowSpeedTimePct > 1.0f && report.balance.rearLowSpeedTimePct < 45.0f) {
                                                report.warnings.push_back(
                                                    "Histograma trasero demasiado plano (<45% en baja velocidad): zaga oscilando rapido; endurecer Rear Bump (+1) o bajar Rear Rebound (-1) estabiliza la plataforma.");
                                              }
                                            }

                                            // Front & Rear TOE Alignment Diagnostics (Official GR86 Manual V2 Pages 11 & 14; Guardrail: NEVER Rear Toe-out < 0 mm)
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
                                                        "Vigilar temperatura delantera en rectas largas.",
                                                        "Subviraje en entrada / respuesta lenta de turn-in: sumar -0.5 mm de divergencia delantera (Toe-out) aumenta el angulo de deriva inicial en la rueda interior y agiliza la entrada.",
                                                        SetupScenarioId::EntryUndersteer,
                                                        false});
                                              } else if ((report.tires.anyRaceOver100C || math.maxFrontThermalRateCS > 0.35f ||
                                                          m.aeroRearInstabilityScore > 0.12f) &&
                                                         curFToe < -0.5f) {
                                                const float nextFToe = std::min(0.0f, curFToe + 0.5f);
                                                report.proposedSetup.frontToeInMm = nextFToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Front Toe-in",
                                                        FormatToeValue(curFToe, unitSystem),
                                                        FormatToeValue(nextFToe, unitSystem),
                                                        "Revisar presiones frias si baja la temperatura de carcasa.",
                                                        "Alta temperatura delantera o nerviosismo en recta: cerrar Front Toe-in (+0.5 mm hacia 0) mejora la estabilidad direccional y reduce la acumulacion de calor en los neumaticos delanteros (Manual GR86).",
                                                        SetupScenarioId::EnduranceThermalOverpressure,
                                                        false});
                                              }

                                              const float curRToe = report.proposedSetup.rearToeInMm;
                                              const bool anyOversteer = (m.entryOversteerScore > 0.10f ||
                                                                         m.midCornerLooseScore > 0.10f ||
                                                                         m.powerOversteerScore > 0.10f ||
                                                                         m.aeroRearInstabilityScore > 0.10f);
                                              if (anyOversteer && curRToe < 3.5f) {
                                                const float nextRToe = std::min(4.0f, curRToe + 0.5f);
                                                report.proposedSetup.rearToeInMm = nextRToe;
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Rear Toe-in",
                                                        FormatToeValue(curRToe, unitSystem),
                                                        FormatToeValue(nextRToe, unitSystem),
                                                        "Aplicar simetricamente en LR y RR (nunca Rear Toe-out).",
                                                        "Inestabilidad o sobreviraje trasero detectado: aumentar Rear Toe-in (+0.5 mm en LR y RR) fija el eje trasero en frenada, apoyo y aceleracion (Manual GR86).",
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
                                                        "Mantener siempre positivo (>= +0.5 mm); nunca usar Toe-out trasero.",
                                                        "Subviraje sostenido sin signos de sobreviraje trasero: reducir ligeramente Rear Toe-in (-0.5 mm manteniendolo positivo) libera la rotacion del eje trasero y reduce arrastre.",
                                                        SetupScenarioId::MidCornerPush,
                                                        false});
                                              }
                                            }

                                            // Brakes & In-Car Dials (F8) Diagnostics: Brake Pads, ABS Setting, TC Setting (Brake Bias LOCKED at 50.0%)
                                            {
                                              const bool heavyAbs = (report.balance.absActivePctOfBraking > 20.0f) ||
                                                                    (report.balance.brakeOver80PctOfBraking > 28.0f) ||
                                                                    (lapAnalysis != nullptr && lapAnalysis->hasBrakePlateau);
                                              if (heavyAbs && report.proposedSetup.brakePads != gr86::BrakePadCompound::LowFriction) {
                                                const auto curPads = report.proposedSetup.brakePads;
                                                report.proposedSetup.brakePads = gr86::BrakePadCompound::LowFriction;
                                                char buf[260];
                                                std::snprintf(buf, sizeof(buf),
                                                              "Intrusiones de ABS en %.0f%% del frenado (y %.0f%% del frenado sobre 80%% de pedal): pasar a pastillas Low Friction amplia la ventana de modulacion en el rango optimo 65-80%% del GR86 (reparto estructuralmente fijo al 50.0%%).",
                                                              report.balance.absActivePctOfBraking,
                                                              report.balance.brakeOver80PctOfBraking);
                                                AppendProposalIfValid(
                                                    report,
                                                    SetupChangeProposal{
                                                        "Brake Pads",
                                                        curPads == gr86::BrakePadCompound::HighFriction ? "High Friction" : "Medium Friction",
                                                        "Low Friction",
                                                        "Modular pedal entre 65% y 80% evitando activar ABS prolongado.",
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
                                                        "Vigilar que no aparezca activacion prolongada de ABS.",
                                                        "Frenada limpia sin ABS (<2%) pero baja desaceleracion maxima (<0.95 G): subir pastillas a Medium Friction mejora la mordida inicial y acorta distancias de frenado.",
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
                                                        "Ajustable en vivo desde la caja negra F8.",
                                                        "ABS interviniendo en >30% de la frenada: reducir 1 punto el nivel de ABS en seco permite mejor modulacion en trail-braking evitando cortes excesivos de presion.",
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
                                                        "Ajustable en vivo desde F8.",
                                                        "Alto slip longitudinal en frenada (>16%): subir ABS a 2 protege los neumaticos delanteros contra micro-bloqueos y planos.",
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
                                                        "Ajustable en pista desde la caja negra F8.",
                                                        "Patinamiento o sobreviraje en aceleracion detectado: subir 1 punto el TC en F8 controla la salida mientras validas cambios mecanicos traseros.",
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
                                                        "En pista seca TC 1 evita cortes de potencia innecesarios en el 2.4L.",
                                                        "Sin perdida de traccion trasera: bajar TC a 1 en seco maximiza la aceleracion a la salida de curvas lentas (Manual GR86).",
                                                        SetupScenarioId::PushOnExit,
                                                        false});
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
