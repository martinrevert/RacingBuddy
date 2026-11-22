#include "ai/llm_advisor.hpp"
#include "core/logger.hpp"
#include "core/session_info_parser.hpp"

#include <windows.h>
#include <winhttp.h>
#include <simdjson.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace rb::ai {
namespace {

struct ParsedHttpUrl {
    bool isHttps = false;
    std::wstring host;
    INTERNET_PORT port = 80;
    std::wstring path;
    bool valid = false;
};

[[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return L"";
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return L"";
    std::wstring wide(static_cast<std::size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

[[nodiscard]] ParsedHttpUrl ParseUrl(std::string_view url) {
    ParsedHttpUrl out{};
    const std::wstring wurl = Utf8ToWide(url);
    if (wurl.empty()) return out;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[1024]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 1024;

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        return out;
    }

    out.isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    out.host = std::wstring(uc.lpszHostName, uc.dwHostNameLength);
    out.port = uc.nPort;
    out.path = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (out.path.empty()) out.path = L"/";
    out.valid = true;
    return out;
}

[[nodiscard]] std::string JsonEscape(std::string_view sv) {
    std::string out;
    out.reserve(sv.size() + 32);
    std::size_t i = 0;
    while (i < sv.size()) {
        const auto c = static_cast<unsigned char>(sv[i]);
        switch (c) {
            case '"':  out += "\\\""; ++i; continue;
            case '\\': out += "\\\\"; ++i; continue;
            case '\b': out += "\\b";  ++i; continue;
            case '\f': out += "\\f";  ++i; continue;
            case '\n': out += "\\n";  ++i; continue;
            case '\r': out += "\\r";  ++i; continue;
            case '\t': out += "\\t";  ++i; continue;
            default: break;
        }
        if (c < 0x20) {
            char buf[8]{};
            std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
            out += buf;
            ++i;
            continue;
        }
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        // Preserve valid UTF-8 sequences; convert stray Latin-1 bytes (e.g. iRacing YAML 0xFC) to valid UTF-8
        if ((c & 0xE0) == 0xC0 && i + 1 < sv.size() &&
            (static_cast<unsigned char>(sv[i + 1]) & 0xC0) == 0x80 && c >= 0xC2) {
            out.append(sv.substr(i, 2));
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < sv.size() &&
                   (static_cast<unsigned char>(sv[i + 1]) & 0xC0) == 0x80 &&
                   (static_cast<unsigned char>(sv[i + 2]) & 0xC0) == 0x80) {
            out.append(sv.substr(i, 3));
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < sv.size() &&
                   (static_cast<unsigned char>(sv[i + 1]) & 0xC0) == 0x80 &&
                   (static_cast<unsigned char>(sv[i + 2]) & 0xC0) == 0x80 &&
                   (static_cast<unsigned char>(sv[i + 3]) & 0xC0) == 0x80 && c <= 0xF4) {
            out.append(sv.substr(i, 4));
            i += 4;
        } else {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
            ++i;
        }
    }
    return out;
}

[[nodiscard]] std::string SanitizeLogSnippet(std::string_view text, std::size_t maxLen = 400) {
    std::string out;
    const std::size_t n = std::min(text.size(), maxLen);
    out.reserve(n + 4);
    for (std::size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\r' || c == '\n' || c == '\t') {
            out.push_back(' ');
        } else if (c >= 0x20) {
            out.push_back(static_cast<char>(c));
        }
    }
    if (text.size() > maxLen) out += "...";
    return out;
}

struct HttpResponse {
    bool ok = false;
    bool timedOut = false;
    DWORD statusCode = 0;
    std::string body;
    std::string errorDetail;
};

struct AsyncHttpContext {
    HANDLE stepEvent = nullptr;
    HANDLE closedEvent = nullptr;
    std::atomic<bool> failed{false};
    DWORD asyncError = 0;
    DWORD bytesRead = 0;
};

void CALLBACK WinHttpAsyncCallback(HINTERNET /*hInternet*/,
                                   DWORD_PTR dwContext,
                                   DWORD dwInternetStatus,
                                   LPVOID lpvStatusInformation,
                                   DWORD dwStatusInformationLength) {
    auto* ctx = reinterpret_cast<AsyncHttpContext*>(dwContext);
    if (!ctx) return;

    switch (dwInternetStatus) {
        case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
        case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
            SetEvent(ctx->stepEvent);
            break;
        case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
            ctx->bytesRead = dwStatusInformationLength;
            SetEvent(ctx->stepEvent);
            break;
        case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
            if (lpvStatusInformation && dwStatusInformationLength >= sizeof(WINHTTP_ASYNC_RESULT)) {
                ctx->asyncError = reinterpret_cast<const WINHTTP_ASYNC_RESULT*>(lpvStatusInformation)->dwError;
            }
            ctx->failed.store(true, std::memory_order_release);
            SetEvent(ctx->stepEvent);
            break;
        case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
            SetEvent(ctx->closedEvent);
            break;
        default:
            break;
    }
}

[[nodiscard]] HttpResponse WinHttpPostJson(std::string_view url,
                                           std::string_view jsonBody,
                                           int timeoutMs,
                                           std::wstring_view extraHeaders = L"") {
    HttpResponse resp{};
    const ParsedHttpUrl parsed = ParseUrl(url);
    if (!parsed.valid) {
        resp.errorDetail = "URL invalida";
        return resp;
    }

    const bool isLoopback = (parsed.host == L"127.0.0.1" || parsed.host == L"localhost" || parsed.host == L"::1");
    HINTERNET session = WinHttpOpen(L"RacingBuddy/1.0",
                                    isLoopback ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS,
                                    WINHTTP_FLAG_ASYNC);
    if (!session) {
        resp.errorDetail = "No se pudo inicializar WinHTTP";
        return resp;
    }

    const int clampedTimeout = std::clamp(timeoutMs, 200, 120000);
    WinHttpSetTimeouts(session, clampedTimeout, clampedTimeout, clampedTimeout, clampedTimeout);

    HINTERNET connect = WinHttpConnect(session, parsed.host.c_str(), parsed.port, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        resp.errorDetail = "Error de conexion HTTP";
        return resp;
    }

    const DWORD flags = parsed.isHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"POST", parsed.path.c_str(),
                                           nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        resp.errorDetail = "Error al abrir peticion HTTP";
        return resp;
    }

    AsyncHttpContext ctx{};
    ctx.stepEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ctx.closedEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    WinHttpSetStatusCallback(
        request,
        WinHttpAsyncCallback,
        WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_FLAG_HANDLES,
        0);

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(clampedTimeout);
    auto waitStep = [&]() -> bool {
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (rem <= 0) {
            resp.timedOut = true;
            return false;
        }
        const DWORD waitRes = WaitForSingleObject(ctx.stepEvent, static_cast<DWORD>(rem));
        if (waitRes == WAIT_TIMEOUT) {
            resp.timedOut = true;
            return false;
        }
        return waitRes == WAIT_OBJECT_0 && !ctx.failed.load(std::memory_order_acquire);
    };

    std::wstring headers = L"Content-Type: application/json\r\n";
    if (!extraHeaders.empty()) {
        headers.append(extraHeaders);
    }

    BOOL ok = WinHttpSendRequest(
        request,
        headers.c_str(),
        static_cast<DWORD>(headers.size()),
        const_cast<char*>(jsonBody.data()),
        static_cast<DWORD>(jsonBody.size()),
        static_cast<DWORD>(jsonBody.size()),
        reinterpret_cast<DWORD_PTR>(&ctx));

    if (ok) ok = waitStep();
    if (ok) ok = WinHttpReceiveResponse(request, nullptr) && waitStep();

    if (ok) {
        DWORD statusSize = sizeof(resp.statusCode);
        WinHttpQueryHeaders(request,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX,
                            &resp.statusCode,
                            &statusSize,
                            WINHTTP_NO_HEADER_INDEX);

        char chunk[4096];
        while (true) {
            ctx.bytesRead = 0;
            if (!WinHttpReadData(request, chunk, sizeof(chunk), nullptr) || !waitStep()) {
                ok = FALSE;
                break;
            }
            if (ctx.bytesRead == 0) {
                break;
            }
            resp.body.append(chunk, ctx.bytesRead);
        }
    }

    if (!ok) {
        if (resp.timedOut) {
            resp.errorDetail = "Timeout de " + std::to_string(std::max(1, clampedTimeout / 1000)) + " s superado";
        } else {
            const DWORD err = ctx.asyncError != 0 ? ctx.asyncError : GetLastError();
            resp.errorDetail = "Fallo de red WinHTTP (" + std::to_string(err) + ")";
        }
    }

    WinHttpCloseHandle(request);
    WaitForSingleObject(ctx.closedEvent, 2000);
    CloseHandle(ctx.stepEvent);
    CloseHandle(ctx.closedEvent);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);

