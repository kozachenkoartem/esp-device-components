#include "device_ota/journal_audit.hpp"
#include "event_journal/codec.hpp"

namespace device_ota {
namespace {
constexpr uint8_t kSystem = 6;
constexpr uint8_t kAccepted = 2;
constexpr uint8_t kFailed = 3;
constexpr uint8_t kAdmin = 1;
constexpr uint8_t kDevice = 3;

uint16_t event_code(const event_journal::Event& event)
{
    if (event.event_code) return event.event_code;
    if (!event.ota || event.type != kSystem) return 0;
    if (event.source == kAdmin && event.result == kAccepted) return static_cast<uint16_t>(event_journal::CommonEvent::OtaPrepared);
    if (event.source == kAdmin && event.result == kFailed) return static_cast<uint16_t>(event_journal::CommonEvent::OtaFailed);
    if (event.source == kDevice && event.result == kAccepted) return static_cast<uint16_t>(event_journal::CommonEvent::OtaConfirmed);
    if (event.source == kDevice && event.result == kFailed) return static_cast<uint16_t>(event_journal::CommonEvent::OtaRecoveryUnconfirmed);
    return 0;
}

bool same_ota(const event_journal::Record& left, const event_journal::Record& right)
{
    const auto a = event_journal::decode_event(left);
    const auto b = event_journal::decode_event(right);
    return a.ota && b.ota && a.source == b.source && event_code(a) == event_code(b) && a.ota->attempt_id == b.ota->attempt_id;
}

uint16_t audit_reason(FailureReason reason)
{
    using event_journal::OtaReason;
    switch (reason) {
    case FailureReason::BeginFailed: return static_cast<uint16_t>(OtaReason::BeginFailed);
    case FailureReason::WriteFailed: return static_cast<uint16_t>(OtaReason::WriteFailed);
    case FailureReason::FinalizeFailed: return static_cast<uint16_t>(OtaReason::FinalizeFailed);
    case FailureReason::SizeMismatch: return static_cast<uint16_t>(OtaReason::SizeMismatch);
    case FailureReason::Aborted: return static_cast<uint16_t>(OtaReason::Aborted);
    case FailureReason::JournalFailed: return static_cast<uint16_t>(OtaReason::JournalFailed);
    case FailureReason::AuditFailed: return static_cast<uint16_t>(OtaReason::AuditFailed);
    }
    return static_cast<uint16_t>(OtaReason::Unspecified);
}
}

bool JournalAudit::write(const JournalEntry& entry, event_journal::CommonEvent code, uint16_t reason,
                         bool digest_complete, uint64_t now_ms)
{
    if (failed_.load() || !entry.attempt_id || !entry.image_size) return false;
    event_journal::Event event;
    event.type = kSystem;
    event.result = code == event_journal::CommonEvent::OtaFailed || code == event_journal::CommonEvent::OtaRecoveryUnconfirmed ? kFailed : kAccepted;
    event.source = code == event_journal::CommonEvent::OtaPrepared || code == event_journal::CommonEvent::OtaFailed ? kAdmin : kDevice;
    event.elapsed_ms = now_ms;
    event.event_code = static_cast<uint16_t>(code);
    event.reason_code = reason;
    event.ota = event_journal::OtaDetails{entry.attempt_id, entry.image_size, entry.sha256, digest_complete};
    auto encoded = event_journal::encode_event(event);
    bool inserted = false;
    if (store_.append_once(&encoded, same_ota, &inserted) == event_journal::Result::Ok) return true;
    failed_.store(true);
    return false;
}

bool JournalAudit::prepared(const JournalEntry& entry, uint64_t now_ms)
{ return write(entry, event_journal::CommonEvent::OtaPrepared, 0, true, now_ms); }
bool JournalAudit::failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms)
{ return write(entry, event_journal::CommonEvent::OtaFailed, audit_reason(reason), digest_complete, now_ms); }
bool JournalAudit::record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms)
{
    return write(entry, confirmed ? event_journal::CommonEvent::OtaConfirmed : event_journal::CommonEvent::OtaRecoveryUnconfirmed,
                 confirmed ? 0 : static_cast<uint16_t>(event_journal::OtaReason::RecoveryUndetermined), true, now_ms);
}

bool JournalAudit::import_snapshot(const AuditSnapshot& snapshot)
{
    if (!snapshot.attempt_id || !snapshot.image_size) return false;
    JournalEntry entry;
    entry.attempt_id = snapshot.attempt_id;
    entry.image_size = snapshot.image_size;
    entry.sha256 = snapshot.sha256;
    const bool failure_digest_known = snapshot.digest_complete && !snapshot.prepared && !snapshot.confirmed && !snapshot.recovery_unconfirmed;
    if (snapshot.prepared && !write(entry, event_journal::CommonEvent::OtaPrepared, 0, snapshot.digest_complete, event_journal::kUnknownElapsedMs)) return false;
    if (snapshot.failed && !write(entry, event_journal::CommonEvent::OtaFailed,
        snapshot.failure_reason ? audit_reason(*snapshot.failure_reason) : 0, failure_digest_known, event_journal::kUnknownElapsedMs)) return false;
    if (snapshot.confirmed && !write(entry, event_journal::CommonEvent::OtaConfirmed, 0, snapshot.digest_complete, event_journal::kUnknownElapsedMs)) return false;
    if (snapshot.recovery_unconfirmed && !write(entry, event_journal::CommonEvent::OtaRecoveryUnconfirmed,
        static_cast<uint16_t>(event_journal::OtaReason::RecoveryUndetermined), snapshot.digest_complete, event_journal::kUnknownElapsedMs)) return false;
    return true;
}

bool MirroredJournalAudit::prepared(const JournalEntry& entry, uint64_t now_ms)
{ return import_latest() && existing_.prepared(entry, now_ms) && history_.prepared(entry, now_ms); }
bool MirroredJournalAudit::failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t now_ms)
{ return import_latest() && existing_.failed(entry, digest_complete, reason, now_ms) && history_.failed(entry, digest_complete, reason, now_ms); }
bool MirroredJournalAudit::record_once(const JournalEntry& entry, bool confirmed, uint64_t now_ms)
{ return import_latest() && existing_.record_once(entry, confirmed, now_ms) && history_.record_once(entry, confirmed, now_ms); }
bool MirroredJournalAudit::import_latest()
{
    if (!healthy()) return false;
    AuditSnapshot snapshot;
    const auto result = existing_.snapshot(&snapshot);
    if (result == device_storage::Result::NotFound) return true;
    if (result == device_storage::Result::Ok && history_.import_snapshot(snapshot)) return true;
    failed_.store(true);
    return false;
}
}
