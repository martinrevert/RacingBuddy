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
                                           std::wstring_view extraHeaders = L"",
                                           AppLanguage lang = GetActiveLanguage()) {
    HttpResponse resp{};
    const ParsedHttpUrl parsed = ParseUrl(url);
    if (!parsed.valid) {
        resp.errorDetail = Tr(lang, "URL invalida", "Invalid URL");
        return resp;
    }

    const bool isLoopback = (parsed.host == L"127.0.0.1" || parsed.host == L"localhost" || parsed.host == L"::1");
    HINTERNET session = WinHttpOpen(L"RacingBuddy/1.0",
                                    isLoopback ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS,
                                    WINHTTP_FLAG_ASYNC);
    if (!session) {
        resp.errorDetail = Tr(lang, "No se pudo inicializar WinHTTP", "Failed to initialize WinHTTP");
        return resp;
    }

    const int clampedTimeout = std::clamp(timeoutMs, 200, 120000);
    WinHttpSetTimeouts(session, clampedTimeout, clampedTimeout, clampedTimeout, clampedTimeout);

    HINTERNET connect = WinHttpConnect(session, parsed.host.c_str(), parsed.port, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        resp.errorDetail = Tr(lang, "Error de conexion HTTP", "HTTP connection error");
        return resp;
    }

    const DWORD flags = parsed.isHttps ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"POST", parsed.path.c_str(),
                                           nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        resp.errorDetail = Tr(lang, "Error al abrir peticion HTTP", "Failed to open HTTP request");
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
            const std::string secsStr = std::to_string(std::max(1, clampedTimeout / 1000));
            resp.errorDetail = IsEnglish(lang)
                                   ? ("Timeout of " + secsStr + " s exceeded")
                                   : ("Timeout de " + secsStr + " s superado");
        } else {
            const DWORD err = ctx.asyncError != 0 ? ctx.asyncError : GetLastError();
            resp.errorDetail = std::string(Tr(lang, "Fallo de red WinHTTP (", "WinHTTP network error (")) +
                               std::to_string(err) + ")";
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

[[nodiscard]] const char* FormatSectionStatusForPrompt(GarageSectionStatus st, AppLanguage lang) noexcept {
    switch (st) {
        case GarageSectionStatus::Optimal: return "OK";
        case GarageSectionStatus::Attention: return Tr(lang, "ATENCION", "ATTENTION");
        case GarageSectionStatus::ActionNeeded: return Tr(lang, "AJUSTAR", "ADJUST");
    }
    return "OK";
}

struct QueryTopics {
    bool asksLapRecords = false;
    bool asksSuspension = false;
    bool asksBraking = false;
    bool asksTires = false;
    bool asksCorners = false;
};

[[nodiscard]] std::string ToLowerAsciiLocal(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

[[nodiscard]] bool ContainsAnyKeyword(std::string_view lowerText,
                                      std::initializer_list<std::string_view> keys) {
    for (std::string_view k : keys) {
        if (lowerText.find(k) != std::string_view::npos) return true;
    }
    return false;
}

[[nodiscard]] QueryTopics DetectQueryTopics(std::string_view question) {
    const std::string q = ToLowerAsciiLocal(question);
    QueryTopics t{};
    t.asksLapRecords = ContainsAnyKeyword(q, {
        "record", "récord", "vuelta", "tiempo", "mejor", "rapida", "rápida", "ritmo",
        "lap", "best", "fastest", "pace", "stint", "consist", "delta", "pb", "personal"
    });
    t.asksSuspension = ContainsAnyKeyword(q, {
        "suspens", "amortiguador", "damper", "tope", "bumpstop", "bump rubber", "muelle",
        "spring", "altura", "ride height", "rake", "rolido", "roll", "perch", "rebote",
        "rebound", "compresion", "compresión", "barra", "arb", "splitter", "chasis", "chassis"
    });
    t.asksBraking = ContainsAnyKeyword(q, {
        "fren", "brak", "abs", "pedal", "trail", "bloqueo", "lock", "pastilla", "pad", "f8"
    });
    t.asksTires = ContainsAnyKeyword(q, {
        "neumatic", "neumátic", "goma", "llanta", "rueda", "tire", "tyre", "presion",
        "presión", "pressure", "temp", "omi", "imo", "desgaste", "wear", "degrad", "calent", "camber"
    });
    t.asksCorners = ContainsAnyKeyword(q, {
        "curva", "corner", "turn", "vertice", "vértice", "apex", "sector", "entrada", "salida", "apoyo"
    });
    return t;
}

[[nodiscard]] std::string BuildEngineeringPrompt(const AiQueryRequest& req) {
    std::ostringstream ss;
    if (IsEnglish(req.language)) {
        ss << "You are a Senior Race Engineer for Toyota GR86 Cup in iRacing (RacingBuddy).\n"
           << "CONVERSATION & ANSWERING RULES (HIGHEST PRIORITY):\n"
           << "- FIRST and FOREMOST, answer the driver's exact question naturally, directly, and conversationally in 'summary', grounded in the exact numbers from the telemetry dossier below.\n"
           << "- Do NOT dump a mechanical Level-1 summary or unrelated setup checklist when the driver asks a specific question (e.g., lap record, braking check, suspension check, corner analysis, tire wear).\n"
           << "- If the driver asks whether there are problems in a specific area (e.g. suspension, braking, tires), evaluate THAT area honestly using the telemetry numbers (say clearly if it looks healthy or cite the exact metrics/corners where an issue exists).\n"
           << "- If the driver asks about lap records, best lap, pace, or stint progression, report the exact lap times and lap numbers from Section 0 / Section 6 (and explicitly note if no telemetry is loaded yet).\n"
           << "- Only include 'proposals' if the driver asked for setup changes OR if the telemetry reveals a real mechanical issue directly relevant to their question; otherwise return \"proposals\": [].\n"
           << "- Only include 'driver_advice' if technique coaching is relevant to their question; otherwise return \"driver_advice\": \"\".\n"
           << "- Never merely copy the Level-1 table verbatim; when giving setup guidance, explain the coupled chassis cause-and-effect (ARBs + Springs + Perch/Rake + Bump Rubber + Dampers + Alignment + Aero + Driver).\n";
        if (req.isVoiceRadio) {
            ss << "- PIT-RADIO VOICE MODE: Keep 'summary' to 2-3 natural, direct spoken sentences (under ~300 characters) suitable for live audio playback. Avoid lists or dense formatting.\n";
        }
        ss << "\nIMMUTABLE GR86 MECHANICAL RULES (OFFICIAL MANUAL V2):\n"
           << "- Brake Bias is locked at 50.0% (FORBIDDEN to suggest changing brake balance).\n"
           << "- Bump Rubber applies to the FRONT axle only. Rear Camber is not adjustable. Rear Toe-out (< 0 mm) is forbidden.\n"
           << "- Rear Wing only accepts 5, 10, or 15 deg. Front ARB: Stiff 1-3, Soft 1-3, or Disconnected. Rear ARB: Soft 1-2 or Disconnected.\n"
           << "- Ride Height & Spring Perch Offset limits (Front & Rear): minimum legal static Ride Height is 111.0 mm (4.37 in) Front and 114.0 mm (4.49 in) Rear; mechanical Spring Perch Offset bounds are 70-125 mm Front and 65-125 mm Rear (decreasing perch offset raises ride height; increasing lowers it). Adding negative Front Camber lowers static Front Ride Height (~0.7 mm per -0.2 deg): NEVER recommend more negative Front Camber without checking that Front Ride Height stays >= 111.0 mm (pair a lower Front Spring Perch Offset L+R if headroom exists, or do not recommend more camber if perch is near 70 mm).\n"
           << "- Official GR86 damper convention: LOWER Front/Rear Rebound (- clicks) = more resistant to extension; HIGHER (+ clicks) = less resistant to extension. HIGHER Rear Bump (+ clicks) = stronger corner-exit traction.\n"
           << "- Empirical iRacing tire rules: NEVER assume an arbitrary fixed target (such as 207 kPa / 30 psi). Use the calibrated .ibt sweep target if active; otherwise optimize for a flat OMI/IMO crown (T_M ~= (T_O+T_I)/2) and warmer inner edge with T_I - T_O <= 7 C, never below 172 kPa (25.0 psi) cold.\n"
           << "- Respond in clear ENGLISH for all human-readable text ('summary', 'driver_advice', 'engineering_reasoning'), keeping canonical GR86 component names in 'component'.\n"
           << "- Reply ONLY with a single valid JSON object (no markdown fences, max 6 proposals): "
           << "{\"summary\":\"direct natural answer to the driver's question\",\"driver_advice\":\"optional concise technique advice or empty string\","
           << "\"proposals\":[{\"component\":\"exact GR86 component name\",\"current_val\":\"current value\","
           << "\"proposed_val\":\"proposed value\",\"engineering_reasoning\":\"brief reasoning\"}]}.\n\n"
           << "DRIVER QUESTION: " << req.userQuestion << "\n\n";
        if (!req.conversationHistory.empty()) {
            ss << "RECENT CONVERSATION CONTEXT:\n";
            for (const auto& [q, a] : req.conversationHistory) {
                ss << "  Driver: " << q << "\n  Engineer: " << a << "\n";
            }
            ss << "\n";
        }
        ss << LlmAdvisor::BuildSystemicEngineeringDossier(req);
        return ss.str();
    }

    ss << "Eres un Ingeniero de Pista Senior de Toyota GR86 Cup en iRacing (RacingBuddy).\n"
       << "REGLAS DE CONVERSACION Y RESPUESTA (MAXIMA PRIORIDAD):\n"
       << "- ANTE TODO, responde de forma directa, natural y conversacional a la pregunta exacta del piloto en 'summary', apoyandote en los numeros reales del dossier de telemetria.\n"
       << "- NO repitas mecanicamente el resumen determinista Nivel 1 ni vuelques una lista generica de setup si el piloto hizo una pregunta puntual (ej. record de vuelta, revision de frenada, revision de suspension, analisis de una curva o desgaste).\n"
       << "- Si el piloto pregunta si ves problemas en un area concreta (ej. suspension, frenada, neumaticos), evalua ESA area con honestidad usando los datos reales (di claramente si esta bien o cita exactamente las metricas/curvas/metros donde hay un problema).\n"
       << "- Si el piloto pregunta por su record de vuelta, mejor vuelta, ritmo o evolucion de tanda, informa los tiempos exactos y numeros de vuelta de la Seccion 0 / Seccion 6 (y aclara si todavia no hay telemetria cargada).\n"
       << "- Incluye 'proposals' SOLO si el piloto pidio cambios de setup O si la telemetria muestra un problema mecanico real ligado a su pregunta; de lo contrario devuelve \"proposals\": [].\n"
       << "- Incluye 'driver_advice' SOLO si aporta un consejo tecnico relevante a la pregunta; si no aplica (ej. consulta de record de vuelta), devuelve \"driver_advice\": \"\".\n"
       << "- Nunca copies literalmente la tabla Nivel 1; cuando propongas ajustes, explica la causa-efecto del chasis acoplado (Barras ARB + Muelles + Perch/Rake + Bump Rubber + Amortiguadores + Alineacion + Aero + Tecnica).\n";
    if (req.isVoiceRadio) {
        ss << "- MODO RADIO POR VOZ (PTT): Responde en 'summary' en 2 o 3 frases naturales, claras y directas para escuchar por radio (maximo ~300 caracteres). Sin listas ni formato denso.\n";
    }
    ss << "\nREGLAS MECANICAS INMUTABLES DEL GR86 (MANUAL OFICIAL V2):\n"
       << "- Brake Bias bloqueado en 50.0% (PROHIBIDO sugerir cambiar reparto de frenos).\n"
       << "- Bump Rubber solo en eje delantero. Rear Camber no es ajustable. Prohibido Rear Toe-out (< 0 mm).\n"
       << "- Rear Wing solo 5, 10 o 15 deg. Front ARB: Stiff 1-3, Soft 1-3 o Disconnected. Rear ARB: Soft 1-2 o Disconnected.\n"
       << "- Limites de Altura y Spring Perch Offset (Delantero y Trasero): la altura estatica minima legal en iRacing es 111.0 mm (4.37 in) delante y 114.0 mm (4.49 in) detras; rango mecanico de Spring Perch Offset: 70-125 mm delante y 65-125 mm detras (bajar perch offset sube la altura; subirlo la baja). Sumar caida negativa delantera baja la altura delantera (~0.7 mm por cada -0.2 deg): NUNCA recomiendes mas Front Camber negativo sin comprobar que la altura delantera quede >= 111.0 mm (acompana con menor Front Spring Perch Offset L+R si hay margen, o no recomiendes mas caida si el perch ya esta cerca de 70 mm).\n"
       << "- Convencion oficial GR86 de amortiguadores: Front/Rear Rebound MAS BAJO (- clics) = mas resistente a expandirse; MAS ALTO (+ clics) = menos resistente a expandirse. Rear Bump MAS ALTO (+ clics) = mayor traccion al acelerar.\n"
       << "- Reglas termicas empiricas iRacing: NO asumas una presion fija arbitraria (como 207 kPa / 30 psi). Usa la meta calibrada por barrido .ibt si existe; si no, optimiza por corona plana OMI/IMO (T_M ~= (T_O+T_I)/2) e Interior mas caliente con T_I - T_O <= 7 C, nunca por debajo de 172 kPa (25.0 psi) en frio.\n"
       << "- Responde en ESPAÑOL para todos los textos legibles ('summary', 'driver_advice', 'engineering_reasoning'), manteniendo los nombres canonicos del componente en 'component'.\n"
       << "- Responde UNICAMENTE con un objeto JSON valido (sin markdown, maximo 6 propuestas): "
       << "{\"summary\":\"respuesta directa y natural a la consulta del piloto\",\"driver_advice\":\"consejo tecnico breve opcional o cadena vacia\","
       << "\"proposals\":[{\"component\":\"nombre exacto del componente GR86\",\"current_val\":\"valor actual\","
       << "\"proposed_val\":\"valor propuesto\",\"engineering_reasoning\":\"razonamiento breve\"}]}.\n\n"
       << "CONSULTA DEL PILOTO: " << req.userQuestion << "\n\n";
    if (!req.conversationHistory.empty()) {
        ss << "HISTORIAL RECIENTE DE CONVERSACION:\n";
        for (const auto& [q, a] : req.conversationHistory) {
            ss << "  Piloto: " << q << "\n  Ingeniero: " << a << "\n";
        }
        ss << "\n";
    }
    ss << LlmAdvisor::BuildSystemicEngineeringDossier(req);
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

[[nodiscard]] Result<std::string> ExtractOpenAiCompatibleContentJson(std::string_view body) {
    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(body);
        auto doc = parser.iterate(padded);
        auto choices = doc["choices"].get_array();
        for (auto ch : choices) {
            std::string_view text;
            if (ch["message"]["content"].get_string().get(text) == simdjson::SUCCESS) {
                return std::string(text);
            }
        }
        return ErrorCode::ParseError;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

[[nodiscard]] Result<std::string> ExtractClaudeContentJson(std::string_view body) {
    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(body);
        auto doc = parser.iterate(padded);
        auto blocks = doc["content"].get_array();
        for (auto blk : blocks) {
            std::string_view text;
            if (blk["text"].get_string().get(text) == simdjson::SUCCESS) {
                return std::string(text);
            }
        }
        return ErrorCode::ParseError;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

[[nodiscard]] std::string ResolveEnvKey(const std::string& explicitKey, const char* envName) {
    if (!explicitKey.empty()) {
        return explicitKey;
    }
    char* envKey = nullptr;
    size_t len = 0;
    if (_dupenv_s(&envKey, &len, envName) == 0 && envKey != nullptr) {
        std::string key(envKey);
        std::free(envKey);
        return key;
    }
    return "";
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
    return ResolveEnvKey(config.geminiApiKey, "GEMINI_API_KEY");
}

std::string LlmAdvisor::ResolveClaudeApiKey(const LlmConfig& config) {
    return ResolveEnvKey(config.claudeApiKey, "ANTHROPIC_API_KEY");
}

std::string LlmAdvisor::ResolveOpenAiApiKey(const LlmConfig& config) {
    return ResolveEnvKey(config.openaiApiKey, "OPENAI_API_KEY");
}

std::string LlmAdvisor::ResolveOpenRouterApiKey(const LlmConfig& config) {
    return ResolveEnvKey(config.openrouterApiKey, "OPENROUTER_API_KEY");
}

std::string LlmAdvisor::BuildSystemicEngineeringDossier(const AiQueryRequest& req) {
    std::ostringstream ss;
    const AppLanguage lang = req.language;
    const bool en = IsEnglish(lang);
    const auto& trk = req.recording.metadata.track;
    const auto& cur = req.recording.metadata.setup;
    const auto& prop = req.setupReport.proposedSetup;
    const auto& bal = req.setupReport.balance;
    const auto& sys = req.setupReport.systemic;
    const QueryTopics topics = DetectQueryTopics(req.userQuestion);

    // Precompute exact session lap records (clean best, overall fastest, mean clean pace, consistency)
    int bestCleanLapNum = -1;
    float bestCleanTime = 1e9f;
    int bestOverallLapNum = -1;
    float bestOverallTime = 1e9f;
    int analyzedLapNum = req.setupReport.analyzedLapNumber;
    float analyzedLapTime = 0.0f;
    double cleanSumSec = 0.0;
    int cleanCount = 0;
    float worstCleanTime = 0.0f;

    for (const auto& l : req.recording.laps) {
        if (l.lapNumber == analyzedLapNum && l.lapTimeSeconds > 1.0f) {
            analyzedLapTime = l.lapTimeSeconds;
        }
        if (l.lapTimeSeconds > 5.0f && !l.isOutLap && !l.isInLap && !l.isPaceLap && !l.isIncomplete) {
            if (l.lapTimeSeconds < bestOverallTime) {
                bestOverallTime = l.lapTimeSeconds;
                bestOverallLapNum = l.lapNumber;
            }
            if (l.isValid && !l.isFirstLaunchLap && l.incidentCount == 0) {
                if (l.lapTimeSeconds < bestCleanTime) {
                    bestCleanTime = l.lapTimeSeconds;
                    bestCleanLapNum = l.lapNumber;
                }
                if (l.lapTimeSeconds > worstCleanTime) {
                    worstCleanTime = l.lapTimeSeconds;
                }
                cleanSumSec += l.lapTimeSeconds;
                ++cleanCount;
            }
        }
    }
    const float avgCleanTime = (cleanCount > 0) ? static_cast<float>(cleanSumSec / static_cast<double>(cleanCount)) : 0.0f;

    auto appendSection0AndCorners = [&](bool english) {
        if (english) {
            ss << "0. SESSION & TRACK RECORDS (EXACT TIMES):\n";
            if (req.recording.laps.empty()) {
                ss << "  Status: NO TELEMETRY LAPS LOADED YET.\n";
            } else {
                ss << "  Total Laps in Recording: " << req.recording.laps.size() << " (" << cleanCount << " clean timed laps)\n";
                if (bestCleanLapNum >= 0) {
                    ss << "  Session Best Clean Lap: Lap #" << bestCleanLapNum << " -> " << FormatLapTimeMmSsMs(bestCleanTime) << "\n";
                }
                if (bestOverallLapNum >= 0 && bestOverallLapNum != bestCleanLapNum) {
                    ss << "  Session Fastest Overall Lap (incl. incident/launch): Lap #" << bestOverallLapNum
                       << " -> " << FormatLapTimeMmSsMs(bestOverallTime) << "\n";
                }
                if (cleanCount >= 2) {
                    ss << "  Clean Pace: Avg " << FormatLapTimeMmSsMs(avgCleanTime)
                       << " | Spread (Best-to-Worst Clean): " << (worstCleanTime - bestCleanTime) << " s\n";
                }
                if (analyzedLapTime > 1.0f) {
                    ss << "  Currently Selected/Analyzed Lap: Lap #" << analyzedLapNum << " -> " << FormatLapTimeMmSsMs(analyzedLapTime) << "\n";
                }
            }
            if (req.historicalTrackRecordSec > 1.0f) {
                ss << "  Historical Personal Track Record (SQLite DB): " << FormatLapTimeMmSsMs(req.historicalTrackRecordSec) << "\n";
            } else {
                ss << "  Historical Personal Track Record (SQLite DB): None saved yet for this track.\n";
            }
            if (req.activeGhostLapSec > 1.0f) {
                ss << "  Active Ghost Reference: " << FormatLapTimeMmSsMs(req.activeGhostLapSec);
                if (!req.activeGhostOrigin.empty()) ss << " (" << req.activeGhostOrigin << ")";
                ss << "\n";
            }
            ss << "\n";
        } else {
            ss << "0. RECORDS DE SESION Y CIRCUITO (TIEMPOS EXACTOS):\n";
            if (req.recording.laps.empty()) {
                ss << "  Estado: TODAVIA NO HAY VUELTAS DE TELEMETRIA CARGADAS.\n";
            } else {
                ss << "  Vueltas Totales en la Tanda: " << req.recording.laps.size() << " (" << cleanCount << " vueltas limpias cronometradas)\n";
                if (bestCleanLapNum >= 0) {
                    ss << "  Mejor Vuelta Limpia de la Sesion: Vuelta #" << bestCleanLapNum << " -> " << FormatLapTimeMmSsMs(bestCleanTime) << "\n";
                }
                if (bestOverallLapNum >= 0 && bestOverallLapNum != bestCleanLapNum) {
                    ss << "  Vuelta Mas Rapida Absoluta (con incidente/largada): Vuelta #" << bestOverallLapNum
                       << " -> " << FormatLapTimeMmSsMs(bestOverallTime) << "\n";
                }
                if (cleanCount >= 2) {
                    ss << "  Ritmo Limpio: Promedio " << FormatLapTimeMmSsMs(avgCleanTime)
                       << " | Dispersion (Mejor vs Peor Limpia): " << (worstCleanTime - bestCleanTime) << " s\n";
                }
                if (analyzedLapTime > 1.0f) {
                    ss << "  Vuelta Seleccionada/Analizada: Vuelta #" << analyzedLapNum << " -> " << FormatLapTimeMmSsMs(analyzedLapTime) << "\n";
                }
            }
            if (req.historicalTrackRecordSec > 1.0f) {
                ss << "  Record Personal Historico del Circuito (DB SQLite): " << FormatLapTimeMmSsMs(req.historicalTrackRecordSec) << "\n";
            } else {
                ss << "  Record Personal Historico del Circuito (DB SQLite): Ninguno guardado aun para esta pista.\n";
            }
            if (req.activeGhostLapSec > 1.0f) {
                ss << "  Ghost de Referencia Activo: " << FormatLapTimeMmSsMs(req.activeGhostLapSec);
                if (!req.activeGhostOrigin.empty()) ss << " (" << req.activeGhostOrigin << ")";
                ss << "\n";
            }
            ss << "\n";
        }
    };

    auto appendCornersAndTopicFocus = [&](bool english) {
        if (!req.cornerSegments.empty()) {
            ss << (english ? "\n2B. CORNER-BY-CORNER TELEMETRY (SELECTED LAP):\n"
                           : "\n2B. TELEMETRIA CURVA POR CURVA (VUELTA SELECCIONADA):\n");
            const std::size_t maxCorners = std::min<std::size_t>(req.cornerSegments.size(), 18);
            for (std::size_t i = 0; i < maxCorners; ++i) {
                const auto& c = req.cornerSegments[i];
                ss << "  C" << c.cornerNumber << " (" << (c.isRightTurn ? (english ? "R" : "Der") : (english ? "L" : "Izq"))
                   << ", " << static_cast<int>(c.startDistMeters) << "-" << static_cast<int>(c.endDistMeters) << "m): "
                   << (english ? "Entry " : "Ent ") << static_cast<int>(c.entrySpeedKmh)
                   << " -> Apex " << static_cast<int>(c.minApexSpeedKmh) << " km/h"
                   << " | Brake " << static_cast<int>(c.peakBrakePct) << "% (ABS " << static_cast<int>(c.peakAbsCutPct) << "%)"
                   << " | LatG " << c.peakLatG << " | US " << c.meanUndersteerDeg << " deg";
                if (c.hasReference) {
                    ss << " | dApex " << c.apexSpeedDeltaKmh << " km/h | dT " << c.sectorTimeDeltaSec << " s";
                }
                ss << "\n";
            }
        }

        // Section 2C: Extended 60Hz Cross-System Metrics (TC Cut, Shifts, FFB Clip, Roll/Pitch Rate, Wind, Engine, Traffic)
        {
            const auto& la = req.lapAnalysis;
            if (la.hasTcCutData || la.hasShiftData || la.hasFfbClippingData ||
                la.hasVertRollPitchData || la.hasEngineHealthData || la.hasWindVectorData) {
                ss << (english ? "\n2C. EXTENDED 60HZ CROSS-SYSTEM TELEMETRY:\n"
                               : "\n2C. TELEMETRIA EXTENDIDA 60HZ (SISTEMAS ACOPLADOS):\n");
                if (la.hasTcCutData) {
                    ss << "  TC Cut: " << la.tcCutActivePct << "% active (peak " << la.maxTcCutPct << "%)\n";
                }
                if (la.hasShiftData) {
                    ss << "  Shifts: Early=" << la.earlyShiftCount << " | RevLimiter=" << la.revLimiterTimeSec
                       << " s | AvgShiftInd=" << la.meanShiftIndicatorPct << "%\n";
                }
                if (la.hasFfbClippingData) {
                    ss << "  FFB Clipping: " << la.ffbClippingPct << "%\n";
                }
                if (la.hasVertRollPitchData) {
                    ss << "  Transient Chassis: PeakRollRate=" << la.peakRollRateDegS
                       << " deg/s | EntryPitchRate=" << la.meanEntryPitchRateDegS
                       << " deg/s | PeakVertG=" << la.peakVertAccelG << " G\n";
                }
                if (la.hasWindVectorData) {
                    ss << "  Wind: MeanHeadwind=" << la.meanHeadwindKmh
                       << " km/h | MaxCrosswind=" << la.maxCrosswindKmh << " km/h\n";
                }
                if (la.hasEngineHealthData) {
                    ss << "  Engine: MaxWater=" << la.maxWaterTempC << " C | MaxOil=" << la.maxOilTempC << " C\n";
                }
                if (la.draftPctOfLap > 1.0f || la.trafficCornerPctOfLap > 1.0f) {
                    ss << "  Traffic/Draft: Draft=" << la.draftPctOfLap << "% | CornerTraffic=" << la.trafficCornerPctOfLap << "%\n";
                }
            }
        }

        // On-demand deep-dive slices so prompts stay compact unless the driver asks about a specific subsystem
        if (topics.asksBraking) {
            const auto& la = req.lapAnalysis;
            ss << (english ? "\n[ON-DEMAND BRAKING DEEP-DIVE]:\n" : "\n[DETALLE BAJO DEMANDA - FRENADA Y ABS]:\n")
               << "  BrakePlateau=" << (la.hasBrakePlateau ? "YES" : "NO")
               << " | TwoStageBrake=" << (la.hasTwoStageBrake ? "YES" : "NO")
               << (la.hasTwoStageBrake ? (" @" + std::to_string(static_cast<int>(la.twoStageBrakeDist)) + "m") : "")
               << " | TrailBrakingOverlap=" << la.trailBrakingOverlapPct << "%"
               << " | MaxBrakeABScutPct=" << (la.hasBrakeAbsCutData ? la.maxBrakeAbsCutPct : bal.absActivePctOfBraking) << "%"
               << " | OverSlowing=" << (la.hasOverSlowing ? "YES" : "NO") << "\n";
        }
        if (topics.asksSuspension) {
            const auto& la = req.lapAnalysis;
            ss << (english ? "\n[ON-DEMAND SUSPENSION & PLATFORM DEEP-DIVE]:\n" : "\n[DETALLE BAJO DEMANDA - SUSPENSION Y PLATAFORMA]:\n")
               << "  FrontBumpstopPenetration=" << la.frontBumpstopPenetrationMm << " mm @" << static_cast<int>(la.bumpstopContactDist) << "m"
               << " | DamperAsymF=" << (la.frontDamperAsymmetryRatio * 100.0f) << "% | DamperAsymR=" << (la.rearDamperAsymmetryRatio * 100.0f) << "%"
               << " | MinSplitterRH=" << (la.hasRealRideHeightData ? la.minSplitterRideHeightMm : -1.0f) << " mm"
               << " | FrontTireTorqueDropoff=" << (la.hasSteeringTorqueData ? la.frontTireTorqueDropoffPct : 0.0f) << "%\n";
        }
    };

    if (en) {
        ss << "=== TOYOTA GR86 SYSTEMIC ENGINEERING DOSSIER ===\n"
           << "Track: " << trk.trackName << " (" << trk.trackLengthMeters << " m, Track Temp "
           << trk.trackTempC << " C, Air " << trk.airTempC << " C)\n"
           << "Analyzed Lap: #" << req.setupReport.analyzedLapNumber
           << " | Stint Status: " << req.setupReport.stint.summaryMessage << "\n\n";
        appendSection0AndCorners(true);

        ss << "1. COMPLETE CURRENT SETUP (6 GARAGE SECTIONS):\n"
           << "  [FRONT] ARB: " << FormatFrontArbForPrompt(cur.frontArbSize, cur.frontArbSetting)
           << " | Toe-in: " << cur.frontToeInMm << " mm | Bump Rubber: " << cur.frontBumpRubberLengthMm
           << " mm | CrossWeight: " << cur.crossWeightPct << "% | NoseWeight: " << cur.noseWeightPct << "%\n"
           << "  [IN-CAR DIALS] Brake Bias: 50.0% (locked) | Pads: " << FormatBrakePadsForPrompt(cur.brakePads)
           << " | ABS: " << static_cast<int>(cur.absSetting) << " | TC: " << static_cast<int>(cur.tcSetting) << "\n"
           << "  [FRONT CORNERS] Weight LF/RF: " << cur.cornerWeightLbs[0] << "/" << cur.cornerWeightLbs[1]
           << " lbs | RideHeight: " << cur.rideHeightMm[0] << "/" << cur.rideHeightMm[1]
           << " mm | FenderHeight: " << cur.fenderHeightMm[0] << "/" << cur.fenderHeightMm[1]
           << " mm | Spring: " << cur.frontSpringRateNmm << " N/mm | Perch Offset: "
           << cur.frontSpringPerchOffsetMm << " mm | Bump: " << static_cast<int>(cur.frontBumpClicks)
           << " clicks | Rebound: " << static_cast<int>(cur.frontReboundClicks)
           << " clicks | Camber: " << cur.frontCamberDeg << " deg\n"
           << "  [REAR CORNERS] Weight LR/RR: " << cur.cornerWeightLbs[2] << "/" << cur.cornerWeightLbs[3]
           << " lbs | RideHeight: " << cur.rideHeightMm[2] << "/" << cur.rideHeightMm[3]
           << " mm | FenderHeight: " << cur.fenderHeightMm[2] << "/" << cur.fenderHeightMm[3]
           << " mm | Spring: " << cur.rearSpringRateNmm << " N/mm | Perch Offset: "
           << cur.rearSpringPerchOffsetMm << " mm | Bump: " << static_cast<int>(cur.rearBumpClicks)
           << " clicks | Rebound: " << static_cast<int>(cur.rearReboundClicks)
           << " clicks | Camber: " << cur.rearCamberDeg << " deg | Rear Toe-in: " << cur.rearToeInMm << " mm\n"
           << "  [REAR] ARB: " << FormatRearArbForPrompt(cur.rearArbSize, cur.rearArbSetting)
           << " | Wing: " << static_cast<int>(cur.rearWingAngle) << " deg | Fuel: " << cur.fuelLevelLiters << " L\n\n";

        ss << "2. DYNAMIC TELEMETRY & 3 DERIVED MATH CHANNELS:\n"
           << "  Balance by Phase: Entry (US " << bal.entryUndersteerPct << "% / OS " << bal.entryOversteerPct
           << "%), Mid (Push " << bal.midCornerPushPct << "% / Loose " << bal.midCornerLoosePct
           << "%), Exit (OS " << bal.powerOversteerPct << "% / Push " << bal.pushOnExitPct
           << "%), Aero >125km/h (US " << bal.aeroUndersteerPct << "% / OS " << bal.aeroRearInstabilityPct << "%)\n"
           << "  Suspension (Histogram): Low-Speed Symmetry F " << (bal.frontDamperAsymRatio * 100.0f) << "% / R "
           << (bal.rearDamperAsymRatio * 100.0f) << "% (Target +/-2.5%) | Low/High Speed F "
           << bal.frontLowSpeedTimePct << "%/" << bal.frontHighSpeedTimePct << "% | R "
           << bal.rearLowSpeedTimePct << "%/" << bal.rearHighSpeedTimePct << "% | Max Front Bumpstop: "
           << bal.maxFrontBumpstopMm << " mm (" << bal.bumpstopContactPct << "% lap)\n"
           << "  Brakes & F8: ABS active " << bal.absActivePctOfBraking << "% of braking | Pedal >80% "
           << bal.brakeOver80PctOfBraking << "% | Peak Pedal " << bal.maxBrakePct << "% | Peak Decel "
           << bal.peakDecelG << " G\n"
           << "  Channel 1 (Vehicle Slip Angle Beta): Optimal Beta=" << bal.optimalSlipAngleBetaDeg
           << " deg at Peak LatG=" << bal.peakLateralGripG << " G | Over-slip Dropoff=" << bal.overSlipDropoffPct << "%\n"
           << "  Channel 2 (Ackermann Gradient Front vs Rear, +US/-OS): Entry=" << bal.meanEntryUndersteerGradDeg
           << " deg | Mid=" << bal.meanMidUndersteerGradDeg << " deg | Exit=" << bal.meanExitUndersteerGradDeg << " deg\n"
           << "  Channel 3 (Thermal Degradation Rate dT/dt LF/RF CM when |LatG|>0.5G): Mean=" << bal.meanCorneringThermalRateCS
           << " C/s | Peak=" << bal.maxFrontThermalRateCS << " C/s at meter " << bal.thermalHotspotDistMeters
           << " m | Peak Surface-Carcass=" << bal.maxFrontSurfaceSpikeC << " C\n"
           << "  Longitudinal Slip Ratio: Braking=" << (bal.peakBrakingSlipRatio * 100.0f)
           << "% | Traction=" << (bal.peakTractionSlipRatio * 100.0f) << "%\n";
        appendCornersAndTopicFocus(true);
        ss << "\n";

        const auto& tiresSum = req.setupReport.tires;
        if (tiresSum.usingEmpiricalCalibration) {
            ss << "3. TIRES (SOURCE: .IBT EMPIRICAL CALIBRATION | Hot Target Front="
               << tiresSum.targetHotPsiFront << " psi / Rear=" << tiresSum.targetHotPsiRear
               << " psi | Window " << tiresSum.optimalTempMinC << "-" << tiresSum.optimalTempPeakC
               << " C, ceiling " << tiresSum.optimalTempMaxC << " C):\n";
        } else {
            ss << "3. TIRES (SOURCE: EMPIRICAL OMI/IMO CROWN ANALYSIS WITHOUT FIXED TARGET | Evaluate dTp = T_M - (T_O+T_I)/2 ~= 0 C and T_I-T_O <= 7 C):\n";
        }
        static constexpr const char* kCornersEn[4] = {"LF(OMI)", "RF(IMO)", "LR(OMI)", "RR(IMO)"};
        for (std::size_t c = 0; c < 4; ++c) {
            const auto& tc = req.setupReport.tires.corners[c];
            ss << "  " << kCornersEn[c] << ": Cold " << tc.startingColdPsi << " -> Hot " << tc.lastHotPsi
               << " psi (Target Cold " << tc.recommendedColdPsi << " psi, PeakG " << bal.peakGripHotPressurePsi[c]
               << " psi) | O/M/I=" << tc.tempsOmiC[0] << "/" << tc.tempsOmiC[1] << "/" << tc.tempsOmiC[2]
               << " C | T_avg=" << tc.avgTempC << " C | dTp=" << tc.pressureTempDeltaC
               << " C | T_I-T_O=" << tc.camberTempDeltaC << " C | Linear=" << (tc.hasSmoothLinearGradient ? "YES" : "NO")
               << " | Tread=" << tc.treadRemainingPct[1] << "%\n";
        }

        ss << "\n4. SYSTEMIC CHASSIS COUPLING:\n"
           << "  Front % RSD (ARBs+Springs+Bumpstops): " << sys.frontRollStiffnessShareCurrentPct
           << "% -> " << sys.frontRollStiffnessShareProposedPct << "%\n"
           << "  Static Rake: " << sys.staticRakeCurrentMm << " mm -> " << sys.staticRakeProposedMm
           << " mm (Delta " << sys.staticRakeDeltaMm << " mm) | Front Bumpstop Clearance: "
           << sys.frontBumpstopClearanceCurrentMm << " mm -> " << sys.frontBumpstopClearanceProposedMm << " mm\n";
        for (const auto& ph : sys.phases) {
            if (!ph.phaseName.empty()) {
                ss << "  Phase " << ph.phaseName << ": ARBs=" << ph.barsShiftPct
                   << "%, Springs=" << ph.springsShiftPct << "%, Perch/Rake=" << ph.perchRakeShiftPct
                   << "%, Bumpstop=" << ph.bumpstopShiftPct << "%, Dampers=" << ph.dampersShiftPct
                   << "%, Align/Aero=" << ph.alignmentAeroShiftPct << "% => Net=" << ph.netCombinedShiftPct << "%";
                if (!ph.coordinationNote.empty()) ss << " [" << ph.coordinationNote << "]";
                ss << "\n";
            }
        }
        for (const auto& note : sys.systemicNotes) {
            ss << "  * Systemic Note: " << note << "\n";
        }

        if (req.setupReport.stintAggregate.valid) {
            const auto& sa = req.setupReport.stintAggregate;
            ss << "\n4B. FULL-STINT AGGREGATE ANALYSIS (FUEL, WEIGHT, VARIABLE RAKE, ROLL & AERO - "
               << sa.lapsAggregated << " TECHNICAL LAPS OF " << sa.totalRecordingLaps
               << " TOTAL, " << sa.refuelStops << " REFUELS):\n"
               << "  Fuel Burn: " << sa.fuelBurnPerLapL << " L/lap (Total " << sa.totalFuelUsedL
               << " L, weight loss -" << sa.weightLossKg << " kg, ~" << sa.estimatedLapsRemaining << " laps rem)\n"
               << "  Dynamic Nose Weight: " << sa.noseWeightStartPct << "% -> " << sa.noseWeightEndPct
               << "% (" << sa.noseWeightDriftPct << "%)\n"
               << "  Fuel-Driven Variable Rake: " << sa.rakeStartMm << " mm -> " << sa.rakeEndMm
               << " mm (Delta " << sa.rakeDriftMm << " mm; Front rise " << sa.frontRhRiseMm
               << " mm / Rear rise " << sa.rearRhRiseMm << " mm)\n"
               << "  Roll & Platform (60 Hz): Gradient=" << sa.rollGradientDegPerG
               << " deg/G | Measured Front Roll Share=" << sa.measuredFrontRollSharePct
               << "% | Braking Dive=" << sa.brakingDiveMm << " mm\n"
               << "  Stint Aero: Top Speed=" << sa.topSpeedKmh << " km/h | Low-Speed Ackermann="
               << sa.lowSpeedUndersteerDeg << " deg vs High-Speed=" << sa.highSpeedUndersteerDeg
               << " deg (Shift=" << sa.aeroBalanceShiftDeg << " deg) | Rear Aero Squat=" << sa.rearAeroSquatMm << " mm\n";
        }

        ss << "\n5. 6-GARAGE-SECTIONS AUDIT (WHAT WORKS WELL VS WHAT TO ADJUST):\n";
        for (const auto& sec : req.setupReport.sectionAssessments) {
            if (!sec.sectionName.empty()) {
                ss << "  [" << sec.sectionName << " | " << FormatSectionStatusForPrompt(sec.status, lang) << "] "
                   << "OK: " << sec.whatWorksWell << " | Adjust: " << sec.whatNeedsAdjustment << "\n";
            }
        }

        if (!req.recording.laps.empty()) {
            std::size_t nClean = 0, nOffPace = 0, nIncident = 0, nLaunch = 0, nInlap = 0, nOutPaceIncomp = 0;
            float bestClean = 1e9f;
            for (const auto& l : req.recording.laps) {
                if (l.isValid && !l.isOutLap && !l.isInLap && !l.isPaceLap && !l.isIncomplete &&
                    !l.isFirstLaunchLap && l.incidentCount == 0 && l.lapTimeSeconds > 5.0f) {
                    bestClean = std::min(bestClean, l.lapTimeSeconds);
                }
            }
            for (const auto& l : req.recording.laps) {
                if (l.isOutLap || l.isPaceLap || l.isIncomplete) ++nOutPaceIncomp;
                else if (l.isInLap) ++nInlap;
                else if (l.isFirstLaunchLap) ++nLaunch;
                else if (l.incidentCount > 0) ++nIncident;
                else if (l.isValid && bestClean < 1e8f && (l.lapTimeSeconds - bestClean) > 1.0f) ++nOffPace;
                else if (l.isValid) ++nClean;
            }
            ss << "\n6. SESSION LAP PROGRESSION (" << req.recording.laps.size()
               << " total -> GoodPace:" << nClean << ", OffPace:" << nOffPace
               << ", Incident:" << nIncident << ", StartLap:" << nLaunch << ", Inlap:" << nInlap
               << ", Out/Pace/Incomp:" << nOutPaceIncomp << "):\n";

            const std::size_t totalL = req.recording.laps.size();
            const std::size_t step = topics.asksLapRecords ? 1 : std::max<std::size_t>(1, (totalL + 15) / 16);
            for (std::size_t i = 0; i < totalL; i += step) {
                const auto& lap = req.recording.laps[i];
                const char* lbl = lap.isPaceLap ? "PACE_LAP"
                                : (lap.isOutLap ? "OUTLAP"
                                : (lap.isInLap ? "INLAP"
                                : (lap.isIncomplete ? "INCOMPLETE"
                                : (lap.isFirstLaunchLap ? "START_LAP"
                                : (lap.incidentCount > 0 ? "INCIDENT"
                                : (lap.isValid ? "CLEAN" : "INCOMPLETE"))))));
                ss << "  L" << lap.lapNumber << " [Stint " << lap.stintIndex << "]: "
                   << FormatLapTimeMmSsMs(lap.lapTimeSeconds) << " (" << lbl
                   << ", Fuel " << lap.fuelEndLiters << "L";
                if (lap.hasWeatherData) {
                    ss << ", Track " << lap.avgTrackTempC << "C, Hum " << static_cast<int>(lap.avgHumidityPct) << "%";
                    if (lap.maxTrackWetness >= 2 || lap.maxPrecipitationPct > 1.0f) {
                        ss << ", Wet=" << static_cast<int>(lap.maxTrackWetness)
                           << "/Rain=" << static_cast<int>(lap.maxPrecipitationPct) << "%";
                    }
                }
                if (lap.hasCarDamage) ss << ", DAMAGED";
                if (lap.hadYellowFlag) ss << ", YELLOW";
                ss << ")\n";
            }
        }

        ss << "\n7. LEVEL-1 DETERMINISTIC BASELINE (JSON): " << req.setupReport.recommendationsJson << "\n";
        ss << "Proposed Setup Summary: FrontARB=" << FormatFrontArbForPrompt(prop.frontArbSize, prop.frontArbSetting)
           << ", RearARB=" << FormatRearArbForPrompt(prop.rearArbSize, prop.rearArbSetting)
           << ", FrontSpring=" << prop.frontSpringRateNmm << "N/mm, RearSpring=" << prop.rearSpringRateNmm
           << "N/mm, FrontBumpRubber=" << prop.frontBumpRubberLengthMm << "mm, Wing=" << static_cast<int>(prop.rearWingAngle) << "deg\n";

        if (!req.lapAnalysis.findings.empty()) {
            ss << "\n8. DRIVING & TELEMETRY FINDINGS (DRIVER VS CHASSIS):\n";
            for (const auto& f : req.lapAnalysis.findings) {
                ss << "  - " << f.title << ": " << f.diagnosis << " | Action: " << f.recommendation << "\n";
            }
        }
        return ss.str();
    }

    ss << "=== DOSSIER DE INGENIERIA SISTEMICA TOYOTA GR86 ===\n"
       << "Circuito: " << trk.trackName << " (" << trk.trackLengthMeters << " m, Temp Pista "
       << trk.trackTempC << " C, Aire " << trk.airTempC << " C)\n"
       << "Vuelta Analizada: #" << req.setupReport.analyzedLapNumber
       << " | Estado Stint: " << req.setupReport.stint.summaryMessage << "\n\n";
    appendSection0AndCorners(false);

    ss << "1. SETUP ACTUAL COMPLETO (6 SECCIONES DEL GARAJE):\n"
       << "  [FRONT] ARB: " << FormatFrontArbForPrompt(cur.frontArbSize, cur.frontArbSetting)
       << " | Toe-in: " << cur.frontToeInMm << " mm | Bump Rubber: " << cur.frontBumpRubberLengthMm
       << " mm | CrossWeight: " << cur.crossWeightPct << "% | NoseWeight: " << cur.noseWeightPct << "%\n"
       << "  [IN-CAR DIALS] Brake Bias: 50.0% (fijo) | Pads: " << FormatBrakePadsForPrompt(cur.brakePads)
       << " | ABS: " << static_cast<int>(cur.absSetting) << " | TC: " << static_cast<int>(cur.tcSetting) << "\n"
       << "  [FRONT CORNERS] Peso LF/RF: " << cur.cornerWeightLbs[0] << "/" << cur.cornerWeightLbs[1]
       << " lbs | RideHeight: " << cur.rideHeightMm[0] << "/" << cur.rideHeightMm[1]
       << " mm | FenderHeight: " << cur.fenderHeightMm[0] << "/" << cur.fenderHeightMm[1]
       << " mm | Spring: " << cur.frontSpringRateNmm << " N/mm | Perch Offset: "
       << cur.frontSpringPerchOffsetMm << " mm | Bump: " << static_cast<int>(cur.frontBumpClicks)
       << " clics | Rebound: " << static_cast<int>(cur.frontReboundClicks)
       << " clics | Camber: " << cur.frontCamberDeg << " deg\n"
       << "  [REAR CORNERS] Peso LR/RR: " << cur.cornerWeightLbs[2] << "/" << cur.cornerWeightLbs[3]
       << " lbs | RideHeight: " << cur.rideHeightMm[2] << "/" << cur.rideHeightMm[3]
       << " mm | FenderHeight: " << cur.fenderHeightMm[2] << "/" << cur.fenderHeightMm[3]
       << " mm | Spring: " << cur.rearSpringRateNmm << " N/mm | Perch Offset: "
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
       << "% | Traccion=" << (bal.peakTractionSlipRatio * 100.0f) << "%\n";
    appendCornersAndTopicFocus(false);
    ss << "\n";

    const auto& tiresSum = req.setupReport.tires;
    if (tiresSum.usingEmpiricalCalibration) {
        ss << "3. NEUMATICOS (FUENTE: CALIBRACION EMPIRICA .IBT | Meta Caliente Del="
           << tiresSum.targetHotPsiFront << " psi / Tras=" << tiresSum.targetHotPsiRear
           << " psi | Ventana " << tiresSum.optimalTempMinC << "-" << tiresSum.optimalTempPeakC
           << " C, techo " << tiresSum.optimalTempMaxC << " C):\n";
    } else {
        ss << "3. NEUMATICOS (FUENTE: ANALISIS EMPIRICO CORONA OMI/IMO SIN META FIJA | Evaluar dTp = T_M - (T_O+T_I)/2 ~= 0 C y T_I-T_O <= 7 C):\n";
    }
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

    if (req.setupReport.stintAggregate.valid) {
        const auto& sa = req.setupReport.stintAggregate;
        ss << "\n4B. ANALISIS AGREGADO DE TANDA COMPLETA (COMBUSTIBLE, PESO, RAKE VARIABLE, ROLIDO Y AERO - "
           << sa.lapsAggregated << " VUELTAS TECNICAS DE " << sa.totalRecordingLaps
           << " TOTALES, " << sa.refuelStops << " RECARGAS):\n"
           << "  Consumo: " << sa.fuelBurnPerLapL << " L/vta (Total " << sa.totalFuelUsedL
           << " L, perdida de peso -" << sa.weightLossKg << " kg, autonomia ~" << sa.estimatedLapsRemaining << " vtas)\n"
           << "  Nose Weight Dinamico: " << sa.noseWeightStartPct << "% -> " << sa.noseWeightEndPct
           << "% (" << sa.noseWeightDriftPct << "%)\n"
           << "  Rake Variable por Combustible: " << sa.rakeStartMm << " mm -> " << sa.rakeEndMm
           << " mm (Delta " << sa.rakeDriftMm << " mm; alza Del " << sa.frontRhRiseMm
           << " mm / Tras " << sa.rearRhRiseMm << " mm)\n"
           << "  Rolido y Plataforma (60 Hz): Gradiente=" << sa.rollGradientDegPerG
           << " deg/G | Reparto Rolido Delantero Medido=" << sa.measuredFrontRollSharePct
           << "% | Dive Frenada=" << sa.brakingDiveMm << " mm\n"
           << "  Aerodinamia Tanda: Punta=" << sa.topSpeedKmh << " km/h | Ackermann Lenta="
           << sa.lowSpeedUndersteerDeg << " deg vs Rapida=" << sa.highSpeedUndersteerDeg
           << " deg (Shift=" << sa.aeroBalanceShiftDeg << " deg) | Squat Trasero Aero=" << sa.rearAeroSquatMm << " mm\n";
    }

    ss << "\n5. AUDITORIA DE LAS 6 SECCIONES DEL GARAJE (QUE FUNCIONA BIEN VS QUE AJUSTAR):\n";
    for (const auto& sec : req.setupReport.sectionAssessments) {
        if (!sec.sectionName.empty()) {
            ss << "  [" << sec.sectionName << " | " << FormatSectionStatusForPrompt(sec.status, lang) << "] "
               << "OK: " << sec.whatWorksWell << " | Ajuste: " << sec.whatNeedsAdjustment << "\n";
        }
    }

    if (!req.recording.laps.empty()) {
        std::size_t nClean = 0, nOffPace = 0, nIncident = 0, nLaunch = 0, nInlap = 0, nOutPaceIncomp = 0;
        float bestClean = 1e9f;
        for (const auto& l : req.recording.laps) {
            if (l.isValid && !l.isOutLap && !l.isInLap && !l.isPaceLap && !l.isIncomplete &&
                !l.isFirstLaunchLap && l.incidentCount == 0 && l.lapTimeSeconds > 5.0f) {
                bestClean = std::min(bestClean, l.lapTimeSeconds);
            }
        }
        for (const auto& l : req.recording.laps) {
            if (l.isOutLap || l.isPaceLap || l.isIncomplete) ++nOutPaceIncomp;
            else if (l.isInLap) ++nInlap;
            else if (l.isFirstLaunchLap) ++nLaunch;
            else if (l.incidentCount > 0) ++nIncident;
            else if (l.isValid && bestClean < 1e8f && (l.lapTimeSeconds - bestClean) > 1.0f) ++nOffPace;
            else if (l.isValid) ++nClean;
        }
        ss << "\n6. EVOLUCION DE VUELTAS EN LA SESION (" << req.recording.laps.size()
           << " totales -> BuenRitmo:" << nClean << ", FueraRitmo:" << nOffPace
           << ", Incidente:" << nIncident << ", Largada:" << nLaunch << ", Inlap:" << nInlap
           << ", Out/Pace/Incomp:" << nOutPaceIncomp << "):\n";

        // Sample evenly up to 16 milestone laps, or include ALL laps when the driver asks about lap records/times
        const std::size_t totalL = req.recording.laps.size();
        const std::size_t step = topics.asksLapRecords ? 1 : std::max<std::size_t>(1, (totalL + 15) / 16);
        for (std::size_t i = 0; i < totalL; i += step) {
            const auto& lap = req.recording.laps[i];
            const char* lbl = lap.isPaceLap ? "PACE_PREVIA"
                            : (lap.isOutLap ? "OUTLAP"
                            : (lap.isInLap ? "INLAP"
                            : (lap.isIncomplete ? "INCOMPLETA"
                            : (lap.isFirstLaunchLap ? "LARGADA"
                            : (lap.incidentCount > 0 ? "INCIDENTE"
                            : (lap.isValid ? "LIMPIA" : "INCOMPLETA"))))));
            ss << "  V" << lap.lapNumber << " [Stint " << lap.stintIndex << "]: "
               << FormatLapTimeMmSsMs(lap.lapTimeSeconds) << " (" << lbl
               << ", Fuel " << lap.fuelEndLiters << "L";
            if (lap.hasWeatherData) {
                ss << ", Pista " << lap.avgTrackTempC << "C, Hum " << static_cast<int>(lap.avgHumidityPct) << "%";
                if (lap.maxTrackWetness >= 2 || lap.maxPrecipitationPct > 1.0f) {
                    ss << ", Agua=" << static_cast<int>(lap.maxTrackWetness)
                       << "/Lluvia=" << static_cast<int>(lap.maxPrecipitationPct) << "%";
                }
            }
            if (lap.hasCarDamage) ss << ", DANADO";
            if (lap.hadYellowFlag) ss << ", AMARILLA";
            ss << ")\n";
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
    const AppLanguage lang = request.language;
    AiQueryResult res{};
    res.success = true;
    res.usedDeterministicFallback = true;
    res.providerUsed = request.config.provider;
    res.statusNote = std::move(reason);

    std::ostringstream sum;
    sum << Tr(lang, "[Diagnostico Determinista Nivel 1] ", "[Level-1 Deterministic Diagnostics] ");
    if (!request.setupReport.stint.summaryMessage.empty()) {
        sum << request.setupReport.stint.summaryMessage;
    } else {
        sum << Tr(lang, "Resumen generado sin conexion LLM.", "Summary generated offline without LLM connection.");
    }
    res.response.summary = sum.str();

    if (!request.lapAnalysis.findings.empty()) {
        const auto& top = request.lapAnalysis.findings.front();
        res.response.driverAdvice = top.title + ": " + top.recommendation;
    } else {
        res.response.driverAdvice = Tr(
            lang,
            "Manten frenada umbral (65-80%) y trail-braking suave hacia el vertice.",
            "Hold threshold braking (65-80%) with smooth trail-braking into the apex.");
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

        const AppLanguage lang = request.language;
        HttpResponse httpResp = WinHttpPostJson(request.config.ollamaEndpoint,
                                                buildOllamaPayload(kOllamaJsonSchema),
                                                request.config.timeoutMs,
                                                L"",
                                                lang);
        // Backwards-compatibility retry if an older Ollama version rejects JSON Schema in "format"
        if (!httpResp.ok && httpResp.statusCode == 400) {
            RB_LOG_WARN("Ollama rejected structured schema format (HTTP 400); retrying with format='json'");
            httpResp = WinHttpPostJson(request.config.ollamaEndpoint,
                                       buildOllamaPayload("\"json\""),
                                       request.config.timeoutMs,
                                       L"",
                                       lang);
        }
        if (!httpResp.ok) {
            RB_LOG_ERROR("Ollama HTTP request failed at '{}' (model='{}'): {} {}",
                         request.config.ollamaEndpoint, request.config.ollamaModel,
                         httpResp.errorDetail, SanitizeLogSnippet(httpResp.body, 300));
            const std::string msg = IsEnglish(lang)
                                        ? ("Ollama unavailable (" + httpResp.errorDetail + ") -> Level-1 Fallback")
                                        : ("Ollama no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
            return BuildDeterministicFallback(request, msg);
        }
        RB_LOG_DEBUG("Received Ollama response ({} bytes) for model '{}'", httpResp.body.size(), request.config.ollamaModel);

        const auto envRes = ExtractOllamaContentJson(httpResp.body);
        if (!envRes) {
            RB_LOG_ERROR("Failed to extract Ollama message content (model='{}', body='{}')",
                         request.config.ollamaModel, SanitizeLogSnippet(httpResp.body, 400));
            return BuildDeterministicFallback(
                request, Tr(lang, "Respuesta Ollama malformada -> Fallback Nivel 1", "Malformed Ollama response -> Level-1 Fallback"));
        }

        const auto& env = envRes.value();
        auto validated = ParseAndValidateAiSetupJson(env.content, lang);
        if (!validated && !env.thinking.empty()) {
            validated = ParseAndValidateAiSetupJson(env.thinking, lang);
        }
        if (!validated) {
            RB_LOG_ERROR("Ollama JSON validation failed (model='{}', done_reason='{}', content_len={}, thinking_len={}, snippet='{}')",
                         request.config.ollamaModel, env.doneReason, env.content.size(), env.thinking.size(),
                         SanitizeLogSnippet(env.content.empty() ? env.thinking : env.content, 500));
            const std::string detail = (env.doneReason == "length")
                ? std::string(Tr(lang, "JSON de Ollama truncado por limite de tokens -> Fallback Nivel 1",
                                       "Ollama JSON truncated by token limit -> Level-1 Fallback"))
                : std::string(Tr(lang, "JSON de Ollama invalido -> Fallback Nivel 1",
                                       "Invalid Ollama JSON -> Level-1 Fallback"));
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

    if (request.config.provider == LlmProvider::AnthropicClaude) {
        const AppLanguage lang = request.language;
        const std::string apiKey = ResolveClaudeApiKey(request.config);
        if (apiKey.empty()) {
            return BuildDeterministicFallback(
                request, Tr(lang, "Falta ANTHROPIC_API_KEY -> Fallback Nivel 1", "Missing ANTHROPIC_API_KEY -> Level-1 Fallback"));
        }
        const std::string model = request.config.claudeModel.empty() ? "claude-sonnet-4-20250514" : request.config.claudeModel;
        const std::string payload =
            "{\"model\":\"" + JsonEscape(model) + "\","
            "\"max_tokens\":1800,"
            "\"temperature\":0.2,"
            "\"messages\":[{\"role\":\"user\",\"content\":\"" + JsonEscape(prompt) + "\"}]}";
        const std::wstring headers =
            L"x-api-key: " + Utf8ToWide(apiKey) + L"\r\nanthropic-version: 2023-06-01\r\n";
        const HttpResponse httpResp = WinHttpPostJson(request.config.claudeEndpoint, payload, request.config.timeoutMs, headers, lang);
        if (!httpResp.ok) {
            RB_LOG_ERROR("Claude HTTP request failed (model='{}', detail='{}'): {}",
                         model, httpResp.errorDetail, SanitizeLogSnippet(httpResp.body, 400));
            const std::string msg = IsEnglish(lang)
                                        ? ("Claude unavailable (" + httpResp.errorDetail + ") -> Level-1 Fallback")
                                        : ("Claude no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
            return BuildDeterministicFallback(request, msg);
        }
        const auto contentRes = ExtractClaudeContentJson(httpResp.body);
        if (!contentRes) {
            return BuildDeterministicFallback(
                request, Tr(lang, "Respuesta Claude malformada -> Fallback Nivel 1", "Malformed Claude response -> Level-1 Fallback"));
        }
        auto validated = ParseAndValidateAiSetupJson(contentRes.value(), lang);
        if (!validated) {
            return BuildDeterministicFallback(
                request, Tr(lang, "JSON de Claude invalido -> Fallback Nivel 1", "Invalid Claude JSON -> Level-1 Fallback"));
        }
        AiQueryResult out{};
        out.success = true;
        out.usedDeterministicFallback = false;
        out.providerUsed = LlmProvider::AnthropicClaude;
        out.statusNote = "Claude (" + model + ")";
        out.response = std::move(validated.value());
        return out;
    }

    if (request.config.provider == LlmProvider::OpenAI || request.config.provider == LlmProvider::OpenRouter) {
        const AppLanguage lang = request.language;
        const bool isOpenRouter = (request.config.provider == LlmProvider::OpenRouter);
        const std::string apiKey = isOpenRouter ? ResolveOpenRouterApiKey(request.config)
                                                : ResolveOpenAiApiKey(request.config);
        if (apiKey.empty()) {
            const char* keyName = isOpenRouter ? "OPENROUTER_API_KEY" : "OPENAI_API_KEY";
            const std::string msg = IsEnglish(lang)
                                        ? (std::string("Missing ") + keyName + " -> Level-1 Fallback")
                                        : (std::string("Falta ") + keyName + " -> Fallback Nivel 1");
            return BuildDeterministicFallback(request, msg);
        }
        const std::string model = isOpenRouter
                                      ? (request.config.openrouterModel.empty() ? "anthropic/claude-sonnet-4" : request.config.openrouterModel)
                                      : (request.config.openaiModel.empty() ? "gpt-4o-mini" : request.config.openaiModel);
        const std::string endpoint = isOpenRouter ? request.config.openrouterEndpoint : request.config.openaiEndpoint;
        const std::string payload =
            "{\"model\":\"" + JsonEscape(model) + "\","
            "\"temperature\":0.2," +
            (isOpenRouter ? std::string("") : std::string("\"response_format\":{\"type\":\"json_object\"},")) +
            "\"messages\":[{\"role\":\"user\",\"content\":\"" + JsonEscape(prompt) + "\"}]}";
        std::wstring headers = L"Authorization: Bearer " + Utf8ToWide(apiKey) + L"\r\n";
        if (isOpenRouter) {
            headers += L"HTTP-Referer: https://racingbuddy.local\r\nX-Title: RacingBuddy\r\n";
        }
        const HttpResponse httpResp = WinHttpPostJson(endpoint, payload, request.config.timeoutMs, headers, lang);
        const char* provLabel = isOpenRouter ? "OpenRouter" : "OpenAI";
        if (!httpResp.ok) {
            RB_LOG_ERROR("{} HTTP request failed (model='{}', detail='{}'): {}",
                         provLabel, model, httpResp.errorDetail, SanitizeLogSnippet(httpResp.body, 400));
            const std::string msg = IsEnglish(lang)
                                        ? (std::string(provLabel) + " unavailable (" + httpResp.errorDetail + ") -> Level-1 Fallback")
                                        : (std::string(provLabel) + " no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
            return BuildDeterministicFallback(request, msg);
        }
        const auto contentRes = ExtractOpenAiCompatibleContentJson(httpResp.body);
        if (!contentRes) {
            return BuildDeterministicFallback(
                request,
                IsEnglish(lang) ? (std::string("Malformed ") + provLabel + " response -> Level-1 Fallback")
                                : (std::string("Respuesta ") + provLabel + " malformada -> Fallback Nivel 1"));
        }
        auto validated = ParseAndValidateAiSetupJson(contentRes.value(), lang);
        if (!validated) {
            return BuildDeterministicFallback(
                request,
                IsEnglish(lang) ? (std::string("Invalid ") + provLabel + " JSON -> Level-1 Fallback")
                                : (std::string("JSON de ") + provLabel + " invalido -> Fallback Nivel 1"));
        }
        AiQueryResult out{};
        out.success = true;
        out.usedDeterministicFallback = false;
        out.providerUsed = request.config.provider;
        out.statusNote = std::string(provLabel) + " (" + model + ")";
        out.response = std::move(validated.value());
        return out;
    }

    // Google Gemini API (HTTPS via WinHTTP)
    const AppLanguage lang = request.language;
    const std::string apiKey = ResolveGeminiApiKey(request.config);
    if (apiKey.empty()) {
        return BuildDeterministicFallback(
            request, Tr(lang, "Falta GEMINI_API_KEY -> Fallback Nivel 1", "Missing GEMINI_API_KEY -> Level-1 Fallback"));
    }

    std::string endpoint = request.config.geminiEndpoint;
    if (!endpoint.empty() && endpoint.back() == '/') endpoint.pop_back();
    const std::string url = endpoint + "/v1beta/models/" + request.config.geminiModel + ":generateContent";

    const std::string payload =
        "{\"contents\":[{\"parts\":[{\"text\":\"" + JsonEscape(prompt) + "\"}]}],"
        "\"generationConfig\":{\"responseMimeType\":\"application/json\",\"temperature\":0.2}}";

    const std::wstring header = L"x-goog-api-key: " + Utf8ToWide(apiKey) + L"\r\n";
    const HttpResponse httpResp = WinHttpPostJson(url, payload, request.config.timeoutMs, header, lang);
    if (!httpResp.ok) {
        const std::string bodySnippet = httpResp.body.size() > 500 ? httpResp.body.substr(0, 500) : httpResp.body;
        RB_LOG_ERROR("Gemini HTTP request failed (model='{}', detail='{}'): {}",
                     request.config.geminiModel, httpResp.errorDetail, bodySnippet);
        const std::string msg = IsEnglish(lang)
                                    ? ("Gemini unavailable (" + httpResp.errorDetail + ") -> Level-1 Fallback")
                                    : ("Gemini no disponible (" + httpResp.errorDetail + ") -> Fallback Nivel 1");
        return BuildDeterministicFallback(request, msg);
    }

    const auto contentRes = ExtractGeminiContentJson(httpResp.body);
    if (!contentRes) {
        return BuildDeterministicFallback(
            request, Tr(lang, "Respuesta Gemini malformada -> Fallback Nivel 1", "Malformed Gemini response -> Level-1 Fallback"));
    }

    auto validated = ParseAndValidateAiSetupJson(contentRes.value(), lang);
    if (!validated) {
        return BuildDeterministicFallback(
            request, Tr(lang, "JSON de Gemini invalido -> Fallback Nivel 1", "Invalid Gemini JSON -> Level-1 Fallback"));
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
