#include "ui/dashboard_panels.hpp"
#include "core/i18n.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace rb::ui {

AiTerminalPanel::AiTerminalPanel(ai::LlmAdvisor* advisor) : advisor_(advisor) {}

void AiTerminalPanel::LoadFromSettings(const AppSettings& settings) {
    providerIdx_ = std::clamp(settings.aiProviderIndex, 0, 4);
    const std::string effOllamaModel = settings.ollamaModel.empty() ? "qwen2.5:7b" : settings.ollamaModel;
    const std::string effOllamaEndpoint =
        settings.ollamaEndpoint.empty() ? "http://127.0.0.1:11434/api/chat" : settings.ollamaEndpoint;
    const std::string effGeminiModel =
        settings.geminiModel.empty() ? "gemini-3.5-flash-lite" : settings.geminiModel;
    const std::string effClaudeModel =
        settings.claudeModel.empty() ? "claude-sonnet-4-20250514" : settings.claudeModel;
    const std::string effOpenaiModel =
        settings.openaiModel.empty() ? "gpt-4o-mini" : settings.openaiModel;
    const std::string effOpenrouterModel =
        settings.openrouterModel.empty() ? "anthropic/claude-sonnet-4" : settings.openrouterModel;
    std::snprintf(ollamaModelBuf_, sizeof(ollamaModelBuf_), "%s", effOllamaModel.c_str());
    std::snprintf(ollamaEndpointBuf_, sizeof(ollamaEndpointBuf_), "%s", effOllamaEndpoint.c_str());
    std::snprintf(geminiModelBuf_, sizeof(geminiModelBuf_), "%s", effGeminiModel.c_str());
    std::snprintf(claudeModelBuf_, sizeof(claudeModelBuf_), "%s", effClaudeModel.c_str());
    std::snprintf(openaiModelBuf_, sizeof(openaiModelBuf_), "%s", effOpenaiModel.c_str());
    std::snprintf(openrouterModelBuf_, sizeof(openrouterModelBuf_), "%s", effOpenrouterModel.c_str());
    ollamaTimeoutSec_ = std::clamp(settings.ollamaTimeoutSec, 10, 120);
    geminiTimeoutSec_ = std::clamp(settings.geminiTimeoutSec, 10, 120);
    claudeTimeoutSec_ = std::clamp(settings.claudeTimeoutSec, 10, 120);
    openaiTimeoutSec_ = std::clamp(settings.openaiTimeoutSec, 10, 120);
    openrouterTimeoutSec_ = std::clamp(settings.openrouterTimeoutSec, 10, 120);
    geminiApiKey_ = settings.geminiApiKey;
    claudeApiKey_ = settings.claudeApiKey;
    openaiApiKey_ = settings.openaiApiKey;
    openrouterApiKey_ = settings.openrouterApiKey;
    aiConfigDirty_ = false;
}

bool AiTerminalPanel::SyncChangesToSettings(AppSettings& settings) {
    if (!aiConfigDirty_) {
        return false;
    }
    aiConfigDirty_ = false;

    auto trimStr = [](const char* raw) {
        std::string s(raw);
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
        return s;
    };

    bool changed = false;
    if (settings.aiProviderIndex != providerIdx_) {
        settings.aiProviderIndex = std::clamp(providerIdx_, 0, 4);
        changed = true;
    }
    if (const std::string om = trimStr(ollamaModelBuf_); !om.empty() && om != settings.ollamaModel) {
        settings.ollamaModel = om;
        changed = true;
    }
    if (const std::string oe = trimStr(ollamaEndpointBuf_); !oe.empty() && oe != settings.ollamaEndpoint) {
        settings.ollamaEndpoint = oe;
        changed = true;
    }
    if (settings.ollamaTimeoutSec != ollamaTimeoutSec_) {
        settings.ollamaTimeoutSec = std::clamp(ollamaTimeoutSec_, 10, 120);
        changed = true;
    }
    if (const std::string gm = trimStr(geminiModelBuf_); !gm.empty() && gm != settings.geminiModel) {
        settings.geminiModel = gm;
        changed = true;
    }
    if (settings.geminiTimeoutSec != geminiTimeoutSec_) {
        settings.geminiTimeoutSec = std::clamp(geminiTimeoutSec_, 10, 120);
        changed = true;
    }
    if (const std::string cm = trimStr(claudeModelBuf_); !cm.empty() && cm != settings.claudeModel) {
        settings.claudeModel = cm;
        changed = true;
    }
    if (settings.claudeTimeoutSec != claudeTimeoutSec_) {
        settings.claudeTimeoutSec = std::clamp(claudeTimeoutSec_, 10, 120);
        changed = true;
    }
    if (const std::string oim = trimStr(openaiModelBuf_); !oim.empty() && oim != settings.openaiModel) {
        settings.openaiModel = oim;
        changed = true;
    }
    if (settings.openaiTimeoutSec != openaiTimeoutSec_) {
        settings.openaiTimeoutSec = std::clamp(openaiTimeoutSec_, 10, 120);
        changed = true;
    }
    if (const std::string orm = trimStr(openrouterModelBuf_); !orm.empty() && orm != settings.openrouterModel) {
        settings.openrouterModel = orm;
        changed = true;
    }
    if (settings.openrouterTimeoutSec != openrouterTimeoutSec_) {
        settings.openrouterTimeoutSec = std::clamp(openrouterTimeoutSec_, 10, 120);
        changed = true;
    }
    return changed;
}