    resp.ok = ok && (resp.statusCode >= 200 && resp.statusCode < 300);
    if (ok && !resp.ok) {
        resp.errorDetail = "HTTP " + std::to_string(resp.statusCode);
    }
    return resp;
}

[[nodiscard]] std::string FormatFrontArbForPrompt(gr86::FrontArbSize sz, uint8_t set) {
    if (sz == gr86::FrontArbSize::Disconnected) return "Disconnected";
    return std::string(sz == gr86::FrontArbSize::Stiff ? "Stiff " : "Soft ") + std::to_string(set);
}

[[nodiscard]] std::string FormatRearArbForPrompt(gr86::RearArbSize sz, uint8_t set) {
    if (sz == gr86::RearArbSize::Disconnected) return "Disconnected";
    return "Soft " + std::to_string(set);
}

[[nodiscard]] const char* FormatBrakePadsForPrompt(gr86::BrakePadCompound pads) noexcept {
    switch (pads) {
        case gr86::BrakePadCompound::LowFriction: return "Low Friction";
        case gr86::BrakePadCompound::HighFriction: return "High Friction";
        default: return "Medium Friction";
    }
}

[[nodiscard]] const char* FormatSectionStatusForPrompt(GarageSectionStatus st) noexcept {
    switch (st) {
        case GarageSectionStatus::Optimal: return "OK";
        case GarageSectionStatus::Attention: return "ATENCION";
        case GarageSectionStatus::ActionNeeded: return "AJUSTAR";
    }
    return "OK";
}

