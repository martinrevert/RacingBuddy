#pragma once

#include "ai/setup_guardrail.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/telemetry_interpreter.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace rb::ai {

enum class LlmProvider : uint8_t {
    OllamaLocal = 0,
    GoogleGemini = 1
};

struct LlmConfig {
    LlmProvider provider = LlmProvider::OllamaLocal;
    std::string ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
    std::string ollamaModel = "qwen2.5:7b";
    std::string geminiEndpoint = "https://generativelanguage.googleapis.com";
    std::string geminiModel = "gemini-2.5-flash";
    std::string geminiApiKey; // Optional override; falls back to GEMINI_API_KEY env var
    int timeoutMs = 10000;    // Strict 10s timeout (SKILL_AI_TELEMETRY_ENGINE.md)
};

struct AiQueryRequest {
    std::string userQuestion;
    TelemetryRecording recording;
    TelemetryAnalysisResult lapAnalysis;
    SetupDiagnosticReport setupReport;
    LlmConfig config;
};

struct AiQueryResult {
    bool success = false;
    bool usedDeterministicFallback = false;
    LlmProvider providerUsed = LlmProvider::OllamaLocal;
    std::string statusNote;
    AiValidatedResponse response;
};

class LlmAdvisor {
public:
    using CompletionCallback = std::function<void(AiQueryResult)>;

    LlmAdvisor();
    ~LlmAdvisor();

    LlmAdvisor(const LlmAdvisor&) = delete;
    LlmAdvisor& operator=(const LlmAdvisor&) = delete;

    // Enqueues an asynchronous request on the dedicated AI worker thread (non-blocking).
    void SubmitQueryAsync(AiQueryRequest request, CompletionCallback callback);

    // Executes synchronously (used by worker thread and integration tests).
    [[nodiscard]] static AiQueryResult ExecuteQuerySync(const AiQueryRequest& request);

    // Builds an immediate deterministic Level 1 summary when LLM is unreachable or times out.
    [[nodiscard]] static AiQueryResult BuildDeterministicFallback(const AiQueryRequest& request,
                                                                  std::string reason);

    [[nodiscard]] static std::string ResolveGeminiApiKey(const LlmConfig& config);

private:
    void WorkerLoop();

    struct PendingJob {
        AiQueryRequest request;
        CompletionCallback callback;
    };

    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<PendingJob> queue_;
    bool stopRequested_ = false;
    std::thread worker_;
};

} // namespace rb::ai
