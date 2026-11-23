#include "ai/llm_advisor.hpp"
#include "ai/setup_guardrail.hpp"
#include "core/i18n.hpp"
#include "core/input_bindings.hpp"
#include "core/session_info_parser.hpp"
#include "test_telemetry_fixtures.hpp"

#include <catch2/catch_test_macros.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <thread>

namespace {

class LoopbackHttpTestServer {
public:
    LoopbackHttpTestServer(std::string responseJson, int delayMs = 0)
        : responseJson_(std::move(responseJson)), delayMs_(delayMs) {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);

        listenSock_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0; // ephemeral port

        bind(listenSock_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
        int addrLen = sizeof(addr);
        getsockname(listenSock_, reinterpret_cast<sockaddr*>(&addr), &addrLen);
        port_ = ntohs(addr.sin_port);
        listen(listenSock_, 1);

        thread_ = std::thread([this]() {
            SOCKET client = accept(listenSock_, nullptr, nullptr);
            if (client != INVALID_SOCKET) {
                char buf[2048];
                recv(client, buf, sizeof(buf), 0);
                if (delayMs_ > 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(delayMs_));
                }
                const std::string http =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Connection: close\r\n"
                    "Content-Length: " + std::to_string(responseJson_.size()) + "\r\n\r\n" +
                    responseJson_;
                send(client, http.data(), static_cast<int>(http.size()), 0);
                closesocket(client);
            }
        });
    }

    ~LoopbackHttpTestServer() {
        if (listenSock_ != INVALID_SOCKET) {
            closesocket(listenSock_);
        }
        if (thread_.joinable()) {
            thread_.join();
        }
        WSACleanup();
    }

    [[nodiscard]] std::string Url() const {
        return "http://127.0.0.1:" + std::to_string(port_) + "/api/chat";
    }

private:
    std::string responseJson_;
    int delayMs_ = 0;
    SOCKET listenSock_ = INVALID_SOCKET;
    uint16_t port_ = 0;
    std::thread thread_;
};

} // namespace

TEST_CASE("AI setup guardrail filters valid GR86 changes and blocks LLM hallucinations", "[phase4][ai][guardrail]") {
    const std::string llmJson = R"JSON({
        "summary": "Subviraje en apoyo medio y saturacion de freno.",
        "driver_advice": "Modula el freno al 75% en lugar de activar ABS al 100%.",
        "proposals": [
            {
                "component": "Front ARB",
                "current_val": "Stiff 2",
                "proposed_val": "Soft 2",
                "engineering_reasoning": "Aumentar agarre mecanico delantero."
            },
            {
                "component": "Brake Pressure Bias",
                "current_val": "50.0%",
                "proposed_val": "48.0%",
                "engineering_reasoning": "Mover reparto atras."
            },
            {
                "component": "Rear Bump Rubber",
                "current_val": "20 mm",
                "proposed_val": "16 mm",
                "engineering_reasoning": "Fantasía trasera."
            },
            {
                "component": "Rear Toe-in",
                "current_val": "2.0 mm",
                "proposed_val": "-1.0 mm",
                "engineering_reasoning": "Probar toe-out trasero."
            },
            {
                "component": "Rear Wing Angle",
                "current_val": "10 deg",
                "proposed_val": "12 deg",
                "engineering_reasoning": "Angulo intermedio inexistente."
            },
            {
                "component": "Cold Tire Pressure",
                "current_val": "27.0 psi",
                "proposed_val": "25.5 psi",
                "engineering_reasoning": "Bajar frio respetando minimo legal 172 kPa (25.0 psi)."
            }
        ]
    })JSON";

    const auto res = rb::ai::ParseAndValidateAiSetupJson(llmJson);
    REQUIRE(res.has_value());
    const auto& validated = res.value();

    REQUIRE(validated.acceptedProposals.size() == 2);
    REQUIRE(validated.acceptedProposals[0].component == "Front ARB");
    REQUIRE(validated.acceptedProposals[1].component == "Cold Tire Pressure");
    REQUIRE(validated.rejectedProposals.size() == 4);
}

