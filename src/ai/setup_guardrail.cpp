#include "ai/setup_guardrail.hpp"

#include <simdjson.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>

namespace rb::ai {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
    std::string s(sv);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

[[nodiscard]] bool ContainsAny(std::string_view haystackLower, std::initializer_list<std::string_view> needles) {
    for (std::string_view n : needles) {
        if (haystackLower.find(n) != std::string_view::npos) return true;
    }
    return false;
}

[[nodiscard]] bool ExtractFirstFloat(std::string_view text, float& outVal) noexcept {
    const std::string s(text);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (std::isdigit(static_cast<unsigned char>(s[i])) ||
            ((s[i] == '-' || s[i] == '+') && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
            char* endPtr = nullptr;
            const float v = std::strtof(s.c_str() + i, &endPtr);
            if (endPtr != s.c_str() + i && std::isfinite(v)) {
                outVal = v;
                return true;
            }
        }
    }
    return false;
}

[[nodiscard]] bool IsAllowedCatalogComponent(std::string_view compLower) noexcept {
    static constexpr std::string_view kAllowed[] = {
        "front arb", "rear arb",
        "front bump rubber", "bump rubber length",
        "front spring rate", "rear spring rate",
        "front bump stiffness", "rear bump stiffness",
        "front rebound stiffness", "rear rebound stiffness",
        "front spring perch offset", "rear spring perch offset",
        "rear wing angle", "rear wing",
        "front camber",
        "front toe-in", "front toe",
        "rear toe-in", "rear toe",
        "cold tire pressure", "starting pressure",
        "brake pads", "abs setting", "tc setting"
    };
    for (std::string_view allowed : kAllowed) {
        if (compLower == allowed) return true;
    }
    return false;
}

} // namespace

Result<void> ValidateAiProposalItem(const SetupChangeProposal& proposal) {
    const std::string compLower = ToLowerAscii(proposal.component);
    const std::string propLower = ToLowerAscii(proposal.proposedValue);
    const std::string reasonLower = ToLowerAscii(proposal.engineeringReasoning);

    if (compLower.empty() || propLower.empty()) {
        return ErrorCode::GuardrailViolation;
    }

    // 1. Forbidden concepts regardless of component label (GR86 iRacing garage limits)
    if (ContainsAny(compLower, {"bias", "reparto", "rear bump rubber", "tope trasero",
                                "rear camber", "camber trasero", "caida trasera",
                                "differential", "diferencial", "diff", "ride height rear direct"}) ||
        ContainsAny(propLower, {"brake bias", "rear bump rubber", "reparto de fren", "rear camber"}) ||
        ContainsAny(reasonLower, {"move brake bias", "adjust brake bias", "cambiar reparto de fren"})) {
        return ErrorCode::GuardrailViolation;
    }

    // 2. Closed catalog check
    if (!IsAllowedCatalogComponent(compLower)) {
        return ErrorCode::GuardrailViolation;
    }

    // 3. Component-specific physical bounds on Toyota GR86
    if (compLower == "rear wing angle" || compLower == "rear wing") {
        float deg = 0.0f;
        if (!ExtractFirstFloat(propLower, deg)) return ErrorCode::GuardrailViolation;
        const int intDeg = static_cast<int>(std::lround(deg));
        if (!gr86::IsValidRearWingAngle(intDeg)) {
            return ErrorCode::GuardrailViolation;
        }
    } else if (compLower == "front arb") {
        if (propLower.find("discon") == std::string::npos) {
            if (propLower.find("stiff") == std::string::npos && propLower.find("soft") == std::string::npos) {
                return ErrorCode::GuardrailViolation;
            }
            float setting = 0.0f;
            if (ExtractFirstFloat(propLower, setting)) {
                if (setting < 1.0f || setting > 3.0f) return ErrorCode::GuardrailViolation;
            }
        }
    } else if (compLower == "rear arb") {
        if (propLower.find("stiff") != std::string::npos) {
            return ErrorCode::GuardrailViolation; // Rear ARB only has Soft 1-2 or Disconnected on GR86
        }
        if (propLower.find("discon") == std::string::npos) {
            float setting = 0.0f;
            if (ExtractFirstFloat(propLower, setting)) {
                if (setting < 1.0f || setting > 2.0f) return ErrorCode::GuardrailViolation;
            }
        }
    } else if (compLower == "rear toe-in" || compLower == "rear toe") {
        if (propLower.find("toe-out") != std::string::npos) {
            return ErrorCode::GuardrailViolation;
        }
        float toeMm = 0.0f;
        if (ExtractFirstFloat(propLower, toeMm) && toeMm < 0.0f) {
            return ErrorCode::GuardrailViolation; // Never Rear Toe-out
        }
    } else if (compLower == "cold tire pressure" || compLower == "starting pressure") {
        float val = 0.0f;
        if (ExtractFirstFloat(propLower, val)) {
            if (propLower.find("kpa") != std::string::npos) {
                if (val < 171.5f || val > 225.0f) return ErrorCode::GuardrailViolation;
            } else {
                if (val < 24.9f || val > 32.5f) return ErrorCode::GuardrailViolation;
            }
        }
    } else if (compLower == "abs setting" || compLower == "tc setting") {
        float lvl = 0.0f;
        if (!ExtractFirstFloat(propLower, lvl) || lvl < 0.0f || lvl > 3.0f) {
            return ErrorCode::GuardrailViolation;
        }
    } else if (compLower == "brake pads") {
        if (!ContainsAny(propLower, {"low", "medium", "high"})) {
            return ErrorCode::GuardrailViolation;
        }
    }

    return Result<void>::Ok();
}

