#include "audio/voice_backends_advanced.hpp"
#include "core/logger.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace rb::audio {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

[[nodiscard]] std::vector<std::filesystem::path> CollectFilesWithExtension(const std::filesystem::path& dir,
                                                                           std::string_view ext) {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return files;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && ToLowerAscii(entry.path().extension().string()) == ToLowerAscii(ext)) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

[[nodiscard]] std::filesystem::path SelectPiperOnnxForLanguage(const std::filesystem::path& dir,
                                                               AppLanguage language) {
    const auto files = CollectFilesWithExtension(dir, ".onnx");
    if (files.empty()) return {};

    auto isSpanishName = [](const std::string& lower) {
        return lower.rfind("es_", 0) == 0 || lower.rfind("es-", 0) == 0;
    };
    auto isEnglishName = [](const std::string& lower) {
        return lower.rfind("en_", 0) == 0 || lower.rfind("en-", 0) == 0;
    };

    if (language == AppLanguage::English) {
        for (const auto& p : files) {
            const std::string fn = ToLowerAscii(p.filename().string());
            if (isEnglishName(fn)) return p;
        }
        // Do not read English text through an es_* phonetic voice model: fall back to Windows SAPI5 English.
        return {};
    }

    for (const auto& p : files) {
        const std::string fn = ToLowerAscii(p.filename().string());
        if (isSpanishName(fn)) return p;
    }
    for (const auto& p : files) {
        const std::string fn = ToLowerAscii(p.filename().string());
        if (!isEnglishName(fn)) return p;
    }
    return {};
}

[[nodiscard]] std::filesystem::path SelectWhisperModelForLanguage(const std::filesystem::path& dir,
                                                                  AppLanguage language) {
    const auto files = CollectFilesWithExtension(dir, ".bin");
    if (files.empty()) return {};

    auto isEnglishOnlyModel = [](const std::string& lower) {
        return lower.find(".en.bin") != std::string::npos || lower.find("-en.bin") != std::string::npos;
    };

    if (language == AppLanguage::Spanish) {
        for (const auto& p : files) {
            if (!isEnglishOnlyModel(ToLowerAscii(p.filename().string()))) {
                return p;
            }
        }
        return {};
    }

    // English accepts both .en.bin and multilingual .bin models cleanly.
    return files.front();
}

[[nodiscard]] bool HasSpeechEnergy(const std::vector<int16_t>& pcmMono) noexcept {
    if (pcmMono.size() < 1600) { // < 0.1 s at 16 kHz
        return false;
    }
    double sumSq = 0.0;
    for (int16_t s : pcmMono) {
        const double d = static_cast<double>(s);
        sumSq += d * d;
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(pcmMono.size()));
    return rms >= 120.0;
}

bool WriteWav16k(const std::filesystem::path& path,
                 const std::vector<int16_t>& pcm,
                 uint32_t sampleRate) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    const uint32_t dataSize = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    const uint32_t riffSize = 36 + dataSize;
    const uint16_t audioFmt = 1;
    const uint16_t channels = 1;
    const uint32_t byteRate = sampleRate * 2;
    const uint16_t blockAlign = 2;
    const uint16_t bitsPerSample = 16;
    const uint32_t fmtSize = 16;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVEfmt ", 8);
    out.write(reinterpret_cast<const char*>(&fmtSize), 4);
    out.write(reinterpret_cast<const char*>(&audioFmt), 2);
    out.write(reinterpret_cast<const char*>(&channels), 2);
    out.write(reinterpret_cast<const char*>(&sampleRate), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataSize), 4);
    out.write(reinterpret_cast<const char*>(pcm.data()), dataSize);
    return static_cast<bool>(out);
}

} // namespace

PiperTtsBackend::PiperTtsBackend(std::filesystem::path piperDir, AppLanguage language)
    : piperDir_(std::move(piperDir)), language_(language) {}