TEST_CASE("LlmAdvisor parses local Ollama loopback response and applies guardrail", "[phase4][ai][ollama]") {
    const std::string ollamaEnvelope = R"JSON({
        "model": "qwen2.5:7b",
        "message": {
            "role": "assistant",
            "content": "{\"summary\":\"Balance estable\",\"driver_advice\":\"Manten 10% trail-braking.\",\"proposals\":[{\"component\":\"Rear Wing Angle\",\"current_val\":\"10 deg\",\"proposed_val\":\"15 deg\",\"engineering_reasoning\":\"Mas carga trasera.\"},{\"component\":\"Brake Pressure Bias\",\"current_val\":\"50%\",\"proposed_val\":\"52%\",\"engineering_reasoning\":\"Invalido\"}]}"
        },
        "done": true
    })JSON";

    LoopbackHttpTestServer server(ollamaEnvelope, 0);

    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps);
    const auto rec = src.GenerateRecording();
    const auto report = rb::DiagnoseGr86Setup(rec);

    rb::ai::AiQueryRequest req{};
    req.userQuestion = "Analiza la tanda";
    req.recording = rec;
    req.setupReport = report;
    req.config.provider = rb::ai::LlmProvider::OllamaLocal;
    req.config.ollamaEndpoint = server.Url();
    req.config.timeoutMs = 3000;

    const auto res = rb::ai::LlmAdvisor::ExecuteQuerySync(req);
    REQUIRE(res.success);
    REQUIRE_FALSE(res.usedDeterministicFallback);
    REQUIRE(res.response.acceptedProposals.size() == 1);
    REQUIRE(res.response.acceptedProposals[0].component == "Rear Wing Angle");
    REQUIRE(res.response.rejectedProposals.size() == 1);
}

TEST_CASE("LlmAdvisor falls back to Level 1 deterministic diagnostics on HTTP timeout", "[phase4][ai][timeout]") {
    LoopbackHttpTestServer slowServer(R"({"message":{"content":"{}"}})", 2500);

    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::EnduranceStint12Laps);
    const auto rec = src.GenerateRecording();
    const auto report = rb::DiagnoseGr86Setup(rec);

    rb::ai::AiQueryRequest req{};
    req.userQuestion = "Resumen rapido";
    req.recording = rec;
    req.setupReport = report;
    req.config.provider = rb::ai::LlmProvider::OllamaLocal;
    req.config.ollamaEndpoint = slowServer.Url();
    req.config.timeoutMs = 300; // Shorter than server delay (2500ms)

    const auto t0 = std::chrono::steady_clock::now();
    const auto res = rb::ai::LlmAdvisor::ExecuteQuerySync(req);
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();

    REQUIRE(res.success);
    REQUIRE(res.usedDeterministicFallback);
    REQUIRE(elapsedMs < 1500);
    REQUIRE_FALSE(res.response.acceptedProposals.empty());
}

TEST_CASE("LlmAdvisor builds rich systemic engineering dossier across all 6 garage sections and 3 math channels", "[phase4][ai][dossier]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    const auto report = rb::DiagnoseGr86Setup(rec);

    rb::ai::AiQueryRequest req{};
    req.userQuestion = "Analiza integralmente el balance del auto y propone Paso 1 vs Paso 2.";
    req.recording = rec;
    req.setupReport = report;

    const std::string dossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(req);
    REQUIRE(dossier.find("6 SECCIONES DEL GARAJE") != std::string::npos);
    REQUIRE(dossier.find("[FRONT]") != std::string::npos);
    REQUIRE(dossier.find("[IN-CAR DIALS]") != std::string::npos);
    REQUIRE(dossier.find("[FRONT CORNERS]") != std::string::npos);
    REQUIRE(dossier.find("[REAR CORNERS]") != std::string::npos);
    REQUIRE(dossier.find("[REAR]") != std::string::npos);
    REQUIRE(dossier.find("Vehicle Slip Angle Beta") != std::string::npos);
    REQUIRE(dossier.find("Gradiente Ackermann") != std::string::npos);
    REQUIRE(dossier.find("Thermal Degradation Rate") != std::string::npos);
    REQUIRE(dossier.find("% RSD Delantero") != std::string::npos);
    REQUIRE(dossier.find("T_I-T_O") != std::string::npos);
}

