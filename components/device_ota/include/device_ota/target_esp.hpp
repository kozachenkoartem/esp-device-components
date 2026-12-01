#pragma once

#include "device_ota/journal.hpp"
#include "device_ota/audit.hpp"
#include "device_ota/transaction.hpp"
#include "esp_ota_ops.h"
#include "mbedtls/sha256.h"

namespace device_ota {
class EspOtaTarget final : public OtaTarget {
public:
    EspOtaTarget(Journal& journal, TargetAudit& audit);
    ~EspOtaTarget() override;
    EspOtaTarget(const EspOtaTarget&) = delete;
    EspOtaTarget& operator=(const EspOtaTarget&) = delete;
    bool begin(size_t size) override;
    bool write(const void* data, size_t size) override;
    bool finish() override;
    size_t image_size() const override { return image_size_; }
    void reject_image() override { record_failure(FailureReason::SizeMismatch); }
    void abort() override;
    OtaSelectionPreparation prepare_selection() override;
    bool select() override;
private:
    Journal& journal_;
    TargetAudit& audit_;
    JournalEntry entry_{};
    const esp_partition_t* target_ = nullptr;
    esp_ota_handle_t handle_ = 0;
    bool handle_open_ = false;
    bool used_ = false;
    size_t image_size_ = 0;
    mbedtls_sha256_context sha_;
    bool digest_complete_ = false;
    bool failure_recorded_ = false;
    FailureReason failure_reason_ = FailureReason::Aborted;
    void record_failure(FailureReason reason);
};
}