bool PiperTtsBackend::Initialize() {
    std::error_code ec;
    piperExePath_ = piperDir_ / "piper.exe";
    onnxModelPath_ = SelectPiperOnnxForLanguage(piperDir_, language_);
    hasPiperAssets_ = std::filesystem::exists(piperExePath_, ec) && !onnxModelPath_.empty();
    if (hasPiperAssets_) {
        return true;
    }
    return fallback_.Initialize();
}

std::string_view PiperTtsBackend::Name() const noexcept {
    return hasPiperAssets_ ? "Piper ONNX (Local)" : "Windows SAPI5/OneCore (Fallback)";
}

bool PiperTtsBackend::SynthesizePcm(std::string_view text, PcmAudioBuffer& outPcm) {
    if (!hasPiperAssets_) {
        return fallback_.SynthesizePcm(text, outPcm);
    }

    std::error_code ec;
    const auto tempOut = std::filesystem::temp_directory_path() / "rb_piper_out.wav";
    std::filesystem::remove(tempOut, ec);

    // Piper C++ 1.2 aborts on Piper 1.5 multi-codepoint diphthong keys in phoneme_id_map (e.g. "aɪ").
    // If the sidecar .onnx.json contains any of those keys, write a sanitized temp config for --config.
    std::filesystem::path configPathOverride;
    const auto sidecarJson = std::filesystem::path(onnxModelPath_.string() + ".json");
    if (std::filesystem::exists(sidecarJson, ec)) {
        std::ifstream jf(sidecarJson, std::ios::binary);
        if (jf.is_open()) {
            std::string content((std::istreambuf_iterator<char>(jf)), std::istreambuf_iterator<char>());
            static constexpr const char* kMultiCpBlock =
                ",\n    \"a\xC9\xAA\":";
            const std::size_t badPos = content.find(kMultiCpBlock);
            if (badPos != std::string::npos) {
                const std::size_t closeBrace = content.find("\n  },", badPos);
                if (closeBrace != std::string::npos) {
                    content.erase(badPos, closeBrace - badPos);
                    configPathOverride = std::filesystem::temp_directory_path() / "rb_piper_cfg_sanitized.json";
                    std::ofstream outCfg(configPathOverride, std::ios::binary | std::ios::trunc);
                    if (outCfg.is_open()) {
                        outCfg.write(content.data(), static_cast<std::streamsize>(content.size()));
                    } else {
                        configPathOverride.clear();
                    }
                }
            }
        }
    }

    std::string cmd = "\"" + piperExePath_.string() + "\" --model \"" + onnxModelPath_.string() + "\"";
    if (!configPathOverride.empty()) {
        cmd += " --config \"" + configPathOverride.string() + "\"";
    }
    const auto espeakDir = piperDir_ / "espeak-ng-data";
    if (std::filesystem::exists(espeakDir, ec)) {
        cmd += " --espeak_data \"" + espeakDir.string() + "\"";
    }
    cmd += " --output_file \"" + tempOut.string() + "\"";

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hInRead = nullptr;
    HANDLE hInWrite = nullptr;
    if (!CreatePipe(&hInRead, &hInWrite, &sa, 0)) {
        RB_LOG_WARN("Piper TTS CreatePipe failed -> falling back to Windows SAPI5");
        return fallback_.SynthesizePcm(text, outPcm);
    }
    SetHandleInformation(hInWrite, HANDLE_FLAG_INHERIT, 0);

    HANDLE hNullOut = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hInRead;
    si.hStdOutput = (hNullOut != INVALID_HANDLE_VALUE) ? hNullOut : nullptr;
    si.hStdError = (hNullOut != INVALID_HANDLE_VALUE) ? hNullOut : nullptr;

    PROCESS_INFORMATION pi{};
    const std::string workDir = piperDir_.string();
    const BOOL created = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr,
                                        workDir.empty() ? nullptr : workDir.c_str(), &si, &pi);
    CloseHandle(hInRead);
    if (hNullOut != INVALID_HANDLE_VALUE) {
        CloseHandle(hNullOut);
    }

    if (!created) {
        CloseHandle(hInWrite);
        RB_LOG_WARN("Piper TTS CreateProcessA failed (err={}) -> falling back to Windows SAPI5", GetLastError());
        return fallback_.SynthesizePcm(text, outPcm);
    }

    DWORD written = 0;
    WriteFile(hInWrite, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    const char nl = '\n';
    WriteFile(hInWrite, &nl, 1, &written, nullptr);
    CloseHandle(hInWrite);

    WaitForSingleObject(pi.hProcess, 8000);
    DWORD exitCode = 0;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::ifstream in(tempOut, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        RB_LOG_WARN("Piper TTS produced no WAV output (exit={}) -> falling back to Windows SAPI5", exitCode);
        std::filesystem::remove(tempOut, ec);
        return fallback_.SynthesizePcm(text, outPcm);
    }

    const std::streamsize totalBytes = in.tellg();
    if (totalBytes < 46) {
        in.close();
        RB_LOG_WARN("Piper TTS WAV too small ({} bytes, exit={}) -> falling back to Windows SAPI5",
                    static_cast<long long>(totalBytes), exitCode);
        std::filesystem::remove(tempOut, ec);
        return fallback_.SynthesizePcm(text, outPcm);
    }

    std::vector<uint8_t> wav(static_cast<std::size_t>(totalBytes));
    in.seekg(0, std::ios::beg);
    in.read(reinterpret_cast<char*>(wav.data()), totalBytes);
    in.close();
    std::filesystem::remove(tempOut, ec);

    // Parse RIFF/WAVE chunks to extract exact sampleRateHz, channels, and PCM data payload
    uint32_t sampleRate = 22050;
    uint16_t channels = 1;
    std::size_t dataOffset = 44;
    std::size_t dataBytes = (wav.size() > 44) ? (wav.size() - 44) : 0;

    if (wav.size() >= 12 && std::memcmp(wav.data(), "RIFF", 4) == 0 && std::memcmp(wav.data() + 8, "WAVE", 4) == 0) {
        std::size_t pos = 12;
        while (pos + 8 <= wav.size()) {
            uint32_t chunkSize = 0;
            std::memcpy(&chunkSize, wav.data() + pos + 4, 4);
            const std::size_t payloadPos = pos + 8;
            if (std::memcmp(wav.data() + pos, "fmt ", 4) == 0 && payloadPos + 16 <= wav.size()) {
                std::memcpy(&channels, wav.data() + payloadPos + 2, 2);
                std::memcpy(&sampleRate, wav.data() + payloadPos + 4, 4);
            } else if (std::memcmp(wav.data() + pos, "data", 4) == 0 && payloadPos <= wav.size()) {
                dataOffset = payloadPos;
                dataBytes = std::min<std::size_t>(chunkSize, wav.size() - payloadPos);
                break;
            }
            const std::size_t nextPos = payloadPos + chunkSize + (chunkSize & 1u);
            if (nextPos <= pos || nextPos > wav.size()) break;
            pos = nextPos;
        }
    }

    if (dataBytes < 2 || dataOffset + dataBytes > wav.size()) {
        RB_LOG_WARN("Piper TTS WAV had empty PCM data -> falling back to Windows SAPI5");
        return fallback_.SynthesizePcm(text, outPcm);
    }

    outPcm.sampleRateHz = (sampleRate >= 8000 && sampleRate <= 96000) ? sampleRate : 22050;
    outPcm.channels = (channels == 1 || channels == 2) ? channels : 1;
    outPcm.samples.resize(dataBytes / 2);
    std::memcpy(outPcm.samples.data(), wav.data() + dataOffset, outPcm.samples.size() * sizeof(int16_t));
    return !outPcm.samples.empty();
}