TEST_CASE("AI JSON parser tolerates reasoning tags, Spanish keys, nested objects and numeric values", "[phase4][ai][guardrail]") {
    const std::string ollamaVariantJson = R"JSON(<think>Analizando telemetria de Hockenheimring...</think>
```json
{
    "resumen": {
        "balance": "Subviraje leve en entrada y apoyo.",
        "neumaticos": "Delanteros en ventana optima."
    },
    "consejo_piloto": ["Libera freno mas progresivo hacia el vertice", "Evita 100% de ABS"],
    "propuestas": [
        {
            "componente": "Rear Wing Angle",
            "valor_actual": 10,
            "valor_propuesto": 15,
            "justificacion": "Mayor estabilidad en curva rapida."
        }
    ]
}
```)JSON";

    const auto res = rb::ai::ParseAndValidateAiSetupJson(ollamaVariantJson);
    REQUIRE(res.has_value());
    REQUIRE(res.value().summary.find("Subviraje leve") != std::string::npos);
    REQUIRE(res.value().driverAdvice.find("ABS") != std::string::npos);
    REQUIRE(res.value().acceptedProposals.size() == 1);
    REQUIRE(res.value().acceptedProposals[0].component == "Rear Wing Angle");
    REQUIRE(res.value().acceptedProposals[0].proposedValue == "15");
}

TEST_CASE("SessionInfo parser converts Latin-1 track names like Hockenheimring Baden-Wuerttemberg to valid UTF-8", "[phase4][ai][utf8]") {
    std::string yaml = "WeekendInfo:\n  TrackID: 398\n  TrackDisplayName: Hockenheimring Baden-W";
    yaml.push_back(static_cast<char>(0xFC)); // Latin-1 'ü'
    yaml += "rttemberg\n  TrackLength: 4.57 km\n";

    const auto meta = rb::ParseSessionInfoYaml(yaml);
    REQUIRE(meta.has_value());
    // UTF-8 sequence for 'ü' is 0xC3 0xBC
    REQUIRE(meta.value().track.trackName == "Hockenheimring Baden-W\xC3\xBCrttemberg");
}

TEST_CASE("LlmAdvisor dossier, fallback, and SetupGuardrail produce English output when requested", "[phase4][ai][i18n]") {
    rb::ai::AiQueryRequest req{};
    req.language = rb::AppLanguage::English;
    req.userQuestion = "Summarize main setup changes for turn entry.";
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::FrontBumpstopContactLap, 191, 3660.0f);
    req.recording = src.GenerateRecording();
    req.lapAnalysis.hasValidData = true;
    req.lapAnalysis.trailBrakingOverlapPct = 14.0f;
    req.setupReport.hasAnalyzedLap = true;
    req.setupReport.analyzedLapNumber = 1;
    req.setupReport.systemic.frontRollStiffnessShareCurrentPct = 58.0f;
    req.setupReport.systemic.frontRollStiffnessShareProposedPct = 55.0f;

    const std::string dossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(req);
    REQUIRE(dossier.find("6 GARAGE SECTIONS") != std::string::npos);
    REQUIRE(dossier.find("Ackermann Gradient Front vs Rear") != std::string::npos);
    REQUIRE(dossier.find("Front % RSD") != std::string::npos);

    const auto fallback = rb::ai::LlmAdvisor::BuildDeterministicFallback(req, "timeout");
    REQUIRE(fallback.usedDeterministicFallback);
    REQUIRE(fallback.statusNote == "timeout");
    REQUIRE(fallback.response.summary.find("Level-1 Deterministic") != std::string::npos);
    REQUIRE(fallback.response.driverAdvice.find("Hold threshold braking") != std::string::npos);

    const std::string badJson =
        R"({"summary":"Ok","driver_advice":"Modulate brake","proposals":[{"component":"Brake Bias","current_value":"50.0%","proposed_value":"54.0%","engineering_reasoning":"Move bias forward"}]})";
    const auto guarded = rb::ai::ParseAndValidateAiSetupJson(badJson, rb::AppLanguage::English);
    REQUIRE(guarded.has_value());
    REQUIRE(guarded.value().acceptedProposals.empty());
    REQUIRE(guarded.value().rejectedProposals.size() == 1);
    REQUIRE(guarded.value().rejectedProposals[0].find("Blocked by GR86 guardrail") != std::string::npos);
}

