#include "ai/setup_guardrail.hpp"
#include "cars/car_registry.hpp"

#include <simdjson.h>

#include <algorithm>
#include <cctype>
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

} // namespace

Result<void> ValidateAiProposalItem(const SetupChangeProposal& proposal, CarId carId) {
    return CarRegistry::ResolveByCarId(carId).ValidateAiProposal(proposal);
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
                         AppLanguage lang,
                         CarId carId) {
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

    const auto& carMod = CarRegistry::ResolveByCarId(carId);
    if (ValidateAiProposalItem(p, carId).has_value()) {
        out.acceptedProposals.push_back(std::move(p));
    } else {
        out.rejectedProposals.push_back(
            std::string(Tr(lang, "Bloqueado por guardrail ", "Blocked by ")) +
            std::string(carMod.Spec().shortName) +
            std::string(Tr(lang, ": [", " guardrail: [")) +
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
                     AppLanguage lang,
                     CarId carId) {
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
                            ParseProposalObject(pObj, out, lang, carId);
                        }
                    }
                }
            } else if (t == simdjson::ondemand::json_type::object) {
                simdjson::ondemand::object pObj;
                if (fVal.get_object().get(pObj) == simdjson::SUCCESS) {
                    ParseProposalObject(pObj, out, lang, carId);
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

Result<AiValidatedResponse> ParseAndValidateAiSetupJson(std::string_view jsonText, AppLanguage lang, CarId carId) {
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
        ParseRootObject(root, out, fallbackSummary, lang, carId);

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
