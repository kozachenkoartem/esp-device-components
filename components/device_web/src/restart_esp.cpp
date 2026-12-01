#include "device_web/restart_esp.hpp"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace device_web {
void restart_task(void* context)
{
    const auto& policy = *static_cast<const RestartPolicy*>(context);
    uint32_t command = 0;
    for (;;) {
        if (xTaskNotifyWait(0, UINT32_MAX, &command, portMAX_DELAY) != pdTRUE) continue;
        if (command == static_cast<uint32_t>(RestartCommand::Finalized) ||
            command == static_cast<uint32_t>(RestartCommand::Cancel) ||
            command == static_cast<uint32_t>(RestartCommand::ResponseSent)) break;
    }
    if (command == static_cast<uint32_t>(RestartCommand::Cancel)) {
        vTaskDelete(nullptr);
        return;
    }
    bool response_finished = command == static_cast<uint32_t>(RestartCommand::ResponseSent);
    if (command == static_cast<uint32_t>(RestartCommand::Finalized)) {
        response_finished = xTaskNotifyWait(0, UINT32_MAX, &command, pdMS_TO_TICKS(policy.response_timeout_ms)) == pdTRUE &&
            command == static_cast<uint32_t>(RestartCommand::ResponseSent);
    }
    if (response_finished) vTaskDelay(pdMS_TO_TICKS(policy.response_drain_ms));
    while (!policy.prepare || !policy.prepare(policy.context)) vTaskDelay(pdMS_TO_TICKS(policy.retry_delay_ms));
    esp_restart();
}
}
