#pragma once

#include "analysis/telemetry_interpreter.hpp"

#include <functional>

namespace rb::ui {

class InterpretationView {
public:
    using JumpToZoneCallback = std::function<void(float startMeters, float endMeters, float focusMeters)>;

    void Render(const TelemetryAnalysisResult& analysis, const JumpToZoneCallback& onJumpToZone = {});
};

} // namespace rb::ui
