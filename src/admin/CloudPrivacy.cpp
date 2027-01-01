#include "CloudPrivacy.h"
#include "firefly/config/Configuration.h"
#include "../Text.h"
#include <regex>

namespace firefly::admin {
bool containsAccessCredential(std::string_view folded) {
    // std::regex works on UTF-8 bytes. Require a delimiter after the Russian
    // label so that e.g. «кабинет секретаря» remains ordinary input.
    static const std::regex markers(
        R"((?:токен|секрет)(?:а|у|е|ом|ы|ов|ам|ами|ах|ный|ного|ным)?(?:$|[[:space:][:punct:]0-9]|»)|)"
        R"(authorization["' \t]*[=:]|(?:bearer|token)\s+\S|//[^\s/?#@]+@|)"
        R"((?:api|апи)[\s_-]*(?:key|ключ)|ключ(?:а|ом|и)?[\s_-]+(?:доступа|api|апи)|)"
        R"((?:^|[^a-z0-9])(?:sk-|gsk_|xai-|pza_|aiza|bce-v3/altak-)[a-z0-9_-]{8})");
    return std::regex_search(folded.begin(), folded.end(), markers);
}

void validateCloudInput(std::string_view text) {
    // Refuse the whole request instead of editing away the user's constraints.
    // These checks catch recognizable credentials and network details. Free text
    // and entity names still require the owner's consent before leaving the board.
    static const std::regex privateData(
        R"(парол|логин|)"
        R"(password|passwd|secret|token|username|login|credentials?|bearer\s+|)"
        R"(mqtt|modbus|https?|://|www\.|@|/dev/|rs[- ]?485|брокер|топик|хост|адрес|)"
        R"(\b(ipv?[46]?|host|port|broker|topic|tcp|udp|ssid|wi-?fi|url|localhost|payload)\b|)"
        R"((?:порт|портом|порту)\s*[:=]?\s*[0-9]|(?:[0-9]{1,3}\.){3}[0-9]{1,3}|)"
        R"(::|(?:[a-f0-9]{1,4}:){3,7}[a-f0-9]{1,4}|[a-z0-9-]\.[a-z]{2,63}\b)");
    const auto folded = detail::lowercase(text);
    if (containsAccessCredential(folded) || std::regex_search(folded, privateData))
        throw config::ConfigError("cloud_private_input", "/text",
            "Запрос не отправлен в облако. Для адресов и сетевых настроек выберите локальную модель. Пароли вводите только в настройках доступа.");
}

Json cloudFieldSchema(const Json& state) {
    // Physical configuration, descriptions, initial and observed values are
    // not needed to identify the field or propose numeric bounds.
    Json fields = Json::array();
    for (const auto& field : state) {
        validateCloudInput(field.at("id").get_ref<const std::string&>());
        Json schema{{"id", field.at("id")}, {"type", field.at("type")}};
        for (const auto* key : {"minimum", "maximum"})
            if (field.contains(key)) schema[key] = field.at(key);
        fields.push_back(std::move(schema));
    }
    return fields;
}
}
