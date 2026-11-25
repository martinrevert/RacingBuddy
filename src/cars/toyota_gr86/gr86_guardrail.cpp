#include "cars/toyota_gr86/gr86_guardrail.hpp"
#include "cars/toyota_gr86/gr86_constants.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <string>
#include <string_view>

namespace rb::cars::toyota_gr86 {
namespace {

[[nodiscard]] std::string ToLowerAscii(std::string_view sv) {
  std::string s(sv);
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

[[nodiscard]] bool ContainsAny(std::string_view haystackLower,
                               std::initializer_list<std::string_view> needles) {
  for (std::string_view n : needles) {
    if (haystackLower.find(n) != std::string_view::npos) return true;
  }
  return false;
}

[[nodiscard]] bool ExtractFirstFloat(std::string_view text, float& outVal) noexcept {
  const std::string s(text);
  for (std::size_t i = 0; i < s.size(); ++i) {
    if (std::isdigit(static_cast<unsigned char>(s[i])) ||
        ((s[i] == '-' || s[i] == '+') && i + 1 < s.size() &&
         std::isdigit(static_cast<unsigned char>(s[i + 1])))) {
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

[[nodiscard]] bool IsAllowedGr86CatalogComponent(std::string_view compLower) noexcept {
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

Result<void> ValidateGr86AiProposalItem(const SetupChangeProposal& proposal) {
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
  if (!IsAllowedGr86CatalogComponent(compLower)) {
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
      if (propLower.find("stiff") == std::string::npos &&
          propLower.find("soft") == std::string::npos) {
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
      return ErrorCode::GuardrailViolation; // Never Rear Toe-out on GR86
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

} // namespace rb::cars::toyota_gr86
