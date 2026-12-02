#include "device_ota/journal_audit.hpp"
#include "event_journal/codec.hpp"
#include "event_journal/events.hpp"
#include <cstdlib>
#include <map>

namespace {
void require(bool value) { if (!value) std::abort(); }
class Storage final : public device_storage::KeyValueStore {
public:
    device_storage::Result get(const std::string& key, std::vector<uint8_t>* out) const override {
        const auto it = values.find(key);
        if (it == values.end()) return device_storage::Result::NotFound;
        *out = it->second; return device_storage::Result::Ok;
    }
    device_storage::Result put(const std::string& key, const std::vector<uint8_t>& value) override {
        if (fail_put) return device_storage::Result::Failed;
        values[key] = value; return device_storage::Result::Ok;
    }
    device_storage::Result erase(const std::string& key) override { values.erase(key); return device_storage::Result::Ok; }
    std::map<std::string, std::vector<uint8_t>> values;
    bool fail_put = false;
};
class AmbiguousFlash final : public event_journal::Storage {
public:
    size_t size() const override { return memory.size(); }
    event_journal::Result read(size_t offset, void* data, size_t size) const override { return memory.read(offset, data, size); }
    event_journal::Result write(size_t offset, const void* data, size_t size) override {
        const auto result = memory.write(offset, data, size);
        if (result == event_journal::Result::Ok && fail_after_write && offset >= event_journal::kDataOffset && size == event_journal::kRecordSize) {
            fail_after_write = false;
            return event_journal::Result::Unavailable;
        }
        return result;
    }
    event_journal::Result erase(size_t offset, size_t size) override { return memory.erase(offset, size); }
    event_journal::MemoryStorage memory;
    bool fail_after_write = false;
};
}

