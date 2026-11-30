#include "device_ota/journal.hpp"

#include <algorithm>
#include <cstddef>

namespace device_ota {
namespace {
constexpr uint8_t kVersion = 1;
constexpr size_t kSize = 48;

bool subtype_valid(const JournalPolicy& policy, uint8_t subtype)
{
    return policy.first_subtype != policy.second_subtype &&
        (subtype == policy.first_subtype || subtype == policy.second_subtype);
}

bool valid(const JournalPolicy& policy, const JournalEntry& entry)
{
    return (entry.phase == JournalPhase::Prepared || entry.phase == JournalPhase::SelectionAttempted) &&
        entry.attempt_id != 0 && entry.image_size > 0 && entry.image_size <= policy.maximum_image_size &&
        subtype_valid(policy, entry.target_subtype);
}
}

RecoveryAction recovery_action(const JournalPolicy& policy, const JournalEntry& entry, uint8_t running_subtype,
                               uint8_t selected_subtype, BootState target_state)
{
    if (!valid(policy, entry) || !subtype_valid(policy, running_subtype) || !subtype_valid(policy, selected_subtype))
        return RecoveryAction::Unavailable;
    if (running_subtype == entry.target_subtype) {
        if (target_state == BootState::PendingVerification) return RecoveryAction::WaitForValidation;
        if (target_state == BootState::Valid && entry.phase == JournalPhase::SelectionAttempted)
            return RecoveryAction::RecordSuccess;
        return RecoveryAction::Unavailable;
    }
    if (selected_subtype == entry.target_subtype)
        return target_state == BootState::Invalid ? RecoveryAction::Unavailable : RecoveryAction::Restart;
    return RecoveryAction::RecordFailure;
}

StorageResult Journal::load(JournalEntry* entry) const
{
    if (latch_.failed()) return StorageResult::Failed;
    if (!entry) return StorageResult::Corrupt;
    std::vector<uint8_t> bytes;
    const auto result = storage_.read(&bytes);
    if (result != StorageResult::Ok) return result;
    if (bytes.size() != kSize || bytes[0] != kVersion || bytes[3] != 0) return StorageResult::Corrupt;
    JournalEntry decoded;
    decoded.phase = static_cast<JournalPhase>(bytes[1]);
    decoded.target_subtype = bytes[2];
    for (size_t i = 0; i < 8; ++i) decoded.attempt_id |= static_cast<uint64_t>(bytes[4 + i]) << (i * 8);
    for (size_t i = 0; i < 4; ++i) decoded.image_size |= static_cast<uint32_t>(bytes[12 + i]) << (i * 8);
    std::copy(bytes.begin() + 16, bytes.end(), decoded.sha256.begin());
    if (!valid(policy_, decoded)) return StorageResult::Corrupt;
    *entry = decoded;
    return StorageResult::Ok;
}

StorageResult Journal::save(const JournalEntry& entry)
{
    if (latch_.failed()) return StorageResult::Failed;
    if (!valid(policy_, entry)) return StorageResult::Corrupt;
    std::vector<uint8_t> bytes(kSize, 0);
    bytes[0] = kVersion;
    bytes[1] = static_cast<uint8_t>(entry.phase);
    bytes[2] = entry.target_subtype;
    for (size_t i = 0; i < 8; ++i) bytes[4 + i] = static_cast<uint8_t>(entry.attempt_id >> (i * 8));
    for (size_t i = 0; i < 4; ++i) bytes[12 + i] = static_cast<uint8_t>(entry.image_size >> (i * 8));
    std::copy(entry.sha256.begin(), entry.sha256.end(), bytes.begin() + 16);
    if (storage_.write(bytes) == StorageResult::Ok) return StorageResult::Ok;
    latch_.fail();
    return StorageResult::Failed;
}

StorageResult Journal::clear()
{
    if (latch_.failed()) return StorageResult::Failed;
    const auto result = storage_.erase();
    if (result == StorageResult::Ok || result == StorageResult::NotFound) return StorageResult::Ok;
    latch_.fail();
    return StorageResult::Failed;
}
}
