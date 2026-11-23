#include "audio/tts_engine.hpp"
#include "core/i18n.hpp"

#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <objbase.h>
#include <psapi.h>
#include <sapi.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace rb::audio {
namespace {

struct ComScope {
    HRESULT hr = E_FAIL;
    ComScope() noexcept { hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED); }
    ~ComScope() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

template <typename T>
void SafeComRelease(T*& ptr) noexcept {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

[[nodiscard]] std::wstring Utf8ToWide(std::string_view sv) {
    if (sv.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), out.data(), n);
    return out;
}

[[nodiscard]] bool IsSimulatorProcess(DWORD pid) {
    if (pid == 0) return false;
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return false;
    wchar_t exePath[MAX_PATH]{};
    DWORD size = MAX_PATH;
    const BOOL ok = QueryFullProcessImageNameW(hProc, 0, exePath, &size);
    CloseHandle(hProc);
    if (!ok) return false;
    std::wstring path(exePath, size);
    std::transform(path.begin(), path.end(), path.begin(), ::towlower);
    return path.find(L"iracingsim") != std::wstring::npos;
}

void SelectSapiVoiceForLanguage(ISpVoice* voice, AppLanguage lang) {
    if (!voice) return;
    ISpObjectTokenCategory* category = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL,
                                IID_ISpObjectTokenCategory, reinterpret_cast<void**>(&category))) || !category) {
        return;
    }
    if (FAILED(category->SetId(SPCAT_VOICES, FALSE))) {
        category->Release();
        return;
    }
    // Primary language ID: Spanish = 0x0A (e.g. 40A, 80A, C0A, 2C0A), English = 0x09 (e.g. 409, 809)
    const wchar_t* reqAttr = (lang == AppLanguage::Spanish)
                                 ? L"Language=C0A;80A;2C0A;40A"
                                 : L"Language=409;809;C09";
    IEnumSpObjectTokens* tokens = nullptr;
    if (SUCCEEDED(category->EnumTokens(reqAttr, nullptr, &tokens)) && tokens) {
        ISpObjectToken* token = nullptr;
        ULONG fetched = 0;
        if (SUCCEEDED(tokens->Next(1, &token, &fetched)) && fetched == 1 && token) {
            (void)voice->SetVoice(token);
            token->Release();
        }
        tokens->Release();
    }
    category->Release();
}

} // namespace

bool WindowsNativeTtsBackend::Initialize() {
    ComScope com;
    ISpVoice* voice = nullptr;
    const HRESULT hr = CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                        reinterpret_cast<void**>(&voice));
    if (SUCCEEDED(hr) && voice) {
        voice->Release();
        return true;
    }
    return false;
}

bool WindowsNativeTtsBackend::SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) {
    outPcm = PcmAudioBuffer{};
    outPcm.sampleRateHz = 22050;
    outPcm.channels = 1;
    if (text.empty()) return false;

    ComScope com;
    ISpVoice* voice = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice,
                                reinterpret_cast<void**>(&voice))) || !voice) {
        return false;
    }

    ISpStream* spStream = nullptr;
    IStream* memStream = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream)) || !memStream) {
        voice->Release();
        return false;
    }

    if (FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_ISpStream,
                                reinterpret_cast<void**>(&spStream))) || !spStream) {
        memStream->Release();
        voice->Release();
        return false;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = 1;
    wfx.nSamplesPerSec = 22050;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = 2;
    wfx.nAvgBytesPerSec = 44100;

    // SPDFID_WaveFormatEx = {C31ADBAE-527F-4ff5-A230-F62BB61FF70C}
    static const GUID kWaveFormatExGuid =
        {0xC31ADBAE, 0x527F, 0x4FF5, {0xA2, 0x30, 0xF6, 0x2B, 0xB6, 0x1F, 0xF7, 0x0C}};

    bool ok = false;
    if (SUCCEEDED(spStream->SetBaseStream(memStream, kWaveFormatExGuid, &wfx))) {
        if (SUCCEEDED(voice->SetOutput(spStream, FALSE))) {
            SelectSapiVoiceForLanguage(voice, GetActiveLanguage());
            (void)voice->SetRate(2); // Slightly brisk engineer cadence
            const std::wstring wtext = Utf8ToWide(text);
            if (SUCCEEDED(voice->Speak(wtext.c_str(), SPF_DEFAULT, nullptr))) {
                (void)voice->WaitUntilDone(5000);
                STATSTG stat{};
                if (SUCCEEDED(memStream->Stat(&stat, STATFLAG_NONAME)) && stat.cbSize.QuadPart >= 2) {
                    const std::size_t sampleCount = static_cast<std::size_t>(stat.cbSize.QuadPart / 2);
                    outPcm.samples.resize(sampleCount);
                    LARGE_INTEGER zero{};
                    memStream->Seek(zero, STREAM_SEEK_SET, nullptr);
                    ULONG readBytes = 0;
                    if (SUCCEEDED(memStream->Read(outPcm.samples.data(),
                                                  static_cast<ULONG>(sampleCount * 2), &readBytes))) {
                        outPcm.samples.resize(readBytes / 2);
                        ok = !outPcm.samples.empty();
                    }
                }
            }
        }
    }

    spStream->Close();
    SafeComRelease(spStream);
    SafeComRelease(memStream);
    SafeComRelease(voice);
    return ok;
}

