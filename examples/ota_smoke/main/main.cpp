#include "device_ota/boot_guard_esp.hpp"
#include "device_ota/target_esp.hpp"

namespace {
constexpr device_ota::JournalPolicy kPolicy{0x100000, 0x10, 0x11};
constexpr uint32_t kRequiredReadiness = 1;
constexpr uint64_t kDeadlineMs = 60000;
class Storage final : public device_ota::JournalStorage {
public:
    device_ota::StorageResult read(std::vector<uint8_t>* value) const override {
        if (bytes_.empty()) return device_ota::StorageResult::NotFound;
        *value = bytes_; return device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult write(const std::vector<uint8_t>& value) override {
        bytes_ = value; return device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult erase() override { bytes_.clear(); return device_ota::StorageResult::Ok; }
private:
    std::vector<uint8_t> bytes_;
};
class Audit final : public device_ota::TargetAudit {
public:
    bool prepared(const device_ota::JournalEntry&, uint64_t) override { return false; }
    bool failed(const device_ota::JournalEntry&, bool, device_ota::FailureReason, uint64_t) override { return false; }
};
bool prepare_restart(void*) { return true; }
}

extern "C" void app_main()
{
    static Storage storage;
    static device_ota::JournalFaultLatch latch;
    static device_ota::Journal journal(storage, latch, kPolicy);
    static Audit audit;
    device_ota::EspOtaTarget target(journal, audit);
    device_ota::OtaTransaction transaction(target, kPolicy.maximum_image_size);
    static device_ota::EspBootGuard guard(kRequiredReadiness, kDeadlineMs, prepare_restart, nullptr);
    (void)transaction;
    (void)guard;
}