WhisperSttBackend::WhisperSttBackend(std::filesystem::path whisperDir, AppLanguage language)
    : whisperDir_(std::move(whisperDir)), language_(language) {}

bool WhisperSttBackend::Initialize() {
    std::error_code ec;
    whisperExePath_ = whisperDir_ / "whisper-cli.exe";
    if (!std::filesystem::exists(whisperExePath_, ec)) {
        whisperExePath_ = whisperDir_ / "main.exe";
    }
    modelBinPath_ = SelectWhisperModelForLanguage(whisperDir_, language_);
    hasWhisperAssets_ = std::filesystem::exists(whisperExePath_, ec) && !modelBinPath_.empty();
    if (hasWhisperAssets_) {
        return true;
    }
    return fallback_.Initialize();
}

std::string_view WhisperSttBackend::Name() const noexcept {
    return hasWhisperAssets_ ? "whisper.cpp (Local)" : "Windows Native Speech (Fallback)";
}

std::string WhisperSttBackend::BuildCommandLine(const std::filesystem::path& wavPath,
                                                const std::filesystem::path& txtBase) const {
    return "\"" + whisperExePath_.string() + "\" -m \"" + modelBinPath_.string() +
           "\" -f \"" + wavPath.string() + "\" -l " + WhisperLanguageFlagValue(language_) +
           " -bs 1 -bo 1 -nt -otxt -of \"" + txtBase.string() + "\"";
}

