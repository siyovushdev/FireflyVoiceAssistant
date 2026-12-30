#pragma once
#include "firefly/InputPolicy.h"
#include "firefly/SafetyGate.h"
#include "firefly/admin/RuntimeGeneration.h"
#include "firefly/language/Integer.h"
#include "../Text.h"
#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>

namespace firefly::admin {
struct BrightnessChange {
    std::string device, action, field;
    std::int64_t delta;
};

inline bool dimmableLight(const config::Device& device) {
    if (device.kind == config::DeviceKind::Light) return true;
    // A separate power switch could be off even when a saved level is nonzero.
    if (device.kind != config::DeviceKind::Generic || device.metadata.type != "light" || device.state.size() != 1) return false;
    const auto& level = device.state.front();
    return (level.id == "level" || level.id == "brightness") && level.type == "integer" &&
           level.unit == "percent" && level.minimum == 0 && level.maximum == 100;
}

// Account for the whole request. Only exact location spans are consumed as
// locations. In particular, a configured device alias cannot hide a condition.
inline std::optional<BrightnessChange> brightnessChange(std::string_view original, const runtime::DomainView& domain) {
    if (!validInput(original) || original.find_first_of("?;:\"'()[]{}\n\r") != original.npos) return {};
    const auto grounding = domain.resolve(original, false);
    if (grounding.ambiguous || grounding.locations.size() != 1) return {};
    const auto& catalog = domain.snapshot()->configuration();
    const config::Device* target = nullptr;
    for (const auto& device : catalog.devices) {
        if (device.roomId != grounding.locations.front() || !(device.kind == config::DeviceKind::Light ||
            (device.kind == config::DeviceKind::Generic && device.metadata.type == "light"))) continue;
        if (target) return {};
        target = &device;
    }
    if (!target || !target->enabled || !dimmableLight(*target) ||
        (!grounding.devices.empty() && grounding.devices.front() != target->id)) return {};
    const std::string field = target->kind == config::DeviceKind::Light ? "brightness" : target->state.front().id;
    const config::ActionDefinition* setter = nullptr;
    for (const auto& id : target->actionIds) {
        const auto& action = catalog.actions.at(domain.snapshot()->actionIndex().at(id));
        if (action.parameters.size() != 1) continue;
        const auto& p = action.parameters.front();
        if (p.id != field || p.type != "integer" || !p.required || p.unit != "percent" ||
            p.minimum < 0 || p.maximum > 100) continue;
        if (target->kind == config::DeviceKind::Generic && (action.assignments.size() != 1 ||
            action.assignments.front().field != field || action.assignments.front().argument != field)) continue;
        if (setter) return {};
        setter = &action;
    }
    if (!setter || !domain.effectiveAction(target->id, setter->id)->permitted) return {};
    const auto requested = domain.requestedActions(original, *target);
    if (!requested.empty() && (requested.size() != 1 || requested.front() != setter->id)) return {};

    const auto lower = detail::lowercase(original);
    if (const auto dot = lower.find_first_of(".!"); dot != lower.npos &&
        lower.find_first_not_of(".! \t", dot) != lower.npos) return {};
    const auto all = detail::words(original);
    std::vector<std::string> words;
    std::vector<std::size_t> positions;
    std::size_t offset = 0;
    for (std::size_t n = 0; n < all.size(); ++n) {
        const auto& w = all[n];
        const auto begin = lower.find(w, offset);
        offset = begin + w.size();
        if (w == "не" || w == "нет" || w == "ни" || w == "и" || w == "или" || w == "либо") return {};
        if (std::any_of(grounding.mentions.begin(), grounding.mentions.end(), [&](const auto& m) {
            return m.category == "location" && begin >= m.begin && offset <= m.end;
        })) continue;
        if (w != "пожалуйста") { words.push_back(w); positions.push_back(n); }
    }
    if (words.empty()) return {};
    std::size_t i = 0;
    const auto take = [&](std::string_view token) {
        if (i == words.size() || words[i] != token) return false;
        ++i;
        return true;
    };
    const bool dark = take("темновато") || take("темно");
    std::int64_t delta;
    if (take("сделай") || take("сделайте")) {
        if (!take("свет")) take("освещение");
        if (!(take("чуть") || take("немного"))) return {};
        if (take("поярче") || take("ярче") || take("посветлее") || take("светлее")) delta = 10;
        else if (take("потемнее") || take("темнее") || take("потусклее") || take("тусклее")) delta = -10;
        else return {};
    } else {
        const bool increase = take("прибавь") || take("увеличь");
        if (!increase && !(take("убавь") || take("уменьши"))) return {};
        if (!(take("яркость") || take("свет")) || !take("на") || original.find(',') != original.npos) return {};
        const auto number = language::integerAt(words, i);
        if (!number || number->value <= 0 || number->value > 100) return {};
        if (number->count == 2 && (positions[i + 1] != positions[i] + 1 || words[i].back() == '%')) return {};
        i += number->count;
        if (words[i - 1].back() != '%') {
            if (i == words.size() || !language::percentWord(words[i])) return {};
            ++i;
        }
        delta = increase ? number->value : -number->value;
    }
    if (i != words.size() || (dark && delta < 0)) return {};
    return BrightnessChange{target->id, setter->id, field, delta};
}

inline std::optional<std::int64_t> confirmedBrightness(const execution::DeviceStateStore& state,
                                                       const BrightnessChange& change) {
    const auto d = state.device(change.device);
    if (!d || d->observationDisconnected || d->connectivity != execution::Connectivity::Reachable) return {};
    const auto it = d->properties.find(change.field);
    if (it == d->properties.end()) return {};
    const auto& prop = it->second;
    const auto now = state.steadyNowMs();
    if (prop.knowledge != execution::StateKnowledge::Confirmed || !prop.freshnessSteadyMs ||
        *prop.freshnessSteadyMs > now || execution::isStale(prop, now) || !prop.value ||
        !std::holds_alternative<std::int64_t>(prop.value->data())) return {};
    const auto value = prop.value->value();
    if (value < 1 || value > 100) return {};
    return value;
}
}

