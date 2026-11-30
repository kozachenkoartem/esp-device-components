#pragma once

#include "device_ota/journal.hpp"

namespace device_ota {
enum class RecoveryResult { None, Pending, Recorded, RestartRequired, Unavailable };

class RecoveryAudit {
public:
    virtual ~RecoveryAudit() = default;
    virtual bool record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms) = 0;
};

RecoveryResult reconcile(Journal& journal, RecoveryAudit& audit, uint8_t running_subtype,
                         uint8_t selected_subtype, BootState target_state, uint64_t now_ms);
}
