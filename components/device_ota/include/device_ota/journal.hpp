#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

namespace device_ota {

enum class JournalPhase : uint8_t { Prepared = 1, SelectionAttempted = 2 };
struct JournalEntry {
    JournalPhase phase = JournalPhase::Prepared;
    uint64_t attempt_id = 0;
    uint32_t image_size = 0;
    uint8_t target_subtype = 0;
    std::array<uint8_t, 32> sha256{};
};

struct JournalPolicy {
    uint32_t maximum_image_size;
    uint8_t first_subtype;
    uint8_t second_subtype;
};

enum class StorageResult { Ok, NotFound, Corrupt, Failed };
class JournalStorage {
public:
    virtual ~JournalStorage() = default;
    virtual StorageResult read(std::vector<uint8_t>* bytes) const = 0;
    virtual StorageResult write(const std::vector<uint8_t>& bytes) = 0;
    virtual StorageResult erase() = 0;
};

class JournalFaultLatch {
public:
    bool failed() const { return failed_.load(); }
    void fail() { failed_.store(true); }
private:
    std::atomic<bool> failed_{false};
};

enum class BootState { PendingVerification, Valid, Invalid, Unknown };
enum class RecoveryAction { WaitForValidation, RecordSuccess, RecordFailure, Restart, Unavailable };
RecoveryAction recovery_action(const JournalPolicy& policy, const JournalEntry& entry, uint8_t running_subtype,
                               uint8_t selected_subtype, BootState target_state);

class Journal {
public:
    Journal(JournalStorage& storage, JournalFaultLatch& latch, JournalPolicy policy)
        : storage_(storage), latch_(latch), policy_(policy) {}
    StorageResult load(JournalEntry* entry) const;
    StorageResult save(const JournalEntry& entry);
    StorageResult clear();
    JournalPolicy policy() const { return policy_; }
private:
    JournalStorage& storage_;
    JournalFaultLatch& latch_;
    JournalPolicy policy_;
};
}
