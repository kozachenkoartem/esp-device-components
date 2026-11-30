#pragma once
#include "esp_ota_ops.h"
using esp_task_wdt_user_handle_t = void*;
struct esp_task_wdt_config_t { unsigned timeout_ms; unsigned idle_core_mask; bool trigger_panic; };
esp_err_t esp_task_wdt_reconfigure(const esp_task_wdt_config_t*);
esp_err_t esp_task_wdt_add_user(const char*, esp_task_wdt_user_handle_t*);
esp_err_t esp_task_wdt_reset_user(esp_task_wdt_user_handle_t);
esp_err_t esp_task_wdt_delete_user(esp_task_wdt_user_handle_t);