TEST_CASE("LlmAdvisor parses Anthropic Claude, OpenAI, and OpenRouter loopback responses with GR86 guardrail",
          "[phase4][ai][cloud]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps);
    const auto rec = src.GenerateRecording();
    const auto report = rb::DiagnoseGr86Setup(rec);

    // 1. Anthropic Claude Messages API envelope: content[0].text
    {
        const std::string claudeEnvelope = R"JSON({
            "id": "msg_test",
            "type": "message",
            "role": "assistant",
            "content": [
                {
                    "type": "text",
                    "text": "{\"summary\":\"Claude diagnosis\",\"driver_advice\":\"Trail brake deeper into apex.\",\"proposals\":[{\"component\":\"Front ARB\",\"current_val\":\"Stiff 2\",\"proposed_val\":\"Soft 3\",\"engineering_reasoning\":\"Reduce entry understeer.\"},{\"component\":\"Brake Bias\",\"current_val\":\"50%\",\"proposed_val\":\"53%\",\"engineering_reasoning\":\"Illegal\"}]}"
                }
            ]
        })JSON";
        LoopbackHttpTestServer server(claudeEnvelope, 0);

        rb::ai::AiQueryRequest req{};
        req.userQuestion = "Check entry understeer";
        req.recording = rec;
        req.setupReport = report;
        req.config.provider = rb::ai::LlmProvider::AnthropicClaude;
        req.config.claudeEndpoint = server.Url();
        req.config.claudeApiKey = "sk-ant-test-key";
        req.config.timeoutMs = 3000;

        const auto res = rb::ai::LlmAdvisor::ExecuteQuerySync(req);
        REQUIRE(res.success);
        REQUIRE_FALSE(res.usedDeterministicFallback);
        REQUIRE(res.response.summary == "Claude diagnosis");
        REQUIRE(res.response.acceptedProposals.size() == 1);
        REQUIRE(res.response.acceptedProposals[0].component == "Front ARB");
        REQUIRE(res.response.rejectedProposals.size() == 1);
    }

    // 2. OpenAI & OpenRouter Chat Completions envelope: choices[0].message.content
    for (const auto provider : {rb::ai::LlmProvider::OpenAI, rb::ai::LlmProvider::OpenRouter}) {
        const std::string openAiEnvelope = R"JSON({
            "id": "chatcmpl_test",
            "choices": [
                {
                    "index": 0,
                    "message": {
                        "role": "assistant",
                        "content": "{\"summary\":\"OpenAI-compat diagnosis\",\"driver_advice\":\"Avoid 100% brake ABS cut.\",\"proposals\":[{\"component\":\"Rear Wing Angle\",\"current_val\":\"10 deg\",\"proposed_val\":\"15 deg\",\"engineering_reasoning\":\"Stabilize fast corners.\"}]}"
                    }
                }
            ]
        })JSON";
        LoopbackHttpTestServer server(openAiEnvelope, 0);

        rb::ai::AiQueryRequest req{};
        req.userQuestion = "Check rear stability";
        req.recording = rec;
        req.setupReport = report;
        req.config.provider = provider;
        if (provider == rb::ai::LlmProvider::OpenAI) {
            req.config.openaiEndpoint = server.Url();
            req.config.openaiApiKey = "sk-openai-test-key";
        } else {
            req.config.openrouterEndpoint = server.Url();
            req.config.openrouterApiKey = "sk-or-test-key";
        }
        req.config.timeoutMs = 3000;

        const auto res = rb::ai::LlmAdvisor::ExecuteQuerySync(req);
        REQUIRE(res.success);
        REQUIRE_FALSE(res.usedDeterministicFallback);
        REQUIRE(res.response.summary == "OpenAI-compat diagnosis");
        REQUIRE(res.response.acceptedProposals.size() == 1);
        REQUIRE(res.response.acceptedProposals[0].component == "Rear Wing Angle");
        REQUIRE(res.response.rejectedProposals.empty());
    }

    // 3. AppSettings JSON roundtrip for all new AI providers
    {
        const auto tmpPath = std::filesystem::temp_directory_path() / "rb_test_ai_providers_settings.json";
        rb::AppSettings saved{};
        saved.aiProviderIndex = 4; // OpenRouter
        saved.claudeApiKey = "sk-ant-roundtrip";
        saved.claudeModel = "claude-sonnet-4-20250514";
        saved.claudeTimeoutSec = 55;
        saved.openaiApiKey = "sk-openai-roundtrip";
        saved.openaiModel = "gpt-4o";
        saved.openaiTimeoutSec = 42;
        saved.openrouterApiKey = "sk-or-roundtrip";
        saved.openrouterModel = "anthropic/claude-sonnet-4";
        saved.openrouterTimeoutSec = 60;

        REQUIRE(rb::SaveAppSettingsFile(tmpPath, saved).has_value());
        const auto loadedRes = rb::LoadAppSettingsFile(tmpPath);
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        REQUIRE(loadedRes.has_value());
        const rb::AppSettings& loaded = loadedRes.value();

        REQUIRE(loaded.aiProviderIndex == 4);
        REQUIRE(loaded.claudeApiKey == "sk-ant-roundtrip");
        REQUIRE(loaded.claudeModel == "claude-sonnet-4-20250514");
        REQUIRE(loaded.claudeTimeoutSec == 55);
        REQUIRE(loaded.openaiApiKey == "sk-openai-roundtrip");
        REQUIRE(loaded.openaiModel == "gpt-4o");
        REQUIRE(loaded.openaiTimeoutSec == 42);
        REQUIRE(loaded.openrouterApiKey == "sk-or-roundtrip");
        REQUIRE(loaded.openrouterModel == "anthropic/claude-sonnet-4");
        REQUIRE(loaded.openrouterTimeoutSec == 60);
    }
}