[[nodiscard]] std::string StripReasoningTags(std::string_view text) {
    std::string out(text);
    while (true) {
        const std::size_t openPos = out.find("<think>");
        if (openPos == std::string::npos) break;
        const std::size_t closePos = out.find("</think>", openPos);
        if (closePos == std::string::npos) {
            out.erase(openPos);
            break;
        }
        out.erase(openPos, (closePos + 8) - openPos);
    }
    return out;
}

[[nodiscard]] std::string JsonValueToReadableText(simdjson::ondemand::value val, int depth = 0) {
    if (depth > 4) return "";
    simdjson::ondemand::json_type t;
    if (val.type().get(t) != simdjson::SUCCESS) return "";

    switch (t) {
        case simdjson::ondemand::json_type::string: {
            std::string_view sv;
            if (val.get_string().get(sv) == simdjson::SUCCESS) {
                return std::string(sv);
            }
            return "";
        }
        case simdjson::ondemand::json_type::number: {
            simdjson::ondemand::number num;
            if (val.get_number().get(num) == simdjson::SUCCESS) {
                std::ostringstream oss;
                if (num.is_int64()) {
                    oss << num.get_int64();
                } else if (num.is_uint64()) {
                    oss << num.get_uint64();
                } else {
                    oss << num.get_double();
                }
                return oss.str();
            }
            return "";
        }
        case simdjson::ondemand::json_type::boolean: {
            bool b = false;
            if (val.get_bool().get(b) == simdjson::SUCCESS) {
                return b ? "true" : "false";
            }
            return "";
        }
        case simdjson::ondemand::json_type::array: {
            simdjson::ondemand::array arr;
            if (val.get_array().get(arr) != simdjson::SUCCESS) return "";
            std::ostringstream oss;
            bool first = true;
            for (auto elem : arr) {
                simdjson::ondemand::value ev;
                if (elem.get(ev) != simdjson::SUCCESS) continue;
                const std::string item = JsonValueToReadableText(ev, depth + 1);
                if (item.empty()) continue;
                if (!first) oss << "\n- ";
                else oss << "- ";
                oss << item;
                first = false;
            }
            return oss.str();
        }
        case simdjson::ondemand::json_type::object: {
            simdjson::ondemand::object obj;
            if (val.get_object().get(obj) != simdjson::SUCCESS) return "";
            std::ostringstream oss;
            bool first = true;
            for (auto field : obj) {
                std::string_view k;
                if (field.unescaped_key().get(k) != simdjson::SUCCESS) continue;
                simdjson::ondemand::value fv;
                if (field.value().get(fv) != simdjson::SUCCESS) continue;
                const std::string vText = JsonValueToReadableText(fv, depth + 1);
                if (vText.empty()) continue;
                if (!first) oss << "\n";
                oss << k << ": " << vText;
                first = false;
            }
            return oss.str();
        }
        case simdjson::ondemand::json_type::null:
        default:
            return "";
    }
}

void ParseProposalObject(simdjson::ondemand::object& pObj,
                         AiValidatedResponse& out,
                         AppLanguage lang) {
    SetupChangeProposal p{};
    for (auto field : pObj) {
        std::string_view rawKey;
        if (field.unescaped_key().get(rawKey) != simdjson::SUCCESS) continue;
        const std::string key = ToLowerAscii(rawKey);
        simdjson::ondemand::value fVal;
        if (field.value().get(fVal) != simdjson::SUCCESS) continue;
        const std::string text = JsonValueToReadableText(fVal);

        if (key == "component" || key == "componente" || key == "parameter" || key == "parametro" || key == "setting") {
            p.component = text;
        } else if (key == "current_val" || key == "current_value" || key == "current" || key == "valor_actual" || key == "actual") {
            p.currentValue = text;
        } else if (key == "proposed_val" || key == "proposed_value" || key == "proposed" || key == "target_val" ||
                   key == "valor_propuesto" || key == "propuesto" || key == "new_val" || key == "recommended") {
            p.proposedValue = text;
        } else if (key == "engineering_reasoning" || key == "reasoning" || key == "reason" ||
                   key == "justificacion" || key == "explicacion" || key == "rationale") {
            p.engineeringReasoning = text;
        }
    }

    if (p.component.empty() && p.proposedValue.empty()) {
        return;
    }

    if (ValidateAiProposalItem(p).has_value()) {
        out.acceptedProposals.push_back(std::move(p));
    } else {
        out.rejectedProposals.push_back(
            std::string(Tr(lang, "Bloqueado por guardrail GR86: [", "Blocked by GR86 guardrail: [")) +
            p.component + " -> " + p.proposedValue + "]");
    }
}

