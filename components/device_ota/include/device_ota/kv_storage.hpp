#pragma once

#include "device_ota/journal.hpp"
#include "device_storage/kv.hpp"
#include <utility>

namespace device_ota {
class KvJournalStorage final : public JournalStorage {
public:
    KvJournalStorage(device_storage::KeyValueStore& storage, std::string key)
        : storage_(storage), key_(std::move(key)) {}
    StorageResult read(std::vector<uint8_t>* bytes) const override { return convert(storage_.get(key_, bytes)); }
    StorageResult write(const std::vector<uint8_t>& bytes) override { return convert(storage_.put(key_, bytes)); }
    StorageResult erase() override { return convert(storage_.erase(key_)); }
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
