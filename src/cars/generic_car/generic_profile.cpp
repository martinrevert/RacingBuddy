#include "cars/generic_car/generic_profile.hpp"
#include "core/i18n.hpp"

#include <sstream>

namespace rb::cars::generic_car {
namespace {

constexpr CarProfileSpec kGenericSpec = []() constexpr {
  CarProfileSpec s{};
  s.id = CarId::Generic;
  s.carKey = "generic";
  s.displayName = "Generic iRacing Car";
  s.shortName = "Generic";
  s.drivetrain = DrivetrainType::Rwd;
  s.hasAbs = true;
  s.hasTc = true;
  s.hasAdjustableBrakeBias = true;
  s.hasAdjustableRearCamber = true;
  s.hasAdjustableDifferentials = true;
  s.hasFrontBumpRubbers = true;
  s.hasRearBumpRubbers = true;
  s.allowRearToeOut = false;
  s.damperReboundInverted = false;
  return s;
}();

} // namespace

const CarProfileSpec& GenericCarModule::Spec() const noexcept {
  return kGenericSpec;
}

bool GenericCarModule::MatchesCarMetadata(std::string_view /*carPath*/,
                                          std::string_view /*carScreenName*/) const noexcept {
  return false; // Fallback only when no specialized car module matches
}

void GenericCarModule::EnforceInvariantsOnSetup(GarageSetup& /*setup*/) const noexcept {
  // No GR86-specific locked fields forced on generic vehicles.
}

SetupDiagnosticReport GenericCarModule::DiagnoseSetup(
    const TelemetryRecording& recording,
    const TelemetryAnalysisResult* lapAnalysis,
    int selectedLapIndex,
    UnitSystem unitSystem,
    const TireCalibrationProfile* calibration) const {
  SetupDiagnosticReport rep =
      DiagnoseGr86Setup(recording, lapAnalysis, selectedLapIndex, unitSystem, calibration);
  // Keep tire/balance metrics & stint validation, but avoid emitting GR86-specific
  // discrete garage steps for unprofiled vehicles.
  rep.proposals.clear();
  rep.recommendationsJson = "[]";
  rep.warnings.push_back(Tr(
      "Auto sin perfil especifico en src/cars/: telemetria, ghost, coaching y diagnostico termico activos; las propuestas deterministas de garaje estan desactivadas hasta agregar un modulo para este auto.",
      "Vehicle has no dedicated module under src/cars/: telemetry, ghost, coaching, and thermal diagnostics are active; deterministic garage setup proposals are disabled until a car module is added."));
  return rep;
}

Result<void> GenericCarModule::ValidateSetupProposal(
    const SetupChangeProposal& proposal,
    const GarageSetup& /*resultingSetup*/) const {
  if (proposal.component.empty() || proposal.proposedValue.empty()) {
    return ErrorCode::GuardrailViolation;
  }
  return Result<void>::Ok();
}

Result<void> GenericCarModule::ValidateAiProposal(
    const SetupChangeProposal& proposal) const {
  if (proposal.component.empty() || proposal.proposedValue.empty()) {
    return ErrorCode::GuardrailViolation;
  }
  return Result<void>::Ok();
}

std::string GenericCarModule::BuildAiMechanicalRulesPrompt(AppLanguage lang) const {
  std::ostringstream ss;
  if (IsEnglish(lang)) {
    ss << "\nVEHICLE MECHANICAL RULES (GENERIC iRACING PROFILE):\n"
       << "- Ground all setup recommendations strictly in the channels and CarSetup values present in the dossier; never invent garage parameters not shown in the car's setup YAML.\n"
       << "- Optimize cold tire pressures empirically using OMI/IMO carcass symmetry (T_M ~= (T_O+T_I)/2) and inner-outer camber spread (T_I - T_O <= 7 C).\n"
       << "- Always differentiate driver technique deficits from mechanical setup balance issues.\n";
  } else {
    ss << "\nREGLAS MECANICAS DEL VEHICULO (PERFIL GENERICO iRACING):\n"
       << "- Basa todas las recomendaciones estrictamente en los canales y valores CarSetup presentes en el dossier; no inventes parametros que no existan en el YAML del garaje del auto.\n"
       << "- Optimiza presiones en frio empiricamente segun simetria de carcasa OMI/IMO (T_M ~= (T_O+T_I)/2) y diferencial interior-exterior (T_I - T_O <= 7 C).\n"
       << "- Diferencia siempre fallos de tecnica de pilotaje frente a problemas de balance mecanico.\n";
  }
  return ss.str();
}

const GenericCarModule& GetGenericCarModule() noexcept {
  static const GenericCarModule kInstance;
  return kInstance;
}

} // namespace rb::cars::generic_car
