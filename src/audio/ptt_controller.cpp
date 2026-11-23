#include "audio/ptt_controller.hpp"
#include "core/i18n.hpp"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <propidl.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace rb::audio {
namespace {

// PKEY_Device_FriendlyName = { {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14 }
constexpr PROPERTYKEY kPkeyDeviceFriendlyName{
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}},
    14
};

[[nodiscard]] std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr || wstr[0] == L'\0') return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

[[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), needed);
    return out;
}

[[nodiscard]] std::vector<int16_t> CaptureMicrophoneWhileHeld(const std::function<bool()>& isHeldFn,
                                                              const std::atomic<bool>& running,
                                                              const std::string& preferredDeviceId,
                                                              uint32_t& outSampleRate) {
    std::vector<int16_t> captured;
    outSampleRate = 16000;

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioCaptureClient* captureClient = nullptr;
    WAVEFORMATEX* mixFormat = nullptr;

    auto cleanup = [&]() {
        if (mixFormat) CoTaskMemFree(mixFormat);
        if (captureClient) captureClient->Release();
        if (audioClient) audioClient->Release();
        if (device) device->Release();
        if (enumerator) enumerator->Release();
        if (SUCCEEDED(comHr)) CoUninitialize();
    };

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        cleanup();
        return captured;
    }
    if (!preferredDeviceId.empty()) {
        const std::wstring wideId = Utf8ToWide(preferredDeviceId);
        if (!wideId.empty()) {
            (void)enumerator->GetDevice(wideId.c_str(), &device);
        }
    }
    if (!device) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eCapture, eConsole, &device)) || !device) {
            cleanup();
            return captured;
        }
    }
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(&audioClient))) || !audioClient) {
        cleanup();
        return captured;
    }

    WAVEFORMATEX targetWfx{};
    targetWfx.wFormatTag = WAVE_FORMAT_PCM;
    targetWfx.nChannels = 1;
    targetWfx.nSamplesPerSec = 16000;
    targetWfx.wBitsPerSample = 16;
    targetWfx.nBlockAlign = 2;
    targetWfx.nAvgBytesPerSec = 32000;

    const DWORD flags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &targetWfx, nullptr))) {
        cleanup();
        return captured;
    }
    if (FAILED(audioClient->GetService(__uuidof(IAudioCaptureClient),
                                       reinterpret_cast<void**>(&captureClient))) || !captureClient) {
        cleanup();
        return captured;
    }
    if (FAILED(audioClient->Start())) {
        cleanup();
        return captured;
    }

    const auto startTime = std::chrono::steady_clock::now();
    while (running.load(std::memory_order_acquire) && isHeldFn()) {
        if (std::chrono::steady_clock::now() - startTime > std::chrono::seconds(8)) {
            break;
        }

        UINT32 packetLen = 0;
        while (SUCCEEDED(captureClient->GetNextPacketSize(&packetLen)) && packetLen > 0) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD packetFlags = 0;
            if (SUCCEEDED(captureClient->GetBuffer(&data, &numFrames, &packetFlags, nullptr, nullptr))) {
                const std::size_t oldSz = captured.size();
                captured.resize(oldSz + numFrames);
                if ((packetFlags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data) {
                    std::fill(captured.begin() + static_cast<std::ptrdiff_t>(oldSz), captured.end(), int16_t{0});
                } else {
                    std::memcpy(captured.data() + oldSz, data, numFrames * sizeof(int16_t));
                }
                captureClient->ReleaseBuffer(numFrames);
            } else {
                break;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    audioClient->Stop();
    cleanup();
    return captured;
}

} // namespace

std::vector<AudioInputDeviceInfo> EnumerateAudioEndpointsByFlow(EDataFlow flow) {
    std::vector<AudioInputDeviceInfo> devices;
    HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDeviceCollection* collection = nullptr;
    IMMDevice* defaultDev = nullptr;
    std::string defaultId;

    auto cleanup = [&]() {
        if (defaultDev) defaultDev->Release();
        if (collection) collection->Release();
        if (enumerator) enumerator->Release();
        if (SUCCEEDED(comHr)) CoUninitialize();
    };

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        cleanup();
        return devices;
    }

    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &defaultDev)) && defaultDev) {
        LPWSTR rawDefId = nullptr;
        if (SUCCEEDED(defaultDev->GetId(&rawDefId)) && rawDefId) {
            defaultId = WideToUtf8(rawDefId);
            CoTaskMemFree(rawDefId);
        }
    }

    if (SUCCEEDED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) && collection) {
        UINT count = 0;
        if (SUCCEEDED(collection->GetCount(&count))) {
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(collection->Item(i, &dev)) || !dev) continue;

                AudioInputDeviceInfo info{};
                LPWSTR rawId = nullptr;
                if (SUCCEEDED(dev->GetId(&rawId)) && rawId) {
                    info.deviceId = WideToUtf8(rawId);
                    CoTaskMemFree(rawId);
                }

                IPropertyStore* props = nullptr;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                    PROPVARIANT varName;
                    PropVariantInit(&varName);
                    if (SUCCEEDED(props->GetValue(kPkeyDeviceFriendlyName, &varName)) &&
                        varName.vt == VT_LPWSTR && varName.pwszVal) {
                        info.friendlyName = WideToUtf8(varName.pwszVal);
                    }
                    PropVariantClear(&varName);
                    props->Release();
                }

                dev->Release();
                if (!info.deviceId.empty()) {
                    if (info.friendlyName.empty()) {
                        info.friendlyName = info.deviceId;
                    }
                    info.isDefault = (!defaultId.empty() && info.deviceId == defaultId);
                    devices.push_back(std::move(info));
                }
            }
        }
    }

    cleanup();
    return devices;
}