namespace firefly {
inline actions::CandidateResult SafetyGate::applyRelativeBrightness(std::string_view original,
        const actions::CandidateResult& candidate, const runtime::DomainView& domain, std::int64_t confirmed) {
    const auto change = admin::brightnessChange(original, domain);
    if (!change || confirmed < 1 || confirmed > 100 || confirmed + change->delta < 1 ||
        confirmed + change->delta > 100) return actions::Unsupported{};
    const auto* action = std::get_if<actions::GenericAction>(&candidate);
    if (!action || action->targetId() != change->device || action->actionId() != change->action ||
        action->arguments().size() != 1 || action->arguments().begin()->first != change->field ||
        action->arguments().begin()->second != actions::Scalar(confirmed + change->delta)) return actions::Unsupported{};
    return domain.validate(candidate);
}
}

namespace firefly::admin {
// The model can confirm or veto the signed step. It never supplies a target,
// the current level or the absolute value passed to the executor.
inline bool confirmBrightnessStep(ContextModel& model, std::string_view original, std::int64_t delta, CommandResult& result) {
    const auto start = std::chrono::steady_clock::now();
    auto& timings = result.llmTimings;
    timings.task = "relative_brightness";
    result.path = CommandPath::LlmFallback;
    try {
        model.prepareCommandContext("Из поля text извлеки изменение яркости в процентных пунктах. "
            "Чуть или немного означает 10. Прибавь на 15 процентов → [15]. Сделай чуть темнее → [-10]. "
            "Ответ только [целое число]. Отрицание, условие, несколько команд, вопрос, нет просьбы → null.");
        timings.contextMs = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - start).count();
        result.rawOutput = model.invokeCommand(original, R"({"operation":"relative_brightness","output":"[signed integer] or null"})", &timings);
        const auto metrics = nlohmann::json::parse(model.inferenceMetrics());
        timings.prefillMs = metrics.value("prefill_ms", 0.0);
        timings.generationMs = metrics.value("generation_ms", 0.0);
        timings.outputTokens = metrics.value("output_tokens", 0);
        result.latencyMs = std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now() - start).count();
        if (llm::compactInteger(result.rawOutput) == delta) {
            result.decodeStatus = llm::DecodeStatus::Action;
            return true;
        }
        result.invalidModelOutput = result.rawOutput != "null";
        result.decodeStatus = result.invalidModelOutput ? llm::DecodeStatus::InvalidArguments : llm::DecodeStatus::Unsupported;
        result.reason = "Не удалось подтвердить изменение. Какую яркость установить в процентах?";
    } catch (...) {
        result.error = "model_unavailable";
        result.reason = "Модель недоступна. Яркость не изменена.";
    }
    return false;
}

