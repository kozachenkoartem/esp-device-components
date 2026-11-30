#include "device_ota/recovery.hpp"

namespace device_ota {
RecoveryResult reconcile(Journal& journal, RecoveryAudit& audit, uint8_t running_subtype,
                         uint8_t selected_subtype, BootState target_state, uint64_t now_ms)
{
    JournalEntry entry;
    const auto loaded = journal.load(&entry);
    if (loaded == StorageResult::NotFound) return RecoveryResult::None;
    if (loaded != StorageResult::Ok) return RecoveryResult::Unavailable;
    const auto action = recovery_action(journal.policy(), entry, running_subtype, selected_subtype, target_state);
    if (action == RecoveryAction::WaitForValidation) return RecoveryResult::Pending;
    if (action == RecoveryAction::Restart) return RecoveryResult::RestartRequired;
    if (action == RecoveryAction::Unavailable) return RecoveryResult::Unavailable;
    if (!audit.record_once(entry, action == RecoveryAction::RecordSuccess, now_ms) || journal.clear() != StorageResult::Ok)
        return RecoveryResult::Unavailable;
    return RecoveryResult::Recorded;
}
}
