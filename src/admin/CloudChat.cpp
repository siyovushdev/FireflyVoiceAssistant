#include "CloudChat.h"
#include "Json.h"
#include <curl/curl.h>
#include <algorithm>
#include <chrono>
#include <initializer_list>
#include <memory>
#include <utility>
#include <sys/random.h>
#include <unistd.h>

namespace firefly::admin {
namespace {
constexpr std::size_t MaxBody = 128 * 1024;
constexpr std::size_t MaxContent = 32 * 1024;
constexpr char TokenChars[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.";
constexpr char InvalidReply[] = "Облачная модель не вернула один завершённый текстовый ответ.";

using Clock = std::chrono::steady_clock;
constexpr char GigaChatTokenUrl[] = "https://ngw.devices.sberbank.ru:9443/api/v2/oauth";
constexpr char GigaChatCA[] = "/etc/firefly/gigachat-ca.pem";

struct Provider {
    std::string_view id;
    const char* url;
    const char* limit = "max_tokens";
};

// Only these destinations can receive a credential. Model IDs never form part of a URL.
constexpr Provider Providers[] = {
    {"openai", "https://api.openai.com/v1/chat/completions", "max_completion_tokens"},
    {"openrouter", "https://openrouter.ai/api/v1/chat/completions"},
    {"anthropic", "https://api.anthropic.com/v1/chat/completions"},
    {"gemini", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"},
    {"xai", "https://api.grok.com/v1/chat/completions", "max_completion_tokens"},
    {"mistral", "https://api.mistral.ai/v1/chat/completions"},
    {"groq", "https://api.groq.com/openai/v1/chat/completions", "max_completion_tokens"},
    {"together", "https://api.together.ai/v1/chat/completions"},
    {"cohere", "https://api.cohere.ai/compatibility/v1/chat/completions"},
    {"cerebras", "https://api.cerebras.ai/v1/chat/completions", "max_completion_tokens"},
    {"fireworks", "https://api.fireworks.ai/inference/v1/chat/completions"},
    {"deepseek", "https://api.deepseek.com/chat/completions"},
    {"qwen", "https://dashscope-intl.aliyuncs.com/compatible-mode/v1/chat/completions"},
    {"qwen-cn", "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions"},
    {"kimi", "https://api.moonshot.ai/v1/chat/completions", "max_completion_tokens"},
    {"zai", "https://api.z.ai/api/paas/v4/chat/completions"},
    {"minimax", "https://api.minimax.io/v1/chat/completions", "max_completion_tokens"},
    {"siliconflow", "https://api.siliconflow.com/v1/chat/completions"},
    {"mimo", "https://api.xiaomimimo.com/v1/chat/completions", "max_completion_tokens"},
    {"tencent", "https://tokenhub.tencentmaas.com/v1/chat/completions"},
    {"doubao", "https://ark.cn-beijing.volces.com/api/v3/chat/completions"},
    {"baidu", "https://qianfan.baidubce.com/v2/chat/completions"},
    {"yandex", "https://ai.api.cloud.yandex.net/v1/chat/completions"},
    {"gigachat", "https://api.giga.chat/v1/chat/completions"},
    {"cloudru", "https://foundation-models.api.cloud.ru/v1/chat/completions"},
    {"timeweb", "https://api.timeweb.ai/v1/chat/completions"},
    {"polza", "https://polza.ai/api/v1/chat/completions"},
};

// Ubuntu 22.04 ships libcurl versions that require initialization before threads start.
struct CurlRuntime {
    const CURLcode status = curl_global_init(CURL_GLOBAL_DEFAULT);
    ~CurlRuntime() { if (status == CURLE_OK) curl_global_cleanup(); }
} const runtime;

bool modelPart(std::string_view name) {
    return !name.empty() && name.find_first_not_of(TokenChars) == name.npos &&
        name.find_first_of("-_.") != 0 && name.find("..") == name.npos && name.substr(0, 3) != "sk-";
}

bool validKey(std::string_view provider, std::string_view key) {
    if (key.size() < 8 || key.size() > 512) return false;
    for (const auto& [prefix, owner] : {std::pair{"sk-proj-", "openai"}, {"sk-or-", "openrouter"},
            {"sk-ant-", "anthropic"}, {"gsk_", "groq"}, {"AIza", "gemini"}, {"xai-", "xai"},
            {"pza_", "polza"}, {"bce-v3/", "baidu"}}) {
        if (key.rfind(prefix, 0) == 0 && provider != owner) return false;
    }
    if (provider == "gigachat") {
        constexpr char base64[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789+/";
        if (key.size() % 4) return false;
        if (key.back() == '=') key.remove_suffix(1);
        if (key.back() == '=') key.remove_suffix(1);
        return key.find_first_not_of(base64) == key.npos;
    }
    if (provider == "baidu" && key.rfind("bce-v3/", 0) == 0)
        return key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_./") == key.npos;
    return key.find_first_not_of(TokenChars) == key.npos;
}

bool modelPath(std::string_view id, int maxParts) {
    while (maxParts-- > 0) {
        const auto slash = id.find('/');
        if (!modelPart(id.substr(0, slash))) return false;
        if (slash == id.npos) return true;
        id.remove_prefix(slash + 1);
    }
    return false;
}

const Provider& checkedProvider(const CloudProfile& profile) {
    const auto& provider = profile.provider;
    const auto found = std::find_if(std::begin(Providers), std::end(Providers),
        [&](const Provider& entry) { return entry.id == provider; });
    if (found == std::end(Providers))
        throw std::invalid_argument("Неизвестный провайдер облачной модели.");
    if (!validKey(provider, profile.apiKey))
        throw std::invalid_argument("Проверьте API-ключ и выбранного провайдера.");
    std::string_view id = profile.model;
    if (id.empty() || id.size() > 160 || id.find(profile.apiKey) != id.npos)
        throw std::invalid_argument("Проверьте идентификатор модели.");
    int parts = 1;
    if (provider == "openrouter") {
        if (id.find('/') == id.npos || id.rfind("openrouter/", 0) == 0)
            throw std::invalid_argument("Укажите конкретную модель OpenRouter в формате автор/модель.");
        if (id.size() >= 5 && id.substr(id.size() - 5) == ":free") id.remove_suffix(5);
        parts = 2;
    } else if (provider == "yandex") {
        if (id.rfind("gpt://", 0) != 0 || id.find('/', 6) == id.npos)
            throw std::invalid_argument("Укажите URI модели Яндекса вместе с ID каталога.");
        id.remove_prefix(6);
        parts = 3;
    } else if (provider == "fireworks") {
        parts = 4;
    } else if (provider == "groq" || provider == "together" || provider == "siliconflow" ||
               provider == "cloudru" || provider == "timeweb" || provider == "polza") {
        parts = 2;
    }
    if (!modelPath(id, parts)) throw std::invalid_argument("Проверьте идентификатор модели.");
    return *found;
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

std::string post(const char* url, const std::string& body, Clock::time_point deadline,
                 std::initializer_list<std::string> fields, bool gigaChat = false) {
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
    add("Accept: application/json");
    for (const auto& field : fields) add(field.c_str());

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
    if (gigaChat && ::access(GigaChatCA, F_OK) == 0)
        check(curl_easy_setopt(curl, CURLOPT_CAINFO, GigaChatCA));
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
    if (remaining.count() <= 0) throw std::runtime_error("Облачная модель не ответила вовремя.");
    check(curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(remaining.count())));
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

std::string requestUuid() {
    unsigned char bytes[16];
    if (::getrandom(bytes, sizeof(bytes), 0) != sizeof(bytes))
        throw std::runtime_error("Не удалось создать идентификатор запроса.");
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) id += '-';
        id += hex[bytes[i] >> 4];
        id += hex[bytes[i] & 15];
    }
    return id;
}

std::string gigaChatToken(const std::string& key, Clock::time_point deadline) {
    const auto response = post(GigaChatTokenUrl, "scope=GIGACHAT_API_PERS", deadline,
        {"Content-Type: application/x-www-form-urlencoded", "Authorization: Basic " + key,
         "RqUID: " + requestUuid()}, true);
    try {
        if (response.find('\0') != response.npos) throw std::invalid_argument(InvalidReply);
        const auto data = parseMessage(response);
        auto token = data.at("access_token").get<std::string>();
        if (data.contains("error") || token.size() < 8 || token.size() > 8192 ||
            token.find_first_not_of(TokenChars) != token.npos || token == key)
            throw std::invalid_argument(InvalidReply);
        return token;
    } catch (const std::exception&) {
        throw std::runtime_error("Не удалось получить токен GigaChat.");
    }
}

void setOptions(Json& request, const CloudProfile& profile) {
    const auto& id = profile.provider;
    const auto& model = profile.model;
    if (id == "openai") request["store"] = false;
    if (id == "openrouter")
        request["provider"] = {{"allow_fallbacks", false}, {"require_parameters", true}};

    // Keep short replies within the task's token budget where the model supports it.
    if (id == "deepseek" || id == "zai" || id == "mimo" || id == "tencent" || id == "doubao" ||
        (id == "minimax" && model == "MiniMax-M3") || (id == "kimi" && model == "kimi-k2.6"))
        request["thinking"] = {{"type", "disabled"}};
    if (id == "qwen" || id == "qwen-cn" || (id == "siliconflow" && model.rfind("Qwen/Qwen3", 0) == 0))
        request["enable_thinking"] = false;
    if (id == "kimi" && model.rfind("kimi-k3", 0) == 0) request["reasoning_effort"] = "low";
    if (id == "gemini" && model.rfind("gemini-3.1-flash-lite", 0) == 0) request["reasoning_effort"] = "minimal";
}

std::string completion(const std::string& bytes, const std::string& key, std::string_view token = {}) {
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
            text.find(key) != text.npos || (!token.empty() && text.find(token) != text.npos))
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
    checkedProvider(profile);
}

std::string cloudChat(const CloudProfile& profile, std::string_view system,
                      std::string_view user, int budget, bool admin) {
    const auto& provider = checkedProvider(profile);
    if (system.empty() || system.size() > MaxBody || user.empty() || user.size() > MaxBody ||
        budget <= 0 || budget > 4096 || system.find('\0') != system.npos || user.find('\0') != user.npos ||
        system.find(profile.apiKey) != system.npos || user.find(profile.apiKey) != user.npos)
        throw std::invalid_argument("Некорректный запрос к облачной модели.");
    Json request = {{"model", profile.model}, {"stream", false}, {provider.limit, budget},
                    {"messages", Json::array({{{"role", "system"}, {"content", system}},
                                             {{"role", "user"}, {"content", user}}})}};
    setOptions(request, profile);
    std::string body;
    try { body = request.dump(); }
    catch (const Json::exception&) { throw std::invalid_argument("Некорректный текст запроса."); }
    if (body.size() > MaxBody) throw std::invalid_argument("Слишком большой запрос к облачной модели.");
    // OAuth and completion share one deadline. Never persist or reuse the access token.
    const auto deadline = Clock::now() + std::chrono::seconds(admin ? 45 : 8);
    if (provider.id == "yandex") {
        const auto folder = profile.model.substr(6, profile.model.find('/', 6) - 6);
        const auto reply = post(provider.url, body, deadline, {"Content-Type: application/json",
            "Authorization: Api-Key " + profile.apiKey, "OpenAI-Project: " + folder});
        return completion(reply, profile.apiKey);
    }
    const bool gigaChat = provider.id == "gigachat";
    const auto token = gigaChat ? gigaChatToken(profile.apiKey, deadline) : std::string{};
    const auto reply = post(provider.url, body, deadline,
        {"Content-Type: application/json", "Authorization: Bearer " + (gigaChat ? token : profile.apiKey)}, gigaChat);
    return completion(reply, profile.apiKey, token);
}
}
