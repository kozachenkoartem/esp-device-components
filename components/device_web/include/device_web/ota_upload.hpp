#pragma once

#include "device_ota/transaction.hpp"
#include "esp_http_server.h"
#include <cstddef>
#include <cstdint>

namespace device_web {
struct OtaUploadConfig {
    size_t max_image_size;
    size_t buffer_size;
    size_t max_header_size;
    uint64_t total_timeout_ms;
    uint64_t idle_timeout_ms;
};

class OtaPort {
public:
    virtual ~OtaPort() = default;
    virtual bool pending_verification() = 0;
    virtual bool acquire_hold() = 0;
    virtual void release_hold() = 0;
    virtual device_ota::OtaTarget& ota_target() = 0;
    virtual uint64_t now_ms() = 0;
    virtual void inhibit(bool state) = 0;
    virtual bool start_restart() = 0;
    virtual void cancel_restart() = 0;
    virtual void finalized() = 0;
    virtual void response_finished() = 0;
};

esp_err_t handle_ota_upload(httpd_req_t* request, OtaPort& port, const OtaUploadConfig& config);
}
