#pragma once
#include "esp_err.h"
#include <sys/time.h>
struct esp_sntp_config_t {
    bool wait_for_sync;
    void (*sync_cb)(timeval*);
    const char* servers[1];
};
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) esp_sntp_config_t{true, nullptr, {server}}
esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config);
void esp_netif_sntp_deinit();
