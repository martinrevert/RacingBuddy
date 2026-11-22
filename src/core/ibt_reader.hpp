#pragma once

#include "core/result.hpp"
#include "core/telemetry_types.hpp"

#include <filesystem>
#include <vector>

namespace rb {

// Reads an official iRacing binary .ibt file into structured per-lap SoA buffers + SessionMetadata.
[[nodiscard]] Result<TelemetryRecording> ReadIbtFile(const std::filesystem::path& filePath);

// Writes a valid iRacing .ibt binary file from raw samples & SessionInfo YAML (used for export & deterministic tests).
[[nodiscard]] Result<void> WriteIbtFile(const std::filesystem::path& filePath,
                                        std::string_view sessionInfoYaml,
                                        const std::vector<TelemetrySample>& samples,
                                        int32_t tickRate = 60);

// Segments raw 60 Hz samples into per-lap LapTelemetryData structures.
[[nodiscard]] std::vector<LapTelemetryData> SegmentSamplesIntoLaps(const std::vector<TelemetrySample>& samples,
                                                                   const TrackInfo& trackInfo);

} // namespace rb
