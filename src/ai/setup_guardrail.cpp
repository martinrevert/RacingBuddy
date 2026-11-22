#include "ai/setup_guardrail.hpp"

#include <simdjson.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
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
        "front camber", "rear camber",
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

    // 1. Forbidden concepts regardless of component label
    if (ContainsAny(compLower, {"bias", "rear bump rubber", "differential", "diff", "ride height rear direct"}) ||
        ContainsAny(propLower, {"brake bias", "rear bump rubber"}) ||
        ContainsAny(reasonLower, {"move brake bias", "adjust brake bias", "cambiar reparto de frenada"})) {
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
        float psi = 0.0f;
        if (ExtractFirstFloat(propLower, psi)) {
            if (psi < 20.0f || psi > 30.5f) return ErrorCode::GuardrailViolation;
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

Result<AiValidatedResponse> ParseAndValidateAiSetupJson(std::string_view jsonText) {
    if (jsonText.empty()) {
        return ErrorCode::ParseError;
    }

    // Strip optional Markdown code fences if a model wraps JSON in ```json ... ```
    std::string cleaned(jsonText);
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
        {
            auto f = root.find_field_unordered("summary");
            std::string_view sv;
            if (!f.error() && f.get_string().get(sv) == simdjson::SUCCESS) {
                out.summary = std::string(sv);
            }
        }
        {
            auto f = root.find_field_unordered("driver_advice");
            std::string_view sv;
            if (!f.error() && f.get_string().get(sv) == simdjson::SUCCESS) {
                out.driverAdvice = std::string(sv);
            }
        }

        auto propField = root.find_field_unordered("proposals");
        if (!propField.error()) {
            simdjson::ondemand::array arr;
            if (propField.get_array().get(arr) == simdjson::SUCCESS) {
                for (auto elem : arr) {
                    simdjson::ondemand::object pObj;
                    if (elem.get_object().get(pObj) != simdjson::SUCCESS) continue;

                    SetupChangeProposal p{};
                    auto readStr = [&](std::string_view key) -> std::string {
                        auto sf = pObj.find_field_unordered(key);
                        std::string_view sv;
                        if (!sf.error() && sf.get_string().get(sv) == simdjson::SUCCESS) {
                            return std::string(sv);
                        }
                        return "";
                    };

                    p.component = readStr("component");
                    p.currentValue = readStr("current_val");
                    p.proposedValue = readStr("proposed_val");
                    p.engineeringReasoning = readStr("engineering_reasoning");

                    if (ValidateAiProposalItem(p).has_value()) {
                        out.acceptedProposals.push_back(std::move(p));
                    } else {
                        out.rejectedProposals.push_back(
                            "Bloqueado por guardrail GR86: [" + p.component + " -> " + p.proposedValue + "]");
                    }
                }
            }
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
