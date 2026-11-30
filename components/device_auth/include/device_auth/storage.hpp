#pragma once

#include <cstdint>
#include <atomic>
#include <vector>

namespace device_auth {
enum class StorageResult : uint8_t { Ok, NotFound, Corrupt, Failed };

// Один контекст на credentials storage должен жить до перезапуска устройства.
class StorageFaultLatch final {
public:
    bool failed() const { return failed_.load(); }
    void latch() { failed_.store(true); }
private:
    std::atomic<bool> failed_{false};
};

// Ошибка записи может означать как отсутствие, так и фактическое сохранение.
class CredentialStorage {
public:
    virtual ~CredentialStorage() = default;
    virtual StorageResult load(std::vector<uint8_t>* value) const = 0;
    virtual StorageResult save(const std::vector<uint8_t>& value) = 0;
};
}
