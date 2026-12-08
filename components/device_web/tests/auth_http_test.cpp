#include "device_web/auth_http.hpp"
#include "device_web/network_http.hpp"
#include "device_web/management.hpp"
#include "device_web/settings_http.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
struct Storage final : device_auth::CredentialStorage {
    device_auth::StorageResult load(std::vector<uint8_t>* out) const override {
        if (bytes.empty()) return device_auth::StorageResult::NotFound;
        *out = bytes; return device_auth::StorageResult::Ok;
    }
    device_auth::StorageResult save(const std::vector<uint8_t>& input) override {
        bytes = input; return device_auth::StorageResult::Ok;
    }
    std::vector<uint8_t> bytes;
};
struct Network final : device_web::NetworkPort {
    std::string maintenance_json() override { return "{}"; }
    bool maintenance_allowed(httpd_req_t*) override { return true; }
    uint32_t reserve(device_network::NetworkOperation operation, const device_network::WifiCredentials& credentials,
                     const std::string&) override { ++reserved; last_operation = operation; last_ssid = credentials.ssid; return 42; }
    void finish_response(uint32_t id, bool sent) override { finished = id; delivered = sent; }
    void report(bool) override {}
    unsigned reserved = 0, finished = 0;
    bool delivered = true;
    device_network::NetworkOperation last_operation = device_network::NetworkOperation::Recovery;
    std::string last_ssid;
};
struct ManagementPort final : device_web::ManagementPort {
    std::string status_json() override { return "{\"status\":\"ready\"}"; }
    std::string ota_status_json() override { return "{\"status\":\"idle\"}"; }
    bool confirm_baseline() override { baseline_confirmed = true; return true; }
    std::unique_ptr<device_web::OtaPort> create_ota_port() override { return {}; }
    uint64_t now_ms() override { return 5; }
    bool baseline_confirmed = false;
};
struct TimePort final : device_web::TimePort {
    device_web::TimeStatus time_status() override { device_web::TimeStatus status; status.server = server; return status; }
    device_web::TimeSaveResult save(const std::string& value) override { server=value;++writes;return device_web::TimeSaveResult::Ok; }
    void finish_response(bool) override {}
    std::string server;
    unsigned writes=0;
};
struct Journal final : device_web::JournalPort {
    device_web::JournalResult read(device_web::JournalCursor after, size_t limit, device_web::JournalPage* page) override {
        ++reads; last = after; require(limit == 32);
        if (result != device_web::JournalResult::Ok) return result;
        device_web::JournalRecord event; event.cursor = {1, 7}; event.event_code = 0x8001; event.subject = "\"<img>";
        page->events.push_back(event); page->next = event.cursor;
        if (oversized) page->events.resize(33, event);
        return device_web::JournalResult::Ok;
    }
    unsigned reads = 0;
    bool oversized = false;
    device_web::JournalResult result = device_web::JournalResult::Ok;
    device_web::JournalCursor last;
};
struct Time final : device_web::TimePort {
    device_web::TimeStatus time_status() override { return {"pool.ntp.org", true, true, false, false, 1000, 2, 3}; }
    device_web::TimeSaveResult save(const std::string& server) override { saved = server; return result; }
    void finish_response(bool sent) override { ++finished; delivered = sent; }
    std::string saved;
    device_web::TimeSaveResult result = device_web::TimeSaveResult::Ok;
    unsigned finished = 0;
    bool delivered = true;
};
struct Mqtt final : device_web::MqttPort {
    device_web::MqttStatus mqtt_status() override { return {true, "broker", 1883, "user", true, "home/gate", true, false, "none", 1, 2, 3}; }
    device_web::MqttSaveResult save(const device_web::MqttUpdate& value) override { update = value; return result; }
    void finish_response(bool sent) override { ++finished; delivered = sent; }
    device_web::MqttUpdate update;
    device_web::MqttSaveResult result = device_web::MqttSaveResult::Ok;
    unsigned finished = 0;
    bool delivered = true;
};
std::map<std::pair<std::string, httpd_method_t>, httpd_uri_t> routes;
int registration_attempt = 0, fail_registration = 0, unregister_attempt = 0, fail_unregister = 0;
}
size_t httpd_req_get_hdr_value_len(httpd_req_t* req, const char* key) { return req->headers[key].size(); }
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* req, const char* key, char* out, size_t size) {
    if (req->failed_header == key) return ESP_FAIL;
    const auto& value = req->headers[key]; if (size <= value.size()) return ESP_FAIL;
    std::memcpy(out, value.c_str(), value.size() + 1); return ESP_OK;
}
int httpd_req_recv(httpd_req_t* req, char* out, size_t size) {
    size = std::min(size, req->body.size() - req->position);
    if (!size) return 0;
    std::memcpy(out, req->body.data() + req->position, size); req->position += size; return static_cast<int>(size);
}
esp_err_t httpd_resp_set_hdr(httpd_req_t* req, const char* key, const char* value) {
    if (std::string(key) == "Set-Cookie") req->cookie_header = value;
    else req->response_headers[key] = value;
    return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t* req, const char* value) { req->status = value; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t* req, const char* type) { req->response_type = type; return ESP_OK; }
