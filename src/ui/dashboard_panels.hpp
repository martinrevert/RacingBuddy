#pragma once

#include "ai/llm_advisor.hpp"
#include "analysis/setup_diagnostics.hpp"
#include "analysis/telemetry_interpreter.hpp"
#include "core/input_bindings.hpp"
#include "core/telemetry_types.hpp"

#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace rb::ui {

struct AiChatEntry {
    std::string role; // "Piloto" | "Ingeniero AI" | "Nivel 1 Fallback"
    std::string message;
    std::vector<SetupChangeProposal> validatedProposals;
    std::vector<std::string> rejectedNotes;
};

class AiTerminalPanel {
public:
    explicit AiTerminalPanel(ai::LlmAdvisor* advisor = nullptr);

    void SetAdvisor(ai::LlmAdvisor* advisor) noexcept { advisor_ = advisor; }
    void SetGeminiApiKey(const std::string& apiKey) { geminiApiKey_ = apiKey; }
    void SetApiKeys(const AppSettings& settings) {
        geminiApiKey_ = settings.geminiApiKey;
        claudeApiKey_ = settings.claudeApiKey;
        openaiApiKey_ = settings.openaiApiKey;
        openrouterApiKey_ = settings.openrouterApiKey;
    }
    void SetSessionExtras(const std::vector<CornerSegmentMetrics>& corners,
                          float historicalTrackRecordSec,
                          float activeGhostLapSec,
                          std::string activeGhostOrigin) {
        cornerSegments_ = corners;
        historicalTrackRecordSec_ = historicalTrackRecordSec;
        activeGhostLapSec_ = activeGhostLapSec;
        activeGhostOrigin_ = std::move(activeGhostOrigin);
    }
    void LoadFromSettings(const AppSettings& settings);
    [[nodiscard]] bool SyncChangesToSettings(AppSettings& settings);
    void Render(const TelemetryRecording& recording,
                const TelemetryAnalysisResult& lapAnalysis,
                const SetupDiagnosticReport& setupReport);

private:
    void DispatchQuery(const std::string& question,
                       const TelemetryRecording& recording,
                       const TelemetryAnalysisResult& lapAnalysis,
                       const SetupDiagnosticReport& setupReport);
    void PollCompletedResponse();

    ai::LlmAdvisor* advisor_ = nullptr;
    int providerIdx_ = 0; // 0=Ollama, 1=Gemini, 2=Claude, 3=OpenAI, 4=OpenRouter
    char ollamaModelBuf_[128] = "qwen2.5:7b";
    char ollamaEndpointBuf_[256] = "http://127.0.0.1:11434/api/chat";
    char geminiModelBuf_[128] = "gemini-3.5-flash-lite";
    char claudeModelBuf_[128] = "claude-sonnet-4-20250514";
    char openaiModelBuf_[128] = "gpt-4o-mini";
    char openrouterModelBuf_[128] = "anthropic/claude-sonnet-4";
    bool aiConfigDirty_ = false;
    std::string geminiApiKey_;
    std::string claudeApiKey_;
    std::string openaiApiKey_;
    std::string openrouterApiKey_;
    int ollamaTimeoutSec_ = 60;
    int geminiTimeoutSec_ = 30;
    int claudeTimeoutSec_ = 45;
    int openaiTimeoutSec_ = 45;
    int openrouterTimeoutSec_ = 45;
    char promptBuf_[512] = "";

    bool queryInFlight_ = false;
    std::mutex resultMutex_;
    std::optional<ai::AiQueryResult> pendingResult_;
    std::vector<AiChatEntry> history_;
    std::vector<CornerSegmentMetrics> cornerSegments_;
    float historicalTrackRecordSec_ = 0.0f;
    float activeGhostLapSec_ = 0.0f;
    std::string activeGhostOrigin_;
};

} // namespace rb::ui
