#pragma once

#include "analysis/setup_diagnostics.hpp"
#include "core/result.hpp"

namespace rb::cars::toyota_gr86 {

// Validates an AI-generated setup proposal against the closed Toyota GR86 Cup
// garage catalog and mechanical bounds.
[[nodiscard]] Result<void> ValidateGr86AiProposalItem(const SetupChangeProposal& proposal);

} // namespace rb::cars::toyota_gr86