TtsEngine::~TtsEngine() {
    Stop();
}

void TtsEngine::Start(TelemetryPipeline* pipeline,
                      std::unique_ptr<ITtsBackend> backend,
                      bool duckingEnabled,
                      float duckingAttenuation) {
    Stop();
    pipeline_ = pipeline;
    duckingEnabled_.store(duckingEnabled, std::memory_order_relaxed);
    duckingAttenuation_.store(std::clamp(duckingAttenuation, 0.1f, 1.0f), std::memory_order_relaxed);

    if (backend) {
        backend_ = std::move(backend);
    } else {
        backend_ = std::make_unique<WindowsNativeTtsBackend>();
    }

    running_.store(true, std::memory_order_release);
    worker_ = std::thread(&TtsEngine::WorkerLoop, this);
}

void TtsEngine::Stop() {
    running_.store(false, std::memory_order_release);
    if (worker_.joinable()) {
        worker_.join();
    }
    queue_.Clear();
}

void TtsEngine::SetBackend(std::unique_ptr<ITtsBackend> backend) {
    if (!backend) return;
    const bool wasRunning = running_.load(std::memory_order_acquire);
    TelemetryPipeline* savedPipe = pipeline_;
    const bool duck = duckingEnabled_.load(std::memory_order_relaxed);
    const float att = duckingAttenuation_.load(std::memory_order_relaxed);
    if (wasRunning) {
        Stop();
        Start(savedPipe, std::move(backend), duck, att);
    } else {
        backend_ = std::move(backend);
    }
}

void TtsEngine::SetDuckingConfig(bool enabled, float attenuation) noexcept {
    duckingEnabled_.store(enabled, std::memory_order_relaxed);
    duckingAttenuation_.store(std::clamp(attenuation, 0.1f, 1.0f), std::memory_order_relaxed);
}

void TtsEngine::SetOutputDeviceId(std::string deviceId) {
    std::lock_guard<std::mutex> lock(deviceMutex_);
    outputDeviceId_ = std::move(deviceId);
}

std::string TtsEngine::OutputDeviceId() const {
    std::lock_guard<std::mutex> lock(deviceMutex_);
    return outputDeviceId_;
}

std::string TtsEngine::ActiveBackendName() const {
    return backend_ ? std::string(backend_->Name()) : std::string(Tr("Inactivo", "Inactive"));
}

void TtsEngine::EnqueueEngineerReply(std::string phrase, float currentDistMeters, float trackLengthMeters) {
    if (phrase.empty()) return;
    AudioCue cue{};
    cue.phrase = std::move(phrase);
    cue.priority = AudioPriority::TacticalCoach;
    cue.emittedDistMeters = currentDistMeters;
    cue.trackLengthMeters = trackLengthMeters;
    cue.timestamp = std::chrono::steady_clock::now();
    cue.maxTtlSeconds = 6.0f;
    queue_.EnqueueCue(std::move(cue));
}

