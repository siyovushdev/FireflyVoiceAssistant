#include "firefly/admin/LightCatalog.h"
#include "LightModel.h"
#include "firefly/config/ConfigValidator.h"
#include <nlohmann/json.hpp>
#include <iostream>

using namespace firefly;
using Json = nlohmann::json;

namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

config::Configuration fixture() {
    config::Configuration cfg;
    cfg.schemaVersion = 2;
    cfg.system.id = "system_test";
    cfg.system.name = "Тест";
    cfg.system.locale = "ru-RU";
    cfg.system.interpretationProfile = "legacy_m4_v1";
    config::Room room;
    room.id = "office";
    room.name = "Кабинет";
    room.mentions = {"кабинет"};
    room.locations = {"в кабинете"};
    cfg.rooms.push_back(room);
    room.id = "shop";
    room.name = "Тестовая мастерская";
    room.mentions = {"тестовая мастерская"};
    room.locations = {"в мастерской"};
    cfg.rooms.push_back(room);

    config::ActionDefinition on;
    on.id = "supply";
    on.operation = config::Operation::AssignState;
    on.name = "Включить";
    on.aliases = {"включи"};
    on.assignments = {{"power", std::nullopt, actions::Scalar(true)}};
    on.enabled = true;
    cfg.actions.push_back(on);
    auto off = on;
    off.id = "disconnect";
    off.name = "Выключить";
    off.aliases = {"выключи"};
    off.assignments.front().value = actions::Scalar(false);
    cfg.actions.push_back(off);

    config::StateField power;
    power.id = "power";
    power.name = "Питание";
    power.type = "boolean";
    power.unit.clear();
    power.initial = actions::Scalar(false);
    config::Device lamp;
    lamp.enabled = true;
    lamp.kind = config::DeviceKind::Generic;
    lamp.id = "fixture";
    lamp.name = "Лампа";
    lamp.spokenAliases = {"лампа"};
    lamp.roomId = "office";
    lamp.actionIds = {"supply", "disconnect"};
    lamp.state = {power};
    cfg.devices.push_back(lamp);
    lamp.id = "task";
    lamp.name = "Рабочая лампа";
    lamp.spokenAliases = {"рабочая лампа"};
    lamp.roomId = "shop";
    cfg.devices.push_back(lamp);
    return cfg;
}
}

