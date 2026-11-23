#pragma once

#include "analysis/empirical_lab.hpp"
#include "core/unit_system.hpp"

namespace rb::ui {

// Renders a native ImDrawList 2x2 4-Suspension Travel & Bumpstop Graphic (matching the 4-Tire visual):
// - Shows static neutral line, compression stroke bar, red Front Bump Rubber penetration zone,
// - Max Compression, Bumpstop Clearance/Contact %, Damper Histogram Low-Speed Symmetry, and click hint.
void RenderSuspensionPlatformGraphic(const ChassisSuspensionLabResult& lab,
                                     UnitSystem unitSystem = UnitSystem::Metric,
                                     const char* widgetId = "SuspensionPlatformGraphic");

} // namespace rb::ui