void TtsEngine::WarmupPhraseCache() {
    phraseCache_.clear();
    if (!backend_ || !backend_->Initialize()) return;

    static constexpr CoachingEventCode kFixedEvents[] = {
        CoachingEventCode::BrakeEarly,
        CoachingEventCode::BrakeLate,
        CoachingEventCode::TurnInEarly,
        CoachingEventCode::TurnInLate,
        CoachingEventCode::ThrottleEarly,
        CoachingEventCode::ThrottleLate,
        CoachingEventCode::AbsAbuse
    };

    const AppLanguage lang = GetActiveLanguage();
    for (CoachingEventCode code : kFixedEvents) {
        const std::string_view phrase = PhraseForCoachingEvent(code, lang);
        PcmAudioBuffer pcm{};
        if (!phrase.empty() && backend_->SynthesizePcm(phrase, pcm)) {
            phraseCache_.emplace(std::string(phrase), std::move(pcm));
        }
    }
}

bool TtsEngine::PlayPcmWasapi(const PcmAudioBuffer& pcm) const {
    if (pcm.samples.empty()) return false;

    ComScope com;
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioClient* audioClient = nullptr;
    IAudioRenderClient* renderClient = nullptr;

    auto cleanup = [&]() {
        SafeComRelease(renderClient);
        SafeComRelease(audioClient);
        SafeComRelease(device);
        SafeComRelease(enumerator);
    };

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        cleanup();
        return false;
    }
    const std::string preferredOutId = OutputDeviceId();
    if (!preferredOutId.empty()) {
        const std::wstring wideId = Utf8ToWide(preferredOutId);
        if (!wideId.empty()) {
            (void)enumerator->GetDevice(wideId.c_str(), &device);
        }
    }
    if (!device) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) || !device) {
            cleanup();
            return false;
        }
    }
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(&audioClient))) || !audioClient) {
        cleanup();
        return false;
    }

    WAVEFORMATEX wfx{};
    wfx.wFormatTag = WAVE_FORMAT_PCM;
    wfx.nChannels = pcm.channels;
    wfx.nSamplesPerSec = pcm.sampleRateHz;
    wfx.wBitsPerSample = 16;
    wfx.nBlockAlign = static_cast<WORD>(pcm.channels * 2);
    wfx.nAvgBytesPerSec = pcm.sampleRateHz * wfx.nBlockAlign;

    // 40 ms shared-mode low-latency buffer with AUTOCONVERTPCM for any output device sample rate
    const REFERENCE_TIME bufferDur = 400000; // 40 ms in 100-ns units
    const DWORD streamFlags = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, bufferDur, 0, &wfx, nullptr))) {
        cleanup();
        return false;
    }

    UINT32 bufferFrames = 0;
    if (FAILED(audioClient->GetBufferSize(&bufferFrames)) || bufferFrames == 0) {
        cleanup();
        return false;
    }

    if (FAILED(audioClient->GetService(__uuidof(IAudioRenderClient),
                                       reinterpret_cast<void**>(&renderClient))) || !renderClient) {
        cleanup();
        return false;
    }

    if (FAILED(audioClient->Start())) {
        cleanup();
        return false;
    }

    std::size_t cursor = 0;
    while (cursor < pcm.samples.size() && running_.load(std::memory_order_acquire)) {
        UINT32 padding = 0;
        if (FAILED(audioClient->GetCurrentPadding(&padding))) break;
        const UINT32 avail = (bufferFrames > padding) ? (bufferFrames - padding) : 0;
        if (avail == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
            continue;
        }
        const std::size_t framesToWrite = std::min<std::size_t>(avail, pcm.samples.size() - cursor);
        BYTE* dst = nullptr;
        if (SUCCEEDED(renderClient->GetBuffer(static_cast<UINT32>(framesToWrite), &dst)) && dst) {
            std::memcpy(dst, pcm.samples.data() + cursor, framesToWrite * sizeof(int16_t));
            renderClient->ReleaseBuffer(static_cast<UINT32>(framesToWrite), 0);
            cursor += framesToWrite;
        }
    }

    // Wait briefly for hardware buffer drain
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    audioClient->Stop();
    cleanup();
    return true;
}

