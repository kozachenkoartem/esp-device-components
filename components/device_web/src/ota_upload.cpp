#include "device_web/ota_upload.hpp"
#include <algorithm>
#include <memory>
#include <new>
#include <string>

namespace device_web {
namespace {
std::string header(httpd_req_t* request, const char* name, size_t max_size)
{
    const auto size = httpd_req_get_hdr_value_len(request, name);
    if (!size || size > max_size) return {};
    std::string value(size + 1, '\0');
    if (httpd_req_get_hdr_value_str(request, name, value.data(), value.size()) != ESP_OK) return {};
    value.resize(size);
    return value;
}

class HoldGuard {
public:
    explicit HoldGuard(OtaPort& port) : port_(port) {}
    ~HoldGuard() { if (!keep_) port_.release_hold(); }
    void keep_until_restart() { keep_ = true; }
private:
    OtaPort& port_;
    bool keep_ = false;
};
}

esp_err_t handle_ota_upload(httpd_req_t* request, OtaPort& port, const OtaUploadConfig& config)
{
    const auto reject = [request](const char* status, const char* message) {
        httpd_resp_set_hdr(request, "Connection", "close");
        httpd_resp_set_status(request, status);
        httpd_resp_set_type(request, "application/json");
        httpd_resp_send(request, message, std::char_traits<char>::length(message));
        return ESP_FAIL;
    };
    if (port.pending_verification()) return reject("403 Forbidden", "{\"error\":\"OTA requires validated firmware\"}");
    if (!config.max_image_size || !config.buffer_size || !config.total_timeout_ms || !config.idle_timeout_ms ||
        header(request, "Content-Type", config.max_header_size) != "application/octet-stream" ||
        httpd_req_get_hdr_value_len(request, "Transfer-Encoding") != 0 || request->content_len <= 0 ||
        static_cast<size_t>(request->content_len) > config.max_image_size)
        return reject("400 Bad Request", "{\"error\":\"Expected a bounded raw firmware image\"}");
    if (!port.acquire_hold()) return reject("409 Conflict", "{\"error\":\"Network transition or OTA operation in progress\"}");
    HoldGuard lease(port);
    std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[config.buffer_size]);
    device_ota::OtaTransaction transaction(port.ota_target(), config.max_image_size);
    if (!buffer || transaction.begin(request->content_len) != device_ota::OtaTransactionResult::Ok)
        return reject("503 Service Unavailable", "{\"error\":\"OTA storage unavailable\"}");
    const uint64_t started = port.now_ms();
    uint64_t last_progress = started;
    while (transaction.received() < static_cast<size_t>(request->content_len)) {
        const auto now = port.now_ms();
        if (now - started >= config.total_timeout_ms || now - last_progress >= config.idle_timeout_ms)
            return reject("408 Request Timeout", "{\"error\":\"OTA upload timed out\"}");
        const auto remaining = static_cast<size_t>(request->content_len) - transaction.received();
        const int received = httpd_req_recv(request, reinterpret_cast<char*>(buffer.get()), std::min(remaining, config.buffer_size));
        if (received == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (received <= 0 || transaction.write(buffer.get(), static_cast<size_t>(received)) != device_ota::OtaTransactionResult::Ok)
            return ESP_FAIL;
        last_progress = port.now_ms();
    }
    port.inhibit(true);
    if (!port.start_restart()) {
        port.inhibit(false);
        return reject("503 Service Unavailable", "{\"error\":\"Restart coordinator unavailable\"}");
    }
    const auto outcome = transaction.finish();
    if (outcome != device_ota::OtaTransactionResult::RestartRequired &&
        outcome != device_ota::OtaTransactionResult::RestartRequiredUncertain) {
        port.cancel_restart();
        port.inhibit(false);
        return reject("400 Bad Request", "{\"error\":\"Firmware validation or preparation failed\"}");
    }
    lease.keep_until_restart();
    port.finalized();
    const char* body = outcome == device_ota::OtaTransactionResult::RestartRequired ?
        "{\"status\":\"restarting\",\"selection\":\"selected\"}" :
        "{\"status\":\"restarting\",\"selection\":\"unknown\"}";
    httpd_resp_set_status(request, "202 Accepted");
    httpd_resp_set_type(request, "application/json");
    const auto sent = httpd_resp_send(request, body, std::char_traits<char>::length(body));
    port.response_finished();
    return sent;
}
}
