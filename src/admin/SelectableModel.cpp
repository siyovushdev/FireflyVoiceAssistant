#include "SelectableModel.h"
#include "CloudPrivacy.h"
#include "firefly/InputPolicy.h"
#include "firefly/RkllmEngine.h"
#include <algorithm>
#include <cerrno>
#include <filesystem>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

namespace firefly::admin {
namespace {
using config::detail::FileDescriptor;
constexpr char File[] = "ai-models.json";
constexpr std::size_t MaxProfiles = 16;
#ifdef FIREFLY_RKLLM_2
constexpr char LocalLabel[] = "Qwen3-4B-Instruct-2507 W8A8";
#else
constexpr char LocalLabel[] = "Qwen3-4B W8A8";
#endif
[[noreturn]] void storageFailure() {
    throw config::ConfigError("ai_models_storage", "", "Не удалось подтвердить настройки ИИ. Проверьте закрытый каталог и перечитайте настройки.");
}
[[noreturn]] void invalid(const char* message = "Проверьте параметры модели и ключ доступа.") {
    throw config::ConfigError("ai_models_invalid", "", message);
}
std::string randomId() {
    unsigned char bytes[16];
    if (::getrandom(bytes, sizeof(bytes), 0) != sizeof(bytes)) storageFailure();
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    for (auto byte : bytes) { id += hex[byte >> 4]; id += hex[byte & 15]; }
    return id;
}
void checkDirectory(int fd) {
    struct stat s{};
    if (::fstat(fd, &s) || !S_ISDIR(s.st_mode) || s.st_uid != ::geteuid() || (s.st_mode & 0777) != 0700)
        storageFailure();
}
}

struct SelectableModel::Selection {
    std::int64_t version = 0;
    bool aiFirst = false;
    std::string commands = "local", setup = "local";
    std::map<std::string, CloudProfile> profiles;

    void add(CloudProfile profile) {
        validateCloudProfile(profile);
        if (profiles.size() >= MaxProfiles) invalid("Сначала удалите одну из 16 сохранённых моделей.");
        for (const auto& pair : profiles)
            if (pair.second.provider == profile.provider && pair.second.model == profile.model)
                invalid("Эта модель уже добавлена у выбранного провайдера.");
        const auto id = profile.id;
        if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != id.npos ||
            !profiles.emplace(id, std::move(profile)).second) invalid();
    }
    void select(const Json& value) {
        if (!value.at("ai_first").is_boolean()) invalid();
        aiFirst = value.at("ai_first").get<bool>();
        commands = value.at("commands").get<std::string>();
        setup = value.at("setup").get<std::string>();
        if ((commands != "local" && !profiles.count(commands)) || (setup != "local" && !profiles.count(setup)))
            invalid("Выберите доступную модель для каждого режима.");
    }
    Json document(bool privateFile) const {
        Json list = Json::array();
        for (const auto& [id, p] : profiles) {
            Json entry{{"id",id},{"provider",p.provider},{"model",p.model}};
            if (privateFile) entry["api_key"] = p.apiKey;
            list.push_back(std::move(entry));
        }
        Json value{{"version",version},{"commands",commands},{"setup",setup},{"ai_first",aiFirst},{"profiles",std::move(list)}};
        if (!privateFile) value.update({{"ok",true},{"enabled",true},{"local_label",LocalLabel}});
        return value;
    }
};

