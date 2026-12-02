#include "device_web/json.hpp"
#include <algorithm>
#include <cstdint>
#include <memory>
#include "cJSON.h"

namespace device_web {
bool valid_utf8(const std::string& value)
{
    for (size_t index = 0; index < value.size();) {
        const auto first = static_cast<uint8_t>(value[index]);
        if (first < 0x80) { ++index; continue; }
        const size_t count = first >= 0xc2 && first <= 0xdf ? 2 :
                             first >= 0xe0 && first <= 0xef ? 3 :
                             first >= 0xf0 && first <= 0xf4 ? 4 : 0;
        if (!count || count > value.size() - index) return false;
        const auto second = static_cast<uint8_t>(value[index + 1]);
        if (second < 0x80 || second > 0xbf || (first == 0xe0 && second < 0xa0) ||
            (first == 0xed && second > 0x9f) || (first == 0xf0 && second < 0x90) ||
            (first == 0xf4 && second > 0x8f)) return false;
        for (size_t next = 2; next < count; ++next) {
            const auto byte = static_cast<uint8_t>(value[index + next]);
            if (byte < 0x80 || byte > 0xbf) return false;
        }
        index += count;
    }
    return true;
}
std::string json_quote(const std::string& value)
{
    constexpr char kHex[] = "0123456789abcdef";
    std::string result = "\"";
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') { result += '\\'; result += static_cast<char>(c); }
        else if (c < 0x20) { result += "\\u00"; result += kHex[c >> 4]; result += kHex[c & 15]; }
        else result += static_cast<char>(c);
    }
    return result + "\"";
}

namespace {
bool flat_object(const std::string& body)
{
    bool quoted = false, escaped = false, root_seen = false;
    for (const char c : body) {
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == '{') { if (root_seen) return false; root_seen = true; }
        else if (c == '[' || c == ']') return false;
    }
    return root_seen && !quoted;
}
}

bool parse_json(const std::string& content_type, const std::string& body,
                const std::vector<std::string>& allowed, size_t max_body,
                std::map<std::string, std::string>* fields)
{
    if (!fields) return false;
    fields->clear();
    if (content_type != "application/json" && content_type != "application/json; charset=utf-8") return false;
    if (body.empty() || body.size() > max_body || body.find('\0') != std::string::npos ||
        body.find("\\u0000") != std::string::npos || !flat_object(body)) return false;
    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> json(
        cJSON_ParseWithLengthOpts(body.c_str(), body.size() + 1, nullptr, true), cJSON_Delete);
    if (!json || !cJSON_IsObject(json.get())) return false;
    for (const cJSON* item = json->child; item; item = item->next) {
        if (!item->string || !cJSON_IsString(item) || !item->valuestring ||
            std::find(allowed.begin(), allowed.end(), item->string) == allowed.end() ||
            !fields->emplace(item->string, item->valuestring).second) {
            fields->clear();
            return false;
        }
    }
    return true;
}

std::string session_cookie_token(const std::string& cookies, const std::string& cookie_name)
{
    std::string token;
    size_t start = 0;
    bool found = false;
    while (start < cookies.size()) {
        const auto end = cookies.find(';', start);
        std::string field = cookies.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const auto first = field.find_first_not_of(" \t");
        if (first != std::string::npos) field.erase(0, first);
        const auto split = field.find('=');
        if (field.substr(0, split) == cookie_name) {
            if (found || split == std::string::npos) return {};
            found = true;
            token = field.substr(split + 1);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (token.size() != 64 || !std::all_of(token.begin(), token.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    })) return {};
    return token;
}
}
