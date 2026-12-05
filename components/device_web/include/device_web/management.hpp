#pragma once

#include "device_web/auth_http.hpp"
#include "device_web/network_http.hpp"
#include "device_web/ota_upload.hpp"
#include "device_web/journal.hpp"
#include <array>
#include <memory>
#include <string_view>

namespace device_web {
enum class TimeSaveResult { Ok, Invalid, Busy, Failed };
class TimePort {
public:
    virtual ~TimePort() = default;
    virtual std::string time_status_json() = 0;
    virtual TimeSaveResult set_time_server(const std::string& server) = 0;
};
class ManagementPort {
public:
    virtual ~ManagementPort() = default;
    virtual std::string status_json() = 0;
    virtual std::string ota_status_json() = 0;
    virtual bool confirm_baseline() = 0;
    virtual std::unique_ptr<OtaPort> create_ota_port() = 0;
    virtual uint64_t now_ms() = 0;
};

struct ManagementConfig {
    std::string_view page;
    size_t max_body_size;
    OtaUploadConfig ota;
    std::string_view stylesheet;
    JournalPort* journal = nullptr;
    std::vector<uint16_t> journal_subject_allowlist;
    std::string_view extension_script;
    TimePort* time = nullptr;
};

class Management {
public:
    static constexpr size_t kRouteCount = 21;
    Management(AuthHttp& auth, NetworkHttp& network, ManagementPort& port, ManagementConfig config)
        : auth_(auth), network_(network), port_(port), config_(config) {}
    Management(const Management&) = delete;
    Management& operator=(const Management&) = delete;
    esp_err_t register_routes(httpd_handle_t server);
    esp_err_t unregister_routes();
private:
    static esp_err_t dispatch(httpd_req_t* request);
    esp_err_t handle(httpd_req_t* request);
    AuthHttp& auth_;
    NetworkHttp& network_;
    ManagementPort& port_;
    ManagementConfig config_;
    httpd_handle_t server_ = nullptr;
    std::array<bool, kRouteCount> registered_{};
};
}