void AppendWithSeparator(std::string& dst, std::string_view part) {
    if (part.empty()) return;
    if (!dst.empty()) dst += "\n";
    dst.append(part);
}

void ParseRootObject(simdjson::ondemand::object& root,
                     AiValidatedResponse& out,
                     std::string& fallbackSummary,
                     AppLanguage lang) {
    for (auto field : root) {
        std::string_view rawKey;
        if (field.unescaped_key().get(rawKey) != simdjson::SUCCESS) continue;
        const std::string key = ToLowerAscii(rawKey);
        simdjson::ondemand::value fVal;
        if (field.value().get(fVal) != simdjson::SUCCESS) continue;

        if (key == "summary" || key == "resumen" || key == "diagnostico" || key == "diagnosis" ||
            key == "analysis" || key == "analisis" || key == "overview" || key == "assessment" || key == "conclusion") {
            AppendWithSeparator(out.summary, JsonValueToReadableText(fVal));
        } else if (key == "driver_advice" || key == "driveradvice" || key == "consejo_piloto" ||
                   key == "consejos_piloto" || key == "driving_advice" || key == "pilot_advice" ||
                   key == "tecnica" || key == "coaching") {
            AppendWithSeparator(out.driverAdvice, JsonValueToReadableText(fVal));
        } else if (key == "proposals" || key == "propuestas" || key == "setup_proposals" ||
                   key == "recommendations" || key == "recomendaciones" || key == "changes" ||
                   key == "ajustes" || key == "setup_changes") {
            simdjson::ondemand::json_type t;
            if (fVal.type().get(t) != simdjson::SUCCESS) continue;
            if (t == simdjson::ondemand::json_type::array) {
                simdjson::ondemand::array arr;
                if (fVal.get_array().get(arr) == simdjson::SUCCESS) {
                    for (auto elem : arr) {
                        simdjson::ondemand::object pObj;
                        if (elem.get_object().get(pObj) == simdjson::SUCCESS) {
                            ParseProposalObject(pObj, out, lang);
                        }
                    }
                }
            } else if (t == simdjson::ondemand::json_type::object) {
                simdjson::ondemand::object pObj;
                if (fVal.get_object().get(pObj) == simdjson::SUCCESS) {
                    ParseProposalObject(pObj, out, lang);
                }
            }
        } else {
            const std::string extra = JsonValueToReadableText(fVal);
            if (!extra.empty()) {
                AppendWithSeparator(fallbackSummary, std::string(rawKey) + ": " + extra);
            }
        }
    }
}

Result<AiValidatedResponse> ParseAndValidateAiSetupJson(std::string_view jsonText, AppLanguage lang) {
    if (jsonText.empty()) {
        return ErrorCode::ParseError;
    }

    // Strip optional reasoning tags (<think>...</think>) and Markdown fences around JSON
    std::string cleaned = StripReasoningTags(jsonText);
    const std::size_t firstBrace = cleaned.find('{');
    const std::size_t lastBrace = cleaned.rfind('}');
    if (firstBrace == std::string::npos || lastBrace == std::string::npos || lastBrace < firstBrace) {
        return ErrorCode::ParseError;
    }
    cleaned = cleaned.substr(firstBrace, lastBrace - firstBrace + 1);

    try {
        simdjson::ondemand::parser parser;
        const simdjson::padded_string padded(cleaned);
        auto doc = parser.iterate(padded);

        simdjson::ondemand::object root;
        if (doc.get_object().get(root) != simdjson::SUCCESS) {
            return ErrorCode::ParseError;
        }

        AiValidatedResponse out{};
        std::string fallbackSummary;
        ParseRootObject(root, out, fallbackSummary, lang);

        if (out.summary.empty() && !fallbackSummary.empty()) {
            out.summary = std::move(fallbackSummary);
        }

        if (out.summary.empty() && out.driverAdvice.empty() &&
            out.acceptedProposals.empty() && out.rejectedProposals.empty()) {
            return ErrorCode::ParseError;
        }
        return out;
    } catch (...) {
        return ErrorCode::ParseError;
    }
}

} // namespace rb::ai