void TtsEngine::ApplySimulatorDucking(bool duck) const {
    if (!duckingEnabled_.load(std::memory_order_relaxed)) return;

    ComScope com;
    IMMDeviceEnumerator* enumerator = nullptr;
    IMMDevice* device = nullptr;
    IAudioSessionManager2* sessionMgr = nullptr;
    IAudioSessionEnumerator* sessionEnum = nullptr;

    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&enumerator))) || !enumerator) {
        return;
    }
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)) && device) {
        if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                       reinterpret_cast<void**>(&sessionMgr))) && sessionMgr) {
            if (SUCCEEDED(sessionMgr->GetSessionEnumerator(&sessionEnum)) && sessionEnum) {
                int count = 0;
                sessionEnum->GetCount(&count);
                const float targetVol = duck ? duckingAttenuation_.load(std::memory_order_relaxed) : 1.0f;
                for (int i = 0; i < count; ++i) {
                    IAudioSessionControl* ctrl = nullptr;
                    if (SUCCEEDED(sessionEnum->GetSession(i, &ctrl)) && ctrl) {
                        IAudioSessionControl2* ctrl2 = nullptr;
                        if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2),
                                                           reinterpret_cast<void**>(&ctrl2))) && ctrl2) {
                            DWORD pid = 0;
                            if (SUCCEEDED(ctrl2->GetProcessId(&pid)) && IsSimulatorProcess(pid)) {
                                ISimpleAudioVolume* vol = nullptr;
                                if (SUCCEEDED(ctrl2->QueryInterface(__uuidof(ISimpleAudioVolume),
                                                                    reinterpret_cast<void**>(&vol))) && vol) {
                                    vol->SetMasterVolume(targetVol, nullptr);
                                    vol->Release();
                                }
                            }
                            ctrl2->Release();
                        }
                        ctrl->Release();
                    }
                }
                sessionEnum->Release();
            }
            sessionMgr->Release();
        }
        device->Release();
    }
    enumerator->Release();
}

void TtsEngine::WorkerLoop() {
    WarmupPhraseCache();

    while (running_.load(std::memory_order_acquire)) {
        if (pipeline_) {
            CoachingEvent evt{};
            const AppLanguage lang = GetActiveLanguage();
            while (pipeline_->PopCoachingEvent(evt)) {
                const std::string_view phrase = PhraseForCoachingEvent(evt.code, lang);
                if (!phrase.empty()) {
                    AudioCue cue{};
                    cue.phrase = std::string(phrase);
                    cue.priority = static_cast<AudioPriority>(std::clamp<int>(evt.priority, 1, 3));
                    cue.emittedDistPct = evt.emittedDistPct;
                    cue.emittedDistMeters = evt.emittedDistMeters;
                    cue.timestamp = std::chrono::steady_clock::now();
                    cue.maxTtlSeconds = evt.maxTtlSeconds;
                    queue_.EnqueueCue(std::move(cue));
                }
            }
        }

        const float curDistM = pipeline_ ? pipeline_->ReadLatestSnapshot().lapDistMeters : 0.0f;
        AudioCue nextCue{};
        if (queue_.PopNextValidCue(nextCue, curDistM, 3660.0f)) {
            PcmAudioBuffer pcm{};
            bool hasPcm = false;
            if (auto it = phraseCache_.find(nextCue.phrase); it != phraseCache_.end()) {
                pcm = it->second;
                hasPcm = true;
            } else if (backend_) {
                hasPcm = backend_->SynthesizePcm(nextCue.phrase, pcm);
            }

            if (hasPcm) {
                ApplySimulatorDucking(true);
                (void)PlayPcmWasapi(pcm);
                ApplySimulatorDucking(false);
            }
        } else {
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
    }
}

} // namespace rb::audio
