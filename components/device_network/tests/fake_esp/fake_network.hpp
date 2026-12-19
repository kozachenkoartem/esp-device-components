#pragma once
#include "esp_wifi.h"
#include <array>
#include <atomic>
#include <string>
#include <vector>

namespace fake_network {
extern std::atomic<int64_t> now_us;
extern std::vector<std::string> calls;
extern bool station_connected;
extern std::array<uint8_t, 6> bssid;
extern bool inject_after_queue_check;
extern bool inject_ip_during_query;
extern std::string fail_operation;
void wait_for_delay();
void block_delays();
void release_delays();
void connected(const std::string& ssid, const std::array<uint8_t, 6>& mac);
void disconnected(const std::string& ssid, const std::array<uint8_t, 6>& mac);
void got_ip(uint32_t address);
void lost_ip(bool clear);
unsigned queued_events();
}
