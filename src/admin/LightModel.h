#pragma once
#include "firefly/LightWorker.h"
#include "firefly/admin/RuntimeGeneration.h"
#include <stdexcept>

namespace firefly::admin {
// 9H classifies a command against the current catalog. It has no generative
// context and cannot stand in for the separate AI Setup model.
class LightModel final : public ContextModel {
public:
    explicit LightModel(const std::string& directory)
        : worker_("/usr/bin/python3", directory + "/worker.py", directory + "/model") {}
    LightWorker* lightWorker() const override { return &worker_; }
    llm::CommandProtocol commandProtocol() const override { return llm::CommandProtocol::StableCompact; }
    void useContext(const std::string&) override {
        if (!ready()) throw std::runtime_error("9H Light unavailable");
    }
    int contextTokens() const override { return 0; }
    bool ready() const override { return worker_.available(); }
    bool setupRequired() const override { return true; }
    void enterSetup() override { throw std::runtime_error("admin_model_not_configured"); }
    std::string infer(std::string_view) override { throw std::runtime_error("9H Light requires a catalog"); }
private:
    mutable LightWorker worker_;
};
}