[[nodiscard]] std::string BuildEngineeringPrompt(const AiQueryRequest& req) {
    std::ostringstream ss;
    ss << "Eres un Ingeniero de Pista Senior de Toyota GR86 Cup en iRacing (RacingBuddy).\n"
       << "TU OBJETIVO DE VALOR AGREGADO (MAS ALLA DEL MOTOR DETERMINISTA):\n"
       << "- NO repitas textualmente la tabla determinista Nivel 1. Utilizala junto con todo el dossier fisico para aportar razonamiento causal cruzado.\n"
       << "- Explica el auto como un SISTEMA ACOPLADO: conecta como interactuan Barras ARB + Muelles + Perch Offsets/Rake + Bump Rubber + Amortiguadores + Alineacion + Aero + Tecnica del Piloto.\n"
       << "- Identifica compromisos (trade-offs: curva lenta vs curva rapida >125 km/h; pico de clasificacion a 100 C vs durabilidad de carrera <= 100 C).\n"
       << "- Propone un orden practico de prueba en pista (Paso 1 prioritario vs Paso 2 opcional) y ajustes rapidos en cabina (caja negra F8: ABS/TC) si aportan valor.\n\n"
       << "REGLAS MECANICAS INMUTABLES DEL GR86 (MANUAL OFICIAL V2):\n"
       << "- Brake Bias bloqueado en 50.0% (PROHIBIDO sugerir cambiar reparto de frenos).\n"
       << "- Bump Rubber solo en eje delantero. Prohibido Rear Toe-out (< 0 mm).\n"
       << "- Rear Wing solo 5, 10 o 15 deg. Front ARB: Stiff 1-3, Soft 1-3 o Disconnected. Rear ARB: Soft 1-2 o Disconnected.\n"
       << "- Convencion oficial GR86 de amortiguadores: Front/Rear Rebound MAS BAJO (- clics) = mas resistente a expandirse; MAS ALTO (+ clics) = menos resistente a expandirse. Rear Bump MAS ALTO (+ clics) = mayor traccion al acelerar.\n"
       << "- Reglas termicas iRacing: Presion caliente meta 30.0 psi (207 kPa); T_avg ideal 85-105 C (carrera <= 100 C, qualy pico ~100 C); gradiente lineal OMI/IMO con T_M ~= (T_O+T_I)/2 e Interior mas caliente con T_I - T_O <= 7 C.\n"
       << "- Responde UNICAMENTE con un objeto JSON valido y conciso (sin markdown, maximo 6 propuestas): "
       << "{\"summary\":\"resumen en texto plano\",\"driver_advice\":\"consejo de manejo en texto plano\","
       << "\"proposals\":[{\"component\":\"nombre exacto del componente GR86\",\"current_val\":\"valor actual\","
       << "\"proposed_val\":\"valor propuesto\",\"engineering_reasoning\":\"razonamiento breve\"}]}.\n\n"
       << LlmAdvisor::BuildSystemicEngineeringDossier(req)
       << "\nConsulta del Piloto: " << req.userQuestion;
    return ss.str();
}

