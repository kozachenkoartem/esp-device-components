#include "device_web/json.hpp"
#include <cstdlib>

namespace { void require(bool value) { if (!value) std::abort(); } }
int main()
{
    using namespace device_web;
    std::map<std::string, std::string> fields;
    require(parse_json("application/json", "{\"password\":\"a\\\"b\"}", {"password"}, 1024, &fields));
    require(fields.at("password") == "a\"b");
    for (const auto* body : {"[]", "{}x", "{\"password\":[1]}", "{\"password\":\"x\",\"password\":\"y\"}", "{\"x\":\"y\"}", "{\"password\":\"a\\u0000b\"}"})
        require(!parse_json("application/json", body, {"password"}, 1024, &fields));
    require(!parse_json("text/plain", "{}", {}, 1024, &fields));
    const std::string token(64, 'a');
    require(session_cookie_token("other=1; __Host-custom=" + token, "__Host-custom") == token);
    require(session_cookie_token("__Host-custom=" + token + "; __Host-custom=" + token, "__Host-custom").empty());
    require(json_quote("x\n\"") == "\"x\\u000a\\\"\"");
}
