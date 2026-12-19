#pragma once
#include "esp_err.h"
#include <cstdint>
struct esp_netif_t {};
struct esp_ip4_addr_t { uint32_t addr = 0; };
struct esp_netif_ip_info_t { esp_ip4_addr_t ip, gw, netmask; };
struct ip_event_got_ip_t { esp_netif_ip_info_t ip_info; };
esp_err_t esp_netif_init();
esp_netif_t* esp_netif_create_default_wifi_ap();
esp_netif_t* esp_netif_create_default_wifi_sta();
esp_err_t esp_netif_dhcps_stop(esp_netif_t*);
esp_err_t esp_netif_dhcps_start(esp_netif_t*);
esp_err_t esp_netif_set_ip_info(esp_netif_t*, const esp_netif_ip_info_t*);
esp_err_t esp_netif_get_ip_info(esp_netif_t*, esp_netif_ip_info_t*);
char* esp_ip4addr_ntoa(const esp_ip4_addr_t*, char*, int);
