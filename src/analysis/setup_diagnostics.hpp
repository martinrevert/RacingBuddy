#pragma once

#include "analysis/math_channels.hpp"
#include "analysis/stint_validator.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "analysis/tire_calculator.hpp"
#include "core/result.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace rb {

enum class SetupScenarioId : uint8_t {
  EntryUndersteer = 0,
  EntryOversteer = 1,
  MidCornerPush = 2,
  MidCornerLoose = 3,
  PowerOversteer = 4,
  PushOnExit = 5,
  AeroUndersteerHighSpeed = 6,
  AeroRearInstabilityHighSpeed = 7,
  EnduranceThermalOverpressure = 8
};

struct SetupChangeProposal {
  std::string
      component; // Closed GR86 catalog: Front ARB, Rear ARB, Front Bump Rubber,
                 // Front Spring Rate, Rear Spring Rate, Front Bump Stiffness,
                 // Rear Bump Stiffness, Front Rebound Stiffness, Rear Rebound
                 // Stiffness, Front Spring Perch Offset, Rear Spring Perch
                 // Offset, Rear Wing Angle, Front Camber, Rear Camber, Front
                 // Toe-in, Rear Toe-in, Cold Tire Pressure, Brake Pads
  std::string currentValue;
  std::string proposedValue;
  std::string secondaryAction;
  std::string engineeringReasoning;
  SetupScenarioId scenario = SetupScenarioId::MidCornerPush;
  bool isPrimary = true;
};

struct ChassisBalanceMetrics {
  float entryUndersteerPct = 0.0f;
  float entryOversteerPct = 0.0f;
  float midCornerPushPct = 0.0f;
  float midCornerLoosePct = 0.0f;
  float powerOversteerPct = 0.0f;
  float pushOnExitPct = 0.0f;
  float aeroUndersteerPct = 0.0f;
  float aeroRearInstabilityPct = 0.0f;
  float frontDamperAsymRatio = 0.0f;
  float rearDamperAsymRatio = 0.0f;
  float maxFrontBumpstopMm = 0.0f;
  float bumpstopContactPct = 0.0f;
};

struct SetupDiagnosticReport {
  bool validForSetupWork = false;
  bool hasAnalyzedLap = false;
  int32_t analyzedLapNumber = -1;
  StintValidationResult stint;
  TireDiagnosticSummary tires;
  ChassisBalanceMetrics balance;
  gr86::GarageSetup proposedSetup;
  std::vector<SetupChangeProposal> proposals;
  std::vector<std::string> warnings;
  std::string recommendationsJson;
};

// Evaluates telemetry stint metrics against the 9-scenario Toyota GR86
// deterministic setup matrix.
[[nodiscard]] SetupDiagnosticReport
DiagnoseGr86Setup(const TelemetryRecording &recording,
                  const TelemetryAnalysisResult *lapAnalysis = nullptr,
                                                      int selectedLapIndex = -1,
                                                      UnitSystem unitSystem = UnitSystem::Metric);

                                                      // Validates a single
                                                      // setup proposal against
                                                      // immutable Toyota GR86
                                                      // mechanical limits
                                                      // (Guardrail #2).
                                                      [[nodiscard]] Result<void>
                                                      ValidateGr86SetupProposal(
                                                          const SetupChangeProposal
                                                              &proposal,
                                                          const gr86::GarageSetup
                                                              &resultingSetup);

                                                      } // namespace rb
