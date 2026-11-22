#pragma once

#include "audio/stt_backend.hpp"
#include "audio/tts_backend.hpp"
#include "audio/ptt_controller.hpp"
#include "audio/tts_engine.hpp"

#include <filesystem>
#include <memory>

namespace rb::audio {

// Piper ONNX TTS backend (invokes local piper.exe + .onnx model in assets/audio/piper,
// falling back transparently to WindowsNativeTtsBackend when optional model files are absent).
class PiperTtsBackend final : public ITtsBackend {
public:
    explicit PiperTtsBackend(std::filesystem::path piperDir);

    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] bool SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) override;
    [[nodiscard]] std::string_view Name() const noexcept override;
    [[nodiscard]] bool IsUsingPiperModel() const noexcept { return hasPiperAssets_; }

private:
    std::filesystem::path piperDir_;
    std::filesystem::path piperExePath_;
    std::filesystem::path onnxModelPath_;
    bool hasPiperAssets_ = false;
    WindowsNativeTtsBackend fallback_;
};

// Local whisper.cpp STT backend (uses local whisper-cli.exe + ggml model in assets/audio/whisper,
// falling back transparently to WindowsNativeSttBackend when optional model files are absent).
class WhisperSttBackend final : public ISttBackend {
public:
    explicit WhisperSttBackend(std::filesystem::path whisperDir);

    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] std::string TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) override;
    [[nodiscard]] std::string_view Name() const noexcept override;
    [[nodiscard]] bool IsUsingWhisperModel() const noexcept { return hasWhisperAssets_; }

private:
    std::filesystem::path whisperDir_;
    std::filesystem::path whisperExePath_;
    std::filesystem::path modelBinPath_;
    bool hasWhisperAssets_ = false;
    WindowsNativeSttBackend fallback_;
};

[[nodiscard]] std::unique_ptr<ITtsBackend> CreatePreferredTtsBackend(const std::filesystem::path& assetsAudioDir,
                                                                     bool preferPiper);
[[nodiscard]] std::unique_ptr<ISttBackend> CreatePreferredSttBackend(const std::filesystem::path& assetsAudioDir,
                                                                     bool preferWhisper);

} // namespace rb::audio
