#pragma once

#include "cars/car_profile.hpp"

namespace rb::cars::generic_car {

// Fallback car module for any iRacing vehicle that does not yet have its own
// dedicated folder under src/cars/<car_key>/.
class GenericCarModule final : public ICarModule {
public:
  [[nodiscard]] const CarProfileSpec& Spec() const noexcept override;
  [[nodiscard]] bool MatchesCarMetadata(std::string_view carPath,
                                        std::string_view carScreenName) const noexcept override;
  void EnforceInvariantsOnSetup(GarageSetup& setup) const noexcept override;
  [[nodiscard]] SetupDiagnosticReport DiagnoseSetup(
      const TelemetryRecording& recording,
      const TelemetryAnalysisResult* lapAnalysis,
      int selectedLapIndex,
      UnitSystem unitSystem,
      const TireCalibrationProfile* calibration) const override;
  [[nodiscard]] Result<void> ValidateSetupProposal(
      const SetupChangeProposal& proposal,
      const GarageSetup& resultingSetup) const override;
  [[nodiscard]] Result<void> ValidateAiProposal(
      const SetupChangeProposal& proposal) const override;
  [[nodiscard]] std::string BuildAiMechanicalRulesPrompt(AppLanguage lang) const override;
};

[[nodiscard]] const GenericCarModule& GetGenericCarModule() noexcept;

} // namespace rb::cars::generic_car
