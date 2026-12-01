#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace device_storage {
enum class Result : uint8_t { Ok, NotFound, Corrupt, Failed };

class KeyValueStore {
public:
    virtual ~KeyValueStore() = default;
    virtual Result get(const std::string& key, std::vector<uint8_t>* value) const = 0;
    virtual Result put(const std::string& key, const std::vector<uint8_t>& value) = 0;
    virtual Result erase(const std::string& key) = 0;
};
}