void AiTerminalPanel::PollCompletedResponse() {
    std::optional<ai::AiQueryResult> done;
    {
        std::lock_guard<std::mutex> lock(resultMutex_);
        if (pendingResult_.has_value()) {
            done = std::move(pendingResult_);
            pendingResult_.reset();
        }
    }

    if (done.has_value()) {
        queryInFlight_ = false;
        const AppLanguage lang = GetActiveLanguage();
        AiChatEntry entry{};
        entry.role = done->usedDeterministicFallback
                         ? Tr(lang, "Nivel 1 Fallback", "Level-1 Fallback")
                         : Tr(lang, "Ingeniero AI", "AI Engineer");
        entry.message = "[" + done->statusNote + "]\n" + done->response.summary;
        if (!done->response.driverAdvice.empty()) {
            entry.message += std::string(Tr(lang, "\nTecnica: ", "\nTechnique: ")) + done->response.driverAdvice;
        }
        entry.validatedProposals = std::move(done->response.acceptedProposals);
        entry.rejectedNotes = std::move(done->response.rejectedProposals);
        history_.push_back(std::move(entry));
    }
}

void AiTerminalPanel::DispatchQuery(const std::string& question,
                                    const TelemetryRecording& recording,
                                    const TelemetryAnalysisResult& lapAnalysis,
                                    const SetupDiagnosticReport& setupReport) {
    if (!advisor_ || queryInFlight_ || question.empty()) return;

    const AppLanguage lang = GetActiveLanguage();
    history_.push_back(AiChatEntry{Tr(lang, "Piloto", "Driver"), question, {}, {}});

    ai::AiQueryRequest req{};
    req.userQuestion = question;
    req.recording = recording;
    req.lapAnalysis = lapAnalysis;
    req.setupReport = setupReport;
    req.cornerSegments = cornerSegments_;
    req.historicalTrackRecordSec = historicalTrackRecordSec_;
    req.activeGhostLapSec = activeGhostLapSec_;
    req.activeGhostOrigin = activeGhostOrigin_;
    // Attach up to the last 4 Q&A turns for natural multi-turn follow-ups
    {
        std::vector<std::pair<std::string, std::string>> turns;
        for (std::size_t i = 0; i + 1 < history_.size(); ++i) {
            const bool isPilot = (history_[i].role == "Piloto" || history_[i].role == "Driver");
            const bool nextIsEng = (history_[i + 1].role == "Ingeniero AI" || history_[i + 1].role == "AI Engineer");
            if (isPilot && nextIsEng) {
                std::string ans = history_[i + 1].message;
                if (ans.size() > 260) ans.resize(260);
                turns.emplace_back(history_[i].message, std::move(ans));
            }
        }
        const std::size_t startIdx = (turns.size() > 4) ? (turns.size() - 4) : 0;
        for (std::size_t i = startIdx; i < turns.size(); ++i) {
            req.conversationHistory.push_back(std::move(turns[i]));
        }
    }
    req.language = lang;
    req.config.provider = static_cast<ai::LlmProvider>(std::clamp(providerIdx_, 0, 4));
    req.config.ollamaEndpoint = ollamaEndpointBuf_;
    req.config.ollamaModel = ollamaModelBuf_;
    req.config.geminiModel = geminiModelBuf_;
    req.config.geminiApiKey = geminiApiKey_;
    req.config.claudeModel = claudeModelBuf_;
    req.config.claudeApiKey = claudeApiKey_;
    req.config.openaiModel = openaiModelBuf_;
    req.config.openaiApiKey = openaiApiKey_;
    req.config.openrouterModel = openrouterModelBuf_;
    req.config.openrouterApiKey = openrouterApiKey_;
    int activeTimeoutSec = ollamaTimeoutSec_;
    if (providerIdx_ == 1) activeTimeoutSec = geminiTimeoutSec_;
    else if (providerIdx_ == 2) activeTimeoutSec = claudeTimeoutSec_;
    else if (providerIdx_ == 3) activeTimeoutSec = openaiTimeoutSec_;
    else if (providerIdx_ == 4) activeTimeoutSec = openrouterTimeoutSec_;
    req.config.timeoutMs = std::clamp(activeTimeoutSec, 5, 120) * 1000;

    queryInFlight_ = true;
    advisor_->SubmitQueryAsync(std::move(req), [this](ai::AiQueryResult res) {
        std::lock_guard<std::mutex> lock(resultMutex_);
        pendingResult_ = std::move(res);
    });
}

