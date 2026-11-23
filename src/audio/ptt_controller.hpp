#pragma once

#include "ai/llm_advisor.hpp"
#include "audio/stt_backend.hpp"
#include "audio/tts_engine.hpp"
#include "core/telemetry_pipeline.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace rb::audio {

struct AudioInputDeviceInfo {
    std::string deviceId;
    std::string friendlyName;
    bool isDefault = false;
};

// Enumerates active Windows WASAPI audio capture (microphone) and render (speaker/headset) endpoints in UTF-8.
[[nodiscard]] std::vector<AudioInputDeviceInfo> EnumerateAudioCaptureDevices();
[[nodiscard]] std::vector<AudioInputDeviceInfo> EnumerateAudioRenderDevices();

class WindowsNativeSttBackend final : public ISttBackend {
public:
    [[nodiscard]] bool Initialize() override;
    [[nodiscard]] std::string TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) override;
    [[nodiscard]] std::string_view Name() const noexcept override { return "Windows Native Speech"; }
};

// Thread 6: Push-to-Talk microphone capture (WASAPI) -> STT -> LlmAdvisor -> TtsEngine.
class PttController {
public:
    PttController() = default;
    ~PttController();

    PttController(const PttController&) = delete;
    PttController& operator=(const PttController&) = delete;

    void Start(TelemetryPipeline* pipeline,
               ai::LlmAdvisor* advisor,
               TtsEngine* tts,
               std::unique_ptr<ISttBackend> sttBackend = nullptr,
               int virtualKeyCode = 0x77 /* VK_F8 */,
               std::function<bool()> customPttHeldFn = {});
    void Stop();

    void SetBackend(std::unique_ptr<ISttBackend> sttBackend);
    void SetHotkeyVirtualKey(int vk) noexcept { pttVirtualKey_.store(vk, std::memory_order_relaxed); }
    void SetCustomHeldQuery(std::function<bool()> fn) { customPttHeldFn_ = std::move(fn); }
    void SetContext(TelemetryRecording recording,
                    TelemetryAnalysisResult analysis,
                    SetupDiagnosticReport setup,
                    std::vector<CornerSegmentMetrics> cornerSegments = {},
                    float historicalTrackRecordSec = 0.0f,
                    float activeGhostLapSec = 0.0f,
                    std::string activeGhostOrigin = {});
    void SetGeminiApiKey(std::string apiKey);
    void SetGeminiModel(std::string model);
    void SetLlmConfig(ai::LlmConfig config);
    void SetInputDeviceId(std::string deviceId);
    [[nodiscard]] std::string InputDeviceId() const;

    [[nodiscard]] bool IsPttActive() const noexcept { return pttActive_.load(std::memory_order_acquire); }
    [[nodiscard]] std::string ActiveBackendName() const;

private:
    void WorkerLoop();
    void RecordAndProcessQuery();

    TelemetryPipeline* pipeline_ = nullptr;
    ai::LlmAdvisor* advisor_ = nullptr;
    TtsEngine* tts_ = nullptr;
    std::unique_ptr<ISttBackend> sttBackend_;

    mutable std::mutex contextMutex_;
    TelemetryRecording recording_;
    TelemetryAnalysisResult analysis_;
    SetupDiagnosticReport setupReport_;
    std::vector<CornerSegmentMetrics> cornerSegments_;
    float historicalTrackRecordSec_ = 0.0f;
    float activeGhostLapSec_ = 0.0f;
    std::string activeGhostOrigin_;
    std::string geminiApiKey_;
    std::string geminiModel_ = "gemini-3.5-flash-lite";
    ai::LlmConfig llmConfig_{};
    bool hasCustomLlmConfig_ = false;
    std::string inputDeviceId_;

    std::atomic<int> pttVirtualKey_{0x77}; // VK_F8
    std::function<bool()> customPttHeldFn_;
    std::atomic<bool> pttActive_{false};
    std::atomic<bool> running_{false};
    std::thread worker_;
};

} // namespace rb::audio
