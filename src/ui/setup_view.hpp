#pragma once

#include "analysis/setup_diagnostics.hpp"
#include "core/telemetry_types.hpp"
#include "core/unit_system.hpp"
#include "db/storage_repository.hpp"

#include <string>

namespace rb::ui {

class SetupView {
public:
  void Render(const TelemetryRecording &recording,
              const SetupDiagnosticReport &report,
              StorageRepository* repo,
              UnitSystem unitSystem = UnitSystem::Metric);

private:
  char profileNameBuf_[128] = "GR86 Setup Sugerido";
  std::string saveStatus_;
};

} // namespace rb::ui
