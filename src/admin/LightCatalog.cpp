#include "firefly/admin/LightCatalog.h"
#include "firefly/config/LanguageProfile.h"
#include "firefly/llm/PowerIntent.h"
#include "firefly/language/Integer.h"
#include "Json.h"
#include "../Text.h"
#include <algorithm>

namespace firefly::admin {
namespace {
using Ops = std::map<std::string, const config::ActionDefinition*>;

std::string unit(const config::Parameter& p) {
    if (p.unit == "percent" || p.unit == "%") return "%";
    if (p.unit == "C" || p.unit == "rpm") return p.unit;
    return {};
}

// Capabilities are derived from the typed assignment, never the action's
// display name or its position in the catalog. No implied level or step.
std::string operation(const config::Device& device, const config::ActionDefinition& action) {
    if (action.operation != config::Operation::AssignState || action.assignments.size() != 1) return {};
    const auto& assignment = action.assignments.front();
    const auto& field = assignment.field;
    if (assignment.argument && action.parameters.size() == 1) {
        const auto& p = action.parameters.front();
        if (!p.required || p.type != "integer" || p.id != *assignment.argument || unit(p).empty()) return {};
        for (const auto& state : device.state)
            if (state.id == field && unit(state) == unit(p) &&
                p.minimum >= state.minimum && p.maximum <= state.maximum) return "set";
    }
    if (!assignment.value || !action.parameters.empty()) return {};
    const auto& value = assignment.value->data();
    if (const auto* flag = std::get_if<bool>(&value)) {
        if (field == "power") return *flag ? "on" : "off";
        if (field == "opened") return *flag ? "open" : "close";
        if (field == "running") return *flag ? "start" : "stop";
        if (field == "increase") return *flag ? "inc" : "dec";
    }
    if (field == "level" && device.metadata.type == "light" && std::holds_alternative<std::int64_t>(value)) {
        for (const auto& state : device.state)
            if (state.id == field && unit(state) == "%" && state.minimum == 0 && state.maximum == 100) {
                if (assignment.value->value() == 100) return "on";
                if (assignment.value->value() == 0) return "off";
            }
    }
    return {};
}

Ops operations(const runtime::DomainView& domain, const config::Device& device) {
    Ops result;
    // Protected entrance and legacy brightness require separate semantics.
    if (!device.enabled || device.kind != config::DeviceKind::Generic) return result;
    const auto& snapshot = *domain.snapshot();
    for (const auto& id : device.actionIds) {
        const auto& definition = snapshot.configuration().actions.at(snapshot.actionIndex().at(id));
        const auto* effective = domain.effectiveAction(device.id, id);
        if (!effective || !effective->permitted) continue;
        const auto op = operation(device, definition);
        if (!op.empty() && !result.emplace(op, &definition).second) result[op] = nullptr;
    }
    for (auto it = result.begin(); it != result.end();)
        if (!it->second) it = result.erase(it);
        else ++it;
    return result;
}

// Mirror the bounded accusative forms in EntityResolver. The original text
// must still resolve to exactly this device with spelling correction disabled.
std::string accusative(const std::string& alias) {
    auto words = detail::words(alias);
    const auto replace = [](std::string& word, std::string_view suffix, std::string_view replacement) {
        if (word.size() < suffix.size() + 6 || word.compare(word.size() - suffix.size(), suffix.size(), suffix)) return false;
        word.replace(word.size() - suffix.size(), suffix.size(), replacement);
        return true;
    };
    if (words.empty()) return {};
    std::string number;
    if (words.back().find_first_not_of("0123456789") == std::string::npos) {
        number = " " + words.back();
        words.pop_back();
    }
    if (words.empty() || words.size() > 2 || !replace(words.back(), "а", "у")) return {};
    if (words.size() == 1) return words.back() + number;
    if (!replace(words.front(), "ая", "ую") && !replace(words.front(), "яя", "юю")) return {};
    return words.front() + " " + words.back() + number;
}
}

std::string lightIndex(const runtime::DomainView& domain) {
    const auto& config = domain.snapshot()->configuration();
    std::map<std::string, std::set<std::size_t>> objects;
    std::map<std::string, std::set<std::string>> locations;
    auto devices = Json::array();
    for (const auto& room : config.rooms) {
        if (room.metadata.container) continue;
        for (const auto* aliases : {&room.mentions, &room.locations, &room.metadata.aliases})
            for (const auto& a : *aliases) locations[config::normalizeLanguageAtom(a)].insert(room.id);
        for (const auto& form : config::locationGrammar(room))
            for (const auto* prefix : {"в ", "во ", "на "}) locations[prefix + form].insert(room.id);
    }
    for (const auto& d : config.devices) {
        // Keep even disabled targets in ambiguity resolution. Dropping one
        // could turn a formerly ambiguous name into a different device.
        for (const auto* aliases : {&d.spokenAliases, &d.metadata.aliases}) {
            for (const auto& alias : *aliases) {
                objects[config::normalizeLanguageAtom(alias)].insert(devices.size());
                const auto form = accusative(alias);
                if (!form.empty()) objects[form].insert(devices.size());
            }
        }
        const auto* room = d.roomId ? domain.room(*d.roomId) : nullptr;
        Json entry = {{"id", d.id}, {"name", config::normalizeLanguageAtom(d.name)}, {"room", d.roomId.value_or("")},
                      {"hint", room ? room->name : ""}, {"landmarks", Json::array()}, {"ops", Json::array()},
                      {"min", 0}, {"max", 0}, {"unit", nullptr}};
        if (d.enabled) entry["ops"].push_back("status");
        for (const auto& [op, action] : operations(domain, d)) {
            entry["ops"].push_back(op);
            if (op == "set") {
                const auto& p = action->parameters.front();
                entry["unit"] = unit(p);
                entry["min"] = p.minimum;
                entry["max"] = p.maximum;
            }
        }
        devices.push_back(std::move(entry));
    }
    return Json{{"devices", devices}, {"objects", objects}, {"locations", locations}}.dump();
}

std::optional<actions::GenericAction> lightAction(const runtime::DomainView& domain,
                                                 std::string_view original, std::string_view reply) {
    try {
        const auto data = parseMessage(reply, true);
        members(data, {"action", "device", "value", "unit", "why"});
        const auto op = data.at("action").get<std::string>();
        if (data.at("why") != "allow" && !(data.at("why") == "rechecked" && (op == "start" || op == "stop")))
            return std::nullopt;
        const auto* target = domain.device(data.at("device").get<std::string>());
        if (!target) return std::nullopt;
        const auto grounding = domain.resolve(original, false);
        if (grounding.ambiguous || grounding.devices.size() != 1 || grounding.devices.front() != target->id)
            return std::nullopt;
        const auto ops = operations(domain, *target);
        const auto found = ops.find(op);
        if (found == ops.end()) return std::nullopt;
        const auto& action = *found->second;
        const auto requested = domain.requestedActions(original, *target);
        if (requested.size() > 1 || (!requested.empty() && requested.front() != action.id)) return std::nullopt;
        // Numeric device names and nouns such as «выключатель» do not
        // supply an argument or a power direction.
        std::string intent(original);
        for (const auto& m : grounding.mentions) intent.replace(m.begin, m.end - m.begin, m.end - m.begin, ' ');
        const auto power = llm::powerPolarity(intent);
        if (power == llm::PowerPolarity::Contradictory || (power == llm::PowerPolarity::On && op != "on") ||
            (power == llm::PowerPolarity::Off && op != "off")) return std::nullopt;
        actions::GenericAction::Arguments args;
        const auto number = intent.find_first_of("0123456789");
        if (op == "set") {
            const auto& p = action.parameters.front();
            if (data.at("unit") != unit(p) || !data.at("value").is_number_integer()) return std::nullopt;
            const auto value = actions::decodeScalar(data.at("value"));
            if (number == intent.npos) return std::nullopt;
            const auto end = intent.find_first_not_of("0123456789", number);
            if (intent.substr(number, end - number) != std::to_string(value.value()) ||
                intent.find_first_of("0123456789", end) != intent.npos) return std::nullopt;
            args.emplace(p.id, value);
        } else {
            if (!data.at("value").is_null() || !data.at("unit").is_null() || number != intent.npos)
                return std::nullopt;
            for (const auto& word : detail::words(intent))
                if (language::percentWord(word)) return std::nullopt;
        }
        actions::GenericAction result(action.id, target->id, std::move(args));
        if (domain.validate(result) == actions::CandidateResult(result)) return result;
    } catch (const Json::exception&) {
        return std::nullopt;
    } catch (const std::invalid_argument&) {
        return std::nullopt;
    }
    return std::nullopt;
}
}
