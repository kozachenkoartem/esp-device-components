#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace device_web {
std::string json_quote(const std::string& value);
bool valid_utf8(const std::string& value);
bool parse_json(const std::string& content_type, const std::string& body,
                const std::vector<std::string>& allowed_fields, size_t max_body,
                std::map<std::string, std::string>* fields);
std::string session_cookie_token(const std::string& cookies, const std::string& cookie_name);
}
