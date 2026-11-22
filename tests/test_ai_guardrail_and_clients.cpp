#include "ai/llm_advisor.hpp"
#include "ai/setup_guardrail.hpp"
#include "core/session_info_parser.hpp"
#include "core/telemetry_source.hpp"

#include <catch2/catch_test_macros.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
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
                "current_val": "25.0 psi",
                "proposed_val": "24.2 psi",
                "engineering_reasoning": "Objetivo 30.0 psi en caliente."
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

    rb::SyntheticGr86Source src(rb::SyntheticScenario::QualifyingStint3Laps);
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

    rb::SyntheticGr86Source src(rb::SyntheticScenario::EnduranceStint12Laps);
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
    rb::SyntheticGr86Source src(rb::SyntheticScenario::QualifyingStint3Laps, 191, 3660.0f);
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