// A scripted worker tests routing and failure handling, never model accuracy.
void runtimeChecks(const std::string& directory) {
    admin::LightModel model(directory);
    admin::RuntimeGenerations runtime(model);
    runtime.apply(config::ConfigValidator::validate(fixture()));
    const auto run = [&](std::string_view text) {
        return runtime.process(text, execution::ExecutionIntent::None, "preview");
    };
    const auto denied = run("Включи лампу в кабинете");
    require(denied.command.path == CommandPath::Light && !denied.execution &&
            std::holds_alternative<actions::Unsupported>(denied.command.action), "no parser fallback");
    const auto accepted = run("Пожалуйста, включи лампу в кабинете");
    const auto* typed = std::get_if<actions::GenericAction>(&accepted.command.action);
    require(!accepted.execution && typed && typed->targetId() == "fixture" && typed->actionId() == "supply", "preview");
    require(!run("Где включить лампу").clarification.empty(), "ask for a full command");
    require(runtime.beginRequest()->classifyOperationalQuestion("Лампа в кабинете работает") == "[1]", "read only");
    require(!run(std::string(193, 'x')).command.llmTimings.invoked, "length limit");
    require(!runtime.previewLocalPower("Включи лампу", runtime.current()->id), "no speculative Qwen");
    try { runtime.enterSetup(); throw std::logic_error("unexpected setup"); }
    catch (const std::runtime_error& e) { require(std::string(e.what()) == "admin_model_not_configured", "setup disabled"); }
    require(!runtime.setupBlocked() && runtime.modelReady(), "available after setup rejection");
    const auto lost = run("Остановить процесс");
    require(!lost.command.error.empty() && !runtime.modelReady(), "lost worker");
    require(std::holds_alternative<actions::Unsupported>(run("Включи лампу в кабинете").command.action),
            "no execution on failure");
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "path to IPC fixture");
        runtimeChecks(argv[1]);
        auto cfg = fixture();
        const runtime::DomainView domain(config::ConfigValidator::validate(cfg));
        const auto index = Json::parse(admin::lightIndex(domain));
        require(index["objects"]["лампу"] == Json::array({0}), "accusative");
        require(index["objects"]["рабочую лампу"] == Json::array({1}), "compound accusative");
        require(index["locations"]["в тестовой мастерской"] == Json::array({"shop"}), "location grammar");
        require(!index.contains("bindings") && !index.contains("connections"), "private catalog data");
        const auto decode = [](const auto& view, std::string_view text, Json answer) {
            return admin::lightAction(view, text, answer.dump());
        };
        const Json on = {{"action","on"},{"device","fixture"},{"unit",nullptr},{"value",nullptr},{"why","allow"}};
        const auto phrase = "Пожалуйста, включи лампу в кабинете";
        auto result = decode(domain, phrase, on);
        require(result && result->targetId() == "fixture" && result->actionId() == "supply" &&
                result->arguments().empty(), "typed power mapping");
        auto off = on;
        off["device"] = "task";
        off["action"] = "off";
        result = decode(domain, "Выключи рабочую лампу в тестовой мастерской", off);
        require(result && result->actionId() == "disconnect" && result->targetId() == "task", "compound target");
        require(!decode(domain, "Включи рабочую лампу", on), "more specific alias");
        require(!decode(domain, "Включи лампу в мастерской", on), "wrong room");
        require(!decode(domain, "Погаси лампу", on), "opposite polarity");
        require(!decode(domain, "Включи и выключи лампу", on), "contradiction");
        require(!decode(domain, "Включи", on), "missing target");
        require(!decode(domain, "Включи лампу на ноль процентов", on), "contradictory spoken state");
        require(!decode(domain, "Включи лампу на 0%", on), "contradictory percentage");
        for (auto op : {"ask","reject","status","open","inc","unknown"}) {
            auto bad = on;
            bad["action"] = op;
            require(!decode(domain, phrase, bad), "unsupported action");
        }
        auto bad = on;
        bad["value"] = true;
        require(!decode(domain, phrase, bad), "unexpected argument");
        bad = on;
        bad["device"] = "absent";
        require(!decode(domain, phrase, bad), "unknown device");
        bad = on;
        bad["extra"] = 1;
        require(!decode(domain, phrase, bad), "extra field");
        require(!admin::lightAction(domain, phrase, "{"), "malformed JSON");
        require(!admin::lightAction(domain, phrase, R"({"action":"off","action":"on","device":"fixture","value":null,"unit":null,"why":"allow"})"), "duplicate key");

        auto ambiguous = cfg;
        ambiguous.devices[1].spokenAliases.push_back("лампа");
        const runtime::DomainView shared(config::ConfigValidator::validate(ambiguous));
        require(!decode(shared, "Включи лампу", on), "ambiguous device");
        require(decode(shared, phrase, on).has_value(), "room disambiguates");
        ambiguous.devices[1].enabled = false;
        const runtime::DomainView disabled(config::ConfigValidator::validate(ambiguous));
        require(!decode(disabled, "Включи лампу", on) &&
                !decode(disabled, "Выключи рабочую лампу", off), "disabled target");
        auto denied = cfg;
        denied.restrictions.push_back({{"restriction","Запрет"}, "fixture", "supply"});
        require(!decode(runtime::DomainView(config::ConfigValidator::validate(denied)), phrase, on), "explicit deny");
        auto duplicate = cfg;
        duplicate.actions.push_back(cfg.actions.front());
        duplicate.actions.back().id = "extra";
        duplicate.actions.back().aliases = {"запитай"};
        duplicate.devices.front().actionIds.push_back("extra");
        require(!decode(runtime::DomainView(config::ConfigValidator::validate(duplicate)), phrase, on), "duplicate operation");

        config::StateField level;
        level.id = "level";
        level.name = "Яркость";
        level.maximum = 90;
        level.initial = actions::Scalar(std::int64_t{10});
        cfg.devices.front().state.push_back(level);
        auto set = cfg.actions.front();
        set.id = "dimmer";
        set.name = "Яркость";
        set.aliases = {"установи яркость"};
        set.parameters = {level};
        set.assignments = {{"level","level",std::nullopt}};
        cfg.actions.push_back(set);
        cfg.devices.front().actionIds.push_back("dimmer");
        const runtime::DomainView dimmer(config::ConfigValidator::validate(cfg));
        const auto command = "Установи яркость лампы на 40%";
        const auto text = "Лампа, установи яркость на 40%";
        const Json value = {{"action","set"},{"device","fixture"},{"unit","%"},{"value",40},{"why","allow"}};
        result = decode(dimmer, text, value);
        require(result && result->arguments().at("level").value() == 40, "typed percentage");
        require(!decode(dimmer, command, value), "undeclared genitive");
        require(!decode(dimmer, "Лампа, установи яркость на 35%", value), "wrong original percentage");
        for (const auto& wrong : Json::array({91, true, "40", 40.0, -1})) {
            bad = value;
            bad["value"] = wrong;
            require(!decode(dimmer, text, bad), "invalid scalar");
        }
        bad = value;
        bad["unit"] = "C";
        require(!decode(dimmer, text, bad), "wrong unit");
        std::cout << "Light catalog tests passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
