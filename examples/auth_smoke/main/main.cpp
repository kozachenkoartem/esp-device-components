#include "device_auth/crypto.hpp"
#include "device_auth/service.hpp"
#include "sdkconfig.h"

namespace {
constexpr char kUsername[] = "operator";

class VolatileStorage final : public device_auth::CredentialStorage {
public:
    device_auth::StorageResult load(std::vector<uint8_t>* value) const override
    {
        if (bytes_.empty()) return device_auth::StorageResult::NotFound;
        *value = bytes_;
        return device_auth::StorageResult::Ok;
    }
    device_auth::StorageResult save(const std::vector<uint8_t>& value) override
    {
        bytes_ = value;
        return device_auth::StorageResult::Ok;
    }
private:
    std::vector<uint8_t> bytes_;
};
}

extern "C" void app_main()
{
    if (!device_auth::crypto::initialize_entropy_before_radio()) return;
    static VolatileStorage storage;
    static device_auth::StorageFaultLatch latch;
    static device_auth::AuthService auth(storage, latch, kUsername);
    auth.initialize(CONFIG_DEVICE_AUTH_EXAMPLE_BOOTSTRAP_PASSWORD, true);
}
