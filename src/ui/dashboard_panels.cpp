#include "ui/dashboard_panels.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdio>

namespace rb::ui {

AiTerminalPanel::AiTerminalPanel(ai::LlmAdvisor* advisor) : advisor_(advisor) {}

void AiTerminalPanel::LoadFromSettings(const AppSettings& settings) {
    providerIdx_ = std::clamp(settings.aiProviderIndex, 0, 1);
    const std::string effOllamaModel = settings.ollamaModel.empty() ? "qwen2.5:7b" : settings.ollamaModel;
    const std::string effOllamaEndpoint =
        settings.ollamaEndpoint.empty() ? "http://127.0.0.1:11434/api/chat" : settings.ollamaEndpoint;
    const std::string effGeminiModel =
        settings.geminiModel.empty() ? "gemini-3.5-flash-lite" : settings.geminiModel;
    std::snprintf(ollamaModelBuf_, sizeof(ollamaModelBuf_), "%s", effOllamaModel.c_str());
    std::snprintf(ollamaEndpointBuf_, sizeof(ollamaEndpointBuf_), "%s", effOllamaEndpoint.c_str());
    std::snprintf(geminiModelBuf_, sizeof(geminiModelBuf_), "%s", effGeminiModel.c_str());
    ollamaTimeoutSec_ = std::clamp(settings.ollamaTimeoutSec, 10, 120);
    geminiTimeoutSec_ = std::clamp(settings.geminiTimeoutSec, 10, 120);
    geminiApiKey_ = settings.geminiApiKey;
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
        settings.aiProviderIndex = std::clamp(providerIdx_, 0, 1);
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
        AiChatEntry entry{};
        entry.role = done->usedDeterministicFallback ? "Nivel 1 Fallback" : "Ingeniero AI";
        entry.message = "[" + done->statusNote + "]\n" + done->response.summary;
        if (!done->response.driverAdvice.empty()) {
            entry.message += "\nTecnica: " + done->response.driverAdvice;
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

    history_.push_back(AiChatEntry{"Piloto", question, {}, {}});

    ai::AiQueryRequest req{};
    req.userQuestion = question;
    req.recording = recording;
    req.lapAnalysis = lapAnalysis;
    req.setupReport = setupReport;
    req.config.provider = (providerIdx_ == 0) ? ai::LlmProvider::OllamaLocal : ai::LlmProvider::GoogleGemini;
    req.config.ollamaEndpoint = ollamaEndpointBuf_;
    req.config.ollamaModel = ollamaModelBuf_;
    req.config.geminiModel = geminiModelBuf_;
    req.config.geminiApiKey = geminiApiKey_;
    const int activeTimeoutSec = (providerIdx_ == 0) ? ollamaTimeoutSec_ : geminiTimeoutSec_;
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

    if (!ImGui::Begin("Ingeniero AI - Ollama / Google Gemini")) {
        ImGui::End();
        return;
    }

    ImGui::TextColored(ImVec4(0.25f, 0.85f, 1.0f, 1.0f), "ASISTENTE DE INGENIERIA GR86");
    RenderSectionHelpButton("ai_terminal");
    const char* providers[] = {"Ollama (Local Loopback)", "Google Gemini API (HTTPS)"};
    if (ImGui::Combo("Proveedor AI", &providerIdx_, providers, IM_ARRAYSIZE(providers))) {
        aiConfigDirty_ = true;
    }

    if (providerIdx_ == 0) {
        if (ImGui::InputText("Modelo Ollama", ollamaModelBuf_, sizeof(ollamaModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::InputText("Endpoint", ollamaEndpointBuf_, sizeof(ollamaEndpointBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt("Timeout Ollama (s)", &ollamaTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
    } else {
        if (ImGui::InputText("Modelo Gemini", geminiModelBuf_, sizeof(geminiModelBuf_))) {
            aiConfigDirty_ = true;
        }
        if (ImGui::SliderInt("Timeout Gemini (s)", &geminiTimeoutSec_, 10, 120)) {
            aiConfigDirty_ = true;
        }
        ai::LlmConfig tmpCfg{};
        tmpCfg.geminiApiKey = geminiApiKey_;
        const bool hasKey = !ai::LlmAdvisor::ResolveGeminiApiKey(tmpCfg).empty();
        if (!geminiApiKey_.empty()) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.45f, 1.0f), "Gemini API Key activa (desde Settings).");
        } else if (hasKey) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.45f, 1.0f), "GEMINI_API_KEY detectada en entorno.");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               "Sin Gemini API Key (configurala en Settings o GEMINI_API_KEY; fallback Nivel 1).");
        }
    }

    ImGui::Separator();

    if (ImGui::SmallButton("Resumen de Tanda")) {
        DispatchQuery("Resume los problemas principales de la tanda y prioriza cambios.", recording, lapAnalysis, setupReport);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Analisis de Frenada")) {
        DispatchQuery("Como puedo mejorar la frenada y el trail-braking en esta vuelta?", recording, lapAnalysis, setupReport);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Presiones Carrera")) {
        DispatchQuery("Que presiones en frio sugieres para estabilizar 30.0 psi en carrera?", recording, lapAnalysis, setupReport);
    }

    ImGui::BeginChild("AiChatHistory", ImVec2(-1.0f, -38.0f), true);
    for (const auto& item : history_) {
        const bool isPilot = (item.role == "Piloto");
        const ImVec4 roleColor = isPilot
                                     ? ImVec4(0.35f, 0.85f, 1.0f, 1.0f)
                                     : (item.role == "Nivel 1 Fallback"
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
        const int activeTimeoutSec = (providerIdx_ == 0) ? ollamaTimeoutSec_ : geminiTimeoutSec_;
        ImGui::TextDisabled("Consultando al ingeniero (timeout maximo %d s)...", activeTimeoutSec);
    }
    ImGui::EndChild();

    const bool enterPressed = ImGui::InputText("##AiPrompt", promptBuf_, sizeof(promptBuf_),
                                               ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool sendClicked = ImGui::Button("Enviar") || enterPressed;
    if (sendClicked && !queryInFlight_ && promptBuf_[0] != '\0') {
        DispatchQuery(promptBuf_, recording, lapAnalysis, setupReport);
        promptBuf_[0] = '\0';
    }

    ImGui::End();
}

} // namespace rb::ui
