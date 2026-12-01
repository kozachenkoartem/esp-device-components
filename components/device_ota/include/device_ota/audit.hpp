#pragma once

#include "device_ota/journal.hpp"

namespace device_ota {
enum class FailureReason { Aborted, BeginFailed, WriteFailed, FinalizeFailed, SizeMismatch, JournalFailed, AuditFailed };
class TargetAudit {
public:
    virtual ~TargetAudit() = default;
    virtual bool prepared(const JournalEntry& entry, uint64_t now_ms) = 0;
    virtual bool failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms) = 0;
};
}
