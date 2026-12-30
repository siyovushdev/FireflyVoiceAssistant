#pragma once
#include <functional>
#include <string>
#include <string_view>

namespace firefly::admin {
struct CloudProfile {
    std::string id, provider, model, apiKey;
};

using ChatRequest = std::function<std::string(const CloudProfile&, std::string_view system,
                                              std::string_view user, int budget, bool admin)>;

void validateCloudProfile(const CloudProfile& profile);
std::string cloudChat(const CloudProfile& profile, std::string_view system,
                      std::string_view user, int budget, bool admin);
}
