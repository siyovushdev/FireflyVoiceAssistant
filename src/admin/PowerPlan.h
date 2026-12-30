#pragma once
#include "firefly/admin/RuntimeGeneration.h"

namespace firefly::admin {
const std::string& powerPlanPrompt(const RuntimeGeneration& generation, bool cloud);
// False selects the existing non-power protocol. Once invoked, a model refusal
// or invalid plan is final and must not fall through to an implicit action.
bool powerPlan(ContextModel& model, std::string_view original, GenerationResult& result,
               const std::optional<CommandResult>& preview = std::nullopt);
}
