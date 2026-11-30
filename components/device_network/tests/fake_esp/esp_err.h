#pragma once
using esp_err_t = int;
inline constexpr esp_err_t ESP_OK = 0;
inline constexpr esp_err_t ESP_FAIL = -1;
inline constexpr esp_err_t ESP_ERR_INVALID_ARG = 1;
inline constexpr esp_err_t ESP_ERR_INVALID_STATE = 2;
inline constexpr esp_err_t ESP_ERR_NO_MEM = 3;
inline constexpr esp_err_t ESP_ERR_ESP_NETIF_DHCP_ALREADY_STOPPED = 4;
inline constexpr esp_err_t ESP_ERR_WIFI_NOT_CONNECT = 5;
const char* esp_err_to_name(esp_err_t);
