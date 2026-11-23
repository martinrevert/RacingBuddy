#pragma once

#include "analysis/empirical_lab.hpp"
#include "analysis/tire_calculator.hpp"
#include "core/unit_system.hpp"

namespace rb::ui {

// Renders a native ImDrawList 4-tire End-of-Run visual (inspired by Garage 61):
// - 2x2 car layout (Front Left/Right, Rear Left/Right) with O-M-I / I-M-O 3-band wear + thermal heatmap
// - Leader lines pointing to aligned Temperature, Tread Remaining, Cold->Hot Pressure, and Suggested New Cold Pressure
// - Optional stint behavior & cold-pressure explanation directly alongside the 4-tire graphic
void RenderEndOfRunTireGraphic(const TireDiagnosticSummary& tires,
                               const StintThermalEvolutionResult* evolution = nullptr,
                               UnitSystem unitSystem = UnitSystem::Metric,
                               const char* widgetId = "EndOfRunTireGraphic");

} // namespace rb::ui
