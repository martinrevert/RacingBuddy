#include "audio/voice_backends_advanced.hpp"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace rb::audio {
namespace {

[[nodiscard]] std::filesystem::path FindFirstWithExtension(const std::filesystem::path& dir,
                                                           std::string_view ext) {
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) return {};
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ext) {
            return entry.path();
        }
    }
    return {};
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

PiperTtsBackend::PiperTtsBackend(std::filesystem::path piperDir)
    : piperDir_(std::move(piperDir)) {}

bool PiperTtsBackend::Initialize() {
    std::error_code ec;
    piperExePath_ = piperDir_ / "piper.exe";
    onnxModelPath_ = FindFirstWithExtension(piperDir_, ".onnx");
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

    const auto tempOut = std::filesystem::temp_directory_path() / "rb_piper_out.raw";
    std::string cmd = "\"" + piperExePath_.string() + "\" --model \"" + onnxModelPath_.string() +
                      "\" --output_raw --output_file \"" + tempOut.string() + "\"";

    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE hInRead = nullptr;
    HANDLE hInWrite = nullptr;
    if (!CreatePipe(&hInRead, &hInWrite, &sa, 0)) {
        return fallback_.SynthesizePcm(text, outPcm);
    }
    SetHandleInformation(hInWrite, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = hInRead;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(hInRead);

    if (!created) {
        CloseHandle(hInWrite);
        return fallback_.SynthesizePcm(text, outPcm);
    }

    DWORD written = 0;
    WriteFile(hInWrite, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    const char nl = '\n';
    WriteFile(hInWrite, &nl, 1, &written, nullptr);
    CloseHandle(hInWrite);

    WaitForSingleObject(pi.hProcess, 3000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::ifstream in(tempOut, std::ios::binary | std::ios::ate);
    std::error_code ec;
    if (!in.is_open()) {
        std::filesystem::remove(tempOut, ec);
        return fallback_.SynthesizePcm(text, outPcm);
    }

    const std::streamsize bytes = in.tellg();
    if (bytes < 2) {
        in.close();
        std::filesystem::remove(tempOut, ec);
        return fallback_.SynthesizePcm(text, outPcm);
    }

    in.seekg(0, std::ios::beg);
    outPcm.sampleRateHz = 22050;
    outPcm.channels = 1;
    outPcm.samples.resize(static_cast<std::size_t>(bytes / 2));
    in.read(reinterpret_cast<char*>(outPcm.samples.data()), bytes);
    in.close();
    std::filesystem::remove(tempOut, ec);
    return !outPcm.samples.empty();
}

WhisperSttBackend::WhisperSttBackend(std::filesystem::path whisperDir)
    : whisperDir_(std::move(whisperDir)) {}

bool WhisperSttBackend::Initialize() {
    std::error_code ec;
    whisperExePath_ = whisperDir_ / "whisper-cli.exe";
    if (!std::filesystem::exists(whisperExePath_, ec)) {
        whisperExePath_ = whisperDir_ / "main.exe";
    }
    modelBinPath_ = FindFirstWithExtension(whisperDir_, ".bin");
    hasWhisperAssets_ = std::filesystem::exists(whisperExePath_, ec) && !modelBinPath_.empty();
    if (hasWhisperAssets_) {
        return true;
    }
    return fallback_.Initialize();
}

std::string_view WhisperSttBackend::Name() const noexcept {
    return hasWhisperAssets_ ? "whisper.cpp (Local)" : "Windows Native Speech (Fallback)";
}

std::string WhisperSttBackend::TranscribePcm(const std::vector<int16_t>& pcmMono, uint32_t sampleRateHz) {
    if (!hasWhisperAssets_) {
        return fallback_.TranscribePcm(pcmMono, sampleRateHz);
    }

    const auto wavPath = std::filesystem::temp_directory_path() / "rb_whisper_in.wav";
    const auto txtBase = std::filesystem::temp_directory_path() / "rb_whisper_out";
    const auto txtFile = std::filesystem::path(txtBase.string() + ".txt");

    if (!WriteWav16k(wavPath, pcmMono, sampleRateHz)) {
        return fallback_.TranscribePcm(pcmMono, sampleRateHz);
    }

    std::string cmd = "\"" + whisperExePath_.string() + "\" -m \"" + modelBinPath_.string() +
                      "\" -f \"" + wavPath.string() + "\" -nt -otxt -of \"" + txtBase.string() + "\"";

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

    WaitForSingleObject(pi.hProcess, 6000);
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
    return transcript.empty() ? fallback_.TranscribePcm(pcmMono, sampleRateHz) : transcript;
}

std::unique_ptr<ITtsBackend> CreatePreferredTtsBackend(const std::filesystem::path& assetsAudioDir,
                                                       bool preferPiper) {
    if (preferPiper) {
        auto piper = std::make_unique<PiperTtsBackend>(assetsAudioDir / "piper");
        if (piper->Initialize() && piper->IsUsingPiperModel()) {
            return piper;
        }
    }
    auto winTts = std::make_unique<WindowsNativeTtsBackend>();
    (void)winTts->Initialize();
    return winTts;
}

std::unique_ptr<ISttBackend> CreatePreferredSttBackend(const std::filesystem::path& assetsAudioDir,
                                                       bool preferWhisper) {
    if (preferWhisper) {
        auto whisper = std::make_unique<WhisperSttBackend>(assetsAudioDir / "whisper");
        if (whisper->Initialize() && whisper->IsUsingWhisperModel()) {
            return whisper;
        }
    }
    auto winStt = std::make_unique<WindowsNativeSttBackend>();
    (void)winStt->Initialize();
    return winStt;
}

} // namespace rb::audio
