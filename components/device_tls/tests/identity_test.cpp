#include "device_tls/identity.hpp"
#include <cstdlib>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
struct Store final : device_storage::KeyValueStore {
    device_storage::Result get(const std::string& key, std::vector<uint8_t>* out) const override {
        if (key != saved_key) return device_storage::Result::NotFound;
        *out = bytes; return device_storage::Result::Ok;
    }
    device_storage::Result put(const std::string& key, const std::vector<uint8_t>& value) override {
        saved_key = key; bytes = value; return fail ? device_storage::Result::Failed : device_storage::Result::Ok;
    }
    device_storage::Result erase(const std::string&) override { return device_storage::Result::Failed; }
    std::string saved_key;
    std::vector<uint8_t> bytes;
    bool fail = false;
};
struct Backend final : device_tls::Backend {
    bool generate(const std::string& host, const std::string& subject, std::vector<uint8_t>* certificate,
                  std::vector<uint8_t>* key) override {
        ++generated; hostname = host; organization = subject;
        *certificate = {'c', 0}; *key = {'k', 0}; return true;
    }
    bool validate(const std::vector<uint8_t>& cert, const std::vector<uint8_t>& key) override {
        return cert == std::vector<uint8_t>({'c', 0}) && key == std::vector<uint8_t>({'k', 0});
    }
    int generated = 0;
    std::string hostname, organization;
};
}

int main()
{
    Store store; Backend backend; device_tls::StorageFaultLatch latch;
    device_tls::Identity first(backend, latch);
    const device_tls::IdentityConfig config{"identity", "device.local", "Example"};
    require(first.initialize(store, config));
    require(store.bytes == std::vector<uint8_t>({1, 0, 2, 'c', 0, 'k', 0}));
    require(backend.hostname == "device.local" && backend.organization == "Example");
    device_tls::Identity reload(backend, latch);
    require(reload.initialize(store, config) && backend.generated == 1 && reload.certificate() == first.certificate());
    store.bytes[0] = 2;
    require(!reload.initialize(store, config) && backend.generated == 1);
    Store uncertain; uncertain.fail = true;
    device_tls::StorageFaultLatch fault;
    device_tls::Identity failed(backend, fault);
    require(!failed.initialize(uncertain, config));
    uncertain.fail = false;
    device_tls::Identity same_boot(backend, fault);
    require(!same_boot.initialize(uncertain, config));
    device_tls::StorageFaultLatch reboot;
    device_tls::Identity after_reboot(backend, reboot);
    require(after_reboot.initialize(uncertain, config));
}
