#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb::audio {

// Abstract Speech-to-Text backend implemented by WindowsNativeSttBackend (Phase 6) and WhisperLocalSttBackend (Phase 7).
class ISttBackend {
public:
    virtual ~ISttBackend() = default;

    [[nodiscard]] virtual bool Initialize() = 0;
    [[nodiscard]] virtual std::string TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) = 0;
    [[nodiscard]] virtual std::string_view Name() const noexcept = 0;
};

} // namespace rb::audio