esp_err_t httpd_resp_send(httpd_req_t* req, const char* body, long size) {
    if (req->cookie_header) { req->response_headers["Set-Cookie"] = req->cookie_header; req->cookie_header = nullptr; }
    req->response.assign(body, size); return req->fail_send ? ESP_FAIL : ESP_OK;
}
esp_err_t httpd_register_uri_handler(httpd_handle_t, const httpd_uri_t* route) {
    if (++registration_attempt == fail_registration) return ESP_FAIL;
    routes[{route->uri, route->method}] = *route; return ESP_OK;
}
esp_err_t httpd_unregister_uri_handler(httpd_handle_t, const char* uri, httpd_method_t method) {
    if (++unregister_attempt == fail_unregister) return ESP_FAIL;
    routes.erase({uri, method}); return ESP_OK;
}

int main()
{
    Storage storage;
    device_auth::StorageFaultLatch latch;
    device_auth::AuthService auth(storage, latch, "operator");
    require(auth.initialize("bootstrap-secret", false) == device_auth::AuthResult::Ok);
    device_web::AuthHttp handler(auth, {"__Host-test", 1024, 1024});
    httpd_req_t request;
    request.method = HTTP_POST; request.body = "{\"username\":\"operator\",\"password\":\"bootstrap-secret\"}";
    request.content_len = request.body.size();
    request.headers["Content-Type"] = "application/json";
    request.headers["Host"] = "device.local";
    request.headers["Origin"] = "https://evil.local";
    require(handler.handle(&request, "/api/login", 1) == ESP_OK && request.status == "403 Forbidden");
    request.headers["Origin"] = "https://device.local";
    request.failed_header = "Origin";
    require(handler.handle(&request, "/api/login", 1) == ESP_OK && request.status == "403 Forbidden");
    request.failed_header.clear();
    require(handler.handle(&request, "/api/login", 1) == ESP_OK && request.status == "200 OK");
    const auto cookie = request.response_headers["Set-Cookie"];
    require(cookie.find("__Host-test=") == 0 && cookie.find("; Secure;") != std::string::npos);
    httpd_req_t other;
    other.method = HTTP_GET; other.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    require(handler.handle(&other, "/api/session", 2) == ESP_OK && other.status == "200 OK");
    other.method = HTTP_POST;
    require(handler.handle(&other, "/api/password", 3) == ESP_OK && other.status == "403 Forbidden");
    const auto csrf_start = request.response.find("\"csrf\":\"");
    require(csrf_start != std::string::npos);
    const auto csrf = request.response.substr(csrf_start + 8, 64);
    Time time;
    Mqtt mqtt;
    device_web::SettingsHttp settings({1024}, &time, &mqtt);
    httpd_req_t missing;
    missing.method = HTTP_GET;
    device_web::SettingsHttp unavailable({1024}, nullptr, nullptr);
    require(unavailable.handle(&missing, "/api/time") == ESP_OK && missing.status == "404 Not Found");
    httpd_req_t time_save;
    time_save.method = HTTP_POST; time_save.body = "{\"server\":\"time.local\"}"; time_save.content_len = time_save.body.size();
    time_save.headers["Content-Type"] = "application/json";
    time.result = device_web::TimeSaveResult::RestartRequired;
    time_save.fail_send = true;
    require(settings.handle(&time_save, "/api/time") == ESP_FAIL && time_save.status == "202 Accepted" &&
            time.saved == "time.local" && time.finished == 1 && !time.delivered &&
            time_save.response.find("\"reboot_required\":true") != std::string::npos);
    httpd_req_t mqtt_save;
    mqtt_save.method = HTTP_POST; mqtt_save.body = "{\"enabled\":\"true\",\"host\":\"broker\",\"port\":\"1883\",\"username\":\"user\",\"topic_prefix\":\"home/gate\"}";
    mqtt_save.content_len = mqtt_save.body.size(); mqtt_save.headers["Content-Type"] = "application/json";
    require(settings.handle(&mqtt_save, "/api/mqtt") == ESP_OK && mqtt_save.status == "200 OK" &&
            !mqtt.update.password.has_value() && mqtt_save.response.find("\"password\":") == std::string::npos);
    mqtt_save.position = 0; mqtt_save.body = "{\"enabled\":\"false\",\"host\":\"broker\",\"port\":\"1883\",\"username\":\"user\",\"password\":\"\",\"topic_prefix\":\"home/gate\"}";
    mqtt_save.content_len = mqtt_save.body.size();
    require(settings.handle(&mqtt_save, "/api/mqtt") == ESP_OK && mqtt.update.password && mqtt.update.password->empty());
    mqtt.result = device_web::MqttSaveResult::RestartRequired;
    mqtt_save.position = 0;
    require(settings.handle(&mqtt_save, "/api/mqtt") == ESP_OK && mqtt_save.status == "202 Accepted" &&
            mqtt_save.response.find("\"reboot_required\":true") != std::string::npos && mqtt.finished == 1);
    httpd_req_t oversized;
    oversized.method = HTTP_POST; oversized.content_len = 1025;
    require(settings.handle(&oversized, "/api/time") == ESP_FAIL && oversized.status == "413 Payload Too Large" &&
            oversized.response_headers["Connection"] == "close");
    httpd_req_t truncated;
    truncated.method = HTTP_POST; truncated.content_len = 20; truncated.body = "{";
    require(settings.handle(&truncated, "/api/time") == ESP_FAIL && truncated.response_headers["Connection"] == "close");
    Network network;
    device_web::NetworkHttp network_http(handler, network, {1024, 1024});
    httpd_req_t wifi;
    wifi.method = HTTP_POST; wifi.body = "{\"ssid\":\"home\",\"password\":\"secret-password\"}";
    wifi.content_len = wifi.body.size();
    wifi.headers["Content-Type"] = "application/json"; wifi.headers["Host"] = "device.local";
    wifi.headers["Origin"] = "https://device.local"; wifi.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    wifi.headers["X-CSRF-Token"] = "bad";
    require(network_http.handle(&wifi, "/api/wifi", 4) == ESP_OK && wifi.status == "403 Forbidden" && network.reserved == 0);
    wifi.headers["X-CSRF-Token"] = csrf; wifi.fail_send = true;
    require(network_http.handle(&wifi, "/api/wifi", 5) == ESP_FAIL && wifi.status == "202 Accepted" &&
            network.reserved == 1 && network.last_operation == device_network::NetworkOperation::Configure &&
            network.last_ssid == "home" && network.finished == 42 && !network.delivered);
    httpd_req_t cross_delete;
    cross_delete.method = HTTP_DELETE; cross_delete.headers["Host"] = "device.local";
    cross_delete.headers["Origin"] = "https://evil.local";
    cross_delete.headers["Cookie"] = cookie.substr(0, cookie.find(';')); cross_delete.headers["X-CSRF-Token"] = csrf;
    require(network_http.handle(&cross_delete, "/api/maintenance", 5) == ESP_OK &&
            cross_delete.status == "403 Forbidden" && network.reserved == 1);
    ManagementPort management_port;
    Journal journal;
    TimePort time_port;
    device_web::Management management(handler, network_http, management_port,
                                      {"<html></html>", 1024, {4096, 1024, 1024, 300000, 10000}, "body{color:white}", &journal, {0x8001},
                                       "globalThis.deviceExtension=()=>{};", &time_port});
    fail_registration = 3;
    require(management.register_routes(reinterpret_cast<void*>(1)) == ESP_FAIL && routes.empty());
    registration_attempt = unregister_attempt = 0; fail_unregister = 1;
    require(management.register_routes(reinterpret_cast<void*>(1)) == ESP_FAIL && routes.size() == 1);
    require(management.register_routes(reinterpret_cast<void*>(1)) == ESP_FAIL);
    fail_unregister = 0;
    require(management.unregister_routes() == ESP_OK && routes.empty());
    fail_registration = 0; registration_attempt = 0;
    require(management.register_routes(reinterpret_cast<void*>(1)) == ESP_OK && !routes.empty());
    httpd_req_t page;
    page.method = HTTP_GET; page.uri = "/";
    auto page_route = routes.at({"/", HTTP_GET});
    page.user_ctx = page_route.user_ctx;
    require(page_route.handler(&page) == ESP_OK && page.response_headers["Content-Security-Policy"].find("style-src 'self'") != std::string::npos);
    httpd_req_t css;
    css.method = HTTP_GET; css.uri = "/device/style.css";
    auto css_route = routes.at({"/device/style.css", HTTP_GET});
    css.user_ctx = css_route.user_ctx;
    require(css_route.handler(&css) == ESP_OK && css.response_type == "text/css; charset=utf-8" &&
            css.response == "body{color:white}");
    httpd_req_t extension;
    extension.method = HTTP_GET; extension.uri = "/device/extension.js";
    auto extension_route = routes.at({"/device/extension.js", HTTP_GET});
    extension.user_ctx = extension_route.user_ctx;
    require(extension_route.handler(&extension) == ESP_OK && extension.response_type == "application/javascript; charset=utf-8" &&
            extension.response == "globalThis.deviceExtension=()=>{};");
    httpd_req_t status;
    status.method = HTTP_GET; status.uri = "/api/status"; status.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    auto route = routes.at({"/api/status", HTTP_GET});
    status.user_ctx = route.user_ctx;
    require(route.handler(&status) == ESP_OK && status.status == "200 OK" && status.response == "{\"status\":\"ready\"}");
    auto time_get = routes.at({"/api/time", HTTP_GET});
    auto time_post = routes.at({"/api/time", HTTP_POST});
    httpd_req_t time_anon;time_anon.method=HTTP_GET;time_anon.uri="/api/time";time_anon.user_ctx=time_get.user_ctx;
    require(time_get.handler(&time_anon)==ESP_OK && time_anon.status=="401 Unauthorized");
    httpd_req_t time_req;time_req.method=HTTP_POST;time_req.uri="/api/time";time_req.user_ctx=time_post.user_ctx;
    time_req.body="{\"server\":\"clock.example\"}";time_req.content_len=time_req.body.size();
    time_req.headers["Content-Type"]="application/json";time_req.headers["Host"]="device.local";
    time_req.headers["Origin"]="https://device.local";time_req.headers["Cookie"]=cookie.substr(0,cookie.find(';'));
    time_req.headers["X-CSRF-Token"]="bad";
    require(time_post.handler(&time_req)==ESP_OK && time_req.status=="403 Forbidden" && time_port.writes==0);
    time_req.headers["X-CSRF-Token"]=csrf;
    require(time_post.handler(&time_req)==ESP_OK && time_req.status=="200 OK" && time_port.writes==1 && time_port.server=="clock.example");
    auto journal_route = routes.at({"/api/device/events", HTTP_GET});
    httpd_req_t anonymous;
    anonymous.method = HTTP_GET; anonymous.uri = "/api/device/events"; anonymous.user_ctx = journal_route.user_ctx;
    require(journal_route.handler(&anonymous) == ESP_OK && anonymous.status == "401 Unauthorized" && journal.reads == 0);
    httpd_req_t events;
    events.method = HTTP_GET; events.uri = "/api/device/events?after=1:6"; events.user_ctx = journal_route.user_ctx;
    events.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    require(journal_route.handler(&events) == ESP_OK && events.status == "200 OK" && journal.reads == 1 &&
            journal.last.epoch == 1 && journal.last.sequence == 6 && events.response.find("\\\"<img>") != std::string::npos);
    events.uri = "/api/device/events?after=1:6&extra=secret";
    require(journal_route.handler(&events) == ESP_OK && events.status == "400 Bad Request" && journal.reads == 1);
    events.uri = "/api/device/events?after=1:6";
    journal.result = device_web::JournalResult::InvalidCursor;
    require(journal_route.handler(&events) == ESP_OK && events.status == "409 Conflict");
    journal.result = device_web::JournalResult::Ok; journal.oversized = true;
    require(journal_route.handler(&events) == ESP_OK && events.status == "503 Service Unavailable");
    httpd_req_t baseline;
    baseline.method = HTTP_POST; baseline.uri = "/api/ota/baseline"; baseline.body = "{}"; baseline.content_len = 2;
    baseline.headers["Content-Type"] = "application/json"; baseline.headers["Host"] = "device.local";
    baseline.headers["Origin"] = "https://device.local"; baseline.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    baseline.headers["X-CSRF-Token"] = csrf;
    auto baseline_route = routes.at({"/api/ota/baseline", HTTP_POST});
    baseline.user_ctx = baseline_route.user_ctx;
    require(baseline_route.handler(&baseline) == ESP_OK && baseline.status == "200 OK" && management_port.baseline_confirmed);
    httpd_req_t change;
    change.method = HTTP_POST; change.body = "{\"new_password\":\"replacement-password\"}";
    change.content_len = change.body.size();
    change.headers["Content-Type"] = "application/json"; change.headers["Host"] = "device.local";
    change.headers["Origin"] = "https://device.local"; change.headers["Cookie"] = cookie.substr(0, cookie.find(';'));
    change.headers["X-CSRF-Token"] = csrf;
    require(handler.handle(&change, "/api/password", 6) == ESP_OK && change.status == "200 OK" &&
            change.response_headers["Set-Cookie"].find("Max-Age=0") != std::string::npos);
    httpd_req_t new_login;
    new_login.method = HTTP_POST; new_login.body = "{\"username\":\"operator\",\"password\":\"replacement-password\"}";
    new_login.content_len = new_login.body.size();
    new_login.headers["Content-Type"] = "application/json"; new_login.headers["Host"] = "device.local";
    new_login.headers["Origin"] = "https://device.local";
    require(handler.handle(&new_login, "/api/login", 7) == ESP_OK && new_login.status == "200 OK");
    const auto new_cookie = new_login.response_headers["Set-Cookie"];
    const auto new_csrf_pos = new_login.response.find("\"csrf\":\"");
    require(new_csrf_pos != std::string::npos);
    httpd_req_t logout;
    logout.method = HTTP_POST; logout.body = "{}"; logout.content_len = 2;
    logout.headers["Content-Type"] = "application/json"; logout.headers["Host"] = "device.local";
    logout.headers["Origin"] = "https://device.local"; logout.headers["Cookie"] = new_cookie.substr(0, new_cookie.find(';'));
    logout.headers["X-CSRF-Token"] = new_login.response.substr(new_csrf_pos + 8, 64);
    require(handler.handle(&logout, "/api/logout", 8) == ESP_OK && logout.status == "200 OK" &&
            logout.response_headers["Set-Cookie"].find("Max-Age=0") != std::string::npos);
}
