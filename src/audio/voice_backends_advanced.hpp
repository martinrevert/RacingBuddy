#pragma once

#include "audio/stt_backend.hpp"
#include "audio/tts_backend.hpp"
#include "audio/ptt_controller.hpp"
#include "audio/tts_engine.hpp"
#include "core/i18n.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace rb::audio {

// Piper ONNX TTS backend (invokes local piper.exe + .onnx model in assets/audio/piper,
// falling back transparently to WindowsNativeTtsBackend when optional model files are absent).
class PiperTtsBackend final : public ITtsBackend {
public:
    explicit PiperTtsBackend(std::filesystem::path piperDir,
                             AppLanguage language = GetActiveLanguage());

    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] bool SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) override;
    [[nodiscard]] std::string_view Name() const noexcept override;
    [[nodiscard]] bool IsUsingPiperModel() const noexcept { return hasPiperAssets_; }
    [[nodiscard]] const std::filesystem::path& SelectedModelPath() const noexcept { return onnxModelPath_; }

private:
    std::filesystem::path piperDir_;
    AppLanguage language_ = AppLanguage::Spanish;
    std::filesystem::path piperExePath_;
    std::filesystem::path onnxModelPath_;
    bool hasPiperAssets_ = false;
    WindowsNativeTtsBackend fallback_;
};

// Local whisper.cpp STT backend (uses local whisper-cli.exe + ggml model in assets/audio/whisper,
// falling back transparently to WindowsNativeSttBackend when optional model files are absent).
class WhisperSttBackend final : public ISttBackend {
public:
    explicit WhisperSttBackend(std::filesystem::path whisperDir,
                               AppLanguage language = GetActiveLanguage());

    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] std::string TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) override;
    [[nodiscard]] std::string_view Name() const noexcept override;
    [[nodiscard]] bool IsUsingWhisperModel() const noexcept { return hasWhisperAssets_; }
    [[nodiscard]] AppLanguage Language() const noexcept { return language_; }
    [[nodiscard]] std::string BuildCommandLine(const std::filesystem::path& wavPath,
                                               const std::filesystem::path& txtBase) const;

private:
    std::filesystem::path whisperDir_;
    AppLanguage language_ = AppLanguage::Spanish;
    std::filesystem::path whisperExePath_;
    std::filesystem::path modelBinPath_;
    bool hasWhisperAssets_ = false;
    WindowsNativeSttBackend fallback_;
};

[[nodiscard]] std::unique_ptr<ITtsBackend> CreatePreferredTtsBackend(const std::filesystem::path& assetsAudioDir,
                                                                     bool preferPiper,
                                                                     AppLanguage language = GetActiveLanguage());
[[nodiscard]] std::unique_ptr<ISttBackend> CreatePreferredSttBackend(const std::filesystem::path& assetsAudioDir,
                                                                     bool preferWhisper,
                                                                     AppLanguage language = GetActiveLanguage());

} // namespace rb::audio
