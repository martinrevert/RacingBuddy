#pragma once

#include "analysis/setup_diagnostics.hpp"
#include "core/i18n.hpp"
#include "core/result.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace rb::ai {

struct AiValidatedResponse {
    std::string summary;
    std::string driverAdvice;
    std::vector<SetupChangeProposal> acceptedProposals;
    std::vector<std::string> rejectedProposals;
};

// Parses LLM JSON output with simdjson and filters every setup proposal against the active car's physical limits.
[[nodiscard]] Result<AiValidatedResponse> ParseAndValidateAiSetupJson(
    std::string_view jsonText,
    AppLanguage lang = GetActiveLanguage(),
    CarId carId = CarId::ToyotaGr86);

// Validates a single JSON-derived proposal against the active car module's catalog and ranges.
[[nodiscard]] Result<void> ValidateAiProposalItem(
    const SetupChangeProposal& proposal,
    CarId carId = CarId::ToyotaGr86);

} // namespace rb::ai
