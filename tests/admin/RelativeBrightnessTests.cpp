#include "Support.h"
#include "RelativeBrightness.h"
#include <iostream>

using namespace firefly;
using admin_test::Json;
namespace {
void check(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }
constexpr auto id = "device_kitchen_light";
constexpr auto genericId = "device_generic_light";
constexpr auto brighter = "на кухне темновато, сделай чуть посветлее";
execution::StateObservation level(int value, std::string field = "brightness") {
    return {field == "level" ? genericId : id, {{field, actions::Scalar(std::int64_t{value})}}, 0, std::nullopt};
}
struct StepModel : admin_test::Model {
    bool fail = false;
    bool aiFirst() const override { return true; }
    std::function<void()> duringInference;
    std::string inferCommand(std::string_view original, std::string_view contract) override {
        if (fail) throw std::runtime_error("simulated timeout");
        if (duringInference) duringInference();
        check(contract.find("relative_brightness") != contract.npos, "wrong step contract");
        return infer(original);
    }
};
Json genericLight(const std::string& root) {
    std::ifstream file(root + "/tests/admin/v2/system.json"), templates(root + "/config/admin-templates.json");
    auto doc = Json::parse(file);
    auto room = admin_test::base(root)["rooms"][0];
    room["metadata"] = doc["rooms"][0]["metadata"];
    doc["rooms"] = Json::array({room});
    auto device = doc["devices"][0];
    const auto list = Json::parse(templates);
    const auto it = std::find_if(list.begin(), list.end(), [](const auto& t) { return t["id"] == "generic_light"; });
    check(it != list.end(), "generic_light template missing");
    const auto& light = *it;
    device["id"] = genericId; device["name"] = "Свет"; device["room_id"] = room["id"];
    device["metadata"]["type"] = light["type"]; device["state"] = light["state"];
    device["spoken_aliases"] = light["aliases"]; device["action_ids"] = {"power_on", "power_off", "set_level"};
    doc["devices"] = Json::array({device}); doc["actions"] = light["actions"];
    doc["connections"] = Json::array(); doc["bindings"] = Json::array(); doc["observations"] = Json::array();
    return doc;
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) return 2;
        admin_test::Model model;
        model.raw = admin_test::light(id, 10).dump();
        admin::RuntimeGenerations runtime(model);
        auto doc = admin_test::base(argv[1]);
        const auto catalog = admin_test::catalog(doc);
        runtime.apply(catalog);
        const auto reject = [&](const std::string& text) {
            const auto result = runtime.process(text, execution::ExecutionIntent::Playground);
            check(!result.execution && std::holds_alternative<actions::Unsupported>(result.command.action) &&
                result.command.languageRoute == "BRIGHTNESS_REQUIRED" && !result.command.reason.empty(), text);
        };
        const auto preview = [&](const std::string& text, const Json& expected) {
            const auto result = runtime.process(text);
            check(!result.execution && result.command.languageRoute == "RELATIVE_BRIGHTNESS" &&
                admin_test::typed(result.command.action) == expected, text + " " + result.command.reason);
        };
        const auto off = actions::GenericAction("action_set_brightness",id,{{"brightness", actions::Scalar(std::int64_t{0})}});
        check(SafetyGate::apply("можешь погасить свет на кухне?",off,runtime.current()->domain) == actions::CandidateResult(off), "polite OFF");
        for (const auto* phrase : {"можешь зажечь свет на кухне?", "можешь погасить свет вечером на кухне?"})
            check(std::holds_alternative<actions::Unsupported>(SafetyGate::apply(phrase,off,runtime.current()->domain)), phrase);
        reject(brighter);
        runtime.observe(level(0));
        reject(brighter);
        runtime.observe(level(40));
        preview(brighter, admin_test::light(id, 50));
        preview("Сделай свет на кухне чуть поярче, пожалуйста!", admin_test::light(id, 50));
        preview("Сделай свет на кухне немного темнее", admin_test::light(id, 30));
        preview("прибавь яркость на кухне на 10 процентов", admin_test::light(id, 50));
        preview("убавь яркость на кухне на двадцать пять процентов", admin_test::light(id, 15));
        preview("увеличь яркость на кухне на 60%", admin_test::light(id, 100));
        for (const auto text : {
            "на кухне темнее", "сделай чуть ярче", "если темно на кухне сделай чуть ярче",
            "сделай свет на кухне ярче", "сделай на кухне чуть темнее?", "на кухне не делай чуть ярче",
            "сделай на кухне чуть ярче и открой дверь", "сделай на кухне или в зале чуть ярче",
            "прибавь яркость на кухне на 10 или 20 процентов", "прибавь яркость на кухне на 10,5%",
            "прибавь яркость на двадцать на кухне пять процентов", "убавь яркость на кухне на двадцать% пять процентов",
            "убавь яркость на кухне на сколько-то процентов", "убавь яркость на кухне на 40%",
            "увеличь яркость на кухне на 70%", "прибавь яркость на кухне на -5%", "прибавь яркость на кухне на 0%"
        }) reject(text);
        const auto& domain = runtime.current()->domain;
        for (const auto& forged : {actions::GenericAction("action_set_brightness", id, {{"brightness", actions::Scalar(std::int64_t{10})}}),
                                   actions::GenericAction("action_set_brightness", "device_bedroom_light", {{"brightness", actions::Scalar(std::int64_t{50})}})})
            check(std::holds_alternative<actions::Unsupported>(SafetyGate::applyRelativeBrightness(
                "прибавь яркость на кухне на 10 процентов", forged, domain, 40)), "forged relative action");
        const auto change = admin::brightnessChange(brighter, domain);
        check(change.has_value(), "missing change");
        std::int64_t now = 100;
        execution::DeviceStateStore state(catalog, [&] { return now; });
        state.applyObservation(level(40));
        now += execution::kDefaultStateTtlMs;
        check(admin::confirmedBrightness(state, *change) == 40, "freshness boundary");
        ++now;
        check(!admin::confirmedBrightness(state, *change), "expired");
        state.applyObservation(level(40)); state.markUnreachable(id, state.nowMs());
        check(!admin::confirmedBrightness(state, *change), "unreachable");
        state.applyObservation(level(40)); state.observationDisconnected(id);
        check(!admin::confirmedBrightness(state, *change), "disconnected");
        auto& production = runtime.current()->executor->production();
        production.applyPrediction(id, level(40).properties, production.nowMs());
        reject(brighter);
        auto generic = genericLight(argv[1]);
        runtime.apply(admin_test::catalog(generic));
        runtime.observe(level(40, "level"));
        preview(brighter, {{"actionId","set_level"},{"targetId",genericId},{"arguments",{{"level",50}}}});
        preview("прибавь яркость на кухне на 10 процентов", {{"actionId","set_level"},{"targetId",genericId},{"arguments",{{"level",50}}}});
        auto second = generic["devices"][0];
        second["id"] = "extra_lamp"; second["name"] = "Бра"; second["spoken_aliases"] = {"бра"};
        generic["devices"].push_back(second);
        runtime.apply(admin_test::catalog(generic));
        runtime.observe(level(40, "level"));
        reject(brighter);
        generic["devices"].erase(1);
        generic["devices"][0]["metadata"]["type"] = "equipment";
        runtime.apply(admin_test::catalog(generic));
        runtime.observe(level(40, "level"));
        reject(brighter);
        check(model.inferences == 0 && runtime.history().empty(), "unexpected inference or hardware action");
        StepModel ai;
        check(!admin::relativeBrightness(*runtime.current(), brighter, &ai), "no dimmers should use regular AI route");
        admin::RuntimeGenerations checked(ai);
        checked.apply(catalog);
        checked.observe(level(40));
        ai.raw = "[10]";
        const auto answer = checked.process(brighter);
        check(answer.command.llmTimings.invoked && answer.command.llmTimings.task == "relative_brightness" &&
              admin_test::typed(answer.command.action) == admin_test::light(id, 50), "AI confirmation");
        ai.raw = "[-15]";
        check(admin_test::typed(checked.process("убавь яркость на кухне на 15%").command.action) ==
              admin_test::light(id, 25), "AI negative step");
        const auto veto = [&] {
            const auto answer = checked.process(brighter, execution::ExecutionIntent::Playground);
            check(!answer.execution && std::holds_alternative<actions::Unsupported>(answer.command.action) &&
                  !answer.command.reason.empty() && checked.history().empty(), "AI veto " + ai.raw);
        };
        for (const auto raw : {"null", "[-10]", "[50]", "[10,20]", "[10] garbage"}) { ai.raw = raw; veto(); }
        ai.fail = true; veto();
        ai.fail = false; ai.raw = "[10]";
        ai.duringInference = [&] { checked.current()->executor->production().observationDisconnected(id); };
        veto();
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
