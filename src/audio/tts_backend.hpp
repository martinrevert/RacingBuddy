#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb::audio {

struct PcmAudioBuffer {
    uint32_t sampleRateHz = 22050;
    uint16_t channels = 1;
    std::vector<int16_t> samples;
};

// Abstract TTS backend implemented by WindowsNativeTtsBackend (Phase 6) and PiperOnnxTtsBackend (Phase 7).
class ITtsBackend {
public:
    virtual ~ITtsBackend() = default;

    [[nodiscard]] virtual bool Initialize() = 0;
    [[nodiscard]] virtual bool SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) = 0;
    [[nodiscard]] virtual std::string_view Name() const noexcept = 0;
};

} // namespace rb::audio