TEST_CASE("LlmAdvisor dossier includes session records, corner segments, and query-aware deep dives",
          "[phase4][ai][dossier][flexible]") {
    rb::test_fixtures::TestTelemetryFixtureSource src(rb::test_fixtures::FixtureProfile::QualifyingStint3Laps, 191, 3660.0f);
    const auto rec = src.GenerateRecording();
    const auto report = rb::DiagnoseGr86Setup(rec);

    rb::CornerSegmentMetrics c1{};
    c1.cornerNumber = 1;
    c1.isRightTurn = true;
    c1.startDistMeters = 210.0f;
    c1.endDistMeters = 390.0f;
    c1.entrySpeedKmh = 175.0f;
    c1.minApexSpeedKmh = 84.0f;
    c1.peakBrakePct = 92.0f;
    c1.peakAbsCutPct = 28.0f;
    c1.peakLatG = 1.24f;
    c1.meanUndersteerDeg = 1.3f;

    rb::ai::AiQueryRequest req{};
    req.recording = rec;
    req.setupReport = report;
    req.cornerSegments = {c1};
    req.historicalTrackRecordSec = 91.425f;
    req.activeGhostLapSec = 91.425f;
    req.activeGhostOrigin = "Record Historico DB";

    // 1. Lap record query includes Section 0 exact times & historical DB record
    req.userQuestion = "Cual es mi record de vuelta en este circuito?";
    const std::string recDossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(req);
    REQUIRE(recDossier.find("0. RECORDS DE SESION Y CIRCUITO") != std::string::npos);
    REQUIRE(recDossier.find("01:31.425") != std::string::npos);
    REQUIRE(recDossier.find("2B. TELEMETRIA CURVA POR CURVA") != std::string::npos);
    REQUIRE(recDossier.find("C1 (Der, 210-390m)") != std::string::npos);
    REQUIRE(recDossier.find("DETALLE BAJO DEMANDA - FRENADA") == std::string::npos);

    // 2. Braking query triggers on-demand braking deep-dive
    req.userQuestion = "Ves algun problema en mi frenada o ABS?";
    const std::string brakeDossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(req);
    REQUIRE(brakeDossier.find("DETALLE BAJO DEMANDA - FRENADA Y ABS") != std::string::npos);

    // 3. Suspension query triggers on-demand suspension deep-dive
    req.userQuestion = "Ves problemas con mi suspension o topes?";
    const std::string suspDossier = rb::ai::LlmAdvisor::BuildSystemicEngineeringDossier(req);
    REQUIRE(suspDossier.find("DETALLE BAJO DEMANDA - SUSPENSION Y PLATAFORMA") != std::string::npos);

    // 4. Conversational JSON reply with empty proposals and empty driver_advice is valid
    const std::string recordReply =
        R"({"summary":"Tu mejor vuelta limpia en esta tanda fue la V2 en 01:32.100, y tu record historico guardado en este circuito es 01:31.425.","driver_advice":"","proposals":[]})";
    const auto parsed = rb::ai::ParseAndValidateAiSetupJson(recordReply, rb::AppLanguage::Spanish);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed.value().summary.find("01:31.425") != std::string::npos);
    REQUIRE(parsed.value().driverAdvice.empty());
    REQUIRE(parsed.value().acceptedProposals.empty());
}
