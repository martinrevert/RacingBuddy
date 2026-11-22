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
    out.reserve(sv.size() + 16);
    for (char c : sv) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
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

    const int clampedTimeout = std::clamp(timeoutMs, 200, 10000);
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
            resp.errorDetail = "Timeout de 10 s superado";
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

[[nodiscard]] std::string BuildEngineeringPrompt(const AiQueryRequest& req) {
    std::ostringstream ss;
    ss << "Eres el Ingeniero de Pista de RacingBuddy para Toyota GR86 en iRacing.\n"
       << "REGLAS MECANICAS INMUTABLES DEL GR86:\n"
       << "- Brake Bias bloqueado en 50.0% (PROHIBIDO sugerir cambiar reparto de frenos).\n"
       << "- Bump Rubber solo en eje delantero.\n"
       << "- Rear Wing solo 5, 10 o 15 deg.\n"
       << "- Front ARB: Stiff 1-3, Soft 1-3 o Disconnected. Rear ARB: Soft 1-2 o Disconnected.\n"
       << "- Prohibido Rear Toe-out (< 0 mm). Presion objetivo caliente: 30.0 psi.\n"
       << "- Responde UNICAMENTE con JSON valido: {\"summary\":\"...\",\"driver_advice\":\"...\","
       << "\"proposals\":[{\"component\":\"...\",\"current_val\":\"...\",\"proposed_val\":\"...\",\"engineering_reasoning\":\"...\"}]}.\n\n"
       << "Circuito: " << req.recording.metadata.track.trackName
       << " (" << req.recording.metadata.track.trackLengthMeters << " m, Pista "
       << req.recording.metadata.track.trackTempC << " C)\n"
       << "Estado Tanda: " << req.setupReport.stint.summaryMessage << "\n"
       << "Diagnostico Nivel 1 JSON: " << req.setupReport.recommendationsJson << "\n";

    if (!req.lapAnalysis.findings.empty()) {
        ss << "Hallazgos Piloto/Chasis:\n";
        for (const auto& f : req.lapAnalysis.findings) {
            ss << "- " << f.title << ": " << f.diagnosis << "\n";
        }
    }
    ss << "\nConsulta del Piloto: " << req.userQuestion;
    return ss.str();
}

[[nodiscard]] Result<std::string> ExtractOllamaContentJson(std::string_view body) {
    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(body);
        auto doc = parser.iterate(padded);
        auto msg = doc["message"];
        if (!msg.error()) {
            std::string_view content;
            if (msg["content"].get_string().get(content) == simdjson::SUCCESS) {
                return std::string(content);
            }
        }
        std::string_view rawResp;
        if (doc["response"].get_string().get(rawResp) == simdjson::SUCCESS) {
            return std::string(rawResp);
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
        const std::string payload =
            "{\"model\":\"" + JsonEscape(request.config.ollamaModel) + "\","
            "\"stream\":false,"
            "\"format\":\"json\","
            "\"messages\":[{\"role\":\"user\",\"content\":\"" + JsonEscape(prompt) + "\"}]}";

        const HttpResponse httpResp = WinHttpPostJson(request.config.ollamaEndpoint, payload, request.config.timeoutMs);
        if (!httpResp.ok) {
            RB_LOG_ERROR("Ollama HTTP request failed at '{}': {}", request.config.ollamaEndpoint, httpResp.errorDetail);
            return BuildDeterministicFallback(request, "Ollama no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
        }
        RB_LOG_DEBUG("Received Ollama response ({} bytes) for model '{}'", httpResp.body.size(), request.config.ollamaModel);

        const auto contentRes = ExtractOllamaContentJson(httpResp.body);
        if (!contentRes) {
            return BuildDeterministicFallback(request, "Respuesta Ollama malformada -> Fallback Nivel 1");
        }

        auto validated = ParseAndValidateAiSetupJson(contentRes.value());
        if (!validated) {
            return BuildDeterministicFallback(request, "JSON de Ollama invalido -> Fallback Nivel 1");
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
