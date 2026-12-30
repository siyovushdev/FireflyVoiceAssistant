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

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Call>
void rejected(Call call, const char* name) {
    try { call(); }
    catch (const std::exception& e) {
        const std::string_view reason = e.what();
        require(reason.find("synthetic-api-key") == reason.npos &&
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
    if (target != "https://api.openai.com/v1/chat/completions" &&
        target != "https://openrouter.ai/api/v1/chat/completions")
        return CURLE_URL_MALFORMAT;
    const auto path = base + (target.find("openrouter.ai") != target.npos ? "/router" : "/direct");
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
            {"", "openai", "synthetic-api-key", "synthetic-api-key"},
            {"", "openrouter", "openrouter/auto", "synthetic-api-key"},
            {"", "openrouter", "org/name:online", "synthetic-api-key"},
            {"", "openrouter", "org/../name", "synthetic-api-key"}}) {
        rejected([&] { cloudChat(invalid, "system", "test", 16, false); }, "invalid profile passed");
    }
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
