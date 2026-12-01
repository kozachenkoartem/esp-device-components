#include "device_ota/boot_health.hpp"
#include "device_ota/transaction.hpp"
#include "device_ota/journal.hpp"
#include "device_ota/kv_storage.hpp"
#include "device_ota/kv_audit.hpp"

#include <cstdlib>
#include <limits>

namespace {
void require(bool condition) { if (!condition) std::abort(); }

struct Target final : device_ota::OtaTarget {
    bool begin(size_t) override { ++begins; return true; }
    bool write(const void*, size_t) override { return true; }
    bool finish() override { return true; }
    size_t image_size() const override { return verified_size; }
    void reject_image() override { ++rejections; }
    void abort() override { ++aborts; }
    device_ota::OtaSelectionPreparation prepare_selection() override { ++preparations; return device_ota::OtaSelectionPreparation::Ready; }
    bool select() override { ++selections; return true; }
    size_t verified_size = 2;
    int begins = 0, rejections = 0, aborts = 0, preparations = 0, selections = 0;
};

struct Storage final : device_ota::JournalStorage {
    device_ota::StorageResult read(std::vector<uint8_t>* out) const override {
        if (bytes.empty()) return device_ota::StorageResult::NotFound;
        *out = bytes;
        return device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult write(const std::vector<uint8_t>& input) override {
        bytes = input;
        return fail_write ? device_ota::StorageResult::Failed : device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult erase() override {
        bytes.clear();
        return fail_erase ? device_ota::StorageResult::Failed : device_ota::StorageResult::Ok;
    }
    std::vector<uint8_t> bytes;
    bool fail_write = false, fail_erase = false;
};
struct Kv final : device_storage::KeyValueStore {
    device_storage::Result get(const std::string& key, std::vector<uint8_t>* out) const override {
        if (key != saved_key) return device_storage::Result::NotFound;
        *out = bytes; return device_storage::Result::Ok;
    }
    device_storage::Result put(const std::string& key, const std::vector<uint8_t>& value) override {
        saved_key = key; bytes = value; ++writes; return fail ? device_storage::Result::Failed : device_storage::Result::Ok;
    }
    device_storage::Result erase(const std::string& key) override {
        if (key != saved_key) return device_storage::Result::NotFound;
        saved_key.clear(); return fail ? device_storage::Result::Failed : device_storage::Result::Ok;
    }
    std::string saved_key;
    std::vector<uint8_t> bytes;
    bool fail = false;
    int writes = 0;
};
}

int main()
{
    using namespace device_ota;
    Target target;
    char data[2]{};
    {
        OtaTransaction tx(target, 2);
        require(tx.begin(3) == OtaTransactionResult::Invalid && target.begins == 0);
        require(tx.begin(2) == OtaTransactionResult::Ok);
        require(tx.write(data, 2) == OtaTransactionResult::Ok);
        target.verified_size = 3;
        require(tx.finish() == OtaTransactionResult::Failed);
        require(tx.finish() == OtaTransactionResult::Invalid);
        require(target.rejections == 1 && target.preparations == 0 && target.selections == 0);
    }
    {
        OtaTransaction tx(target, std::numeric_limits<size_t>::max());
        if (std::numeric_limits<size_t>::max() > std::numeric_limits<uint32_t>::max()) {
            require(tx.begin(static_cast<size_t>(std::numeric_limits<uint32_t>::max()) + 1) == OtaTransactionResult::Invalid);
        }
    }
    {
        OtaTransaction tx(target, 2);
        require(tx.begin(2) == OtaTransactionResult::Ok);
    }
    require(target.aborts == 1);
    OtaBootHealth health(100, 3, 10);
    health.ready(1);
    require(health.evaluate(109) == OtaHealthDecision::Wait);
    health.ready(2);
    require(health.evaluate(109) == OtaHealthDecision::Confirm);
    require(health.evaluate(110) == OtaHealthDecision::Reject);

    Storage storage;
    Kv kv;
    KvJournalStorage kv_adapter(kv, "custom_attempt");
    std::vector<uint8_t> raw;
    require(kv_adapter.read(&raw) == StorageResult::NotFound);
    require(kv_adapter.write({1, 2}) == StorageResult::Ok && kv.saved_key == "custom_attempt");
    require(kv_adapter.read(&raw) == StorageResult::Ok && raw == std::vector<uint8_t>({1, 2}));
    kv.fail = true;
    require(kv_adapter.erase() == StorageResult::Failed);
    const JournalPolicy policy{0x1d0000, 0x10, 0x11};
    JournalFaultLatch latch;
    Journal journal(storage, latch, policy);
    JournalEntry entry;
    entry.phase = JournalPhase::SelectionAttempted;
    entry.attempt_id = 0x0807060504030201ULL;
    entry.image_size = 0x12345;
    entry.target_subtype = 0x11;
    entry.sha256[31] = 0xa5;
    require(journal.save(entry) == StorageResult::Ok);
    std::vector<uint8_t> fixture(48, 0);
    fixture[0] = 1; fixture[1] = 2; fixture[2] = 0x11;
    for (size_t i = 0; i < 8; ++i) fixture[4 + i] = static_cast<uint8_t>(i + 1);
    fixture[12] = 0x45; fixture[13] = 0x23; fixture[14] = 1; fixture[47] = 0xa5;
    require(storage.bytes == fixture);
    JournalEntry decoded;
    require(journal.load(&decoded) == StorageResult::Ok && decoded.attempt_id == entry.attempt_id &&
            decoded.image_size == entry.image_size && decoded.sha256 == entry.sha256);
    require(recovery_action(policy, decoded, 0x10, 0x10, BootState::Unknown) == RecoveryAction::RecordFailure);
    require(recovery_action(policy, decoded, 0x11, 0x11, BootState::Valid) == RecoveryAction::RecordSuccess);
    Kv audit_kv;
    AuditFaultLatch audit_latch;
    KvAudit audit(audit_kv, audit_latch, "ota_audit");
    require(audit.prepared(entry, 0) && audit.prepared(entry, 1) && audit_kv.writes == 1);
    require(audit.record_once(entry, true, 2) && audit_kv.writes == 2);
    AuditSnapshot snapshot;
    require(audit.snapshot(&snapshot) == device_storage::Result::Ok && snapshot.attempt_id == entry.attempt_id &&
            snapshot.prepared && snapshot.confirmed && !snapshot.failed && !snapshot.recovery_unconfirmed);
    AuditFaultLatch audit_reboot_latch;
    KvAudit audit_reboot(audit_kv, audit_reboot_latch, "ota_audit");
    require(audit_reboot.record_once(entry, true, 3) && audit_kv.writes == 2);
    JournalEntry newer = entry; newer.attempt_id++;
    audit_kv.fail = true;
    require(!audit_reboot.prepared(newer, 4));
    require(audit_reboot.snapshot(&snapshot) == device_storage::Result::Failed);
    audit_kv.fail = false;
    require(!audit_reboot.prepared(newer, 5));
    AuditFaultLatch second_audit_boot;
    KvAudit audit_second_boot(audit_kv, second_audit_boot, "ota_audit");
    require(audit_second_boot.prepared(newer, 6));
    storage.fail_write = true;
    require(journal.save(entry) == StorageResult::Failed);
    Journal another(storage, latch, policy);
    require(another.load(&decoded) == StorageResult::Failed && another.clear() == StorageResult::Failed);
    JournalFaultLatch reboot;
    Journal after_reboot(storage, reboot, policy);
    require(after_reboot.load(&decoded) == StorageResult::Ok);
    storage.fail_erase = true;
    require(after_reboot.clear() == StorageResult::Failed && after_reboot.load(&decoded) == StorageResult::Failed);
}