struct OllamaEnvelope {
    std::string content;
    std::string thinking;
    std::string doneReason;
};

[[nodiscard]] Result<OllamaEnvelope> ExtractOllamaContentJson(std::string_view body) {
    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(body);
        auto doc = parser.iterate(padded);
        simdjson::ondemand::object root;
        if (doc.get_object().get(root) != simdjson::SUCCESS) {
            return ErrorCode::ParseError;
        }

        OllamaEnvelope env{};
        bool foundContent = false;
        for (auto field : root) {
            std::string_view k;
            if (field.unescaped_key().get(k) != simdjson::SUCCESS) continue;
            if (k == "message") {
                simdjson::ondemand::object msgObj;
                if (field.value().get_object().get(msgObj) == simdjson::SUCCESS) {
                    for (auto mf : msgObj) {
                        std::string_view mk;
                        if (mf.unescaped_key().get(mk) != simdjson::SUCCESS) continue;
                        if (mk == "content") {
                            std::string_view sv;
                            if (mf.value().get_string().get(sv) == simdjson::SUCCESS) {
                                env.content = std::string(sv);
                                foundContent = true;
                            }
                        } else if (mk == "thinking") {
                            std::string_view sv;
                            if (mf.value().get_string().get(sv) == simdjson::SUCCESS) {
                                env.thinking = std::string(sv);
                            }
                        }
                    }
                }
            } else if (k == "response") {
                std::string_view sv;
                if (field.value().get_string().get(sv) == simdjson::SUCCESS) {
                    env.content = std::string(sv);
                    foundContent = true;
                }
            } else if (k == "done_reason") {
                std::string_view sv;
                if (field.value().get_string().get(sv) == simdjson::SUCCESS) {
                    env.doneReason = std::string(sv);
                }
            }
        }

        if (foundContent || !env.thinking.empty()) {
            return env;
        }
        return ErrorCode::ParseError;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

[[nodiscard]] Result<std::string> ExtractGeminiContentJson(std::string_view body) {
    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(body);
        auto doc = parser.iterate(padded);
        auto candidates = doc["candidates"].get_array();
        for (auto cand : candidates) {
            auto parts = cand["content"]["parts"].get_array();
            for (auto part : parts) {
                std::string_view text;
                if (part["text"].get_string().get(text) == simdjson::SUCCESS) {
                    return std::string(text);
                }
            }
        }
        return ErrorCode::ParseError;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

} // namespace

LlmAdvisor::LlmAdvisor() {
    worker_ = std::thread(&LlmAdvisor::WorkerLoop, this);
}

LlmAdvisor::~LlmAdvisor() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopRequested_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void LlmAdvisor::SubmitQueryAsync(AiQueryRequest request, CompletionCallback callback) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(PendingJob{std::move(request), std::move(callback)});
    }
    cv_.notify_one();
}

void LlmAdvisor::WorkerLoop() {
    while (true) {
        PendingJob job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopRequested_ || !queue_.empty(); });
            if (stopRequested_ && queue_.empty()) {
                return;
            }
            job = std::move(queue_.front());
            queue_.pop_front();
        }

        AiQueryResult result = ExecuteQuerySync(job.request);
        if (job.callback) {
            job.callback(std::move(result));
        }
    }
}

std::string LlmAdvisor::ResolveGeminiApiKey(const LlmConfig& config) {
    if (!config.geminiApiKey.empty()) {
        return config.geminiApiKey;
    }
    char* envKey = nullptr;
    size_t len = 0;
    if (_dupenv_s(&envKey, &len, "GEMINI_API_KEY") == 0 && envKey != nullptr) {
        std::string key(envKey);
        std::free(envKey);
        return key;
    }
    return "";
}

