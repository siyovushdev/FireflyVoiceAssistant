#include "SelectableModel.h"
#include "Support.h"
#include <algorithm>
#include <iostream>
#include <sys/stat.h>
#include <thread>

using namespace firefly::admin;
using admin_test::Json;
namespace {
constexpr char Route[] = "/api/ai/models";
constexpr char Key[] = "test-private-api-key";
constexpr char Room[] = R"({"complete":true,"ops":[["location","Кабинет"]]})";
constexpr char Command[] = "Поставь свет на кухне на сорок процентов";
constexpr char Question[] = "Как прошёл запуск?";
constexpr char PlanText[] = "Включи торшер, а вентилятор выключи";
constexpr char PlanRules[] = "Верни JSON-массив пар [номер устройства, 1 для включения или 0 для выключения].";
constexpr char PlanSchema[] = R"({"task":"power_plan","devices":[[1,"Торшер","Гостиная","свет"],[2,"Вентилятор","Мастерская",""]]})";
constexpr char PlanAnswer[] = "[[1,1],[2,0]]";
void check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
struct Local : admin_test::Model {
    firefly::llm::CommandProtocol commandProtocol() const override {
        return firefly::llm::CommandProtocol::StableCompact;
    }
    int entries = 0, setups = 0;
    void enterSetup() override { ++entries; }
    void useAdminContext(const std::string& value, int) override { prompt = value; }
    std::string inferAdmin(std::string_view) override { ++setups; return Room; }
};
struct Recognizer : firefly::voice::SpeechRecognizer {
    std::string text = Question;
    firefly::voice::RecognitionResult recognize(const std::vector<float>&) override { return {true,text,{},0}; }
};
Json call(Api& api, const std::string& path, const Json& body = nullptr, int status = 200) {
    const auto reply = api.handle(body.is_null() ? "GET" : "POST",path,body.is_null() ? "" : body.dump());
    check(reply.body.find(Key) == std::string::npos && reply.body.find("api_key") == std::string::npos, "secret exposed");
    if (reply.status != status) {
        std::cerr << path << " expected " << status << " got " << reply.status << '\n';
        throw std::runtime_error("unexpected response");
    }
    return Json::parse(reply.body);
}
Json save(int version, const std::string& commands, const std::string& setup) {
    return {{"action","save"},{"version",version},{"commands",commands},{"setup",setup},
            {"consent",commands != "local" || setup != "local"}};
}
}
int main(int argc, char** argv) try {
    check(argc == 2, "expected source root");
    admin_test::Directory home, keys;
    firefly::config::ConfigStore store(home.path);
    std::ifstream input(std::string(argv[1]) + "/config/demo/v1-kitchen.json");
    auto config = Json::parse(input);
    config["system"]["voice_dialogue"] = {{"responses","brief"},{"questions_enabled",true}};
    store.initialize(admin_test::catalog(config));
    const auto original = store.current()->contentHash();
    Local local;
    local.raw = "[40]";
    int probes = 0, commands = 0, setups = 0;
    std::string answer = "[ 40 ]", probeAnswer = "[ 1 ]";
    bool providerDown = false;
    const auto chat = [&](const CloudProfile& p, std::string_view system, std::string_view user, int budget, bool admin) -> std::string {
        check(p.apiKey == Key && system.find(Key) == system.npos && user.find(Key) == user.npos, "unexpected key");
        if (providerDown) throw std::runtime_error("provider offline");
        if (user == "Проверка соединения.") {
            ++probes;
            check(!admin && system.find("кухн") == system.npos, "probe should be synthetic");
            return probeAnswer;
        }
        if (admin) {
            ++setups;
            check(p.provider == "openrouter" && p.model == "org/large" && budget > 0, "wrong setup profile");
            check(system.find("Кабинет") != system.npos, "missing setup text");
            return Room;
        }
        ++commands;
        check(p.provider == "openai" && p.model == "small" && budget == 128, "wrong command profile");
        const auto request = Json::parse(user);
        if (request.at("text") == PlanText) {
            check(system == PlanRules && request == Json{{"text",PlanText},{"schema",Json::parse(PlanSchema)}},
                  "power plan prompt or schema changed");
            return PlanAnswer;
        }
        if (request.at("text") == Question) {
            check(request.at("schema").at("choices").size() == 5, "invalid question schema");
            return "[ 3 ]";
        }
        check(request.at("text") == Command && request.contains("schema"), "invalid command envelope");
        return answer;
    };
    const auto file = keys.path + "/ai-models.json";
    std::string one, two;
    int version = 0;
    {
        SelectableModel model(local, keys.path, home.path, chat);
        RuntimeWorker worker(model);
        LocalRuntimeClient client(worker);
        Api api(store, client);
        api.initializeRuntime();
        auto settings = call(api,Route);
        check(settings.at("enabled") && settings.at("commands") == "local" && settings.at("setup") == "local" &&
              settings.at("ai_first")==false && !model.aiFirst() &&
              !std::filesystem::exists(file) && !probes && !commands && !setups, "local default or boot egress");
        Json add{{"action","add"},{"provider","openai"},{"model","small"},{"api_key",Key},{"version",0}};
        auto rejected = add;
        rejected["url"] = "https://example.invalid/";
        call(api,Route,rejected,422);
        rejected = add;
        rejected["provider"] = "untrusted";
        call(api,Route,rejected,422);
        check(!probes, "bad profile sent to provider");
        providerDown = true;
        call(api,Route,add,502);
        check(!std::filesystem::exists(file), "failed add saved a key");
        providerDown = false;
        settings = call(api,Route,add);
        one = settings.at("profiles").at(0).at("id");
        check(settings.at("version") == ++version && settings.at("commands") == "local", "add changed assignment");
        call(api,Route,add,409);
        add.update({{"provider","openrouter"},{"model","org/large"},{"version",version}});
        settings = call(api,Route,add);
        check(settings.at("version") == ++version, "second add");
        for (const auto& profile : settings.at("profiles"))
            if (profile.at("provider") == "openrouter") two = profile.at("id");
        check(!two.empty() && one != two, "missing profile");
        struct stat st{};
        check(::stat(file.c_str(),&st)==0 && (st.st_mode&0777)==0600 && st.st_nlink==1, "private file mode");
        call(api,Route,{{"action","test"},{"id",one},{"version",version}});
        probeAnswer = "[1.0]";
        call(api,Route,{{"action","test"},{"id",one},{"version",version}},502);
        check(probes == 4, "probe count");
        rejected = save(version,one,two);
        rejected["ai_first"] = true;
        rejected["consent"] = false;
        call(api,Route,rejected,422);
        rejected = save(version,"local","local");
        rejected["ai_first"] = 1;
        call(api,Route,rejected,422);
        call(api,Route,save(version,"missing","local"),422);
        check(call(api,Route).at("version") == version && !model.aiFirst(), "rejected mutation changed settings");

        // A real command holds the request lease throughout parsing and inference.
        local.block = true;
        std::thread task([&]{ api.handle("POST","/api/test-command",Json{{"text",Command}}.dump()); });
        bool entered = false;
        {
            std::unique_lock<std::mutex> lock(local.mutex);
            entered = local.cv.wait_for(lock,std::chrono::seconds(3),[&]{ return local.entered; });
        }
        const auto concurrent = api.handle("POST",Route,save(version,one,two).dump());
        { std::lock_guard<std::mutex> lock(local.mutex); local.release = true; }
        local.cv.notify_all();
        task.join();
        check(entered && concurrent.status == 409, "selection accepted mid-command");

        const auto exercise = [&](bool remoteCommands, bool remoteSetup) {
            const auto priorCommands = commands, priorSetups = setups, priorLocal = local.inferences;
            const auto priorEntries = local.entries, priorAdmin = local.setups;
            const auto cmd = remoteCommands ? one : "local";
            const auto setup = remoteSetup ? two : "local";
            const auto value = call(api,Route,save(version,cmd,setup));
            check(value.at("commands")==cmd && value.at("setup")==setup && value.at("version")==++version,
                  "independent choices");
            const auto priorRefreshes = local.refreshes;
            const auto result = call(api,"/api/test-command",{{"text",Command}});
            check(result.at("result")==admin_test::light("device_kitchen_light",40) &&
                  result.at("execution").is_null() && result.at("route")==(remoteCommands?"cloud":"rkllm"), "command result/route");
            check(commands-priorCommands == int(remoteCommands) && local.inferences-priorLocal == int(!remoteCommands),
                  "wrong command inference count");
            check(result.at("llm").at("invoked") && result.at("llm").at("cloud")==remoteCommands &&
                  local.refreshes-priorRefreshes == int(!remoteCommands), "incorrect command backend or local context refresh");
            const auto state = call(api,"/api/setup/start",Json::object());
            check(state.at("active") && state.at("status")=="editing", "setup did not open");
            auto duringSetup = save(version,cmd,setup);
            duringSetup["ai_first"] = true;
            check(call(api,Route,duringSetup,409).at("errors")[0].at("code")=="setup_in_progress" && !model.aiFirst(),
                  "mode changed during setup");
            const auto session = state.at("session_id");
            const auto draft = call(api,"/api/setup/message",{{"session_id",session},{"version",state.at("version")},
                    {"request_id","cloud-room"},{"text","Создай зону Кабинет."},{"atomic_message",true}});
            const auto& rooms = draft.at("configuration").at("rooms");
            check(!draft.at("message_incomplete") && draft.at("status")=="editing" &&
                  rooms.size() == state.at("configuration").at("rooms").size()+1 &&
                  std::count_if(rooms.begin(),rooms.end(),[](const auto& room){ return room.at("name")=="Кабинет"; })==1,
                  "private room proposal");
            for (const auto& room : rooms)
                if (room.at("name")=="Кабинет") check(room.at("metadata").at("origin") ==
                    (remoteSetup ? "imported" : "local_ai"), "draft model provenance");
            check((setups > priorSetups) == remoteSetup && (local.setups > priorAdmin) == !remoteSetup &&
                  (local.entries > priorEntries) == !remoteSetup, "wrong setup route");
            check(store.current()->contentHash()==original, "proposal published without Apply");
            if (remoteSetup && remoteCommands) {
                const auto applied = call(api,"/api/setup/apply",{{"session_id",session},{"version",draft.at("version")}});
                const auto saved = Json::parse(store.current()->canonicalJson());
                check(applied.at("status")=="applied" && !applied.at("active") &&
                      std::count_if(saved.at("rooms").begin(),saved.at("rooms").end(),[](const auto& room) {
                          return room.at("name")=="Кабинет" && room.at("metadata").at("origin")=="imported" &&
                                 room.at("metadata").at("confirmed")==true;
                      })==1, "cloud room not confirmed on Apply");
            } else {
                check(!call(api,"/api/setup/cancel",{{"session_id",session}}).at("active") &&
                      store.current()->contentHash()==original, "cancel persisted changes");
            }
            check(call(api,"/api/test-command",{{"text",Command}}).at("route")==(remoteCommands?"cloud":"rkllm"), "return to command mode");
        };
        exercise(false,false);
        exercise(false,true);
        exercise(true,false);
        exercise(true,true);
        check(probes==4 && call(api,"/api/config/export").dump().find("org/large")==std::string::npos, "unexpected network or export");
        call(api,Route,{{"action","remove"},{"version",version},{"id",two}},422);
        Recognizer recognizer;
        firefly::voice::Utterance utterance;
        utterance.audio.resize(16000);
        utterance.speech = {0,16000};
        const auto priorQuestions = commands, priorRefreshes = local.refreshes;
        const auto question = worker.processVoice(recognizer, utterance);
        const auto voice = Json::parse(worker.observe()).at("last_voice");
        check(question.route == "OPERATIONAL_QUESTION" && !question.replyText.empty() &&
              question.llmTimings.invoked && voice.at("llm").at("cloud") &&
              commands == priorQuestions + 1 && local.refreshes == priorRefreshes, "question used local command context");
        recognizer.text = "Как прошёл запуск с паролем?";
        const auto blocked = worker.processVoice(recognizer, utterance);
        check(blocked.llmTimings.task == "operational_question" && !blocked.llmTimings.invoked &&
              commands == priorQuestions + 1 && local.refreshes == priorRefreshes, "private question counted as a cloud request");
        const auto sent = commands;
        bool rejectedContext = false;
        firefly::CommandTimings timings;
        try { (void)model.invokeCommand(Command, R"({"name":"192.168.10.2"})", &timings); }
        catch (const firefly::config::ConfigError& e) { rejectedContext = e.code == "cloud_private_input"; }
        check(rejectedContext && commands == sent && !timings.invoked, "private command context sent or invocation reported");
        answer = "[999]";
        check(call(api,"/api/test-command",{{"text",Command}}).at("result").contains("unsupported"), "ungrounded response accepted");
        providerDown = true;
        const auto count = local.inferences;
        const auto unavailable = call(api,"/api/test-command",{{"text",Command}},422);
        check(unavailable.at("execution").is_null() && local.inferences==count && unavailable.at("llm").at("invoked") &&
              unavailable.at("llm").at("cloud"), "provider error executed, fell back or lost attempt");
        const auto profiles = call(api,Route).at("profiles");
        auto enable = save(version,one,two);
        enable["ai_first"] = true;
        const auto enabled = call(api,Route,enable);
        check(enabled.at("version")==++version && enabled.at("ai_first")==true && model.aiFirst() &&
              enabled.at("profiles")==profiles, "mode change altered selection or profiles");
        enable["ai_first"] = false;
        call(api,Route,enable,409);
        check(model.aiFirst(), "stale mode change");

        providerDown = false;
        const auto beforePlan = commands, beforeContext = local.refreshes;
        model.prepareCommandContext(PlanRules);
        firefly::CommandTimings plan;
        check(model.invokeCommand(PlanText, PlanSchema, &plan) == PlanAnswer && plan.invoked &&
              commands == beforePlan + 1 && local.refreshes == beforeContext && local.inferences == count,
              "cloud power plan used wrong backend or changed the reply");
        auto privatePlan = Json::parse(PlanSchema);
        privatePlan["devices"][0][1] = "Торшер 192.168.10.2";
        firefly::CommandTimings denied;
        bool privateRejected = false, sizeRejected = false;
        try { (void)model.invokeCommand(PlanText, privatePlan.dump(), &denied); }
        catch (const firefly::config::ConfigError& e) { privateRejected = e.code == "cloud_private_input"; }
        auto oversized = std::string(PlanSchema);
        oversized.resize(1025, ' ');
        try { (void)model.invokeCommand(PlanText, oversized, &denied); }
        catch (const std::invalid_argument&) { sizeRejected = true; }
        check(privateRejected && sizeRejected && !denied.invoked && commands == beforePlan + 1,
              "private or oversized plan reached the provider");
        providerDown = true;
    }
    {
        admin_test::Directory legacy;
        const auto path = legacy.path + "/ai-models.json";
        auto old = Json::parse(firefly::config::detail::readFile(file));
        old.erase("ai_first");
        std::ofstream(path) << old.dump();
        ::chmod(path.c_str(),0600);
        SelectableModel model(local,legacy.path,home.path,chat);
        const auto settings = Json::parse(model.aiModels(""));
        check(!model.aiFirst() && settings.at("ai_first")==false && settings.at("version")==version &&
              settings.at("commands")==one && settings.at("setup")==two, "legacy settings did not load");
    }
    {
        SelectableModel model(local,keys.path,home.path,chat);
        RuntimeWorker worker(model);
        LocalRuntimeClient client(worker);
        Api api(store,client);
        const auto beforeBoot = local.refreshes;
        api.initializeRuntime();
        check(local.refreshes > beforeBoot, "cloud configuration skipped local admission");
        const auto state = call(api,Route);
        check(state.at("version")==version && state.at("commands")==one && state.at("setup")==two &&
              state.at("ai_first")==true && model.aiFirst(), "selection lost after restart");
        check(call(api,Route,save(version++,"local","local")).at("ai_first")==true, "legacy save reset mode");
        auto disable = save(version++,"local","local");
        disable["ai_first"] = false;
        check(call(api,Route,disable).at("ai_first")==false && !model.aiFirst(), "could not restore rules mode");
        const auto beforeLocal = local.refreshes;
        check(call(api,"/api/test-command",{{"text",Command}}).at("route")=="rkllm" && local.refreshes > beforeLocal,
              "offline return to local");
        for (const auto& id : {one,two}) call(api,Route,{{"action","remove"},{"id",id},{"version",version++}});
        check(call(api,Route).at("profiles").empty() && firefly::config::detail::readFile(file).find(Key)==std::string::npos,
              "profile deletion did not remove secrets");
    }
    const auto inaccessible = [&](const std::string& directory) {
        SelectableModel model(local,directory,home.path,chat);
        check(!model.cloudSetup() && !model.cloudCommands(),"unsafe storage enabled cloud");
        try { (void)model.aiModels(""); }
        catch (const firefly::config::ConfigError& e) { return e.code == "ai_models_storage"; }
        return false;
    };
    check(inaccessible(home.path), "home used for credentials");
    ::chmod(file.c_str(),0644);
    check(inaccessible(keys.path), "readable secret accepted");
    ::unlink(file.c_str());
    check(::symlink("/dev/null",file.c_str()) == 0, "symlink fixture");
    check(inaccessible(keys.path), "symlink accepted");
    std::cout << "Cloud model selection, four routes, private drafts, locking, storage and offline recovery passed\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
