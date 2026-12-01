#include "device_web/ota_upload.hpp"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
struct Target final : device_ota::OtaTarget {
    bool begin(size_t) override { return true; }
    bool write(const void*, size_t) override { return true; }
    bool finish() override { return true; }
    size_t image_size() const override { return 2; }
    void reject_image() override {}
    void abort() override { trace.push_back(1); }
    device_ota::OtaSelectionPreparation prepare_selection() override { return device_ota::OtaSelectionPreparation::Ready; }
    bool select() override { return true; }
    std::vector<int> trace;
};
struct Port final : device_web::OtaPort {
    bool pending_verification() override { return false; }
    bool acquire_hold() override { held = true; return true; }
    void release_hold() override { target.trace.push_back(2); held = false; }
    device_ota::OtaTarget& ota_target() override { return target; }
    uint64_t now_ms() override { return 0; }
    void inhibit(bool state) override { inhibited = state; }
    bool start_restart() override { return true; }
    void cancel_restart() override { cancelled = true; }
    void finalized() override { final = true; }
    void response_finished() override { response_done = true; }
    Target target;
    bool held = false, inhibited = false, cancelled = false, final = false, response_done = false;
};
}
size_t httpd_req_get_hdr_value_len(httpd_req_t* req, const char* name) { return req->headers[name].size(); }
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t* req, const char* name, char* out, size_t size) {
    const auto& value = req->headers[name]; if (size <= value.size()) return ESP_FAIL;
    std::memcpy(out, value.c_str(), value.size() + 1); return ESP_OK;
}
int httpd_req_recv(httpd_req_t* req, char* out, size_t size) {
    size = std::min(size, req->body.size() - req->position);
    if (!size) return 0;
    std::memcpy(out, req->body.data() + req->position, size); req->position += size; return static_cast<int>(size);
}
esp_err_t httpd_resp_set_hdr(httpd_req_t*, const char*, const char*) { return ESP_OK; }
esp_err_t httpd_resp_set_status(httpd_req_t* req, const char* status) { req->status = status; return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t*, const char*) { return ESP_OK; }
esp_err_t httpd_resp_send(httpd_req_t* req, const char* body, long size) {
    req->response.assign(body, size); return req->fail_send ? ESP_FAIL : ESP_OK;
}

int main()
{
    const device_web::OtaUploadConfig config{16, 8, 1024, 300000, 10000};
    httpd_req_t partial; partial.content_len = 2; partial.body = "x"; partial.headers["Content-Type"] = "application/octet-stream";
    Port first;
    require(device_web::handle_ota_upload(&partial, first, config) == ESP_FAIL);
    require(!first.held && first.target.trace == std::vector<int>({1, 2}));
    httpd_req_t complete; complete.content_len = 2; complete.body = "xx";
    complete.headers["Content-Type"] = "application/octet-stream"; complete.fail_send = true;
    Port second;
    require(device_web::handle_ota_upload(&complete, second, config) == ESP_FAIL);
    require(complete.status == "202 Accepted" && second.held && second.inhibited && second.final && second.response_done);
    httpd_req_t transfer; transfer.content_len = 2; transfer.body = "xx";
    transfer.headers["Content-Type"] = "application/octet-stream";
    transfer.headers["Transfer-Encoding"] = std::string(config.max_header_size + 1, 'x');
    Port third;
    require(device_web::handle_ota_upload(&transfer, third, config) == ESP_FAIL &&
            transfer.status == "400 Bad Request" && !third.held);
}