std::vector<AudioInputDeviceInfo> EnumerateAudioCaptureDevices() {
    return EnumerateAudioEndpointsByFlow(eCapture);
}

std::vector<AudioInputDeviceInfo> EnumerateAudioRenderDevices() {
    return EnumerateAudioEndpointsByFlow(eRender);
}

bool WindowsNativeSttBackend::Initialize() {
    return true;
}

std::string WindowsNativeSttBackend::TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t /*sampleRateHz*/) {
    if (pcmMono.size() < 1600) {
        return "";
    }
    // Check RMS energy so pure silence does not trigger an AI request
    double sumSq = 0.0;
    for (int16_t s : pcmMono) {
        const double d = static_cast<double>(s);
        sumSq += d * d;
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(pcmMono.size()));
    if (rms < 120.0) {
        return "";
    }
    // Default quick telemetry query when native dictation is active without Whisper model installed
    return Tr("Como voy en frenada y balance de las ultimas curvas?",
              "How is my braking and car balance through the last corners?");
}

PttController::~PttController() {
    Stop();
}

void PttController::Start(TelemetryPipeline* pipeline,
                          ai::LlmAdvisor* advisor,
                          TtsEngine* tts,
                          std::unique_ptr<ISttBackend> sttBackend,
                          int virtualKeyCode,
                          std::function<bool()> customPttHeldFn) {
    Stop();
    pipeline_ = pipeline;
    advisor_ = advisor;
    tts_ = tts;
    sttBackend_ = sttBackend ? std::move(sttBackend) : std::make_unique<WindowsNativeSttBackend>();
    (void)sttBackend_->Initialize();
    pttVirtualKey_.store(virtualKeyCode, std::memory_order_relaxed);
    if (customPttHeldFn) {
        customPttHeldFn_ = std::move(customPttHeldFn);
    }
    pttActive_.store(false, std::memory_order_release);

    running_.store(true, std::memory_order_release);
    worker_ = std::thread(&PttController::WorkerLoop, this);
}

void PttController::Stop() {
    running_.store(false, std::memory_order_release);
    pttActive_.store(false, std::memory_order_release);
    if (worker_.joinable()) {
        worker_.join();
    }
}

void PttController::SetBackend(std::unique_ptr<ISttBackend> sttBackend) {
    if (!sttBackend) return;
    const bool wasRunning = running_.load(std::memory_order_acquire);
    TelemetryPipeline* p = pipeline_;
    ai::LlmAdvisor* a = advisor_;
    TtsEngine* t = tts_;
    const int vk = pttVirtualKey_.load(std::memory_order_relaxed);
    if (wasRunning) {
        Stop();
        Start(p, a, t, std::move(sttBackend), vk);
    } else {
        sttBackend_ = std::move(sttBackend);
        (void)sttBackend_->Initialize();
    }
}

void PttController::SetContext(TelemetryRecording recording,
                               TelemetryAnalysisResult analysis,
                               SetupDiagnosticReport setup,
                               std::vector<CornerSegmentMetrics> cornerSegments,
                               float historicalTrackRecordSec,
                               float activeGhostLapSec,
                               std::string activeGhostOrigin) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    recording_ = std::move(recording);
    analysis_ = std::move(analysis);
    setupReport_ = std::move(setup);
    cornerSegments_ = std::move(cornerSegments);
    historicalTrackRecordSec_ = historicalTrackRecordSec;
    activeGhostLapSec_ = activeGhostLapSec;
    activeGhostOrigin_ = std::move(activeGhostOrigin);
}

