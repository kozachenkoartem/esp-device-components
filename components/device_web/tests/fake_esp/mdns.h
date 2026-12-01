#pragma once
#include "esp_err.h"
#include <cstddef>
#include <cstdint>
esp_err_t mdns_init();
esp_err_t mdns_hostname_set(const char*);
esp_err_t mdns_instance_name_set(const char*);
esp_err_t mdns_service_add(const char*, const char*, const char*, uint16_t, void*, size_t);
