#pragma once
#include "Json.h"
#include <string_view>

namespace firefly::admin {
// Additional credential markers common to local drafts and cloud prompts.
bool containsAccessCredential(std::string_view folded);
// Apply to user-controlled text before prompt construction, never to the
// application instructions (which describe the supported protocols).
void validateCloudInput(std::string_view text);
Json cloudFieldSchema(const Json& state);
}
