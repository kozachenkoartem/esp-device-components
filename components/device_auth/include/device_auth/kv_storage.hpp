#pragma once

#include "device_auth/storage.hpp"
#include "device_storage/kv.hpp"
#include <utility>

namespace device_auth {
class KvCredentialStorage final : public CredentialStorage {
public:
    KvCredentialStorage(device_storage::KeyValueStore& storage, std::string key)
        : storage_(storage), key_(std::move(key)) {}
    StorageResult load(std::vector<uint8_t>* value) const override { return convert(storage_.get(key_, value)); }
    StorageResult save(const std::vector<uint8_t>& value) override { return convert(storage_.put(key_, value)); }
private:
    static StorageResult convert(device_storage::Result result) {
        switch (result) {
        case device_storage::Result::Ok: return StorageResult::Ok;
        case device_storage::Result::NotFound: return StorageResult::NotFound;
        case device_storage::Result::Corrupt: return StorageResult::Corrupt;
        case device_storage::Result::Failed: return StorageResult::Failed;
        }
        return StorageResult::Failed;
    }
    device_storage::KeyValueStore& storage_;
    std::string key_;
};
}
