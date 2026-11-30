#include "device_ota/target_esp.hpp"
#include "esp_image_format.h"
#include <cstdlib>
#include <cstring>

namespace {
void require(bool condition) { if (!condition) std::abort(); }
esp_partition_t running{0x10, 0, 4096}, next{0x11, 4096, 4096};
uint32_t verified_length = 2;
int begins = 0, aborts = 0, ends = 0, selections = 0;
bool write_fails = false;

struct Storage : device_ota::JournalStorage {
    device_ota::StorageResult read(std::vector<uint8_t>* out) const override {
        if (bytes.empty()) return device_ota::StorageResult::NotFound;
        *out = bytes; return device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult write(const std::vector<uint8_t>& value) override {
        bytes = value; ++writes;
        return writes == fail_write ? device_ota::StorageResult::Failed : device_ota::StorageResult::Ok;
    }
    device_ota::StorageResult erase() override { bytes.clear(); return device_ota::StorageResult::Ok; }
    std::vector<uint8_t> bytes;
    int writes = 0, fail_write = 0;
};
struct Audit : device_ota::TargetAudit {
    bool prepared(const device_ota::JournalEntry&, uint64_t) override { ++preparations; return prepared_ok; }
    bool failed(const device_ota::JournalEntry&, bool, device_ota::FailureReason reason, uint64_t) override {
        ++failures; last_reason = reason; return true;
    }
    int preparations = 0, failures = 0;
    bool prepared_ok = true;
    device_ota::FailureReason last_reason = device_ota::FailureReason::Aborted;
};
}

const esp_partition_t* esp_ota_get_running_partition() { return &running; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return &next; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t* state) { *state = ESP_OTA_IMG_VALID; return ESP_OK; }
esp_err_t esp_ota_begin(const esp_partition_t*, size_t, esp_ota_handle_t* handle) { ++begins; *handle = 1; return ESP_OK; }
esp_err_t esp_ota_write(esp_ota_handle_t, const void*, size_t) { return write_fails ? 1 : ESP_OK; }
esp_err_t esp_ota_end(esp_ota_handle_t) { ++ends; return ESP_OK; }
esp_err_t esp_ota_abort(esp_ota_handle_t) { ++aborts; return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t*) { ++selections; return ESP_OK; }
esp_err_t esp_image_verify(int, const esp_partition_pos_t*, esp_image_metadata_t* meta) { meta->image_len = verified_length; return ESP_OK; }
uint32_t esp_random() { return 42; }
int64_t esp_timer_get_time() { return 1000; }
void mbedtls_sha256_init(mbedtls_sha256_context*) {}
void mbedtls_sha256_free(mbedtls_sha256_context*) {}
int mbedtls_sha256_starts(mbedtls_sha256_context*, int) { return 0; }
int mbedtls_sha256_update(mbedtls_sha256_context*, const unsigned char*, size_t) { return 0; }
int mbedtls_sha256_finish(mbedtls_sha256_context*, unsigned char* digest) { std::memset(digest, 0x5a, 32); return 0; }

int main()
{
    using namespace device_ota;
    const JournalPolicy policy{4096, 0x10, 0x11};
    char data[2]{};
    {
        Storage store; Audit audit; JournalFaultLatch latch; Journal journal(store, latch, policy);
        EspOtaTarget target(journal, audit); OtaTransaction tx(target, 4096);
        verified_length = 4;
        require(tx.begin(2) == OtaTransactionResult::Ok && tx.write(data, 2) == OtaTransactionResult::Ok);
        require(tx.finish() == OtaTransactionResult::Failed && selections == 0 && store.bytes.empty());
        require(audit.failures == 1 && audit.last_reason == FailureReason::SizeMismatch);
    }
    {
        Storage store; Audit audit; JournalFaultLatch latch; Journal journal(store, latch, policy);
        EspOtaTarget target(journal, audit); OtaTransaction tx(target, 4096);
        verified_length = 2; store.fail_write = 2;
        require(tx.begin(2) == OtaTransactionResult::Ok && tx.write(data, 2) == OtaTransactionResult::Ok);
        require(tx.finish() == OtaTransactionResult::RestartRequiredUncertain && selections == 0);
        require(audit.preparations == 1 && latch.failed());
    }
    {
        Storage store; Audit audit; JournalFaultLatch latch; Journal journal(store, latch, policy);
        EspOtaTarget target(journal, audit); OtaTransaction tx(target, 4096);
        store.fail_write = 1;
        require(tx.begin(2) == OtaTransactionResult::Ok && tx.write(data, 2) == OtaTransactionResult::Ok);
        require(tx.finish() == OtaTransactionResult::Failed && latch.failed() && selections == 0);
        require(audit.last_reason == FailureReason::JournalFailed && audit.preparations == 0);
        EspOtaTarget retry(journal, audit); OtaTransaction retry_tx(retry, 4096);
        require(retry_tx.begin(2) == OtaTransactionResult::Failed && selections == 0);
    }
    {
        Storage store; Audit audit; JournalFaultLatch latch; Journal journal(store, latch, policy);
        EspOtaTarget target(journal, audit); OtaTransaction tx(target, 4096);
        write_fails = true;
        require(tx.begin(2) == OtaTransactionResult::Ok && tx.write(data, 2) == OtaTransactionResult::Failed);
        require(aborts == 1 && audit.last_reason == FailureReason::WriteFailed && selections == 0);
        write_fails = false;
        OtaTransaction second(target, 4096);
        require(second.begin(2) == OtaTransactionResult::Failed && begins == 4);
    }
    {
        Storage store; Audit audit; JournalFaultLatch latch; Journal journal(store, latch, policy);
        EspOtaTarget target(journal, audit); OtaTransaction tx(target, 4096);
        require(tx.begin(2) == OtaTransactionResult::Ok && tx.write(data, 2) == OtaTransactionResult::Ok);
        require(tx.finish() == OtaTransactionResult::RestartRequired && selections == 1 && audit.preparations == 1);
    }
}
