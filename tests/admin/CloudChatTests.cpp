#include "CloudChat.h"
#include <curl/curl.h>
#include <chrono>
#include <iostream>
#include <stdexcept>

using namespace firefly::admin;
namespace {
std::string base;
const char* ca = nullptr;
int attempts = 0;
const CloudProfile openai{"id1", "openai", "chat-test", "synthetic-api-key"};
constexpr char GigaKey[] = "U1lOVEhFVElDOktFWQ==";
constexpr char BadTokenKey[] = "U1lOVEhFVElDOkJBRA==";
constexpr char BaiduKey[] = "bce-v3/ALTAK-fixture/fixture0123456";

struct Provider {
    const char* id;
    const char* url;
    const char* model;
    const char* key = "synthetic-api-key";
};
constexpr Provider providers[] = {
    {"anthropic", "https://api.anthropic.com/v1/chat/completions", "claude-sonnet-4-6"},
    {"gemini", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", "gemini-3.1-flash-lite"},
    {"xai", "https://api.grok.com/v1/chat/completions", "grok-4.7"},
    {"mistral", "https://api.mistral.ai/v1/chat/completions", "mistral-small-latest"},
    {"groq", "https://api.groq.com/openai/v1/chat/completions", "llama-3.3-70b-versatile"},
    {"together", "https://api.together.ai/v1/chat/completions", "MiniMaxAI/MiniMax-M3.1-Flash"},
    {"cohere", "https://api.cohere.ai/compatibility/v1/chat/completions", "command-a-plus-05-2026"},
    {"cerebras", "https://api.cerebras.ai/v1/chat/completions", "qwen-3.8-27b"},
    {"fireworks", "https://api.fireworks.ai/inference/v1/chat/completions", "accounts/fireworks/models/glm-5p3-flash"},
    {"deepseek", "https://api.deepseek.com/chat/completions", "deepseek-flash"},
    {"qwen", "https://dashscope-intl.aliyuncs.com/compatible-mode/v1/chat/completions", "qwen3.5-flash"},
    {"qwen-cn", "https://dashscope.aliyuncs.com/compatible-mode/v1/chat/completions", "qwen3.5-flash"},
    {"kimi", "https://api.moonshot.ai/v1/chat/completions", "kimi-k3.2-flash"},
    {"zai", "https://api.z.ai/api/paas/v4/chat/completions", "glm-4.5-flash"},
    {"minimax", "https://api.minimax.io/v1/chat/completions", "MiniMax-M3"},
    {"siliconflow", "https://api.siliconflow.com/v1/chat/completions", "Qwen/Qwen3-8B"},
    {"mimo", "https://api.xiaomimimo.com/v1/chat/completions", "mimo-v2.6-flash"},
    {"tencent", "https://tokenhub.tencentmaas.com/v1/chat/completions", "hy4-flash"},
    {"doubao", "https://ark.cn-beijing.volces.com/api/v3/chat/completions", "doubao-seed-2-2-turbo-261215"},
    {"baidu", "https://qianfan.baidubce.com/v2/chat/completions", "ernie-4.5-turbo-128k", BaiduKey},
    {"yandex", "https://ai.api.cloud.yandex.net/v1/chat/completions", "gpt://folder-id/yandexgpt-5.1"},
    {"gigachat", "https://api.giga.chat/v1/chat/completions", "GigaChat", GigaKey},
    {"cloudru", "https://foundation-models.api.cloud.ru/v1/chat/completions", "ai-sage/GigaChat3.5-432B-A28B"},
    {"timeweb", "https://api.timeweb.ai/v1/chat/completions", "openai/gpt-5.4"},
    {"polza", "https://polza.ai/api/v1/chat/completions", "openai/gpt-5.4"},
};

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Call>
void rejected(Call call, const char* name) {
    try { call(); }
    catch (const std::exception& e) {
        const std::string_view reason = e.what();
        require(reason.find("synthetic-api-key") == reason.npos &&
                reason.find(GigaKey) == reason.npos && reason.find(BadTokenKey) == reason.npos &&
                reason.find("synthetic-access-token") == reason.npos &&
                reason.find("PRIVATE") == reason.npos, "leaked provider data");
        return;
    }
    throw std::runtime_error(name);
}
}

// Linked only into this executable. Validate the real endpoint and replace it
// before libcurl can open a connection. An unwrapped build fails to link.
extern "C" CURLcode __real_curl_easy_perform(CURL*);
extern "C" CURLcode __wrap_curl_easy_perform(CURL* handle) {
    ++attempts;
    char* url = nullptr;
    if (curl_easy_getinfo(handle, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK || !url)
        return CURLE_FAILED_INIT;
    const std::string_view target = url;
    std::string path;
    if (target == "https://api.openai.com/v1/chat/completions") path = base + "/direct";
    if (target == "https://openrouter.ai/api/v1/chat/completions") path = base + "/router";
    if (target == "https://ngw.devices.sberbank.ru:9443/api/v2/oauth") path = base + "/oauth";
    for (const auto& provider : providers) {
        // The fixture compares this expected pair with the submitted user and model.
        if (target == provider.url) path = base + "/" + provider.id + "/" + provider.model;
    }
    if (path.empty()) return CURLE_URL_MALFORMAT;
    if (curl_easy_setopt(handle, CURLOPT_URL, path.c_str()) != CURLE_OK ||
        (ca && curl_easy_setopt(handle, CURLOPT_CAINFO, ca) != CURLE_OK)) return CURLE_FAILED_INIT;
    return __real_curl_easy_perform(handle);
}

int main(int argc, char** argv) try {
    require(argc == 3, "Expected loopback port and temporary CA file");
    base = "https://127.0.0.1:" + std::to_string(std::stoi(argv[1]));
    for (const CloudProfile& invalid : std::initializer_list<CloudProfile>{
            {"", "https://example.invalid", "chat", "synthetic-api-key"},
            {"", "openai", "chat", "synthetic-api-key\r\nX: PRIVATE"},
            {"", "openai", "chat", std::string(513, 'a')},
            {"", "openai", "chat", "sk-or-v1-synthetic"},
            {"", "deepseek", "deepseek-flash", "sk-proj-synthetic"},
            {"", "qwen", "qwen3.5-flash", "sk-ant-synthetic"},
            {"", "gigachat", "GigaChat", "AIza12345678"},
            {"", "gemini", "gemini-3.1-flash-lite", "gsk_synthetic"},
            {"", "openrouter", "org/name", "pza_synthetic"},
            {"", "anthropic", "claude-sonnet-4-6", "sk-proj-synthetic"},
            {"", "openai", "chat", "sk-ant-synthetic"},
            {"", "openai", "synthetic-api-key", "synthetic-api-key"},
            {"", "yandex", "yandexgpt-5.1", "synthetic-api-key"},
            {"", "yandex", "gpt:///yandexgpt-5.1", "synthetic-api-key"},
            {"", "yandex", "gpt://folder-id/../model", "synthetic-api-key"},
            {"", "yandex", "gpt://folder-id\r\nX: PRIVATE/yandexgpt-5.1", "synthetic-api-key"},
            {"", "gigachat", "GigaChat", "Basic U1lOVEhFVElDOktFWQ=="},
            {"", "gigachat", "GigaChat", "U1lO=EhFVElDOktFWQ=="},
            {"", "gigachat", "GigaChat", "synthetic-api-key"},
            {"", "baidu", "ernie-4.5-turbo-128k", "bce-v3/fixture/fixture\r\nX: PRIVATE"},
            {"", "fireworks", "accounts/fireworks/../model", "synthetic-api-key"},
            {"", "together", "org/name?key=value", "synthetic-api-key"},
            {"", "openrouter", "openrouter/auto", "synthetic-api-key"},
            {"", "openrouter", "org/name:online", "synthetic-api-key"},
            {"", "openrouter", "org/../name", "synthetic-api-key"}}) {
        rejected([&] { cloudChat(invalid, "system", "test", 16, false); }, "invalid profile passed");
    }
    validateCloudProfile({"", "yandex", "gpt://folder-id/yandexgpt/latest", "synthetic-api-key"});
    rejected([] { cloudChat(openai, "system", "test", 0, false); }, "zero budget passed");
    rejected([] { cloudChat(openai, "system", openai.apiKey, 16, false); }, "credential in prompt");
    rejected([] { cloudChat(openai, std::string(120000, 'a'), std::string(120000, 'b'), 16, false); },
             "oversized request");
    require(attempts == 0, "client-side rejection tried to connect");
    const auto request = [](std::string_view input) { return cloudChat(openai, "Тест", input, 128, false); };
    rejected([&] { request("untrusted"); }, "untrusted certificate accepted");
    ca = argv[2];
    require(request("Свет") == "[25]", "direct response mismatch");
    require(cloudChat({"id2", "openrouter", "org/model:free", "synthetic-api-key"},
                      "Тест", "Зона", 768, true) == "{}", "OpenRouter response mismatch");
    for (const auto& p : providers) {
        require(cloudChat({"test", p.id, p.model, p.key}, "Тест", p.id, 128, false) == "[25]", p.id);
    }
    for (const char* test : {"gigachat-key", "gigachat-token"}) {
        rejected([&] { cloudChat({"test", "gigachat", "GigaChat", GigaKey}, "Тест", test, 128, false); }, test);
    }
    const int before = attempts;
    rejected([] { cloudChat({"test", "gigachat", "GigaChat", BadTokenKey}, "Тест", "bad-token", 128, false); },
             "GigaChat token with CRLF accepted");
    require(attempts == before + 1, "invalid GigaChat token forwarded");
    for (const char* test : {"401", "429", "500", "redirect", "broken", "duplicate", "huge", "extra",
                             "key", "cut", "tool", "refusal", "role", "array", "empty", "large-content"})
        rejected([&] { request(test); }, test);
    const auto start = std::chrono::steady_clock::now();
    rejected([&] { request("wait"); }, "timeout ignored");
    const auto duration = std::chrono::steady_clock::now() - start;
    require(duration >= std::chrono::seconds(6) && duration < std::chrono::seconds(11), "unexpected timeout");
    std::cout << "Cloud transport and failure checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