// No device I/O. A relative amount must never fall through to the absolute parser as the new brightness.
inline std::optional<CommandResult> relativeBrightness(const RuntimeGeneration& generation, std::string_view original,
                                                       ContextModel* model = nullptr) {
    if (!validInput(original)) return {};
    const auto words = detail::words(original);
    const auto has = [&](std::string_view word) { return std::find(words.begin(), words.end(), word) != words.end(); };
    if (!(has("поярче") || has("ярче") || has("посветлее") || has("светлее") || has("темнее") || has("потемнее") ||
          has("потусклее") || has("тусклее") || ((has("прибавь") || has("убавь") || has("увеличь") || has("уменьши")) &&
          (has("яркость") || has("свет"))))) return {};
    const auto& catalog = generation.domain.snapshot()->configuration();
    if (model && std::none_of(catalog.devices.begin(), catalog.devices.end(), dimmableLight)) return {};
    CommandResult result;
    result.path = CommandPath::GroundingRejected;
    result.languageRoute = "BRIGHTNESS_REQUIRED";
    result.reason = "Уточните комнату и желаемую яркость в процентах.";
    result.indexMatch = generation.languageIndex->match(original);
    result.indexStatus = language::matchName(result.indexMatch.kind);
    result.grounding = generation.domain.resolve(original, false);
    if (result.indexMatch.kind == language::MatchKind::Invalid || result.indexMatch.kind == language::MatchKind::Ambiguous) return result;
    const auto change = brightnessChange(original, generation.domain);
    if (!change || (!result.indexMatch.targetId.empty() && result.indexMatch.targetId != change->device)) return result;
    // A constant-only binding cannot transmit the computed level.
    for (const auto& binding : catalog.bindings) {
        if (binding.targetId != change->device || binding.actionId != change->action) continue;
        const auto& argument = binding.executor == config::ExecutorKind::Http ? binding.http.argument : binding.modbus.argument;
        if (argument != change->field) return result;
    }
    const auto current = confirmedBrightness(generation.executor->production(), *change);
    if (!current) {
        result.reason = "Нет подтверждённой яркости включённого света. Какую яркость установить в процентах?";
        return result;
    }
    if (model) {
        if (!confirmBrightnessStep(*model, original, change->delta, result)) return result;
        // An inference may outlive the observation or race telemetry.
        if (confirmedBrightness(generation.executor->production(), *change) != current) {
            result.reason = "Данные о яркости изменились. Какую яркость установить в процентах?";
            return result;
        }
    }
    result.candidate = actions::GenericAction(change->action, change->device,
        {{change->field, actions::Scalar(*current + change->delta)}});
    result.safeCandidate = SafetyGate::applyRelativeBrightness(original, result.candidate, generation.domain, *current);
    result.action = generation.domain.validate(result.safeCandidate);
    if (std::holds_alternative<actions::Unsupported>(result.action)) {
        result.safetyRejected = true;
        result.reason = "Шаг выводит яркость за допустимые границы. Какую яркость установить в процентах?";
        return result;
    }
    result.languageRoute = "RELATIVE_BRIGHTNESS";
    result.path = model ? CommandPath::LlmFallback : CommandPath::FastPath;
    result.reason.clear();
    return result;
}
}