void AiTerminalPanel::Render(const TelemetryRecording& recording,
                             const TelemetryAnalysisResult& lapAnalysis,
                             const SetupDiagnosticReport& setupReport) {
    PollCompletedResponse();

    const AppLanguage lang = GetActiveLanguage();
    if (!ImGui::Begin(Tr(lang,
                         "Ingeniero AI###AiTerminalWindow",
                         "AI Engineer###AiTerminalWindow"))) {
        ImGui::End();
        return;
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "%s",
                       Tr(lang, "ASISTENTE DE INGENIERIA GR86", "GR86 ENGINEERING ASSISTANT"));
    RenderSectionHelpButton("ai_terminal");
    const char* providers[] = {
        "Ollama (Local Loopback)",
        "Google Gemini API (HTTPS)",
        "Anthropic Claude API (HTTPS)",
        "OpenAI API (HTTPS)",
        "OpenRouter API (HTTPS)"
    };
    if (ImGui::Combo(Tr(lang, "Proveedor AI", "AI Provider"), &providerIdx_, providers, IM_ARRAYSIZE(providers))) {
        aiConfigDirty_ = true;
    }

    auto renderCloudKeyStatus = [&](const char* provName, const char* envName,
                                    const std::string& savedKey, const std::string& resolvedKey) {
        if (!savedKey.empty()) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.45f, 1.0f),
                               Tr(lang, "%s API Key activa (desde Settings).", "%s API Key active (from Settings)."),
                               provName);
        } else if (!resolvedKey.empty()) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.45f, 1.0f),
                               Tr(lang, "%s detectada en entorno.", "%s detected in environment."),
                               envName);
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               Tr(lang,
                                  "Sin %s API Key (configurala en Settings o %s; fallback Nivel 1).",
                                  "No %s API Key (configure in Settings or %s; Level-1 fallback active)."),
                               provName, envName);
        }
    };

    if (providerIdx_ == 0) {
        if (ImGui::InputText(Tr(lang, "Modelo Ollama", "Ollama Model"), ollamaModelBuf_, sizeof(ollamaModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::InputText("Endpoint", ollamaEndpointBuf_, sizeof(ollamaEndpointBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt(Tr(lang, "Timeout Ollama (s)", "Ollama Timeout (s)"), &ollamaTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
    } else if (providerIdx_ == 1) {
        if (ImGui::InputText(Tr(lang, "Modelo Gemini", "Gemini Model"), geminiModelBuf_, sizeof(geminiModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt(Tr(lang, "Timeout Gemini (s)", "Gemini Timeout (s)"), &geminiTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
        ai::LlmConfig tmpCfg{};
        tmpCfg.geminiApiKey = geminiApiKey_;
        renderCloudKeyStatus("Gemini", "GEMINI_API_KEY", geminiApiKey_, ai::LlmAdvisor::ResolveGeminiApiKey(tmpCfg));
    } else if (providerIdx_ == 2) {
        if (ImGui::InputText(Tr(lang, "Modelo Claude", "Claude Model"), claudeModelBuf_, sizeof(claudeModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt(Tr(lang, "Timeout Claude (s)", "Claude Timeout (s)"), &claudeTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
        ai::LlmConfig tmpCfg{};
        tmpCfg.claudeApiKey = claudeApiKey_;
        renderCloudKeyStatus("Claude", "ANTHROPIC_API_KEY", claudeApiKey_, ai::LlmAdvisor::ResolveClaudeApiKey(tmpCfg));
    } else if (providerIdx_ == 3) {
        if (ImGui::InputText(Tr(lang, "Modelo OpenAI", "OpenAI Model"), openaiModelBuf_, sizeof(openaiModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt(Tr(lang, "Timeout OpenAI (s)", "OpenAI Timeout (s)"), &openaiTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
        ai::LlmConfig tmpCfg{};
        tmpCfg.openaiApiKey = openaiApiKey_;
        renderCloudKeyStatus("OpenAI", "OPENAI_API_KEY", openaiApiKey_, ai::LlmAdvisor::ResolveOpenAiApiKey(tmpCfg));
    } else {
        if (ImGui::InputText(Tr(lang, "Modelo OpenRouter", "OpenRouter Model"), openrouterModelBuf_, sizeof(openrouterModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt(Tr(lang, "Timeout OpenRouter (s)", "OpenRouter Timeout (s)"), &openrouterTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
        ai::LlmConfig tmpCfg{};
        tmpCfg.openrouterApiKey = openrouterApiKey_;
        renderCloudKeyStatus("OpenRouter", "OPENROUTER_API_KEY", openrouterApiKey_, ai::LlmAdvisor::ResolveOpenRouterApiKey(tmpCfg));
    }

    ImGui::Separator();

    if (ImGui::SmallButton(Tr(lang, "Resumen de Tanda", "Stint Summary"))) {
        DispatchQuery(Tr(lang,
                         "Resume los problemas principales de la tanda y prioriza cambios.",
                         "Summarize the main stint issues and prioritize changes."),
                      recording, lapAnalysis, setupReport);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Analisis de Frenada", "Braking Analysis"))) {
        DispatchQuery(Tr(lang,
                         "Como puedo mejorar la frenada y el trail-braking en esta vuelta?",
                         "How can I improve braking and trail-braking on this lap?"),
                      recording, lapAnalysis, setupReport);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(Tr(lang, "Presiones Carrera", "Race Pressures"))) {
        DispatchQuery(Tr(lang,
                         "Que presiones en frio sugieres segun el analisis empirico OMI/IMO y la calibracion activa?",
                         "What cold pressures do you suggest based on the OMI/IMO empirical analysis and active calibration?"),
                      recording, lapAnalysis, setupReport);
    }

    ImGui::BeginChild("AiChatHistory", ImVec2(-1.0f, -38.0f), true);
    for (const auto& item : history_) {
        const bool isPilot = (item.role == "Piloto" || item.role == "Driver");
        const bool isFallback = (item.role == "Nivel 1 Fallback" || item.role == "Level-1 Fallback");
        const ImVec4 roleColor = isPilot
                                     ? ImVec4(0.35f, 0.85f, 1.0f, 1.0f)
                                     : (isFallback
                                            ? ImVec4(1.0f, 0.75f, 0.25f, 1.0f)
                                            : ImVec4(0.35f, 0.92f, 0.50f, 1.0f));
        ImGui::TextColored(roleColor, "%s:", item.role.c_str());
        ImGui::TextWrapped("%s", item.message.c_str());

        for (const auto& p : item.validatedProposals) {
            ImGui::BulletText("%s: %s -> %s (%s)",
                              p.component.c_str(), p.currentValue.c_str(),
                              p.proposedValue.c_str(), p.engineeringReasoning.c_str());
        }
        for (const auto& rej : item.rejectedNotes) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "  ! %s", rej.c_str());
        }
        ImGui::Separator();
    }
    if (queryInFlight_) {
        int activeTimeoutSec = ollamaTimeoutSec_;
        if (providerIdx_ == 1) {
            activeTimeoutSec = geminiTimeoutSec_;
        } else if (providerIdx_ == 2) {
            activeTimeoutSec = claudeTimeoutSec_;
        } else if (providerIdx_ == 3) {
            activeTimeoutSec = openaiTimeoutSec_;
        } else if (providerIdx_ == 4) {
            activeTimeoutSec = openrouterTimeoutSec_;
        }
        ImGui::TextDisabled(Tr(lang,
                               "Consultando al ingeniero (timeout maximo %d s)...",
                               "Consulting AI engineer (max timeout %d s)..."),
                           activeTimeoutSec);
    }
    ImGui::EndChild();

    const bool enterPressed = ImGui::InputText("##AiPrompt", promptBuf_, sizeof(promptBuf_),
                                               ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool sendClicked = ImGui::Button(Tr(lang, "Enviar", "Send")) || enterPressed;
    if (sendClicked && !queryInFlight_ && promptBuf_[0] != '\0') {
        DispatchQuery(promptBuf_, recording, lapAnalysis, setupReport);
        promptBuf_[0] = '\0';
    }

    ImGui::End();
}

} // namespace rb::ui
