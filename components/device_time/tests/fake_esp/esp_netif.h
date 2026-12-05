#pragma once
#include "esp_err.h"
using esp_netif_callback_fn = esp_err_t (*)(void*);
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn callback, void* context);
