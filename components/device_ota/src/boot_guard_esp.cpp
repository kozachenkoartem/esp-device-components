#include "device_ota/boot_guard_esp.hpp"
#include "device_ota/boot_health.hpp"

#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace device_ota {
namespace {
constexpr char kLogTag[] = "ota_boot";
constexpr uint32_t kGuardStack = 4096;
constexpr TickType_t kGuardPeriod = pdMS_TO_TICKS(500);
constexpr TickType_t kRestartRetryPeriod = pdMS_TO_TICKS(500);
constexpr UBaseType_t kGuardPriority = 4;
}

void EspBootGuard::reject_pending()
{
    ESP_LOGE(kLogTag, "Pending image failed startup validation");
    if (esp_ota_check_rollback_is_possible()) {
        while (!prepare_restart_ || !prepare_restart_(context_)) {
            ESP_LOGE(kLogTag, "Unable to prepare safe rollback; retrying");
            if (guard_user_) esp_task_wdt_reset_user(guard_user_);
            vTaskDelay(kRestartRetryPeriod);
        }
        esp_ota_mark_app_invalid_rollback_and_reboot();
        esp_restart();
    }
    ESP_LOGE(kLogTag, "No rollback image is available; image remains unconfirmed");
}

void EspBootGuard::task_entry(void* context) { static_cast<EspBootGuard*>(context)->task(); }

void EspBootGuard::task()
{
    OtaBootHealth health(static_cast<uint64_t>(esp_timer_get_time() / 1000), required_, deadline_ms_);
    for (;;) {
        health.ready(ready_.load());
        if (failed_.load()) health.fail();
        const auto decision = health.evaluate(static_cast<uint64_t>(esp_timer_get_time() / 1000));
        if (decision == OtaHealthDecision::Confirm) {
            if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
                pending_.store(false);
                ESP_LOGI(kLogTag, "Pending image confirmed");
                break;
            }
            reject_pending();
            break;
        }
        if (decision == OtaHealthDecision::Reject || esp_task_wdt_reset_user(guard_user_) != ESP_OK) {
            reject_pending();
            break;
        }
        vTaskDelay(kGuardPeriod);
    }
    esp_task_wdt_delete_user(guard_user_);
    guard_user_ = nullptr;
    esp_task_wdt_config_t original = {};
    original.timeout_ms = CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000;
#ifdef CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    original.idle_core_mask = 1;
#endif
#ifdef CONFIG_ESP_TASK_WDT_PANIC
    original.trigger_panic = true;
#endif
    esp_task_wdt_reconfigure(&original);
    vTaskDelete(nullptr);
}

bool EspBootGuard::start()
{
    if (started_.exchange(true)) return false;
    const auto* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    const auto result = running ? esp_ota_get_state_partition(running, &state) : ESP_FAIL;
    if (result == ESP_ERR_NOT_SUPPORTED) return true;
    if (result == ESP_ERR_NOT_FOUND) {
        pending_.store(true);
        baseline_recovery_.store(true);
        return true;
    }
    if (result != ESP_OK) {
        ESP_LOGE(kLogTag, "Unable to determine running image state");
        pending_.store(true);
        failed_.store(true);
        return false;
    }
    if (state != ESP_OTA_IMG_PENDING_VERIFY) return true;
    pending_.store(true);
    if (!esp_ota_check_rollback_is_possible()) {
        ESP_LOGE(kLogTag, "Pending image has no rollback target; leaving it unconfirmed");
        return false;
    }
    esp_task_wdt_config_t config = {};
    config.timeout_ms = CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000;
    config.idle_core_mask = 1;
    config.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&config) != ESP_OK ||
        esp_task_wdt_add_user("ota_boot_guard", &guard_user_) != ESP_OK ||
        xTaskCreate(task_entry, "ota_boot_guard", kGuardStack, this, kGuardPriority, nullptr) != pdPASS) {
        reject_pending();
        return false;
    }
    return true;
}

bool EspBootGuard::baseline_ready() const
{
    return (!pending_.load() || baseline_recovery_.load()) && !failed_.load() &&
        (ready_.load() & required_) == required_;
}

void EspBootGuard::baseline_confirmed()
{
    if (baseline_recovery_.exchange(false)) pending_.store(false);
}
}