std::string LlmAdvisor::BuildSystemicEngineeringDossier(const AiQueryRequest& req) {
    std::ostringstream ss;
    const auto& trk = req.recording.metadata.track;
    const auto& cur = req.recording.metadata.setup;
    const auto& prop = req.setupReport.proposedSetup;
    const auto& bal = req.setupReport.balance;
    const auto& sys = req.setupReport.systemic;

    ss << "=== DOSSIER DE INGENIERIA SISTEMICA TOYOTA GR86 ===\n"
       << "Circuito: " << trk.trackName << " (" << trk.trackLengthMeters << " m, Temp Pista "
       << trk.trackTempC << " C, Aire " << trk.airTempC << " C)\n"
       << "Vuelta Analizada: #" << req.setupReport.analyzedLapNumber
       << " | Estado Stint: " << req.setupReport.stint.summaryMessage << "\n\n";

    ss << "1. SETUP ACTUAL COMPLETO (6 SECCIONES DEL GARAJE):\n"
       << "  [FRONT] ARB: " << FormatFrontArbForPrompt(cur.frontArbSize, cur.frontArbSetting)
       << " | Toe-in: " << cur.frontToeInMm << " mm | Bump Rubber: " << cur.frontBumpRubberLengthMm
       << " mm | CrossWeight: " << cur.crossWeightPct << "% | NoseWeight: " << cur.noseWeightPct << "%\n"
       << "  [IN-CAR DIALS] Brake Bias: 50.0% (fijo) | Pads: " << FormatBrakePadsForPrompt(cur.brakePads)
       << " | ABS: " << static_cast<int>(cur.absSetting) << " | TC: " << static_cast<int>(cur.tcSetting) << "\n"
       << "  [FRONT CORNERS] Spring: " << cur.frontSpringRateNmm << " N/mm | Perch Offset: "
       << cur.frontSpringPerchOffsetMm << " mm | Bump: " << static_cast<int>(cur.frontBumpClicks)
       << " clics | Rebound: " << static_cast<int>(cur.frontReboundClicks)
       << " clics | Camber: " << cur.frontCamberDeg << " deg\n"
       << "  [REAR CORNERS] Spring: " << cur.rearSpringRateNmm << " N/mm | Perch Offset: "
       << cur.rearSpringPerchOffsetMm << " mm | Bump: " << static_cast<int>(cur.rearBumpClicks)
       << " clics | Rebound: " << static_cast<int>(cur.rearReboundClicks)
       << " clics | Camber: " << cur.rearCamberDeg << " deg | Rear Toe-in: " << cur.rearToeInMm << " mm\n"
       << "  [REAR] ARB: " << FormatRearArbForPrompt(cur.rearArbSize, cur.rearArbSetting)
       << " | Wing: " << static_cast<int>(cur.rearWingAngle) << " deg | Fuel: " << cur.fuelLevelLiters << " L\n\n";

    ss << "2. TELEMETRIA DINAMICA Y 3 CANALES MATEMATICOS DERIVADOS:\n"
       << "  Balance por Fase: Entrada (Sub " << bal.entryUndersteerPct << "% / Sob " << bal.entryOversteerPct
       << "%), Apoyo (Sub " << bal.midCornerPushPct << "% / Sob " << bal.midCornerLoosePct
       << "%), Salida (Sob " << bal.powerOversteerPct << "% / Sub " << bal.pushOnExitPct
       << "%), Aero >125km/h (Sub " << bal.aeroUndersteerPct << "% / Sob " << bal.aeroRearInstabilityPct << "%)\n"
       << "  Suspension (Histograma): Simetria Baja Vel F " << (bal.frontDamperAsymRatio * 100.0f) << "% / R "
       << (bal.rearDamperAsymRatio * 100.0f) << "% (Meta +/-2.5%) | Baja/Alta Vel F "
       << bal.frontLowSpeedTimePct << "%/" << bal.frontHighSpeedTimePct << "% | R "
       << bal.rearLowSpeedTimePct << "%/" << bal.rearHighSpeedTimePct << "% | Tope Delantero max: "
       << bal.maxFrontBumpstopMm << " mm (" << bal.bumpstopContactPct << "% vuelta)\n"
       << "  Frenos & F8: ABS activo en " << bal.absActivePctOfBraking << "% del frenado | Pedal >80% en "
       << bal.brakeOver80PctOfBraking << "% | Pico Pedal " << bal.maxBrakePct << "% | Decel Max "
       << bal.peakDecelG << " G\n"
       << "  Canal 1 (Vehicle Slip Angle Beta): Beta optimo=" << bal.optimalSlipAngleBetaDeg
       << " deg en Pico G lateral=" << bal.peakLateralGripG << " G | Sobre-deslizamiento=" << bal.overSlipDropoffPct << "%\n"
       << "  Canal 2 (Gradiente Ackermann Front vs Rear, +Sub/-Sob): Entrada=" << bal.meanEntryUndersteerGradDeg
       << " deg | Apoyo=" << bal.meanMidUndersteerGradDeg << " deg | Salida=" << bal.meanExitUndersteerGradDeg << " deg\n"
       << "  Canal 3 (Thermal Degradation Rate dT/dt LF/RF CM con |LatG|>0.5G): Media=" << bal.meanCorneringThermalRateCS
       << " C/s | Pico=" << bal.maxFrontThermalRateCS << " C/s en metro " << bal.thermalHotspotDistMeters
       << " m | Pico Superficie-Carcasa=" << bal.maxFrontSurfaceSpikeC << " C\n"
       << "  Longitudinal Slip Ratio: Frenada=" << (bal.peakBrakingSlipRatio * 100.0f)
       << "% | Traccion=" << (bal.peakTractionSlipRatio * 100.0f) << "%\n\n";

    ss << "3. NEUMATICOS (PRESIONES, VENTANA 85-105C / 100C, GRADIENTE OMI/IMO <= 7C):\n";
    static constexpr const char* kCorners[4] = {"LF(OMI)", "RF(IMO)", "LR(OMI)", "RR(IMO)"};
    for (std::size_t c = 0; c < 4; ++c) {
        const auto& tc = req.setupReport.tires.corners[c];
        ss << "  " << kCorners[c] << ": Frio " << tc.startingColdPsi << " -> Cal " << tc.lastHotPsi
           << " psi (Meta Frio " << tc.recommendedColdPsi << " psi, PicoG " << bal.peakGripHotPressurePsi[c]
           << " psi) | O/M/I=" << tc.tempsOmiC[0] << "/" << tc.tempsOmiC[1] << "/" << tc.tempsOmiC[2]
           << " C | T_avg=" << tc.avgTempC << " C | dTp=" << tc.pressureTempDeltaC
           << " C | T_I-T_O=" << tc.camberTempDeltaC << " C | Lineal=" << (tc.hasSmoothLinearGradient ? "SI" : "NO")
           << " | Desgaste=" << tc.treadRemainingPct[1] << "%\n";
    }

    ss << "\n4. ACOPLAMIENTO SISTEMICO DEL CHASIS:\n"
       << "  % RSD Delantero (Barras+Muelles+Topes): " << sys.frontRollStiffnessShareCurrentPct
       << "% -> " << sys.frontRollStiffnessShareProposedPct << "%\n"
       << "  Rake Estatico: " << sys.staticRakeCurrentMm << " mm -> " << sys.staticRakeProposedMm
       << " mm (Delta " << sys.staticRakeDeltaMm << " mm) | Margen Bumpstop Delantero: "
       << sys.frontBumpstopClearanceCurrentMm << " mm -> " << sys.frontBumpstopClearanceProposedMm << " mm\n";
    for (const auto& ph : sys.phases) {
        if (!ph.phaseName.empty()) {
            ss << "  Fase " << ph.phaseName << ": Barras=" << ph.barsShiftPct
               << "%, Muelles=" << ph.springsShiftPct << "%, Perch/Rake=" << ph.perchRakeShiftPct
               << "%, Tope=" << ph.bumpstopShiftPct << "%, Amort=" << ph.dampersShiftPct
               << "%, Alin/Aero=" << ph.alignmentAeroShiftPct << "% => Neto=" << ph.netCombinedShiftPct << "%";
            if (!ph.coordinationNote.empty()) ss << " [" << ph.coordinationNote << "]";
            ss << "\n";
        }
    }
    for (const auto& note : sys.systemicNotes) {
        ss << "  * Nota Sistemica: " << note << "\n";
    }

    ss << "\n5. AUDITORIA DE LAS 6 SECCIONES DEL GARAJE (QUE FUNCIONA BIEN VS QUE AJUSTAR):\n";
    for (const auto& sec : req.setupReport.sectionAssessments) {
        if (!sec.sectionName.empty()) {
            ss << "  [" << sec.sectionName << " | " << FormatSectionStatusForPrompt(sec.status) << "] "
               << "OK: " << sec.whatWorksWell << " | Ajuste: " << sec.whatNeedsAdjustment << "\n";
        }
    }

    if (!req.recording.laps.empty()) {
        ss << "\n6. EVOLUCION DE VUELTAS EN LA SESION (" << req.recording.laps.size() << " vueltas):\n";
        const std::size_t maxList = std::min<std::size_t>(req.recording.laps.size(), 12);
        for (std::size_t i = 0; i < maxList; ++i) {
            const auto& lap = req.recording.laps[i];
            ss << "  V" << lap.lapNumber << ": " << FormatLapTimeMmSsMs(lap.lapTimeSeconds) << " ("
               << (lap.isOutLap ? "OUTLAP" : (lap.isFirstLaunchLap ? "LARGADA_1_EXCLUIDA" : (lap.isValid ? "LIMPIA" : "INCIDENTE/INCOMPLETA")))
               << ", Fuel " << lap.fuelEndLiters << "L)\n";
        }
    }

    ss << "\n7. LINEA BASE DETERMINISTA NIVEL 1 (JSON): " << req.setupReport.recommendationsJson << "\n";
    ss << "Setup Propuesto Resumen: FrontARB=" << FormatFrontArbForPrompt(prop.frontArbSize, prop.frontArbSetting)
       << ", RearARB=" << FormatRearArbForPrompt(prop.rearArbSize, prop.rearArbSetting)
       << ", FrontSpring=" << prop.frontSpringRateNmm << "N/mm, RearSpring=" << prop.rearSpringRateNmm
       << "N/mm, FrontBumpRubber=" << prop.frontBumpRubberLengthMm << "mm, Wing=" << static_cast<int>(prop.rearWingAngle) << "deg\n";

    if (!req.lapAnalysis.findings.empty()) {
        ss << "\n8. HALLAZGOS DE CONDUCCION Y TELEMETRIA (PILOTO VS CHASIS):\n";
        for (const auto& f : req.lapAnalysis.findings) {
            ss << "  - " << f.title << ": " << f.diagnosis << " | Accion: " << f.recommendation << "\n";
        }
    }
    return ss.str();
}

