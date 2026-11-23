#pragma once

#include "ai/setup_guardrail.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/i18n.hpp"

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
    GoogleGemini = 1,
    AnthropicClaude = 2,
    OpenAI = 3,
    OpenRouter = 4
};

struct LlmConfig {
    LlmProvider provider = LlmProvider::OllamaLocal;
    std::string ollamaEndpoint = "http://127.0.0.1:11434/api/chat";
    std::string ollamaModel = "qwen2.5:7b";
    std::string geminiEndpoint = "https://generativelanguage.googleapis.com";
    std::string geminiModel = "gemini-3.5-flash-lite";
    std::string geminiApiKey;     // Optional override; falls back to GEMINI_API_KEY env var
    std::string claudeEndpoint = "https://api.anthropic.com/v1/messages";
    std::string claudeModel = "claude-sonnet-4-20250514";
    std::string claudeApiKey;     // Optional override; falls back to ANTHROPIC_API_KEY env var
    std::string openaiEndpoint = "https://api.openai.com/v1/chat/completions";
    std::string openaiModel = "gpt-4o-mini";
    std::string openaiApiKey;     // Optional override; falls back to OPENAI_API_KEY env var
    std::string openrouterEndpoint = "https://openrouter.ai/api/v1/chat/completions";
    std::string openrouterModel = "anthropic/claude-sonnet-4";
    std::string openrouterApiKey; // Optional override; falls back to OPENROUTER_API_KEY env var
    int timeoutMs = 45000;        // Allows local Ollama cold-load + rich systemic dossier generation
};

struct AiQueryRequest {
    std::string userQuestion;
    TelemetryRecording recording;
    TelemetryAnalysisResult lapAnalysis;
    SetupDiagnosticReport setupReport;
    std::vector<CornerSegmentMetrics> cornerSegments;
    float historicalTrackRecordSec = 0.0f; // Best historical lap in SQLite for this track_id
    float activeGhostLapSec = 0.0f;        // Active Ghost reference lap time
    std::string activeGhostOrigin;         // Origin label of active Ghost
    std::vector<std::pair<std::string, std::string>> conversationHistory; // Recent (question, answer) pairs
    bool isVoiceRadio = false;             // True for PTT radio queries (concise spoken reply)
    LlmConfig config;
    AppLanguage language = GetActiveLanguage();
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
    [[nodiscard]] static std::string ResolveClaudeApiKey(const LlmConfig& config);
    [[nodiscard]] static std::string ResolveOpenAiApiKey(const LlmConfig& config);
    [[nodiscard]] static std::string ResolveOpenRouterApiKey(const LlmConfig& config);
    [[nodiscard]] static std::string BuildSystemicEngineeringDossier(const AiQueryRequest& request);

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
