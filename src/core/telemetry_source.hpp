#pragma once

#include "core/telemetry_types.hpp"

#include <cstdint>
#include <vector>

namespace rb {

// Abstract telemetry sample source implemented by LiveIrSdkSource (Phase 5), IbtReplaySource, and SyntheticGr86Source.
class ITelemetrySource {
public:
    virtual ~ITelemetrySource() = default;

    [[nodiscard]] virtual bool Connect() = 0;
    virtual void Disconnect() = 0;
    [[nodiscard]] virtual bool IsConnected() const noexcept = 0;
    [[nodiscard]] virtual bool IsRealTimeBlocking() const noexcept { return false; }
    [[nodiscard]] virtual bool PollNextSample(TelemetrySample& outSample) = 0;
    [[nodiscard]] virtual const SessionMetadata& GetSessionMetadata() const noexcept = 0;
};

enum class SyntheticScenario : uint8_t {
    CleanReferenceLap = 0,
    AbsAbuseAndLateBrakeLap = 1,
    TwoStageBrakeAndNoTrailBrakeLap = 2,
    FrontBumpstopContactLap = 3,
    QualifyingStint3Laps = 4,
    EnduranceStint12Laps = 5
};

// Deterministic Toyota GR86 telemetry generator for offline UI development, benchmarks, and automated testing.
class SyntheticGr86Source final : public ITelemetrySource {
public:
    explicit SyntheticGr86Source(SyntheticScenario scenario = SyntheticScenario::CleanReferenceLap,
                                 int64_t trackId = 191,
                                 float trackLengthMeters = 3660.0f);

    [[nodiscard]] bool Connect() override;
    void Disconnect() override;
    [[nodiscard]] bool IsConnected() const noexcept override { return connected_; }
    [[nodiscard]] bool PollNextSample(TelemetrySample& outSample) override;
    [[nodiscard]] const SessionMetadata& GetSessionMetadata() const noexcept override { return metadata_; }

    // Generates the complete scenario recording directly without real-time sleep.
    [[nodiscard]] TelemetryRecording GenerateRecording();

private:
    void BuildScenarioSamples();

    SyntheticScenario scenario_;
    SessionMetadata metadata_;
    std::vector<TelemetrySample> samples_;
    std::size_t cursor_ = 0;
    bool connected_ = false;
};

} // namespace rb
