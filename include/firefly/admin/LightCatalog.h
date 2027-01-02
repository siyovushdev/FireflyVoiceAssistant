#pragma once
#include "firefly/runtime/DomainView.h"

namespace firefly::admin {
// Both operations must use the same immutable generation. The worker sees
// speech aliases and capabilities only, never bindings or transport details.
std::string lightIndex(const runtime::DomainView& domain);
std::optional<actions::GenericAction> lightAction(const runtime::DomainView& domain,
                                                 std::string_view original,
                                                 std::string_view reply);
}
