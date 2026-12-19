#include "fake_network.hpp"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

struct FakeQueue {
    size_t capacity;
    size_t item_size;
    std::mutex mutex;
    std::deque<std::vector<uint8_t>> items;
};

esp_event_base_t WIFI_EVENT = "wifi";
esp_event_base_t IP_EVENT = "ip";

namespace fake_network {
std::atomic<int64_t> now_us{0};
std::vector<std::string> calls;
bool station_connected = false;
std::array<uint8_t, 6> bssid{};
bool inject_after_queue_check = false;
bool inject_ip_during_query = false;
std::string fail_operation;
namespace {
esp_event_handler_t wifi_handler = nullptr;
esp_event_handler_t ip_handler = nullptr;
void* handler_context = nullptr;
std::mutex delay_mutex;
std::condition_variable delay_cv;
unsigned delay_calls = 0;
bool delay_blocked = false;
wifi_mode_t mode = WIFI_MODE_NULL;
wifi_ps_type_t power_save = WIFI_PS_MIN_MODEM;
esp_netif_t ap;
esp_netif_t sta;
uint32_t station_ip = 0;
FakeQueue* event_queue = nullptr;
}

void wait_for_delay()
{
    std::unique_lock<std::mutex> lock(delay_mutex);
    if (!delay_cv.wait_for(lock, std::chrono::seconds(3), [] { return delay_calls > 0; })) std::abort();
    delay_calls = 0;
}

void block_delays()
{
    std::lock_guard<std::mutex> lock(delay_mutex);
    delay_blocked = true;
}

void release_delays()
{
    std::lock_guard<std::mutex> lock(delay_mutex);
    delay_blocked = false;
    delay_cv.notify_all();
}

void connected(const std::string& ssid, const std::array<uint8_t, 6>& mac)
{
    wifi_event_sta_connected_t value{};
    value.ssid_len = static_cast<uint8_t>(std::min(ssid.size(), sizeof(value.ssid)));
    std::memcpy(value.ssid, ssid.data(), value.ssid_len);
    std::memcpy(value.bssid, mac.data(), mac.size());
    bssid = mac;
    station_connected = true;
    if (wifi_handler) wifi_handler(handler_context, WIFI_EVENT, WIFI_EVENT_STA_CONNECTED, &value);
}

void disconnected(const std::string& ssid, const std::array<uint8_t, 6>& mac)
{
    wifi_event_sta_disconnected_t value{};
    value.ssid_len = static_cast<uint8_t>(std::min(ssid.size(), sizeof(value.ssid)));
    std::memcpy(value.ssid, ssid.data(), value.ssid_len);
    std::memcpy(value.bssid, mac.data(), mac.size());
    station_connected = false;
    if (wifi_handler) wifi_handler(handler_context, WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, &value);
}

void got_ip(uint32_t address)
{
    station_ip = address;
    ip_event_got_ip_t event{};
    event.ip_info.ip.addr = address;
    if (ip_handler) ip_handler(handler_context, IP_EVENT, IP_EVENT_STA_GOT_IP, &event);
}

void lost_ip(bool clear)
{
    if (clear) station_ip=0;
    if (ip_handler) ip_handler(handler_context,IP_EVENT,IP_EVENT_STA_LOST_IP,nullptr);
}

unsigned queued_events()
{
    std::lock_guard<std::mutex> lock(event_queue->mutex);
    return static_cast<unsigned>(event_queue->items.size());
}
}