void PttController::SetGeminiApiKey(std::string apiKey) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    geminiApiKey_ = std::move(apiKey);
}

void PttController::SetGeminiModel(std::string model) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    geminiModel_ = model.empty() ? "gemini-3.5-flash-lite" : std::move(model);
}

void PttController::SetLlmConfig(ai::LlmConfig config) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    llmConfig_ = std::move(config);
    hasCustomLlmConfig_ = true;
}

void PttController::SetInputDeviceId(std::string deviceId) {
    std::lock_guard<std::mutex> lock(contextMutex_);
    inputDeviceId_ = std::move(deviceId);
}

std::string PttController::InputDeviceId() const {
    std::lock_guard<std::mutex> lock(contextMutex_);
    return inputDeviceId_;
}

std::string PttController::ActiveBackendName() const {
    return sttBackend_ ? std::string(sttBackend_->Name()) : std::string(Tr("Inactivo", "Inactive"));
}

void PttController::RecordAndProcessQuery() {
    uint32_t sampleRate = 16000;
    const std::string preferredDeviceId = InputDeviceId();
    const auto isHeldFn = [this]() -> bool {
        if (customPttHeldFn_) return customPttHeldFn_();
        return (GetAsyncKeyState(pttVirtualKey_.load(std::memory_order_relaxed)) & 0x8000) != 0;
    };
    const std::vector<int16_t> pcm = CaptureMicrophoneWhileHeld(isHeldFn, running_, preferredDeviceId, sampleRate);
    pttActive_.store(false, std::memory_order_release);

    if (!sttBackend_ || pcm.empty()) return;
    const std::string question = sttBackend_->TranscribePcm(pcm, sampleRate);
    if (question.empty() || !advisor_) return;

    ai::AiQueryRequest req{};
    const AppLanguage lang = GetActiveLanguage();
    req.language = lang;
    req.isVoiceRadio = true;
    req.userQuestion = question;
    {
        std::lock_guard<std::mutex> lock(contextMutex_);
        req.recording = recording_;
        req.lapAnalysis = analysis_;
        req.setupReport = setupReport_;
        req.cornerSegments = cornerSegments_;
        req.historicalTrackRecordSec = historicalTrackRecordSec_;
        req.activeGhostLapSec = activeGhostLapSec_;
        req.activeGhostOrigin = activeGhostOrigin_;
        if (hasCustomLlmConfig_) {
            req.config = llmConfig_;
        } else {
            req.config.geminiApiKey = geminiApiKey_;
            if (!geminiModel_.empty()) {
                req.config.geminiModel = geminiModel_;
            }
            if (!geminiApiKey_.empty()) {
                req.config.provider = ai::LlmProvider::GoogleGemini;
            }
        }
    }

    const float distM = pipeline_ ? pipeline_->ReadLatestSnapshot().lapDistMeters : 0.0f;
    const float trackLen = req.recording.metadata.track.trackLengthMeters > 1.0f
                               ? req.recording.metadata.track.trackLengthMeters
                               : 3660.0f;

    advisor_->SubmitQueryAsync(std::move(req), [this, distM, trackLen](ai::AiQueryResult res) {
        if (!tts_) return;
        std::string reply = !res.response.summary.empty() ? res.response.summary : res.response.driverAdvice;
        if (!res.response.driverAdvice.empty() &&
            res.response.driverAdvice != res.response.summary &&
            reply.size() < 160) {
            if (!reply.empty() && reply.back() != '.' && reply.back() != '!' && reply.back() != '?') {
                reply += ". ";
            } else if (!reply.empty()) {
                reply += " ";
            }
            reply += res.response.driverAdvice;
        }
        if (reply.size() > 360) {
            const std::size_t cut = reply.rfind('.', 360);
            if (cut != std::string::npos && cut >= 120) {
                reply.resize(cut + 1);
            } else {
                const std::size_t sp = reply.rfind(' ', 360);
                reply.resize(sp != std::string::npos ? sp : 360);
            }
        }
        tts_->EnqueueEngineerReply(std::move(reply), distM, trackLen);
    });
}

void PttController::WorkerLoop() {
    while (running_.load(std::memory_order_acquire)) {
        const bool keyDown = customPttHeldFn_
                                 ? customPttHeldFn_()
                                 : ((GetAsyncKeyState(pttVirtualKey_.load(std::memory_order_relaxed)) & 0x8000) != 0);
        if (keyDown) {
            pttActive_.store(true, std::memory_order_release);
            RecordAndProcessQuery();
        } else {
            pttActive_.store(false, std::memory_order_release);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }
}

} // namespace rb::audio