SelectableModel::SelectableModel(ContextModel& local, const std::string& directory, const std::string& store,
                                 ChatRequest chat)
    : local_(local), chat_(std::move(chat)), disabled_(directory.empty()) {
    if (disabled_) return;
    try {
        directory_ = config::detail::openDirectory(directory);
        const int dir = directory_.get();
        checkDirectory(dir);
        // ConfigStore checkpoints copy the entire tree. Keep credentials outside it.
        const auto relative = std::filesystem::canonical(directory).lexically_relative(std::filesystem::canonical(store));
        if (relative.empty() || *relative.begin() != ".." || ::flock(dir, LOCK_EX | LOCK_NB)) storageFailure();
        auto state = std::make_shared<Selection>();
        FileDescriptor file(::openat(dir, File, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
        if (file.get() < 0) {
            if (errno != ENOENT) storageFailure();
        } else {
            struct stat s{};
            if (::fstat(file.get(), &s) || !S_ISREG(s.st_mode) || s.st_uid != ::geteuid() ||
                s.st_nlink != 1 || (s.st_mode & 0777) != 0600) storageFailure();
            auto saved = parseMessage(config::detail::readDescriptor(file.get()), true);
            if (!saved.contains("ai_first")) saved["ai_first"] = false;
            members(saved, {"version", "profiles", "commands", "setup", "ai_first"});
            if (!saved.at("version").is_number_unsigned() || saved.at("version") > config::MaxRevision ||
                !saved.at("profiles").is_array()) storageFailure();
            state->version = saved.at("version").get<std::int64_t>();
            for (const auto& p : saved.at("profiles")) {
                members(p, {"id","provider","model","api_key"});
                state->add({p.at("id"), p.at("provider"), p.at("model"), p.at("api_key")});
            }
            state->select(saved);
        }
        selection_ = std::move(state);
    } catch (const std::exception&) {
        // Unreadable private data must never enable egress or prevent local boot.
        directory_ = FileDescriptor();
    }
}

void SelectableModel::persist(const std::shared_ptr<Selection>& next) {
    const int dir = directory_.get();
    checkDirectory(dir);
    if (next->version == config::MaxRevision) storageFailure();
    ++next->version;
    const auto bytes = next->document(true).dump();
    const auto temporary = ".models-" + randomId();
    FileDescriptor file(::openat(dir, temporary.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
    if (file.get() < 0) storageFailure();
    if (::write(file.get(), bytes.data(), bytes.size()) != static_cast<ssize_t>(bytes.size()) ||
        ::fsync(file.get()) || ::renameat(dir, temporary.c_str(), dir, File)) {
        ::unlinkat(dir, temporary.c_str(), 0);
        storageFailure();
    }
    // The rename is the commit point, even when directory fsync cannot confirm durability.
    std::atomic_store(&selection_, next);
    if (::fsync(dir)) storageFailure();
}

void SelectableModel::probe(const CloudProfile& profile) const {
    try {
        const auto reply = chat_(profile, "Верни только JSON-массив [1].", "Проверка соединения.", 128, false);
        if (reply.size() > 32 || llm::compactInteger(reply) != 1) invalid();
    } catch (const std::exception&) {
        throw config::ConfigError("ai_models_provider", "", "Модель не прошла проверку. Проверьте доступ, ключ, название модели и поддержку Chat Completions.");
    }
}

std::string SelectableModel::aiModels(std::string_view body) {
    if (disabled_) return {};
    const auto current = std::atomic_load(&selection_);
    if (!current) storageFailure();
    const auto publicSettings = [&](const Selection& selection) {
        auto result = selection.document(false);
        if (local_.lightWorker()) {
            result["local_commands_label"] = "9H Light · RuBERT-tiny2";
            result["local_label"] = "Локальная настройка ИИ отключена";
        }
        return result.dump();
    };
    if (body.empty()) return publicSettings(*current);
    try {
        auto request = parseMessage(body, true);
        const auto action = request.at("action").get<std::string>();
        if (!request.at("version").is_number_unsigned()) invalid();
        if (request.at("version") != current->version)
            throw config::ConfigError("ai_models_conflict", "", "Настройки ИИ уже изменились. Обновите страницу.");
        auto next = std::make_shared<Selection>(*current);
        if (action == "add") {
            members(request, {"action","version","provider","model","api_key"});
            const auto id = randomId();
            next->add({id, request.at("provider"), request.at("model"), request.at("api_key")});
            probe(next->profiles.at(id));
        } else if (action == "save") {
            // A client predating the command mode must not reset it on save.
            if (!request.contains("ai_first")) request["ai_first"] = current->aiFirst;
            members(request, {"action","version","commands","setup","consent","ai_first"});
            next->select(request);
            if (!request.at("consent").is_boolean() ||
                ((next->commands != "local" || next->setup != "local") && request.at("consent") != true))
                invalid("Подтвердите отправку данных выбранным провайдерам.");
        } else if (action == "test" || action == "remove") {
            members(request, {"action","version","id"});
            const auto id = request.at("id").get<std::string>();
            if (!next->profiles.count(id)) invalid("Облачная модель не найдена.");
            if (action == "test") {
                probe(next->profiles.at(id));
                return publicSettings(*current);
            }
            if (id == next->commands || id == next->setup)
                invalid("Сначала выберите другую модель для обоих режимов.");
            next->profiles.erase(id);
        } else invalid();
        persist(next);
        return publicSettings(*next);
    } catch (const config::ConfigError&) { throw; }
    catch (const std::exception&) { invalid(); }
}

bool SelectableModel::aiFirst() const {
    const auto selected = std::atomic_load(&selection_);
    return selected && selected->aiFirst;
}
bool SelectableModel::cloudCommands() const {
    const auto selected = std::atomic_load(&selection_);
    return selected && selected->commands != "local";
}
bool SelectableModel::cloudSetup() const {
    const auto selected = std::atomic_load(&selection_);
    return selected && selected->setup != "local";
}
void SelectableModel::useContext(const std::string& prompt) {
    if (admin_) throw std::runtime_error("setup_in_progress");
    local_.useContext(prompt);
    prompt_ = prompt;
}
void SelectableModel::prepareCommandContext(const std::string& prompt) {
    if (admin_) throw std::runtime_error("setup_in_progress");
    if (cloudCommands()) prompt_ = prompt;
    else local_.prepareCommandContext(prompt);
}
void SelectableModel::enterSetup() {
    if (admin_) throw std::runtime_error("setup_busy");
    if (!cloudSetup()) local_.enterSetup();
    prompt_.clear();
    adminBudget_ = 0;
    admin_ = true;
}
void SelectableModel::leaveSetup(const std::string& prompt) {
    if (cloudSetup()) local_.useContext(prompt);
    else local_.leaveSetup(prompt);
    admin_ = false;
    adminBudget_ = 0;
    prompt_ = prompt;
}
void SelectableModel::useAdminContext(const std::string& prompt, int budget) {
    if (!admin_) throw std::runtime_error("setup_required");
    if (!cloudSetup()) return local_.useAdminContext(prompt, budget);
    prompt_ = prompt;
    adminBudget_ = budget;
}
void SelectableModel::useAdminDocumentContext(const std::string& prompt, int budget) {
    if (!cloudSetup()) return local_.useAdminDocumentContext(prompt, budget);
    useAdminContext(prompt, budget);
}
std::string SelectableModel::inferAdmin(std::string_view text) {
    if (!admin_) throw std::runtime_error("setup_required");
    const auto selected = std::atomic_load(&selection_);
    if (!selected || selected->setup == "local") return local_.inferAdmin(text);
    validateCloudInput(text);
    return chat_(selected->profiles.at(selected->setup), prompt_, text, adminBudget_, true);
}
std::string SelectableModel::inferCommand(std::string_view text, std::string_view contract) {
    return invokeCommand(text, contract, nullptr);
}
std::string SelectableModel::infer(std::string_view text) {
    return invokeCommand(text, std::nullopt, nullptr);
}
std::string SelectableModel::invokeCommand(std::string_view text, std::optional<std::string_view> contract,
                                           CommandTimings* timings) {
    if (admin_) throw std::runtime_error("setup_in_progress");
    const auto selected = std::atomic_load(&selection_);
    if (!selected || selected->commands == "local") return local_.invokeCommand(text, contract, timings);
    if (!validInput(text)) invalid();
    validateCloudInput(text);
    // Non-compact actions can carry user-defined descriptions and aliases.
    if (contract) validateCloudInput(*contract);
    else validateCloudInput(std::string_view(prompt_).substr(0, prompt_.find("\nRULES:\n")));
    const auto input = contract ? commandEnvelope(text, *contract) : std::string(text);
    if (timings) timings->invoked = true;
    return chat_(selected->profiles.at(selected->commands), prompt_, input, RkllmResponseTokens, false);
}
std::string SelectableModel::inferenceMetrics() const {
    const auto selected = std::atomic_load(&selection_);
    if (!selected || (admin_ ? selected->setup : selected->commands) == "local") return local_.inferenceMetrics();
    return R"({"cloud":true})";
}
}