const char* esp_err_to_name(esp_err_t) { return "fake"; }
int64_t esp_timer_get_time() { return fake_network::now_us.load(); }
esp_err_t esp_netif_init() { fake_network::calls.push_back("netif_init"); return fake_network::fail_operation == "netif_init" ? ESP_FAIL : ESP_OK; }
esp_err_t esp_event_loop_create_default() { fake_network::calls.push_back("event_loop"); return fake_network::fail_operation == "event_loop" ? ESP_ERR_INVALID_STATE : ESP_OK; }
esp_netif_t* esp_netif_create_default_wifi_ap() { return &fake_network::ap; }
esp_netif_t* esp_netif_create_default_wifi_sta() { return &fake_network::sta; }
esp_err_t esp_netif_dhcps_stop(esp_netif_t*) { return ESP_OK; }
esp_err_t esp_netif_dhcps_start(esp_netif_t*) { return fake_network::fail_operation == "dhcp_start" ? ESP_FAIL : ESP_OK; }
esp_err_t esp_netif_set_ip_info(esp_netif_t*, const esp_netif_ip_info_t*) { return ESP_OK; }
esp_err_t esp_netif_get_ip_info(esp_netif_t*, esp_netif_ip_info_t* value) {
    if (fake_network::fail_operation == "get_ip") return ESP_FAIL;
    value->ip.addr = fake_network::station_ip;
    if (fake_network::inject_ip_during_query) { fake_network::inject_ip_during_query=false;fake_network::got_ip(0x0a000002); }
    return ESP_OK;
}
char* esp_ip4addr_ntoa(const esp_ip4_addr_t* address, char* output, int size)
{
    std::snprintf(output, size, "%u.%u.%u.%u", address->addr >> 24, (address->addr >> 16) & 255,
                  (address->addr >> 8) & 255, address->addr & 255);
    return output;
}
esp_err_t esp_event_handler_instance_register(esp_event_base_t base, int32_t, esp_event_handler_t handler, void* context, void*)
{
    if (base == IP_EVENT && fake_network::fail_operation == "register_ip") return ESP_FAIL;
    if (base == WIFI_EVENT) fake_network::wifi_handler = handler;
    if (base == IP_EVENT) fake_network::ip_handler = handler;
    fake_network::handler_context = context;
    return ESP_OK;
}
esp_err_t esp_wifi_init(const wifi_init_config_t*) { fake_network::calls.push_back("wifi_init"); return ESP_OK; }
esp_err_t esp_wifi_set_storage(int) { return ESP_OK; }
esp_err_t esp_wifi_set_mode(wifi_mode_t mode) { fake_network::mode = mode; fake_network::calls.push_back("set_mode:" + std::to_string(mode)); return ESP_OK; }
esp_err_t esp_wifi_get_mode(wifi_mode_t* mode) { *mode = fake_network::mode; return ESP_OK; }
esp_err_t esp_wifi_set_ps(wifi_ps_type_t mode) {
    fake_network::calls.push_back("set_ps:none");
    if (fake_network::fail_operation == "set_ps") return ESP_FAIL;
    fake_network::power_save = mode; return ESP_OK;
}
esp_err_t esp_wifi_get_ps(wifi_ps_type_t* mode) { if(fake_network::fail_operation=="get_ps")return ESP_FAIL;*mode = fake_network::power_save; return ESP_OK; }
esp_err_t esp_wifi_start() { fake_network::calls.push_back("wifi_start"); return fake_network::fail_operation == "wifi_start" ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_stop() { fake_network::calls.push_back("wifi_stop"); fake_network::station_connected = false; fake_network::power_save=WIFI_PS_MIN_MODEM; return ESP_OK; }
esp_err_t esp_wifi_set_config(int interface, const wifi_config_t* config)
{
    if (interface == WIFI_IF_AP && config->ap.authmode != WIFI_AUTH_WPA2_PSK) return ESP_FAIL;
    fake_network::calls.push_back(interface == WIFI_IF_AP ? "set_ap_config" : "set_sta_config");
    return ESP_OK;
}
esp_err_t esp_wifi_disconnect() { return fake_network::station_connected ? ESP_OK : ESP_ERR_WIFI_NOT_CONNECT; }
esp_err_t esp_wifi_connect() { fake_network::calls.push_back("wifi_connect"); return fake_network::fail_operation == "wifi_connect" ? ESP_FAIL : ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t* record)
{
    if (!fake_network::station_connected) return ESP_ERR_WIFI_NOT_CONNECT;
    std::memcpy(record->bssid, fake_network::bssid.data(), fake_network::bssid.size());
    return ESP_OK;
}

QueueHandle_t xQueueCreate(size_t capacity, size_t size)
{
    if (fake_network::fail_operation == "queue_create") return nullptr;
    fake_network::event_queue = new FakeQueue{capacity, size, {}, {}};
    return fake_network::event_queue;
}
int xQueueSend(QueueHandle_t queue, const void* value, unsigned)
{
    std::lock_guard<std::mutex> lock(queue->mutex);
    if (queue->items.size() == queue->capacity) return pdFALSE;
    const auto* bytes = static_cast<const uint8_t*>(value);
    queue->items.emplace_back(bytes, bytes + queue->item_size);
    return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue, void* value, unsigned)
{
    std::lock_guard<std::mutex> lock(queue->mutex);
    if (queue->items.empty()) return pdFALSE;
    std::memcpy(value, queue->items.front().data(), queue->item_size);
    queue->items.pop_front();
    return pdTRUE;
}
unsigned uxQueueMessagesWaiting(QueueHandle_t queue)
{
    unsigned count = 0;
    {
        std::lock_guard<std::mutex> lock(queue->mutex);
        count = static_cast<unsigned>(queue->items.size());
    }
    if (fake_network::inject_after_queue_check) {
        fake_network::inject_after_queue_check = false;
        fake_network::disconnected("old", {1, 2, 3, 4, 5, 6});
    }
    return count;
}
void vTaskDelay(TickType_t)
{
    std::unique_lock<std::mutex> lock(fake_network::delay_mutex);
    ++fake_network::delay_calls;
    fake_network::delay_cv.notify_all();
    fake_network::delay_cv.wait(lock, [] { return !fake_network::delay_blocked; });
    fake_network::delay_cv.wait_for(lock, std::chrono::milliseconds(1));
}