AiQueryResult LlmAdvisor::BuildDeterministicFallback(const AiQueryRequest& request,
                                                     std::string reason) {
    RB_LOG_WARN("LLM query using deterministic Level 1 fallback: {}", reason);
    AiQueryResult res{};
    res.success = true;
    res.usedDeterministicFallback = true;
    res.providerUsed = request.config.provider;
    res.statusNote = std::move(reason);

    std::ostringstream sum;
    sum << "[Diagnostico Determinista Nivel 1] ";
    if (!request.setupReport.stint.summaryMessage.empty()) {
        sum << request.setupReport.stint.summaryMessage;
    } else {
        sum << "Resumen generado sin conexion LLM.";
    }
    res.response.summary = sum.str();

    if (!request.lapAnalysis.findings.empty()) {
        const auto& top = request.lapAnalysis.findings.front();
        res.response.driverAdvice = top.title + ": " + top.recommendation;
    } else {
        res.response.driverAdvice = "Manten frenada umbral (65-80%) y trail-braking suave hacia el vertice.";
    }

    res.response.acceptedProposals = request.setupReport.proposals;
    return res;
}

AiQueryResult LlmAdvisor::ExecuteQuerySync(const AiQueryRequest& request) {
    const std::string prompt = BuildEngineeringPrompt(request);

    if (request.config.provider == LlmProvider::OllamaLocal) {
        static constexpr const char* kOllamaJsonSchema =
            "{"
            "\"type\":\"object\","
            "\"properties\":{"
                "\"summary\":{\"type\":\"string\"},"
                "\"driver_advice\":{\"type\":\"string\"},"
                "\"proposals\":{"
                    "\"type\":\"array\","
                    "\"items\":{"
                        "\"type\":\"object\","
                        "\"properties\":{"
                            "\"component\":{\"type\":\"string\"},"
                            "\"current_val\":{\"type\":\"string\"},"
                            "\"proposed_val\":{\"type\":\"string\"},"
                            "\"engineering_reasoning\":{\"type\":\"string\"}"
                        "},"
                        "\"required\":[\"component\",\"current_val\",\"proposed_val\",\"engineering_reasoning\"]"
                    "}"
                "}"
            "},"
            "\"required\":[\"summary\",\"driver_advice\",\"proposals\"]"
            "}";

        auto buildOllamaPayload = [&](std::string_view formatField) {
            return std::string("{\"model\":\"") + JsonEscape(request.config.ollamaModel) + "\","
                   "\"stream\":false,"
                   "\"format\":" + std::string(formatField) + ","
                   "\"keep_alive\":\"10m\","
                   "\"options\":{\"temperature\":0.25,\"num_predict\":2048},"
                   "\"messages\":[{\"role\":\"user\",\"content\":\"" + JsonEscape(prompt) + "\"}]}";
        };

        HttpResponse httpResp = WinHttpPostJson(request.config.ollamaEndpoint,
                                                buildOllamaPayload(kOllamaJsonSchema),
                                                request.config.timeoutMs);
        // Backwards-compatibility retry if an older Ollama version rejects JSON Schema in "format"
        if (!httpResp.ok && httpResp.statusCode == 400) {
            RB_LOG_WARN("Ollama rejected structured schema format (HTTP 400); retrying with format='json'");
            httpResp = WinHttpPostJson(request.config.ollamaEndpoint,
                                       buildOllamaPayload("\"json\""),
                                       request.config.timeoutMs);
        }
        if (!httpResp.ok) {
            RB_LOG_ERROR("Ollama HTTP request failed at '{}' (model='{}'): {} {}",
                         request.config.ollamaEndpoint, request.config.ollamaModel,
                         httpResp.errorDetail, SanitizeLogSnippet(httpResp.body, 300));
            return BuildDeterministicFallback(request, "Ollama no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
        }
        RB_LOG_DEBUG("Received Ollama response ({} bytes) for model '{}'", httpResp.body.size(), request.config.ollamaModel);

        const auto envRes = ExtractOllamaContentJson(httpResp.body);
        if (!envRes) {
            RB_LOG_ERROR("Failed to extract Ollama message content (model='{}', body='{}')",
                         request.config.ollamaModel, SanitizeLogSnippet(httpResp.body, 400));
            return BuildDeterministicFallback(request, "Respuesta Ollama malformada -> Fallback Nivel 1");
        }

        const auto& env = envRes.value();
        auto validated = ParseAndValidateAiSetupJson(env.content);
        if (!validated && !env.thinking.empty()) {
            validated = ParseAndValidateAiSetupJson(env.thinking);
        }
        if (!validated) {
            RB_LOG_ERROR("Ollama JSON validation failed (model='{}', done_reason='{}', content_len={}, thinking_len={}, snippet='{}')",
                         request.config.ollamaModel, env.doneReason, env.content.size(), env.thinking.size(),
                         SanitizeLogSnippet(env.content.empty() ? env.thinking : env.content, 500));
            const std::string detail = (env.doneReason == "length")
                ? "JSON de Ollama truncado por limite de tokens -> Fallback Nivel 1"
                : "JSON de Ollama invalido -> Fallback Nivel 1";
            return BuildDeterministicFallback(request, detail);
        }

        AiQueryResult out{};
        out.success = true;
        out.usedDeterministicFallback = false;
        out.providerUsed = LlmProvider::OllamaLocal;
        out.statusNote = "Ollama (" + request.config.ollamaModel + ")";
        out.response = std::move(validated.value());
        return out;
    }

    // Google Gemini API (HTTPS via WinHTTP)
    const std::string apiKey = ResolveGeminiApiKey(request.config);
    if (apiKey.empty()) {
        return BuildDeterministicFallback(request, "Falta GEMINI_API_KEY -> Fallback Nivel 1");
    }

    std::string endpoint = request.config.geminiEndpoint;
    if (!endpoint.empty() && endpoint.back() == '/') endpoint.pop_back();
    const std::string url = endpoint + "/v1beta/models/" + request.config.geminiModel + ":generateContent";

    const std::string payload =
        "{\"contents\":[{\"parts\":[{\"text\":\"" + JsonEscape(prompt) + "\"}]}],"
        "\"generationConfig\":{\"responseMimeType\":\"application/json\",\"temperature\":0.2}}";

    const std::wstring header = L"x-goog-api-key: " + Utf8ToWide(apiKey) + L"\r\n";
    const HttpResponse httpResp = WinHttpPostJson(url, payload, request.config.timeoutMs, header);
    if (!httpResp.ok) {
        const std::string bodySnippet = httpResp.body.size() > 500 ? httpResp.body.substr(0, 500) : httpResp.body;
        RB_LOG_ERROR("Gemini HTTP request failed (model='{}', detail='{}'): {}",
                     request.config.geminiModel, httpResp.errorDetail, bodySnippet);
        return BuildDeterministicFallback(request, "Gemini no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
    }

    const auto contentRes = ExtractGeminiContentJson(httpResp.body);
    if (!contentRes) {
        return BuildDeterministicFallback(request, "Respuesta Gemini malformada -> Fallback Nivel 1");
    }

    auto validated = ParseAndValidateAiSetupJson(contentRes.value());
    if (!validated) {
        return BuildDeterministicFallback(request, "JSON de Gemini invalido -> Fallback Nivel 1");
    }

    AiQueryResult out{};
    out.success = true;
    out.usedDeterministicFallback = false;
    out.providerUsed = LlmProvider::GoogleGemini;
    out.statusNote = "Google Gemini (" + request.config.geminiModel + ")";
    out.response = std::move(validated.value());
    return out;
}

} // namespace rb::ai
