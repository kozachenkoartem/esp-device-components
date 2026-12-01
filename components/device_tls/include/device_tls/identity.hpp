#pragma once

#include "device_storage/kv.hpp"
#include <atomic>

namespace device_tls {
class StorageFaultLatch {
public:
    bool failed() const { return failed_.load(); }
    void fail() { failed_.store(true); }
private:
    std::atomic<bool> failed_{false};
};

struct IdentityConfig {
    std::string storage_key;
    std::string hostname;
    std::string organization;
};

class Backend {
public:
    virtual ~Backend() = default;
    virtual bool generate(const std::string& hostname, const std::string& organization,
                          std::vector<uint8_t>* certificate, std::vector<uint8_t>* key) = 0;
    virtual bool validate(const std::vector<uint8_t>& certificate, const std::vector<uint8_t>& key) = 0;
};

class Identity {
public:
    Identity(Backend& backend, StorageFaultLatch& latch) : backend_(backend), latch_(latch) {}
    bool initialize(device_storage::KeyValueStore& storage, const IdentityConfig& config);
    const std::vector<uint8_t>& certificate() const { return certificate_; }
    const std::vector<uint8_t>& private_key() const { return key_; }
private:
    Backend& backend_;
    StorageFaultLatch& latch_;
    std::vector<uint8_t> certificate_;
    std::vector<uint8_t> key_;
};
}
