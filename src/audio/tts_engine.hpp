#pragma once

#include "analysis/coaching_engine.hpp"
#include "audio/audio_priority_queue.hpp"
#include "audio/tts_backend.hpp"
#include "core/telemetry_pipeline.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>

namespace rb::audio {

class WindowsNativeTtsBackend final : public ITtsBackend {
public:
    WindowsNativeTtsBackend() = default;
    ~WindowsNativeTtsBackend() override = default;

    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] bool SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) override;
    [[nodiscard]] std::string_view Name() const noexcept override { return "Windows SAPI5/OneCore"; }
};

// Thread 3: drains lock-free CoachingEvents, enforces 40m expiration, caches tactical PCM, plays via WASAPI + ducks iRacing.
class TtsEngine {
public:
    TtsEngine() = default;
    ~TtsEngine();

    TtsEngine(const TtsEngine&) = delete;
    TtsEngine& operator=(const TtsEngine&) = delete;

    void Start(TelemetryPipeline* pipeline,
               std::unique_ptr<ITtsBackend> backend = nullptr,
               bool duckingEnabled = true,
               float duckingAttenuation = 0.45f);
    void Stop();

    void SetBackend(std::unique_ptr<ITtsBackend> backend);
    void EnqueueEngineerReply(std::string phrase, float currentDistMeters, float trackLengthMeters);
    void SetDuckingConfig(bool enabled, float attenuation) noexcept;
    void SetOutputDeviceId(std::string deviceId);
    [[nodiscard]] std::string OutputDeviceId() const;

    [[nodiscard]] bool IsRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    [[nodiscard]] std::size_t CachedPhraseCount() const noexcept { return phraseCache_.size(); }
    [[nodiscard]] std::string ActiveBackendName() const;

private:
    void WorkerLoop();
    void WarmupPhraseCache();
    bool PlayPcmWasapi(const PcmAudioBuffer& pcm) const;
    void ApplySimulatorDucking(bool duck) const;

    TelemetryPipeline* pipeline_ = nullptr;
    std::unique_ptr<ITtsBackend> backend_;
    AudioQueueManager queue_;
    std::unordered_map<std::string, PcmAudioBuffer> phraseCache_;

    std::atomic<bool> duckingEnabled_{true};
    std::atomic<float> duckingAttenuation_{0.45f};
    mutable std::mutex deviceMutex_;
    std::string outputDeviceId_;
    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace rb::audio
