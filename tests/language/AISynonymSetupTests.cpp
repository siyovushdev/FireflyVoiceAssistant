#include "../admin/Support.h"
#include "SetupSession.h"
#include <iostream>

using admin_test::Json;
namespace {
void check(bool value, const char* text) { if (!value) throw std::runtime_error(text); }
// Inference seam only; proposal validation, private draft, Cancel/CAS/Apply/LKG
// and runtime generations are the real product implementations.
class Model final : public admin_test::Model {
public:
    bool opposite = false, cloud = false, wrongGroup = false;
    int grouped = 0, singles = 0;
    Json groupData;
    bool cloudSetup() const override { return cloud; }
    bool setupRequired() const override { return true; }
    void enterSetup() override {}
    void leaveSetup(const std::string& value) override { useContext(value); }
    void useAdminContext(const std::string& value, int) override { prompt = value; }
    std::string inferAdmin(std::string_view) override {
        ++inferences;
        if (prompt.find("Склони названия из DATA") != std::string::npos) {
            ++grouped;
            if (wrongGroup) return R"({"rooms":["в спальне"],"devices":["свет"]})";
            groupData = Json::parse(prompt.substr(prompt.rfind("DATA: ") + 6));
            return R"({"rooms":["на кухне"],"devices":["свет"]})";
        }
        if (prompt.rfind("Предложи только небольшой русский языковой профиль", 0) != 0)
            return R"({"ops":[["location","Кухня"],["power_device","Кухня","Свет"]]})";
        ++singles;
        const auto marker = prompt.rfind("DATA: ");
        check(marker != std::string::npos, "language profile DATA missing");
        const auto data = Json::parse(prompt.substr(marker + 6));
        if (data.contains("assignments")) {
            if (data.at("assignments")[0].at("value").get<bool>())
                return R"({"aliases":["включи","включите","вруби","врубай"]})";
            return opposite ? R"({"aliases":["врубай"]})" :
                R"({"aliases":["выключи","выключите","выключить","отключи","отключите","отключить","выруби","вырубай"]})";
        }
        if (data.contains("speech")) return R"({"aliases":["кухня"],"mentions":["кухня"],"locations":["на кухне"]})";
        if (opposite) return R"({"aliases":["включи свет"]})";
        return R"({"aliases":["свет"]})";
    }
};
}
int main(int argc, char** argv) {
    try {
        if (argc != 2) return 2;
        for (int scenario = 0; scenario != 4; ++scenario) {
            admin_test::Directory d;
            firefly::config::ConfigStore store(d.path);
            const auto original = store.initialize(firefly::config::ConfigLoader::fromFile(std::string(argv[1]) + "/config/empty-home.json"));
            Model model; model.opposite = scenario == 2; model.cloud = scenario == 0; model.wrongGroup = scenario >= 2;
            firefly::admin::RuntimeWorker worker(model);
            const auto call = [&](const Json& q) { return Json::parse(worker.handle(q.dump())); };
            check(call({{"method","apply"},{"configuration",Json::parse(original->canonicalJson())}}).value("ok",false), "initial runtime");
            const auto originalActive = Json::parse(worker.observe()).at("active");
            firefly::admin::SetupSession setup(store, call);
            auto view = setup.handle("start", {});
            const auto token = view.at("session_id");
            view = setup.handle("message", {{"session_id",token},{"version",view.at("version")},
                {"request_id","create-1"},{"atomic_message",true},
                {"text","Создай зону Кухня и свет на кухне, который можно включать и выключать"}});
            check(view.at("status") == "editing", "automatic setup completed");
            if (!model.wrongGroup) {
                check(model.inferences == 2 && model.grouped == 1 && !model.singles, "expected one plan and one language call");
                check(model.groupData == Json::parse(R"({"rooms":["Кухня"],"devices":["Свет"]})"), "only names belong in the language prompt");
            } else {
                check(model.grouped > 0 && model.singles >= 2, "wrong target did not fall back to individual profiles");
            }
            check(view.at("configuration").at("rooms").at(0).at("speech").at("locations") == Json::array({"на кухне"}),
                  "wrong or missing room form");
            check(model.opposite == !view.value("language_warning",std::string{}).empty(), "unexpected language warning state");
            bool foundOff = false;
            for (const auto& a : view.at("configuration").at("actions")) {
                check(a.at("speech_aliases").size()==8, "missing standard action aliases");
                if (a.at("assignments")[0].at("value").get<bool>()) continue;
                foundOff = true;
                const auto aliases = a.at("speech_aliases").get<std::vector<std::string>>();
                check(std::find(aliases.begin(),aliases.end(),"отключи") != aliases.end() &&
                      std::find(aliases.begin(),aliases.end(),"вырубай") != aliases.end(), "automatic semantic synonyms missing");
                check(std::find(aliases.begin(),aliases.end(),"выключить") != aliases.end(), "canonical alias erased");
                if (model.opposite) {
                    const auto before = model.inferences;
                    const auto profile = call({{"method","language_profile"},{"configuration",view.at("configuration")},
                                               {"entity","action"},{"id",a.at("id")}});
                    check(!profile.at("ok").get<bool>() && model.inferences>before, "explicit profile bypassed opposite phrase rejection");
                    check(std::find(aliases.begin(),aliases.end(),"врубай") == aliases.end(), "opposite model phrase admitted");
                }
            }
            check(foundOff, "missing off action");
            auto edited=view.at("configuration");
            auto& action=edited.at("actions")[0];
            const auto id=action.at("id").get<std::string>();
            action["speech_aliases"].push_back("фраза владельца");
            const auto merged=Json::parse(firefly::admin::setupPowerProfile(admin_test::catalog(edited),id)).at("aliases");
            check(std::find(merged.begin(),merged.end(),"фраза владельца")!=merged.end(), "custom alias erased");
            action["name"]="Особое действие";
            check(firefly::admin::setupPowerProfile(admin_test::catalog(edited),id).empty(), "custom action received template aliases");
            check(store.current()->contentHash() == original->contentHash(), "draft mutated store before Apply");
            check(Json::parse(worker.observe()).at("active") == originalActive, "draft changed active generation");
            check(Json::parse(worker.observe()).at("executions").empty(), "draft executed device");
            if (scenario == 1) {
                view = setup.handle("apply", {{"session_id",token},{"version",view.at("version")}});
                check(view.at("status") == "applied" && store.current()->contentHash() != original->contentHash(), "explicit Apply failed");
                const auto active = Json::parse(worker.observe()).at("active");
                check(active.at("hash") == store.current()->contentHash(), "active/stored mismatch");
                check(store.lastKnownGood().value()->contentHash() == store.current()->contentHash(), "LKG not published");
                check(Json::parse(worker.observe()).at("executions").empty(), "Apply executed device");
            } else {
                setup.handle("cancel", {{"session_id",token}});
                check(store.current()->contentHash() == original->contentHash(), "Cancel changed store");
                check(Json::parse(worker.observe()).at("active") == originalActive, "Cancel changed active generation");
            }
        }
        std::cout << "PASS AI synonym enrichment: automatic draft, preservation, Cancel/Apply/LKG, opposite phrase rejection, zero execution\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
