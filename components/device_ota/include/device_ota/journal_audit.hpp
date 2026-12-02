#pragma once

#include "device_ota/kv_audit.hpp"
#include "event_journal/events.hpp"
#include "event_journal/store.hpp"
#include <atomic>

namespace device_ota {
class JournalAudit final : public TargetAudit, public RecoveryAudit {
public:
    explicit JournalAudit(event_journal::Store& store) : store_(store) {}
    bool prepared(const JournalEntry& entry, uint64_t now_ms) override;
    bool failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms) override;
    bool record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms) override;
    bool import_snapshot(const AuditSnapshot& snapshot);
    bool failed() const { return failed_.load(); }
private:
    bool write(const JournalEntry& entry, event_journal::CommonEvent code, uint16_t reason, bool digest_complete, uint64_t now_ms);
    event_journal::Store& store_;
    std::atomic<bool> failed_{false};
};

class MirroredJournalAudit final : public TargetAudit, public RecoveryAudit {
public:
    MirroredJournalAudit(KvAudit& existing, JournalAudit& history) : existing_(existing), history_(history) {}
    bool prepared(const JournalEntry& entry, uint64_t now_ms) override;
    bool failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms) override;
    bool record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms) override;
    bool import_latest();
    bool healthy() const { return !failed_.load() && existing_.healthy() && !history_.failed(); }
private:
    KvAudit& existing_;
    JournalAudit& history_;
    std::atomic<bool> failed_{false};
};
}
