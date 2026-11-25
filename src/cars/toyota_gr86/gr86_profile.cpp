#include "cars/toyota_gr86/gr86_profile.hpp"
#include "cars/toyota_gr86/gr86_constants.hpp"
#include "cars/toyota_gr86/gr86_guardrail.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>

namespace rb::cars::toyota_gr86 {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
  std::string s(sv);
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

constexpr CarProfileSpec kGr86Spec = []() constexpr {
  CarProfileSpec s{};
  s.id = CarId::ToyotaGr86;
  s.carKey = "toyota_gr86";
  s.displayName = "Toyota GR86 Cup";
  s.shortName = "GR86";
  s.drivetrain = DrivetrainType::Rwd;

  s.wheelbaseMeters = gr86::kWheelbaseMeters;
  s.steeringRatio = gr86::kSteeringRatio;
  s.fuelDensityKgPerLtr = gr86::kFuelDensityKgPerLtr;
  s.targetCrossWeightPct = gr86::kTargetCrossWeightPct;

  s.optimalUpshiftRpm = gr86::kOptimalUpshiftRpm;
  s.revLimiterRpm = gr86::kRevLimiterRpm;
  s.optimalBrakeMinPct = gr86::kOptimalBrakeMinPct;
  s.optimalBrakeMaxPct = gr86::kOptimalBrakeMaxPct;

  s.minColdTirePressureKpa = gr86::kMinColdTirePressureKpa;
  s.minColdTirePressurePsi = gr86::kMinColdTirePressurePsi;
  s.maxColdTirePressurePsi = gr86::kMaxColdTirePressurePsi;
  s.targetHotTirePressurePsi = gr86::kTargetHotTirePressurePsi;
  s.optimalTireTempMinC = gr86::kOptimalTireTempMinC;
  s.optimalTireTempRaceMaxC = gr86::kOptimalTireTempRaceMaxC;
  s.optimalTireTempPeakMaxC = gr86::kOptimalTireTempPeakMaxC;
  s.maxCamberTempSpreadC = gr86::kMaxCamberTempSpreadC;

  s.hasAbs = true;
  s.hasTc = true;
  s.hasAdjustableBrakeBias = false;
  s.lockedBrakeBiasPct = gr86::kLockedBrakeBiasPct;
  s.hasAdjustableRearCamber = false;
  s.hasAdjustableDifferentials = false;
  s.hasFrontBumpRubbers = true;
  s.hasRearBumpRubbers = false;
  s.allowRearToeOut = false;
  s.damperReboundInverted = true;

  s.minFrontRideHeightMm = gr86::kMinFrontRideHeightMm;
  s.minRearRideHeightMm = gr86::kMinRearRideHeightMm;
  s.minFrontPerchOffsetMm = gr86::kMinFrontPerchOffsetMm;
  s.maxFrontPerchOffsetMm = gr86::kMaxFrontPerchOffsetMm;
  s.minRearPerchOffsetMm = gr86::kMinRearPerchOffsetMm;
  s.maxRearPerchOffsetMm = gr86::kMaxRearPerchOffsetMm;
  s.frontCamberRideHeightDropMmPerDeg = gr86::kFrontCamberRideHeightDropMmPerDeg;
  s.minDamperClicks = gr86::kMinDamperClicks;
  s.maxDamperClicks = gr86::kMaxDamperClicks;
  return s;
}();

} // namespace

const CarProfileSpec& ToyotaGr86Module::Spec() const noexcept {
  return kGr86Spec;
}

bool ToyotaGr86Module::MatchesCarMetadata(std::string_view carPath,
                                          std::string_view carScreenName) const noexcept {
  const std::string pathLower = ToLowerAscii(carPath);
  const std::string nameLower = ToLowerAscii(carScreenName);
  return (pathLower.find("gr86") != std::string::npos) ||
         (nameLower.find("gr86") != std::string::npos);
}

void ToyotaGr86Module::EnforceInvariantsOnSetup(GarageSetup& setup) const noexcept {
  setup.brakeBiasPct = gr86::kLockedBrakeBiasPct;
  setup.rearToeInMm = std::max(0.0f, setup.rearToeInMm);
}

SetupDiagnosticReport ToyotaGr86Module::DiagnoseSetup(
    const TelemetryRecording& recording,
    const TelemetryAnalysisResult* lapAnalysis,
    int selectedLapIndex,
    UnitSystem unitSystem,
    const TireCalibrationProfile* calibration) const {
  return DiagnoseGr86Setup(recording, lapAnalysis, selectedLapIndex, unitSystem, calibration);
}

