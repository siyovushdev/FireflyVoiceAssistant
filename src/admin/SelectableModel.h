#pragma once
#include "CloudChat.h"
#include "firefly/admin/RuntimeGeneration.h"
#include "../config/Platform.h"

namespace firefly::admin {
// RuntimeGenerations owns the request lease. The local model still validates
// every configuration and stays available for an offline return to local mode.
class SelectableModel final : public ContextModel {
public:
    SelectableModel(ContextModel& local, const std::string& directory, const std::string& store,
                    ChatRequest chat = cloudChat);
    llm::CommandProtocol commandProtocol() const override { return local_.commandProtocol(); }
    int contextTokens() const override { return local_.contextTokens(); }
    bool ready() const override { return local_.ready(); }
    bool setupRequired() const override { return true; }
    LightWorker* lightWorker() const override { return cloudCommands() ? nullptr : local_.lightWorker(); }
    bool aiFirst() const override;
    bool cloudCommands() const override;
    bool cloudSetup() const override;
    std::string aiModels(std::string_view body) override;
    void useContext(const std::string& prompt) override;
    void prepareCommandContext(const std::string& prompt) override;
    std::string invokeCommand(std::string_view text, std::optional<std::string_view> contract,
                              CommandTimings* timings) override;
    void enterSetup() override;
    void leaveSetup(const std::string& prompt) override;
    void useAdminContext(const std::string& prompt, int budget) override;
    void useAdminDocumentContext(const std::string& prompt, int budget) override;
    std::string inferCommand(std::string_view text, std::string_view contract) override;
    std::string infer(std::string_view text) override;
    std::string inferAdmin(std::string_view text) override;
    std::string inferenceMetrics() const override;
private:
    struct Selection;
    void persist(const std::shared_ptr<Selection>& next);
    void probe(const CloudProfile& profile) const;
    ContextModel& local_;
    ChatRequest chat_;
    config::detail::FileDescriptor directory_;
    std::shared_ptr<Selection> selection_;
    std::string prompt_;
    int adminBudget_ = 0;
    bool admin_ = false, disabled_ = false;
};
}