std::string WhisperSttBackend::TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) {
    if (!HasSpeechEnergy(pcmMono)) {
        return "";
    }
    if (!hasWhisperAssets_) {
        return fallback_.TranscribePcm(pcmMono, sampleRateHz);
    }

    const auto wavPath = std::filesystem::temp_directory_path() / "rb_whisper_in.wav";
    const auto txtBase = std::filesystem::temp_directory_path() / "rb_whisper_out";
    const auto txtFile = std::filesystem::path(txtBase.string() + ".txt");

    if (!WriteWav16k(wavPath, pcmMono, sampleRateHz)) {
        return fallback_.TranscribePcm(pcmMono, sampleRateHz);
    }

    std::string cmd = BuildCommandLine(wavPath, txtBase);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    std::error_code ec;
    if (!created) {
        std::filesystem::remove(wavPath, ec);
        return fallback_.TranscribePcm(pcmMono, sampleRateHz);
    }

    WaitForSingleObject(pi.hProcess, 15000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::filesystem::remove(wavPath, ec);

    std::ifstream in(txtFile);
    std::string transcript;
    if (in.is_open()) {
        std::getline(in, transcript, '\0');
        in.close();
    }
    std::filesystem::remove(txtFile, ec);
    while (!transcript.empty() &&
           (transcript.back() == '\n' || transcript.back() == '\r' || transcript.back() == ' ')) {
        transcript.pop_back();
    }
    return transcript.empty() ? fallback_.TranscribePcm(pcmMono, sampleRateHz) : transcript;
}

std::unique_ptr<ITtsBackend> CreatePreferredTtsBackend(const std::filesystem::path& assetsAudioDir,
                                                       bool preferPiper,
                                                       AppLanguage language) {
    if (preferPiper) {
        auto piper = std::make_unique<PiperTtsBackend>(assetsAudioDir / "piper", language);
        if (piper->Initialize() && piper->IsUsingPiperModel()) {
            return piper;
        }
    }
    auto winTts = std::make_unique<WindowsNativeTtsBackend>();
    (void)winTts->Initialize();
    return winTts;
}

std::unique_ptr<ISttBackend> CreatePreferredSttBackend(const std::filesystem::path& assetsAudioDir,
                                                       bool preferWhisper,
                                                       AppLanguage language) {
    if (preferWhisper) {
        auto whisper = std::make_unique<WhisperSttBackend>(assetsAudioDir / "whisper", language);
        if (whisper->Initialize() && whisper->IsUsingWhisperModel()) {
            return whisper;
        }
    }
    auto winStt = std::make_unique<WindowsNativeSttBackend>();
    (void)winStt->Initialize();
    return winStt;
}

} // namespace rb::audio
