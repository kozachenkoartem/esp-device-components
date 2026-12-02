#pragma once

#include "device_ota/audit.hpp"
#include "device_ota/recovery.hpp"
#include "device_storage/kv.hpp"
#include <atomic>
#include <optional>
#include <utility>

namespace device_ota {
class AuditFaultLatch {
public:
    bool failed() const { return failed_.load(); }
    void fail() { failed_.store(true); }
private:
    std::atomic<bool> failed_{false};
};

struct AuditSnapshot {
    uint64_t attempt_id = 0;
    uint32_t image_size = 0;
    bool prepared = false;
    bool failed = false;
    bool confirmed = false;
    bool recovery_unconfirmed = false;
    bool digest_complete = false;
    std::array<uint8_t, 32> sha256{};
    std::optional<FailureReason> failure_reason;
};

class KvAudit final : public TargetAudit, public RecoveryAudit {
public:
    KvAudit(device_storage::KeyValueStore& storage, AuditFaultLatch& latch, std::string key)
        : storage_(storage), latch_(latch), key_(std::move(key)) {}
    bool prepared(const JournalEntry& entry, uint64_t now_ms) override;
    bool failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms) override;
    bool record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms) override;
    device_storage::Result snapshot(AuditSnapshot* out) const;
    bool healthy() const { return !latch_.failed(); }
private:
    bool record(const JournalEntry& entry, uint8_t event, bool digest_complete, uint8_t reason);
    device_storage::KeyValueStore& storage_;
    AuditFaultLatch& latch_;
    std::string key_;
};
}
