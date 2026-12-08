#pragma once
#include <string>

namespace device_time {
inline bool valid_server(const std::string& server)
{
    if (server.empty() || server.size() > 253 || server.front() == '.' || server.back() == '.') return false;
    size_t label = 0;
    for (size_t i = 0; i < server.size(); ++i) {
        const char c = server[i];
        if (c == '.') {
            if (!label || server[i - 1] == '-') return false;
            label = 0;
        } else {
            const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
            if ((!alnum && c != '-') || (!label && c == '-') || ++label > 63) return false;
        }
    }
    return label && server.back() != '-';
}
}
