#pragma once
#include <string>
#include <string_view>
#include "firefly/config/Configuration.h"

namespace firefly::admin {
// Local Admin Copilot: natural language → structured operations → deterministic
// application onto a COPY of the current Admin draft. Never Save/Apply.
std::string copilotPrompt(config::Catalog draft, bool cloud = false);
std::string decodeCopilotProposal(std::string_view raw, config::Catalog draft, bool cloud = false);
// Only for the whole-document decoder, after original-input grounding. Allows
// semantic additions and their explicit connections in one private transaction.
std::string decodeSetupCopilotProposal(std::string_view raw, config::Catalog draft, bool cloud = false);
std::string acceptCopilotProposal(std::string_view currentDraftJson, std::string_view proposalJson);
std::string draftFingerprint(config::Catalog draft);
}
