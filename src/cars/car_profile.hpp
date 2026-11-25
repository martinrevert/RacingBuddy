#pragma once

#include "analysis/setup_diagnostics.hpp"
#include "cars/car_id.hpp"
#include "core/i18n.hpp"
#include "core/result.hpp"

#include <string>
#include <string_view>

namespace rb {

// Pluggable interface implemented by each car folder under src/cars/<car_key>/.
// To add a new car (e.g., src/cars/audi_90_gto/), implement ICarModule and register
// it in src/cars/car_registry.cpp.
class ICarModule {
public:
  virtual ~ICarModule() = default;

  // Static vehicle specification (kinematics, RPM targets, tire envelope, garage limits).
  [[nodiscard]] virtual const CarProfileSpec& Spec() const noexcept = 0;

  // Auto-detection hook matched against iRacing SessionInfo YAML CarPath / CarScreenName.
  [[nodiscard]] virtual bool MatchesCarMetadata(std::string_view carPath,
                                                std::string_view carScreenName) const noexcept = 0;

  // Enforces immutable mechanical invariants on a parsed GarageSetup (e.g., locked Brake Bias).
  virtual void EnforceInvariantsOnSetup(GarageSetup& setup) const noexcept = 0;

  // Deterministic setup diagnostics engine for this vehicle.
  [[nodiscard]] virtual SetupDiagnosticReport DiagnoseSetup(
      const TelemetryRecording& recording,
      const TelemetryAnalysisResult* lapAnalysis,
      int selectedLapIndex,
      UnitSystem unitSystem,
      const TireCalibrationProfile* calibration) const = 0;

  // Validates a deterministic setup proposal against this car's physical rules.
  [[nodiscard]] virtual Result<void> ValidateSetupProposal(
      const SetupChangeProposal& proposal,
      const GarageSetup& resultingSetup) const = 0;

  // Validates a single AI-generated proposal against this car's closed component catalog & limits.
  [[nodiscard]] virtual Result<void> ValidateAiProposal(
      const SetupChangeProposal& proposal) const = 0;

  // Returns car-specific immutable mechanical rules injected into the AI Race Engineer prompt.
  [[nodiscard]] virtual std::string BuildAiMechanicalRulesPrompt(AppLanguage lang) const = 0;
};

} // namespace rb
