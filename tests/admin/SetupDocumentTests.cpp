#include "Support.h"
#include "AdminSetupDocument.h"
#include "firefly/admin/AdminDraft.h"
#include "AdminSetupPlanning.h"
#include "SetupSession.h"
#include "firefly/config/ConfigStore.h"
#include <iostream>
using namespace firefly::admin;
using admin_test::Json;
int main(int argc,char** argv) {
    int checks=0,failures=0;
    const auto check=[&](bool value,const char* name){++checks;if(!value){++failures;std::cerr<<"FAIL "<<name<<'\n';}};
    const auto rejects=[](const auto& operation){try{operation();return false;}catch(const std::exception&){return true;}};
    try {
        if(argc!=2)throw std::runtime_error("source root required");
        auto empty=firefly::config::ConfigLoader::fromFile(std::string(argv[1])+"/config/empty-home.json");
        admin_test::Directory directory;firefly::config::ConfigStore store(directory.path);store.initialize(empty);
        const auto baseHash=store.current()->contentHash();
        std::string longRequest = "Длинное описание: Создай зону Кабинет и лампу в кабинете, которую можно включать и выключать.\n";
        for(int i=0;i<70;++i)longRequest += "Лампа имеет только питание, без яркости и других возможностей.\n";
        const auto deferred = longRequest + "HTTP и MQTT пока не настраивай. Если требуется авторизация, не придумывай логин и пароль. Оставь этот вопрос для меня.";
        check(!stagedSetupDocument(deferred) && setupDocumentPrompt(empty,deferred).find("power_setup")==std::string::npos,
              "excluded transports keep the complete request in logical device mode");
        check(!stagedSetupDocument(longRequest + "Не настраивай MQTT, HTTP и Modbus TCP.") &&
              !stagedSetupDocument(longRequest + "Название «MQTT»."),
              "shared exclusions and quoted names do not request connections");
        for (const std::string tail : {"MQTT используй, HTTP не настраивай.", "HTTP не настраивай, настрой MQTT.", "Подключи через Modbus."}) {
            check(stagedSetupDocument(longRequest+tail) && setupDocumentPrompt(empty,tail).find("power_setup")!=std::string::npos,
                  "explicit transport keeps connection planning in both document sizes");
        }
        const auto checkDeviceRequest=[&](const std::string& text,const std::string& zone,const std::string& device) {
            Json response={{"complete",true},{"ops",Json::array({Json::array({"location",zone})})}};
            bool missingDevice=false;
            try {decodeSetupDocument(response.dump(),empty,text);}
            catch(const std::invalid_argument& error) {
                missingDevice=std::string(error.what()).find("incomplete_setup_document:")==0&&setup_source::mentions(error.what(),device);
            }
            check(missingDevice,"complete marker cannot hide the requested device behind its zone");
            response["ops"].push_back(Json::array({"power_device",zone,device}));
            const auto cfg=Json::parse(decodeSetupDocument(response.dump(),empty,text)).at("configuration");
            check(cfg.at("devices").size()==1&&cfg.at("devices")[0].at("name")==device&&cfg.at("actions").size()==2,
                  "complete power plan accepted with the requested device and both actions");
        };
        checkDeviceRequest(deferred,"Кабинет","Лампа");
        checkDeviceRequest("У меня мастерская, в ней вентилятор. Хочу включать и выключать его голосом. Добавь мастерскую и вентилятор с таким управлением.",
                           "Мастерская","Вентилятор");
        const std::string onlyZone=R"({"complete":true,"ops":[["location","Кабинет"]]})";
        check(!rejects([&]{decodeSetupDocument(onlyZone,empty,"Создай зону Кабинет. Лампу не добавляй, включать и выключать её будем позже.");}),
              "mentioning a future capability does not request a device");
        check(!Json::parse(decodeSetupDocument(R"({"question":"Какое устройство создать?"})",empty,deferred)).contains("configuration"),
              "a clarification remains available without a partial configuration");
        Json wire={{"ops",Json::array({Json::array({"location","Кухня"}),Json::array({"power_device","Кухня","Свет"}),Json::array({"location","Кабинет"}),Json::array({"power_device","Кабинет","Лампа"})})},{"complete",true}};
        std::string input="У меня кухня и кабинет. Добавь Кухня, Свет, Кабинет, Лампа; оба устройства только включать и выключать. ";
        for(int i=0;i<20;++i)input+="Я описываю существующие помещения и хочу сначала увидеть весь план, без отправки команд и без автоматического применения.\n";
        auto result=Json::parse(decodeSetupDocument(wire.dump(),empty,input));
        check(result.at("configuration").at("rooms").size()==2&&result.at("configuration").at("devices").size()==2,"long Russian whole document creates complete multi-zone plan");
        check(result.at("proposal_scope")=="configuration"&&!result.at("saved")&&!result.at("applied"),"private configuration proposal markers");
        auto missing=wire;missing.erase("complete");check(rejects([&]{decodeSetupDocument(missing.dump(),empty,input);}),"long document missing completeness acknowledgement rejected");
        missing=wire;missing["complete"]=false;check(rejects([&]{decodeSetupDocument(missing.dump(),empty,input);}),"explicit incomplete result rejected");
        missing=wire;missing["complete"]="true";check(rejects([&]{decodeSetupDocument(missing.dump(),empty,input);}),"typed completeness marker");
        auto duplicate=wire;duplicate["ops"].push_back(wire["ops"][0]);check(Json::parse(decodeSetupDocument(duplicate.dump(),empty,input)).at("configuration").at("rooms").size()==2,"exact repeat deduplicated without duplicate zone");
        auto excess=wire;while(excess["ops"].size()<13)excess["ops"].push_back(wire["ops"][0]);check(rejects([&]{decodeSetupDocument(excess.dump(),empty,input);}),"oversized operation list fails rather than truncating");
        check(rejects([&]{decodeSetupDocument(wire.dump(),empty,input+" Лампа не добавляй.");}),"late negative before imperative preserved");
        check(rejects([&]{decodeSetupDocument(wire.dump(),empty,input+" Не добавляй Лампа.");}),"late negative after imperative preserved");
        check(Json::parse(decodeSetupDocument(wire.dump(),empty,input+" И настрой UDP подключение.")).value("rejected",false),"unsupported tail rejects whole proposal");
        check(rejects([&]{validateSetupDocumentInput("Создай MQTT: password=private-value");}),"password rejected before model and persistence");
        check(rejects([&]{validateSetupDocumentInput("Пароль не знаю");}),"credentials discussion stays outside model document");
        check(!rejects([&]{validateSetupDocumentInput("MQTT без пароля. Пароль введу отдельно.");}),"separate credential entry is an allowed value-free instruction");
        check(rejects([&]{validateSetupDocumentInput("MQTT без пароля: private-value");}),"benign-prefix wording cannot hide an actual secret");
        std::ifstream credentialFile(std::string(argv[1])+"/tests/admin/setup-credential-cases.json");
        const auto credentialCases=Json::parse(credentialFile);
        for(const auto& item:credentialCases) {
            const auto& text = item.at("text").get_ref<const std::string&>();
            check(rejects([&]{ validateSetupDocumentInput(text); }) == item.at("blocked").get<bool>(),
                  "shared setup credential policy");
            if (item.at("blocked").get<bool>())
                check(rejects([&]{ validateCloudInput(text); }), "credentials rejected before cloud inference");
        }
        validateCloudInput("Добавь лампу в кабинет секретаря");
        validateCloudInput("Включи desk-lamp-test");
        check(rejects([&]{decodeSetupDocument("```json\n{}\n```",empty,input);}),"malformed response rejected");

        Json mqtt={{"ops",Json::array({Json::array({"location","Кухня"}),Json::array({"power_device","Кухня","Свет"}),
            Json::array({"connection","Брокер",{{"type","mqtt"},{"network",{{"host","127.0.0.1"},{"port",1883}}},{"mqtt",{{"tls",false}}}}}),
            Json::array({"binding","Кухня","Свет","ON","Брокер",{{"mqtt",{{"topic","home/light/set"},{"payload","ON"},{"qos",0},{"retain",false}}}}}),
            Json::array({"binding","Кухня","Свет","OFF","Брокер",{{"mqtt",{{"topic","home/light/set"},{"payload","OFF"},{"qos",0},{"retain",false}}}}}),
            Json::array({"observe","Кухня","Свет","Брокер",{{"mqtt",{{"topic","home/light/state"},{"format","text"},{"field","power"},{"true_payload","ON"},{"false_payload","OFF"},{"qos",0}}},{"fields",Json::object()}}})})},{"complete",true}};
        const std::string mqttText="Создай Кухня, Свет включать и выключать. MQTT Брокер 127.0.0.1 порт 1883, topic home/light/set, ON включает, OFF выключает. Состояние home/light/state format=text ON/OFF.";
        auto connected=Json::parse(decodeSetupDocument(mqtt.dump(),empty,mqttText));
        const auto withPower="Создай зону Кухня и устройство Свет с включением и выключением"+mqttText.substr(mqttText.find('.'));
        check(Json::parse(decodeSetupDocument(mqtt.dump(),empty,withPower)).at("configuration")==connected.at("configuration"),
              "the preposition before a power capability is not part of the MQTT device name");
        check(connected.at("configuration").at("connections").size()==1&&connected.at("configuration").at("bindings").size()==2&&connected.at("configuration").at("observations").size()==1,"real MQTT config schema accepts explicit semantic connection mapping observation transaction");
        check(store.current()->contentHash()==baseHash,"proposal never saves active ConfigStore");
        auto priorConnection=connected.at("configuration");
        priorConnection["connections"][0]["enabled"]=false;
        priorConnection["connections"][0]["mqtt"]["credentials_id"]="iot_credentials";
        priorConnection["bindings"]=Json::array();priorConnection["observations"]=Json::array();
        const auto priorCatalog=admin_test::catalog(priorConnection);
        {
            // Exercise the real worker and prompt builders, with no network or device access.
            struct CloudModel : admin_test::Model {
                bool cloudSetup() const override { return true; }
                bool setupRequired() const override { return true; }
                void enterSetup() override {}
            } cloud;
            RuntimeWorker worker(cloud);
            const auto invoke = [&](const Json& request) { return Json::parse(worker.handle(request.dump())); };
            check(invoke({{"method","apply"},{"configuration",Json::parse(empty->canonicalJson())}}).at("ok") &&
                  invoke({{"method","setup_enter"}}).at("cloud_setup"), "cloud test enters Setup");
            const auto message = [&](const std::string& text) {
                return invoke({{"method","dialogue"},{"configuration",priorConnection},{"text",text},{"focus",Json::array()}});
            };
            for (const std::string input : {"Добавь устройство по MQTT", "Создай HTTP запрос", "Адрес 192.168.11.44",
                     "Создай лампу 192.168.11.44", "Лампа по адресу fd00::1","Лампа hub.example.org", "Мой API_KEY=private",
                     "Лампа gsk_synthetic", "Лампа AIzaTESTONLY123", "Лампа pza_synthetic",
                     "Лампа xai-synthetic", "Лампа bce-v3/ALTAK-synthetic/fixture", "Лампа sk-ant-synthetic",
                     "Настрой Modbus порт 502", "Bearer private", "Задай токен private", "Укажи credentials_id iot_credentials"}) {
                const auto blocked = message(input);
                check(!blocked.at("ok").get<bool>() && blocked.at("errors").at(0).at("code") == "cloud_private_input",
                      "sensitive user input refused before cloud inference");
            }
            check(!message("Создай " + std::string(1900,'x') + " MQTT").at("ok").get<bool>() && cloud.inferences == 0,
                  "transport planner cannot disclose the full document or catalog");
            cloud.raw = R"({"complete":true,"ops":[["location","Кабинет"]]})";
            check(message("Создай зону Кабинет. Без подключений.").at("ok") && cloud.inferences == 1,
                  "logical setup still reaches the cloud model");
            const auto logical = setup_document::compactCatalog(priorCatalog, true);
            check(cloud.prompt.find("CATALOG=" + logical.dump()) != std::string::npos && !logical.contains("connections")
                  && logical.at("devices").at(0).at("name") == "Свет" && !logical.at("devices").at(0).at("state").at(0).contains("initial"),
                  "cloud prompt uses only names, actions and safe field schemas");
            const auto copilot = copilotPrompt(priorCatalog, true);
            for (const auto* secret : {"127.0.0.1", "iot_credentials", "Брокер", "home/light", "1883"})
                check(cloud.prompt.find(secret) == std::string::npos && copilot.find(secret) == std::string::npos,
                      "cloud setup and copilot omit connection details");
            check(setupDocumentPrompt(priorCatalog).find("iot_credentials") != std::string::npos &&
                  copilotPrompt(priorCatalog).find("iot_credentials") != std::string::npos, "local prompts keep the full connection catalog");
            const auto& device = priorConnection.at("devices").at(0);
            check(actionDraftPrompt(priorCatalog, device.at("id").get<std::string>(), true).find("\"initial\"") == std::string::npos,
                  "cloud action prompt omits initial values");
            const auto& action = priorConnection.at("actions").at(0);
            const auto language = languageProfilePrompt(priorCatalog, "action", action.at("id").get<std::string>(), false, true);
            check(language.find("DATA: " + Json{{"name",action.at("name")}}.dump()) != std::string::npos,
                  "cloud language follow-up includes only the entity name");
        }
        {
            bool cloud = true;
            int calls = 0;
            SetupSession session(store, [&](const Json& request) {
                Json reply{{"ok",true}};
                if (request.at("method") == "setup_enter" && cloud) reply["cloud_setup"] = true;
                if (request.at("method") == "dialogue") {
                    ++calls;
                    reply["suggestion"] = {{"status","ambiguous"},{"summary","Уточните зону."}};
                }
                return reply;
            });
            auto state = session.handle("start", Json::object());
            const auto send = [&](const std::string& text, bool atomic) {
                return session.handle("message", {{"session_id",state.at("session_id")},{"version",state.at("version")},
                    {"request_id",cloud ? "remote" : "local"},{"text",text},{"atomic_message",atomic}});
            };
            const auto refused = [&](const std::string& text) {
                try { send(text, false); }
                catch (const firefly::config::ConfigError& e) { return e.code == "cloud_private_input"; }
                return false;
            };
            check(refused("Создай зону. Лампа 192.168.11.44") && calls == 0 &&
                  session.handle("status", {}).at("version") == 0, "legacy sentence splitting cannot split an address across requests");
            session.handle("cancel", {{"session_id",state.at("session_id")}});
            cloud = false; // Legacy entry reply omits cloud_setup.
            state = session.handle("start", Json::object());
            check(send(mqttText, true).at("status") == "clarification_required" && calls == 1, "local mode accepts an explicit network request");
            session.handle("cancel", {{"session_id",state.at("session_id")}});
            cloud = true;
            state = session.handle("resume", {{"async_enter",true}});
            // The async status is published before its final fsync releases the
            // session lock. Retry only explicit refusals prior to admission.
            bool blocked = false;
            for (int wait = 0; wait < 200; ++wait) {
                try { blocked = refused("Кухня"); break; }
                catch (const std::runtime_error& error) {
                    const std::string reason = error.what();
                    if (reason != "setup_entering" && reason != "setup_busy") throw;
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            }
            check(blocked && calls == 1, "cloud resume blocks a clarification carrying an earlier local network request");
            session.handle("cancel", {{"session_id",state.at("session_id")}});
        }
        const auto edit=Json::parse(decodeSetupDocument(R"({"ops":[["connection","Брокер",{"type":"mqtt","network":{"host":"127.0.0.2","port":1883}}]],"complete":true})",priorCatalog,"Измени MQTT Брокер host 127.0.0.2 port 1883"));
        check(edit.at("configuration").at("connections")[0].at("mqtt").at("credentials_id")=="iot_credentials" &&
              edit.at("configuration").at("connections")[0].at("enabled")==false,"partial connection edit preserves credentials reference and disabled state");
        auto incompleteMqtt=mqtt;incompleteMqtt["ops"].erase(incompleteMqtt["ops"].begin()+4);
        check(rejects([&]{decodeSetupDocument(incompleteMqtt.dump(),empty,mqttText+" payload ON, payload OFF.");}),"explicit MQTT OFF mapping cannot be silently omitted");
        const std::string observationOnly="Для Света в Кухня MQTT Брокер: topic home/light/newstate, format text, field power, true_payload ON, false_payload OFF.";
        auto changedObservation=mqtt["ops"][5];changedObservation[4]["mqtt"]["topic"]="home/light/newstate";
        check(!rejects([&]{decodeSetupDocument(Json{{"ops",Json::array({changedObservation})},{"complete",true}}.dump(),admin_test::catalog(connected.at("configuration")),observationOnly);}),"read-only true_payload does not require an invented write command");
        check(rejects([&]{decodeSetupDocument(Json{{"ops",Json::array({mqtt["ops"][5]})},{"complete",true}}.dump(),admin_test::catalog(connected.at("configuration")),"Для Света в Кухня MQTT Брокер: topic home/light/state, format text, field power, true_payload OFF, false_payload ON.");}),"an unchanged old read mapping cannot override a newly explicit inverse mapping");
        auto qosObservation=mqtt["ops"][5];qosObservation[4]["mqtt"]["qos"]=1;
        check(!rejects([&]{decodeSetupDocument(Json{{"ops",Json::array({qosObservation})},{"complete",true}}.dump(),admin_test::catalog(connected.at("configuration")),"Для Света в Кухня измени MQTT Брокер QoS 1 независимого состояния, остальные настройки сохрани.");}),"QoS-only edit preserves the already admitted unchanged read mapping");
        const Json flatMqtt={{"ops",Json::array({mqtt["ops"][0],mqtt["ops"][1],
            Json::array({"mqtt_connection","Брокер","127.0.0.1",1883,false,nullptr}),
            Json::array({"mqtt_binding","Кухня","Свет","ON","Брокер","home/light/set","ON",0,false}),
            Json::array({"mqtt_binding","Кухня","Свет","OFF","Брокер","home/light/set","OFF",0,false}),
            Json::array({"mqtt_observe","Кухня","Свет","Брокер","home/light/state","power","ON","OFF",0})})},{"complete",true}};
        check(Json::parse(decodeSetupDocument(flatMqtt.dump(),empty,mqttText)).at("configuration")==connected.at("configuration"),"scalar MQTT wire uses identical original-fact and configuration validation");
        check(rejects([&]{decodeSetupDocument(R"({"ops":[["location","Кухня"],["power_device","Кухня","Свет"]],"complete":true})",empty,"Создай Кухня и Свет включать и выключать, подключи по MQTT, адрес ещё не сообщил");}),"missing connection facts cannot produce a complete semantic-only prefix");
        auto invented=mqtt;invented["ops"][2][2]["network"]["host"]="127.0.0.2";
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"invented host rejected");
        invented=mqtt;invented["ops"][2][2]["network"]["port"]=188;
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"port cannot match a substring of another number");
        invented=mqtt;invented["ops"][3][5]["mqtt"]["payload"]="TOGGLE";
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"invented payload rejected");
        invented=mqtt;invented["ops"][5][4]["mqtt"]["topic"]="home/other/state";
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"invented observation topic rejected");
        invented=mqtt;invented["ops"][2][2]["mqtt"]["password"]="private-value";
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"model cannot place raw secret in config");
        check(rejects([&]{decodeSetupDocument(mqtt.dump(),empty,mqttText+" Но без подключений.");}),"late global no-connect restriction wins over model");
        invented=mqtt;invented["ops"][3][5]["mqtt"]["retain"]=true;
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,mqttText);}),"retain true not inferred");
        check(rejects([&]{setup_document::facts(Json{{"mqtt",{{"tls",true}}}},Json(),"MQTT TLS false; retain true");}),"retain true cannot authorize TLS true");
        check(rejects([&]{setup_document::facts(Json{{"mqtt",{{"retain",true}}}},Json(),"MQTT TLS true; retain false");}),"TLS true cannot authorize retained publishing");
        check(rejects([&]{setup_document::facts(Json{{"mqtt",{{"tls",true}}}},Json{{"mqtt",{{"tls",false}}}},"MQTT TLS false");}),"existing TLS false cannot be silently changed");
        check(!rejects([&]{setup_document::facts(Json{{"mqtt",{{"tls",true},{"retain",true}}}},Json(),"MQTT TLS true; retain true");}),"explicit TLS and retain opt-ins remain supported");
        const auto connectedCatalog=admin_test::catalog(connected.at("configuration"));
        auto keepOn=Json{{"ops",Json::array({mqtt["ops"][3]})},{"complete",true}};
        keepOn["ops"][0][5]["mqtt"]["qos"]=1;
        check(!rejects([&]{decodeSetupDocument(keepOn.dump(),connectedCatalog,"Для Света в Кухня измени только QoS включения через MQTT Брокер на 1");}),"selected ON mapping can reuse its own unchanged facts");
        auto wrongOn=keepOn;wrongOn["ops"][0][5]["mqtt"]["payload"]="OFF";
        check(rejects([&]{decodeSetupDocument(wrongOn.dump(),connectedCatalog,"Для Света в Кухня измени только QoS включения через MQTT Брокер на 1");}),"selected ON mapping cannot borrow another action's OFF payload");

        Json http={{"ops",Json::array({Json::array({"location","Кухня"}),Json::array({"power_device","Кухня","Свет"}),
            Json::array({"connection","HTTP стенд",{{"type","http"},{"http",{{"base_url","http://127.0.0.1:9001"},{"base_path",""}}}}}),
            Json::array({"binding","Кухня","Свет","ON","HTTP стенд",{{"http",{{"method","POST"},{"path","/set"},{"body",{{"power",true}}},{"expected_status",200}}}}}),
            Json::array({"observe","Кухня","Свет","HTTP стенд",{{"http",{{"method","GET"},{"path","/state"},{"expected_status",200}}},{"fields",{{"power","power"}}}}})})},{"complete",true}};
        const std::string httpText="Создай Кухня Свет включать и выключать. HTTP стенд http://127.0.0.1:9001. Включение: POST /set body {\"power\":true}. Состояние: GET /state поле power.";
        auto httpResult=Json::parse(decodeSetupDocument(http.dump(),empty,httpText));
        check(httpResult.at("configuration").at("bindings").size()==1&&httpResult.at("configuration").at("observations").size()==1,"explicit HTTP creation and observed state config");
        invented=http;invented["ops"][3][5]["http"]["path"]="/factory-reset";check(rejects([&]{decodeSetupDocument(invented.dump(),empty,httpText);}),"invented HTTP path rejected");
        invented=http;invented["ops"][3][5]["http"]["body"]["power"]=false;check(rejects([&]{decodeSetupDocument(invented.dump(),empty,httpText);}),"invented HTTP body value rejected");
        Json modbus={{"ops",Json::array({Json::array({"location","Стенд"}),Json::array({"power_device","Стенд","Реле"}),
            Json::array({"connection","Контроллер",{{"type","modbus_tcp"},{"network",{{"host","127.0.0.1"},{"port",1502}}},{"modbus",{{"unit_id",1}}}}}),
            Json::array({"binding","Стенд","Реле","ON","Контроллер",{{"modbus",{{"function",5},{"address",10},{"data_type","boolean"},{"value",true}}}}}),
            Json::array({"observe","Стенд","Реле","Контроллер",{{"modbus",{{"function",1},{"address",11},{"field","power"},{"data_type","boolean"}}},{"fields",Json::object()}}})})},{"complete",true}};
        const std::string modbusText="Создай Стенд и Реле включать и выключать. Контроллер Modbus TCP 127.0.0.1 порт 1502 unit_id 1. ON function 5 address 10 data_type boolean value true; состояние function 1 address 11 поле power boolean.";
        auto modbusResult=Json::parse(decodeSetupDocument(modbus.dump(),empty,modbusText));
        check(modbusResult.at("configuration").at("connections")[0].at("type")=="modbus_tcp"&&modbusResult.at("configuration").at("bindings").size()==1,"explicit Modbus TCP plan admitted by real config schema");
        invented=modbus;invented["ops"][3][5]["modbus"]["address"]=12;
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,modbusText);}),"invented Modbus address rejected");
        invented=modbus;invented["ops"][3][5]["modbus"]["address"]=1;
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,modbusText);}),"Unit ID or function number cannot stand in for labelled register address");
        invented=modbus;invented["ops"][2][2]["modbus"]["unit_id"]=2;
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,modbusText);}),"invented Modbus unit rejected");
        auto rtu=modbus;rtu["ops"][2][2]={{"type","modbus_rtu"},{"serial",{{"port","/dev/ttyUSB0"},{"baud_rate",9600},{"parity","even"},{"stop_bits",1}}},{"modbus",{{"unit_id",1}}}};
        const std::string rtuText="Создай Стенд и Реле включать и выключать. Контроллер Modbus RTU /dev/ttyUSB0 baud_rate 9600 parity even stop_bits 1 unit_id 1. ON function 5 address 10 data_type boolean value true; состояние function 1 address 11 поле power boolean.";
        check(Json::parse(decodeSetupDocument(rtu.dump(),empty,rtuText)).at("configuration").at("connections")[0].at("type")=="modbus_rtu","explicit Modbus RTU draft without opening serial device");
        invented=rtu;invented["ops"][2][2]["serial"]["port"]="/dev/ttyUSB1";
        check(rejects([&]{decodeSetupDocument(invented.dump(),empty,rtuText);}),"invented serial path rejected");
        const std::string perDevice="Создай Кухня, Свет включать и выключать. Добавь Телевизор в Кухня, без управления.";
        const Json perWire={{"ops",Json::array({Json::array({"location","Кухня"}),Json::array({"power_device","Кухня","Свет"}),Json::array({"power_device","Кухня","Телевизор"})})}};
        const auto perResult=Json::parse(decodeSetupDocument(perWire.dump(),empty,perDevice));
        check(perResult.at("configuration").at("devices")[0].at("action_ids").size()==2&&perResult.at("configuration").at("devices")[1].at("action_ids").empty(),"model cannot copy power capabilities from lamp to explicitly unconfigured TV");
        auto semantic=admin_test::catalog(result.at("configuration"));
        check(rejects([&]{decodeSetupDocument(R"({"ops":[["delete_device","Кухня","Свет"]]})",semantic,"Расскажи какие устройства настроены");}),"unrequested model deletion rejected");
        check(rejects([&]{decodeSetupDocument(R"({"ops":[["rename_device","Кухня","Свет","Новый"]]})",semantic,"Переименуй его в Новый");}),"model cannot select referent without unambiguous focus");
        // The generic old Copilot API cannot bypass original-document grounding.
        check(rejects([&]{decodeCopilotProposal(Json{{"status","ok"},{"summary","test"},{"operations",Json::array({{{"op","setup_connection"},{"name","x"},{"settings",{{"type","mqtt"}}}}})}}.dump(),empty);}),"document-only transport operations unavailable to legacy decoder");
        std::ifstream mixedFile(std::string(argv[1])+"/tests/admin/setup-mixed-document.json");
        const auto mixed=Json::parse(mixedFile);const auto mixedText=mixed.at("text").get<std::string>();
        const auto mixedResult=Json::parse(decodeSetupDocument(mixed.at("response").dump(),empty,mixedText));
        const auto& full=mixedResult.at("configuration");
        check(full.at("rooms").size()==3&&full.at("devices").size()==4&&full.at("connections").size()==4&&full.at("bindings").size()==8&&full.at("observations").size()==3,"owner's complete natural mixed transport document expands atomically");
        check(mixedResult.at("operations").size()==22,"compact wire retains all 22 operations beyond old 12 limit");
        auto encodedBodies=mixed.at("response");
        for(const int i:{3,5})encodedBodies["ops"][1][5][i]=encodedBodies["ops"][1][5][i].dump();
        check(Json::parse(decodeSetupDocument(encodedBodies.dump(),empty,mixedText)).at("configuration")==full,"strict JSON-encoded HTTP body objects have identical meaning and grounding");
        encodedBodies["ops"][1][5][3]="{\"on\":true";
        check(rejects([&]{decodeSetupDocument(encodedBodies.dump(),empty,mixedText);}),"malformed encoded HTTP body is never repaired");
        encodedBodies["ops"][1][5][3]="true";
        check(rejects([&]{decodeSetupDocument(encodedBodies.dump(),empty,mixedText);}),"encoded scalar cannot replace HTTP object");
        const auto mixedExisting=Json::parse(decodeSetupDocument(mixed.at("response").dump(),semantic,mixedText));
        check(mixedExisting.at("configuration").at("devices").size()==semantic->configuration().devices.size()+4,"mixed document coexists with existing Свет and Лампа");
        check(setup_document::mentionedTargets("Рабочая лампа",{"Лампа","Рабочая лампа"})==std::set<std::string>{"Рабочая лампа"},"long device name does not also select its shorter existing suffix");
        check(setup_document::mentionedTargets("Лампа и Рабочая лампа",{"Лампа","Рабочая лампа"}).size()==2,"independent mention of short name remains a distinct target");
        auto objects=mixed.at("response");
        for(auto& op:objects["ops"])op=Json{{"op",op[0]},{"zone",op[1]},{"device",op[2]},{"connection",op[4]},{"commands",op[5]},{"observation",op[6]}};
        check(Json::parse(decodeSetupDocument(objects.dump(),empty,mixedText)).at("configuration")==full,"named compact JSON objects use identical strict expansion with device-derived connection names");
        objects["ops"][0]["surprise"]="ignored?";
        check(rejects([&]{decodeSetupDocument(objects.dump(),empty,mixedText);}),"named compact operation rejects unknown members");
        auto occupied=connected.at("configuration");occupied["connections"][0]["name"]="Торшер";
        const auto collision=Json::parse(decodeSetupDocument(mixed.at("response").dump(),admin_test::catalog(occupied),mixedText));
        check(std::find(collision.at("configuration").at("connections").begin(),collision.at("configuration").at("connections").end(),occupied.at("connections")[0])!=collision.at("configuration").at("connections").end(),"default connection name collision preserves the existing connection exactly");
        Json inventory=Json::array(),parts=Json::array();
        for(const auto& op:mixed["response"]["ops"]) {
            inventory.push_back(Json::array({op[1],op[2],op[4][0]}));
            parts.push_back(Json{{"connection",op[4]},{"commands",op[5]},{"observation",op[6]}});
        }
        int stages=0;
        const SetupDocumentCall stagedCall=[&](const std::string&,std::string_view original,int budget,const std::function<std::string(std::string_view)>& decode,int retries) {
            check(original==mixedText,"every planning stage receives the complete original request");
            check(budget==384&&retries==(stages?0:1),"stages share one format retry and use bounded small responses");
            const auto raw=stages==0?Json{{"devices",inventory}}:parts.at(stages-1);
            try {
                const auto decoded=Json::parse(decode(raw.dump()));
                return Json{{"ok",true},{"suggestion",decoded},{"retry_count",stages++?0:1},{"trace",Json::array()}};
            } catch(const std::exception&) {
                ++stages;return Json{{"ok",false},{"retry_count",0},{"trace",Json::array()}};
            }
        };
        const auto staged=planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall);
        check(stages==5&&staged.at("ok")==true&&staged.at("suggestion").at("configuration")==mixedExisting.at("configuration"),"staged model results become one unchanged complete-document validated plan");
        stages=0;const auto safeParts=parts;parts[2]["commands"][2]=1234;
        check(planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall).at("ok")==false,"stage validation rejects an invented fact before the final plan");
        parts=safeParts;stages=0;parts[0]["connection"][4]="iot_credentials";
        const auto borrowed=planSetupDocument(priorCatalog,mixedText,Json::array(),"",stagedCall);
        check(!borrowed.at("ok").get<bool>()&&stages==2&&!borrowed.contains("suggestion"),"new endpoint cannot borrow an existing catalog credential; rejected during its own stage");
        parts=safeParts;stages=0;parts[1]["connection"][1]="http://192.168.68.111:1883";
        const auto crossed=planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall);
        check(!crossed.at("ok").get<bool>()&&stages==3,"HTTP device cannot borrow MQTT endpoint even when both numbers occur in original document");
        parts=safeParts;stages=0;parts[0]["observation"]=nullptr;
        check(!planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall).at("ok").get<bool>()&&stages==2,"stated independent MQTT state cannot be omitted in its stage");
        parts=safeParts;stages=0;parts[0]["connection"].back()=1000;parts[1]["connection"].back()=2000;
        const auto defaults=planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall);
        check(defaults.at("ok")==true&&defaults.at("suggestion").at("configuration")==mixedExisting.at("configuration"),"server owns default and explicit source timeout; model guesses cannot cross devices");
        check(setupConnectionTimeout("MQTT порт 1883") == 2000&&setupConnectionTimeout("Тайм-аут: 1000 мс.")==1000,"source timeout or unchanged application default");
        check(rejects([&]{setupConnectionTimeout("Тайм-аут: 2 секунды");})&&rejects([&]{setupConnectionTimeout("timeout 1000; timeout 2000");}),"unsupported timeout units and contradictions require clarification");
        check(rejects([&]{setupConnectionTimeout("timeout -1");})&&rejects([&]{setupConnectionTimeout("timeout 1.5 ms");})&&rejects([&]{setupConnectionTimeout("timeout 2 minutes");}),"timeout parser cannot discard minus, decimal or unknown units");
        parts=safeParts;stages=0;parts[1]=Json{{"question","Уточните HTTP-порт"}};
        const auto question=planSetupDocument(semantic,mixedText,Json::array(),"",stagedCall);
        check(stages==3&&question.at("suggestion").value("rejected",false)&&!question.at("suggestion").contains("configuration"),"a later clarification cannot expose an accepted prefix");
        parts=safeParts;stages=0;auto instant=std::chrono::steady_clock::time_point{};std::vector<int> offered;
        const auto timed=planSetupDocument(semantic,mixedText,Json::array(),"",
            [&](const std::string&,std::string_view,int,const std::function<std::string(std::string_view)>& decode,int retries) {
                offered.push_back(retries);const auto raw=stages?parts.at(stages-1):Json{{"devices",inventory}};
                ++stages;instant+=std::chrono::seconds(90);
                return Json{{"ok",true},{"suggestion",Json::parse(decode(raw.dump()))},{"retry_count",0},{"trace",Json::array()}};
            },[&]{return instant;});
        check(timed.at("ok")==true&&offered==std::vector<int>({1,1,1,1,0})&&timed.at("retry_count")==0,"late stage can complete once without reserving or inventing an unused format retry");
        for(const auto& device:full.at("devices"))check(device.at("action_ids").size()==2,"separate ON/OFF specification lines preserve power actions");
        for(const auto& connection:full.at("connections"))check(connection.at("timeout_ms")== (connection.at("type")=="mqtt"?2000:1000),"explicit per-connection timeout preserved");
        auto badMixed=mixed.at("response");badMixed["ops"][0][4][1]="192.168.68.199";
        check(rejects([&]{decodeSetupDocument(badMixed.dump(),empty,mixedText);}),"compact decoder does not bypass endpoint grounding");
        badMixed=mixed.at("response");badMixed["ops"][1][4][1]="http://192.168.68.120:9999";
        check(rejects([&]{decodeSetupDocument(badMixed.dump(),empty,mixedText);}),"composed HTTP URL cannot invent a port");
        badMixed=mixed.at("response");badMixed["ops"][0][5][2]="TOGGLE";
        check(rejects([&]{decodeSetupDocument(badMixed.dump(),empty,mixedText);}),"compact decoder rejects invented payload");
        badMixed=mixed.at("response");badMixed["ops"][0][6]=Json::array({"http","/state",Json::object(),200});
        check(rejects([&]{decodeSetupDocument(badMixed.dump(),empty,mixedText);}),"compact observation cannot cross transports");
        check(rejects([&]{decodeSetupDocument(mixed.at("response").dump(),empty,mixedText+" Не добавляй Подсветка.");}),"compact plan respects final exclusions");
        check(rejects([&]{decodeSetupDocument(mixed.at("response").dump(),admin_test::catalog(full),mixedText);}),"compact create cannot replace an existing device");
        check(store.current()->contentHash()==baseHash,"all forced negative outputs leave real store unchanged");
    } catch(const std::exception& error) {++failures;std::cerr<<"EXCEPTION "<<error.what()<<'\n';}
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
