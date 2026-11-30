#include "device_ota/boot_guard_esp.hpp"
#include "freertos/task.h"
#include <cstdlib>

namespace {
void require(bool condition) { if (!condition) std::abort(); }
esp_partition_t running{0x10, 0, 4096};
int tasks = 0, watchdog_users = 0, attempts = 0, resets = 0, rollbacks = 0, restarts = 0;
bool watchdog_missing = false;
esp_err_t state_result = ESP_OK;
void (*entry)(void*) = nullptr;
void* entry_context = nullptr;
bool safe(void*) { return ++attempts == 3; }
}
const esp_partition_t* esp_ota_get_running_partition() { return &running; }
esp_err_t esp_ota_get_state_partition(const esp_partition_t*, esp_ota_img_states_t* state) {
    *state = ESP_OTA_IMG_PENDING_VERIFY; return state_result;
}
bool esp_ota_check_rollback_is_possible() { return true; }
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot() { ++rollbacks; return ESP_OK; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback() { return ESP_OK; }
esp_err_t esp_task_wdt_reconfigure(const esp_task_wdt_config_t*) { return ESP_OK; }
esp_err_t esp_task_wdt_add_user(const char*, esp_task_wdt_user_handle_t* user) { ++watchdog_users; *user = &running; return ESP_OK; }
esp_err_t esp_task_wdt_reset_user(esp_task_wdt_user_handle_t) { ++resets; return watchdog_missing ? ESP_ERR_NOT_FOUND : ESP_OK; }
esp_err_t esp_task_wdt_delete_user(esp_task_wdt_user_handle_t) { return watchdog_missing ? ESP_ERR_NOT_FOUND : ESP_OK; }
int xTaskCreate(void (*task)(void*), const char*, unsigned, void* context, UBaseType_t, void*) {
    ++tasks; entry = task; entry_context = context; return pdPASS;
}
void vTaskDelay(TickType_t) {}
void vTaskDelete(void*) {}
void esp_restart() { ++restarts; }
int64_t esp_timer_get_time() { return 1000; }

int main()
{
    device_ota::EspBootGuard guard(3, 60000, safe, nullptr);
    require(guard.start() && guard.pending());
    require(!guard.start());
    require(tasks == 1 && watchdog_users == 1);
    guard.ready(3);
    require(!guard.baseline_ready());
    guard.fail();
    entry(entry_context);
    require(attempts == 3 && resets == 2 && rollbacks == 1 && restarts == 1);
    state_result = ESP_FAIL;
    device_ota::EspBootGuard unknown(3, 60000, safe, nullptr);
    require(!unknown.start() && unknown.pending() && !unknown.baseline_ready() && tasks == 1);
    state_result = ESP_ERR_NOT_SUPPORTED;
    device_ota::EspBootGuard factory(3, 60000, safe, nullptr);
    factory.ready(3);
    require(factory.start() && !factory.pending() && factory.baseline_ready() && tasks == 1);
    state_result = ESP_ERR_NOT_FOUND;
    device_ota::EspBootGuard baseline(3, 60000, safe, nullptr);
    require(baseline.start() && baseline.pending() && !baseline.baseline_ready());
    baseline.ready(3);
    require(baseline.baseline_ready() && baseline.pending());
    baseline.baseline_confirmed();
    require(!baseline.pending() && baseline.baseline_ready());
    state_result = ESP_OK;
    attempts = resets = 0;
    device_ota::EspBootGuard missing_user(3, 60000, safe, nullptr);
    require(missing_user.start());
    watchdog_missing = true;
    entry(entry_context);
    require(attempts == 3 && resets == 3 && rollbacks == 2 && restarts == 2);
}
