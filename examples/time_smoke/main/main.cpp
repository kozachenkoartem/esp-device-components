#include "device_time/sntp.hpp"
#include "esp_event.h"
#include "esp_netif.h"

extern "C" void app_main()
{
    if (esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK) return;
    device_time::SntpService::instance().start();
}
