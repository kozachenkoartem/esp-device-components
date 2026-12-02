#include "device_ota/kv_audit.hpp"
#include <algorithm>

namespace device_ota {
namespace {
constexpr uint8_t kVersion = 1;
constexpr uint8_t kPrepared = 1U << 0;
constexpr uint8_t kFailed = 1U << 1;
constexpr uint8_t kConfirmed = 1U << 2;
constexpr uint8_t kRecoveryUnconfirmed = 1U << 3;
constexpr uint8_t kAllEvents = kPrepared | kFailed | kConfirmed | kRecoveryUnconfirmed;
constexpr size_t kSize = 48;

bool decode(const std::vector<uint8_t>& bytes, AuditSnapshot* out)
{
    if (bytes.size() != kSize || bytes[0] != kVersion || bytes[3] > 1 ||
        !bytes[1] || (bytes[1] & ~kAllEvents) ||
        ((bytes[1] & (kPrepared | kConfirmed | kRecoveryUnconfirmed)) && !bytes[3])) return false;
    AuditSnapshot decoded;
    for (size_t i = 0; i < 8; ++i) decoded.attempt_id |= static_cast<uint64_t>(bytes[4 + i]) << (8 * i);
    for (size_t i = 0; i < 4; ++i) decoded.image_size |= static_cast<uint32_t>(bytes[12 + i]) << (8 * i);
    if (!decoded.attempt_id || !decoded.image_size) return false;
    decoded.prepared = bytes[1] & kPrepared;
    decoded.failed = bytes[1] & kFailed;
    decoded.confirmed = bytes[1] & kConfirmed;
    decoded.recovery_unconfirmed = bytes[1] & kRecoveryUnconfirmed;
    decoded.digest_complete = bytes[3] == 1;
    if (decoded.digest_complete) std::copy(bytes.begin() + 16, bytes.end(), decoded.sha256.begin());
    if (decoded.failed && bytes[2] <= static_cast<uint8_t>(FailureReason::AuditFailed))
        decoded.failure_reason = static_cast<FailureReason>(bytes[2]);
    *out = decoded;
    return true;
}
}

bool KvAudit::record(const JournalEntry& entry, uint8_t event, bool digest_complete, uint8_t reason)
{
    if (latch_.failed() || !entry.attempt_id || !entry.image_size) return false;
    std::vector<uint8_t> bytes;
    const auto loaded = storage_.get(key_, &bytes);
    if (loaded != device_storage::Result::Ok && loaded != device_storage::Result::NotFound) return false;
    AuditSnapshot existing;
    if (loaded == device_storage::Result::Ok && !decode(bytes, &existing)) return false;
    if (loaded == device_storage::Result::NotFound || existing.attempt_id != entry.attempt_id) {
        bytes.assign(kSize, 0);
        bytes[0] = kVersion;
        for (size_t i = 0; i < 8; ++i) bytes[4 + i] = static_cast<uint8_t>(entry.attempt_id >> (8 * i));
        for (size_t i = 0; i < 4; ++i) bytes[12 + i] = static_cast<uint8_t>(entry.image_size >> (8 * i));
    } else {
        if (existing.image_size != entry.image_size) return false;
        if (bytes[3] && digest_complete && !std::equal(entry.sha256.begin(), entry.sha256.end(), bytes.begin() + 16)) return false;
    }
    if (bytes[1] & event) return true;
    bytes[1] |= event;
    if (event == kFailed) bytes[2] = reason;
    if (digest_complete) {
        bytes[3] = 1;
        std::copy(entry.sha256.begin(), entry.sha256.end(), bytes.begin() + 16);
    }
    if (storage_.put(key_, bytes) == device_storage::Result::Ok) return true;
    latch_.fail();
    return false;
}

bool KvAudit::prepared(const JournalEntry& entry, uint64_t) { return record(entry, kPrepared, true, 0); }
bool KvAudit::failed(const JournalEntry& entry, bool digest_complete, FailureReason reason, uint64_t)
{ return record(entry, kFailed, digest_complete, static_cast<uint8_t>(reason)); }
bool KvAudit::record_once(const JournalEntry& entry, bool confirmed, uint64_t)
{ return record(entry, confirmed ? kConfirmed : kRecoveryUnconfirmed, true, 0); }

device_storage::Result KvAudit::snapshot(AuditSnapshot* out) const
{
    if (latch_.failed()) return device_storage::Result::Failed;
    if (!out) return device_storage::Result::Corrupt;
    std::vector<uint8_t> bytes;
    const auto result = storage_.get(key_, &bytes);
    if (result != device_storage::Result::Ok) return result;
    return decode(bytes, out) ? device_storage::Result::Ok : device_storage::Result::Corrupt;
}
}
