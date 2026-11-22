#pragma once

#include "core/result.hpp"
#include "core/telemetry_types.hpp"

#include <string_view>

namespace rb {

// Parses iRacing SessionInfo YAML (WeekendInfo, DriverInfo, CarSetup for Toyota GR86).
[[nodiscard]] Result<SessionMetadata> ParseSessionInfoYaml(std::string_view yamlText);

// Serializes the subset of Toyota GR86 setup fields used for persistence/diagnostics.
[[nodiscard]] std::string SerializeGr86SetupYaml(const gr86::GarageSetup& setup);

} // namespace rb
