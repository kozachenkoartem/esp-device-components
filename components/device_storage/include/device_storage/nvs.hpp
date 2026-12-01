#pragma once

#include "device_storage/kv.hpp"
#include <utility>

namespace device_storage {
class NvsStore : public KeyValueStore {
public:
    explicit NvsStore(std::string name_space, std::string partition = {})
        : namespace_(std::move(name_space)), partition_(std::move(partition)) {}
    Result initialize();
    Result get(const std::string& key, std::vector<uint8_t>* value) const override;
    Result put(const std::string& key, const std::vector<uint8_t>& value) override;
    Result erase(const std::string& key) override;
private:
    std::string namespace_;
    std::string partition_;
};
}
