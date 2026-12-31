#pragma once
#include "firefly/admin/RuntimeWorker.h"
#include "firefly/admin/AdminTranscriber.h"
#include "firefly/admin/HealthModel.h"
#include "firefly/config/ConfigStore.h"
#include "firefly/execution/MqttCredentials.h"
#include "firefly/admin/LocalMqttBrokerControl.h"
#include <memory>
#include <string>
namespace firefly::admin {
struct HttpReply {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::string body;
};
class Api final {
public:
    Api(config::ConfigStore& store, RuntimeClient& runtime, AdminTranscriber* transcriber = nullptr,
        std::string mqttCredentialsDirectory = execution::MqttCredentials::DefaultDirectory,
        std::shared_ptr<LocalMqttBrokerControl> mqttBrokerControl = {});
    ~Api();
    HttpReply handle(std::string_view method, std::string_view path, std::string_view body, std::string_view setupOwner = {}, bool compact = false);
    // Boot: reconcile store, apply current or Last Known Good, update health.
    void initializeRuntime();
    HealthModel& health();
    const HealthModel& health() const;
    void noteAdminListening();
    void noteStt(bool ready, std::string detail = {});
    // Optional late attach so Admin HTTP can listen before STT construction.
    void attachTranscriber(AdminTranscriber* transcriber);
    void beginShutdown();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