Result<void> ToyotaGr86Module::ValidateSetupProposal(
    const SetupChangeProposal& proposal,
    const GarageSetup& resultingSetup) const {
  return ValidateGr86SetupProposal(proposal, resultingSetup);
}

Result<void> ToyotaGr86Module::ValidateAiProposal(
    const SetupChangeProposal& proposal) const {
  return ValidateGr86AiProposalItem(proposal);
}

std::string ToyotaGr86Module::BuildAiMechanicalRulesPrompt(AppLanguage lang) const {
  std::ostringstream ss;
  if (IsEnglish(lang)) {
    ss << "\nIMMUTABLE GR86 MECHANICAL RULES (OFFICIAL MANUAL V2):\n"
       << "- Brake Bias is locked at 50.0% (FORBIDDEN to suggest changing brake balance).\n"
       << "- Bump Rubber applies to the FRONT axle only. Rear Camber is not adjustable. Rear Toe-out (< 0 mm) is forbidden.\n"
       << "- Rear Wing only accepts 5, 10, or 15 deg. Front ARB: Stiff 1-3, Soft 1-3, or Disconnected. Rear ARB: Soft 1-2 or Disconnected.\n"
       << "- Ride Height & Spring Perch Offset limits (Front & Rear): minimum legal static Ride Height is 111.0 mm (4.37 in) Front and 114.0 mm (4.49 in) Rear; mechanical Spring Perch Offset bounds are 70-125 mm Front and 65-125 mm Rear (decreasing perch offset raises ride height; increasing lowers it). Adding negative Front Camber lowers static Front Ride Height (~0.7 mm per -0.2 deg): NEVER recommend more negative Front Camber without checking that Front Ride Height stays >= 111.0 mm (pair a lower Front Spring Perch Offset L+R if headroom exists, or do not recommend more camber if perch is near 70 mm).\n"
       << "- Official GR86 damper convention: LOWER Front/Rear Rebound (- clicks) = more resistant to extension; HIGHER (+ clicks) = less resistant to extension. HIGHER Rear Bump (+ clicks) = stronger corner-exit traction.\n"
       << "- Empirical iRacing tire rules: NEVER assume an arbitrary fixed target (such as 207 kPa / 30 psi). Use the calibrated .ibt sweep target if active; otherwise optimize for a flat OMI/IMO crown (T_M ~= (T_O+T_I)/2) and warmer inner edge with T_I - T_O <= 7 C, never below 172 kPa (25.0 psi) cold.\n";
  } else {
    ss << "\nREGLAS MECANICAS INMUTABLES DEL GR86 (MANUAL OFICIAL V2):\n"
       << "- Brake Bias bloqueado en 50.0% (PROHIBIDO sugerir cambiar reparto de frenos).\n"
       << "- Bump Rubber solo en eje delantero. Rear Camber no es ajustable. Prohibido Rear Toe-out (< 0 mm).\n"
       << "- Rear Wing solo 5, 10 o 15 deg. Front ARB: Stiff 1-3, Soft 1-3 o Disconnected. Rear ARB: Soft 1-2 o Disconnected.\n"
       << "- Limites de Altura y Spring Perch Offset (Delantero y Trasero): la altura estatica minima legal en iRacing es 111.0 mm (4.37 in) delante y 114.0 mm (4.49 in) detras; rango mecanico de Spring Perch Offset: 70-125 mm delante y 65-125 mm detras (bajar perch offset sube la altura; subirlo la baja). Sumar caida negativa delantera baja la altura delantera (~0.7 mm por cada -0.2 deg): NUNCA recomiendes mas Front Camber negativo sin comprobar que la altura delantera quede >= 111.0 mm (acompana con menor Front Spring Perch Offset L+R si hay margen, o no recomiendes mas caida si el perch ya esta cerca de 70 mm).\n"
       << "- Convencion oficial GR86 de amortiguadores: Front/Rear Rebound MAS BAJO (- clics) = mas resistente a expandirse; MAS ALTO (+ clics) = menos resistente a expandirse. Rear Bump MAS ALTO (+ clics) = mayor traccion al acelerar.\n"
       << "- Reglas termicas empiricas iRacing: NO asumas una presion fija arbitraria (como 207 kPa / 30 psi). Usa la meta calibrada por barrido .ibt si existe; si no, optimiza por corona plana OMI/IMO (T_M ~= (T_O+T_I)/2) e Interior mas caliente con T_I - T_O <= 7 C, nunca por debajo de 172 kPa (25.0 psi) en frio.\n";
  }
  return ss.str();
}

const ToyotaGr86Module& GetToyotaGr86Module() noexcept {
  static const ToyotaGr86Module kInstance;
  return kInstance;
}

} // namespace rb::cars::toyota_gr86