int main()
{
    Storage kv;
    device_ota::AuditFaultLatch latch;
    device_ota::KvAudit old(kv, latch, "audit");
    event_journal::MemoryStorage flash;
    event_journal::Store store(flash);
    require(store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit history(store);
    device_ota::MirroredJournalAudit audit(old, history);
    device_ota::JournalEntry entry;
    entry.attempt_id = 42; entry.image_size = 1024;
    require(audit.prepared(entry, 1));
    require(audit.prepared(entry, 2));
    flash.fail_next_append();
    require(!audit.record_once(entry, true, 3));
    require(!audit.import_latest());
    device_ota::AuditSnapshot snapshot;
    require(old.snapshot(&snapshot) == device_storage::Result::Ok && snapshot.prepared && snapshot.confirmed);
    event_journal::Store restarted_store(flash);
    require(restarted_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit restarted_history(restarted_store);
    device_ota::AuditFaultLatch restarted_latch;
    device_ota::KvAudit restarted_old(kv, restarted_latch, "audit");
    device_ota::MirroredJournalAudit restarted(restarted_old, restarted_history);
    require(restarted.import_latest());
    require(restarted.import_latest());
    event_journal::Page page;
    require(restarted_store.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 2);
    const auto first = event_journal::decode_event(page.events[0]);
    const auto second = event_journal::decode_event(page.events[1]);
    require(first.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaPrepared) && first.ota && first.ota->digest_valid);
    require(second.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaConfirmed) && second.ota &&
            second.ota->digest_valid && second.ota->attempt_id == 42 && !second.timestamp_ms &&
            second.elapsed_ms == event_journal::kUnknownElapsedMs);

    device_ota::JournalEntry newer;
    newer.attempt_id = 43; newer.image_size = 2048;
    require(restarted.prepared(newer, 5));
    require(restarted_store.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 3);

    Storage old_only_storage;
    device_ota::AuditFaultLatch old_only_latch;
    device_ota::KvAudit old_only(old_only_storage, old_only_latch, "audit");
    require(old_only.prepared(entry, 1) && old_only.record_once(entry, true, 2));
    event_journal::MemoryStorage new_flash;
    event_journal::Store new_store(new_flash);
    require(new_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit new_history(new_store);
    device_ota::MirroredJournalAudit migrated(old_only, new_history);
    require(migrated.prepared(newer, 5));
    require(new_store.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 3);

    Storage failed_storage;
    device_ota::AuditFaultLatch failed_latch;
    device_ota::KvAudit old_failure(failed_storage, failed_latch, "audit");
    require(old_failure.failed(entry, false, device_ota::FailureReason::FinalizeFailed, 1));
    event_journal::MemoryStorage failed_flash;
    event_journal::Store failed_store(failed_flash);
    require(failed_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit failure_history(failed_store);
    device_ota::MirroredJournalAudit failure_migration(old_failure, failure_history);
    require(failure_migration.import_latest());
    require(failed_store.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 1);
    const auto failed_event = event_journal::decode_event(page.events[0]);
    require(failed_event.reason_code == static_cast<uint16_t>(event_journal::OtaReason::FinalizeFailed) &&
            failed_event.ota && !failed_event.ota->digest_valid);

    require(old_failure.prepared(entry, 2));
    event_journal::MemoryStorage combined_flash;
    event_journal::Store combined_store(combined_flash);
    require(combined_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit combined_history(combined_store);
    device_ota::MirroredJournalAudit combined(old_failure, combined_history);
    require(combined.import_latest());
    require(combined_store.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 2);
    const auto combined_failed = event_journal::decode_event(page.events[1]);
    require(combined_failed.event_code == static_cast<uint16_t>(event_journal::CommonEvent::OtaFailed) &&
            combined_failed.ota && !combined_failed.ota->digest_valid);

    Storage unavailable_kv;
    unavailable_kv.fail_put = true;
    device_ota::AuditFaultLatch unavailable_latch;
    device_ota::KvAudit unavailable_old(unavailable_kv, unavailable_latch, "audit");
    event_journal::MemoryStorage unavailable_flash;
    event_journal::Store unavailable_store(unavailable_flash);
    require(unavailable_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit unavailable_history(unavailable_store);
    device_ota::MirroredJournalAudit unavailable(unavailable_old, unavailable_history);
    require(!unavailable.prepared(entry, 1) && !unavailable.healthy());

    Storage corrupt_kv;
    corrupt_kv.values["audit"] = {1};
    device_ota::AuditFaultLatch corrupt_latch;
    device_ota::KvAudit corrupt_old(corrupt_kv, corrupt_latch, "audit");
    event_journal::MemoryStorage corrupt_flash;
    event_journal::Store corrupt_store(corrupt_flash);
    require(corrupt_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit corrupt_history(corrupt_store);
    device_ota::MirroredJournalAudit corrupt(corrupt_old, corrupt_history);
    require(!corrupt.import_latest() && !corrupt.healthy());
    corrupt_kv.values.erase("audit");
    require(!corrupt.import_latest() && !corrupt.healthy());

    Storage ambiguous_kv;
    device_ota::AuditFaultLatch ambiguous_latch;
    device_ota::KvAudit ambiguous_old(ambiguous_kv, ambiguous_latch, "audit");
    AmbiguousFlash ambiguous_flash;
    event_journal::Store ambiguous_store(ambiguous_flash);
    require(ambiguous_store.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit ambiguous_history(ambiguous_store);
    device_ota::MirroredJournalAudit ambiguous(ambiguous_old, ambiguous_history);
    require(ambiguous.prepared(entry, 1));
    ambiguous_flash.fail_after_write = true;
    require(!ambiguous.record_once(entry, true, 3) && !ambiguous.healthy());
    event_journal::Store ambiguous_restarted(ambiguous_flash);
    require(ambiguous_restarted.initialize() == event_journal::Result::Ok);
    device_ota::JournalAudit recovered_history(ambiguous_restarted);
    device_ota::AuditFaultLatch recovered_latch;
    device_ota::KvAudit recovered_old(ambiguous_kv, recovered_latch, "audit");
    device_ota::MirroredJournalAudit recovered(recovered_old, recovered_history);
    require(recovered.import_latest());
    require(ambiguous_restarted.read_after({}, 8, &page) == event_journal::Result::Ok && page.events.size() == 2);
    require(event_journal::decode_event(page.events[1]).elapsed_ms == 3);
}
