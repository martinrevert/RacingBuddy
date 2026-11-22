#include "ui/dashboard_panels.hpp"
#include "ui/help_widget.hpp"

#include <imgui.h>

namespace rb::ui {

AiTerminalPanel::AiTerminalPanel(ai::LlmAdvisor* advisor) : advisor_(advisor) {}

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
    req.config.timeoutMs = 10000;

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
    ImGui::Combo("Proveedor AI", &providerIdx_, providers, IM_ARRAYSIZE(providers));

    if (providerIdx_ == 0) {
        ImGui::InputText("Modelo Ollama", ollamaModelBuf_, sizeof(ollamaModelBuf_));
        ImGui::InputText("Endpoint", ollamaEndpointBuf_, sizeof(ollamaEndpointBuf_));
    } else {
        ImGui::InputText("Modelo Gemini", geminiModelBuf_, sizeof(geminiModelBuf_));
        ai::LlmConfig tmpCfg{};
        const bool hasKey = !ai::LlmAdvisor::ResolveGeminiApiKey(tmpCfg).empty();
        if (hasKey) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.45f, 1.0f), "GEMINI_API_KEY detectada en entorno.");
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               "Sin GEMINI_API_KEY (se usara fallback determinista Nivel 1).");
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
        ImGui::TextDisabled("Consultando al ingeniero (timeout maximo 10 s)...");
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
