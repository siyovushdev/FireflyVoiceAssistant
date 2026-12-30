#include "CloudChat.h"
#include "Json.h"
#include <curl/curl.h>
#include <memory>

namespace firefly::admin {
namespace {
constexpr std::size_t MaxBody = 128 * 1024;
constexpr std::size_t MaxContent = 32 * 1024;
constexpr char TokenChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.";
constexpr char InvalidReply[] = "Облачная модель не вернула один завершённый текстовый ответ.";

// Ubuntu 22.04 ships libcurl versions that require initialization before threads start.
struct CurlRuntime {
    const CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
    ~CurlRuntime() { if (status == CURLE_OK) curl_global_cleanup(); }
} const runtime;

bool modelPart(std::string_view name) {
    return !name.empty() && name.find_first_not_of(TokenChars) == name.npos &&
        name.find_first_of("-_.") != 0 && name.find("..") == name.npos && name.substr(0, 3) != "sk-";
}

std::size_t receive(char* data, std::size_t size, std::size_t count, void* context) noexcept {
    auto& bytes = *static_cast<std::string*>(context);
    if (!size || count > (MaxBody - bytes.size()) / size) return 0;
    try { bytes.append(data, size * count); }
    catch (...) { return 0; }
    return size * count;
}

void check(CURLcode result) {
    if (result != CURLE_OK)
        throw std::runtime_error("Не удалось настроить соединение с облачной моделью.");
}

std::string post(const char* url, const std::string& key, const std::string& body, bool admin) {
    check(runtime.status);
    const auto* version = curl_version_info(CURLVERSION_NOW);
    if (!version || !(version->features & CURL_VERSION_ASYNCHDNS))
        throw std::runtime_error("Для запросов с ограничением времени нужен libcurl с асинхронным DNS.");
    std::string reply;
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> headers(nullptr, curl_slist_free_all);
    const auto add = [&](const char* value) {
        auto* list = curl_slist_append(headers.get(), value);
        if (!list) throw std::bad_alloc();
        headers.release();
        headers.reset(list);
    };
    add("Content-Type: application/json");
    add(("Authorization: Bearer " + key).c_str());

    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) throw std::runtime_error("Облачный клиент недоступен.");
    auto* curl = handle.get();
    check(curl_easy_setopt(curl, CURLOPT_URL, url));
    check(curl_easy_setopt(curl, CURLOPT_PROXY, ""));
    check(curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L));
    check(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L));
    check(curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L));
    check(curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L));
    check(curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 4000L));
    check(curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, admin ? 45000L : 8000L));
    check(curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers.get()));
    check(curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str()));
    check(curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive));
    check(curl_easy_setopt(curl, CURLOPT_WRITEDATA, &reply));
    check(curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L));

    const auto result = curl_easy_perform(curl);
    long status = 0;
    check(curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status));
    // Provider error bodies, headers and diagnostics can echo credentials or prompts.
    if (status == 401 || status == 403)
        throw std::runtime_error("Провайдер отклонил API-ключ или доступ к модели.");
    if (status == 429) throw std::runtime_error("Превышен лимит запросов к облачной модели.");
    if (result == CURLE_OPERATION_TIMEDOUT)
        throw std::runtime_error("Облачная модель не ответила вовремя.");
    if (result != CURLE_OK || status != 200)
        throw std::runtime_error("Не удалось получить ответ от провайдера. Проверьте сеть и название модели.");
    return reply;
}

std::string completion(const std::string& bytes, const std::string& key) {
    try {
        if (bytes.find('\0') != bytes.npos) throw std::invalid_argument(InvalidReply);
        const auto reply = parseMessage(bytes);
        const auto& choices = reply.at("choices");
        if (reply.contains("error") || !choices.is_array() || choices.size() != 1 ||
            choices.at(0).at("finish_reason") != "stop")
            throw std::invalid_argument(InvalidReply);
        const auto& message = choices.at(0).at("message");
        const auto& text = message.at("content").get_ref<const std::string&>();
        if (message.at("role") != "assistant" || text.size() > MaxContent ||
            text.find_first_not_of(" \t\r\n") == text.npos || text.find('\0') != text.npos ||
            text.find(key) != text.npos)
            throw std::invalid_argument(InvalidReply);
        for (const char* field : {"refusal", "function_call", "tool_calls", "audio"}) {
            if (message.contains(field) && !message.at(field).is_null() &&
                !(message.at(field).is_array() && message.at(field).empty()))
                throw std::invalid_argument(InvalidReply);
        }
        return text;
    } catch (const std::exception&) {
        // JSON errors may contain a snippet from the remote response.
        throw std::runtime_error(InvalidReply);
    }
}
}

void validateCloudProfile(const CloudProfile& profile) {
    const bool router = profile.provider == "openrouter";
    if (!router && profile.provider != "openai")
        throw std::invalid_argument("Неизвестный провайдер облачной модели.");
    const auto& key = profile.apiKey;
    if (key.size() < 8 || key.size() > 512 || key.find_first_not_of(TokenChars) != key.npos ||
        (!router && key.rfind("sk-or-", 0) == 0) || (router && key.rfind("sk-proj-", 0) == 0))
        throw std::invalid_argument("Проверьте API-ключ и выбранного провайдера.");
    std::string_view id = profile.model;
    if (id.empty() || id.size() > 160 || id.find(key) != id.npos)
        throw std::invalid_argument("Проверьте идентификатор модели.");
    if (router) {
        const auto slash = id.find('/');
        const auto author = id.substr(0, slash);
        if (slash == id.npos || !modelPart(author) || author == "openrouter")
            throw std::invalid_argument("Укажите конкретную модель OpenRouter в формате автор/модель.");
        id.remove_prefix(slash + 1);
        if (id.size() >= 5 && id.substr(id.size() - 5) == ":free") id.remove_suffix(5);
    }
    if (!modelPart(id)) throw std::invalid_argument("Проверьте идентификатор модели.");
}

std::string cloudChat(const CloudProfile& profile, std::string_view system,
                      std::string_view user, int budget, bool admin) {
    validateCloudProfile(profile);
    if (system.empty() || system.size() > MaxBody || user.empty() || user.size() > MaxBody ||
        budget <= 0 || budget > 4096 || system.find('\0') != system.npos || user.find('\0') != user.npos ||
        system.find(profile.apiKey) != system.npos || user.find(profile.apiKey) != user.npos)
        throw std::invalid_argument("Некорректный запрос к облачной модели.");
    const bool router = profile.provider == "openrouter";
    Json request = {{"model", profile.model}, {"stream", false},
                    {"messages", Json::array({{{"role", "system"}, {"content", system}},
                                             {{"role", "user"}, {"content", user}}})}};
    if (router) {
        request["max_tokens"] = budget;
        request["provider"] = {{"allow_fallbacks", false}, {"require_parameters", true}};
    } else {
        request["max_completion_tokens"] = budget;
        request["store"] = false;
    }
    std::string body;
    try { body = request.dump(); }
    catch (const Json::exception&) { throw std::invalid_argument("Некорректный текст запроса."); }
    if (body.size() > MaxBody) throw std::invalid_argument("Слишком большой запрос к облачной модели.");
    const auto* url = router ? "https://openrouter.ai/api/v1/chat/completions"
                             : "https://api.openai.com/v1/chat/completions";
    return completion(post(url, profile.apiKey, body, admin), profile.apiKey);
}
}
