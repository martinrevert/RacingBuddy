#pragma once

#include "core/result.hpp"
#include "core/telemetry_types.hpp"

#include <filesystem>
#include <string_view>

namespace rb {

// Imports a Garage61 JSON telemetry export from disk or raw JSON string.
[[nodiscard]] Result<TelemetryRecording> ImportGarage61JsonFile(const std::filesystem::path& filePath);
[[nodiscard]] Result<TelemetryRecording> ParseGarage61Json(std::string_view jsonText);

} // namespace rb
