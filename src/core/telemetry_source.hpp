#pragma once

#include "core/telemetry_types.hpp"

#include <cstdint>
#include <vector>

namespace rb {

// Abstract telemetry sample source implemented by LiveIrSdkSource (Phase 5) and test fixtures.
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

} // namespace rb
