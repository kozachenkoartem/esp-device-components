#include "device_web/mdns_esp.hpp"
#include <cstdlib>
#include <string>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
int step = 0, fail_at = 0;
std::string hostname, instance, service, protocol;
uint16_t port = 0;
esp_err_t advance() { return ++step == fail_at ? ESP_FAIL : ESP_OK; }
}
esp_err_t mdns_init() { return advance(); }
esp_err_t mdns_hostname_set(const char* value) { hostname = value; return advance(); }
esp_err_t mdns_instance_name_set(const char* value) { instance = value; return advance(); }
esp_err_t mdns_service_add(const char*, const char* type, const char* transport, uint16_t value, void*, size_t) {
    service = type; protocol = transport; port = value; return advance();
}
int main()
{
    require(device_web::announce_https("test-device", "Test Device", 8443) == ESP_OK && step == 4 &&
            hostname == "test-device" && instance == "Test Device" && service == "_https" && protocol == "_tcp" && port == 8443);
    step = 0; fail_at = 2;
    require(device_web::announce_https("test-device", "Test Device", 443) == ESP_FAIL && step == 2);
}
