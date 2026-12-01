#pragma once

#include "device_web/auth_http.hpp"
#include "device_network/network_requests.hpp"

namespace device_web {
class NetworkPort {
public:
    virtual ~NetworkPort() = default;
    virtual std::string maintenance_json() = 0;
    virtual bool maintenance_allowed(httpd_req_t* request) = 0;
    virtual uint32_t reserve(device_network::NetworkOperation operation,
                             const device_network::WifiCredentials& credentials, const std::string& password) = 0;
    virtual void finish_response(uint32_t id, bool sent) = 0;
    virtual void report(bool accepted) = 0;
};

struct NetworkHttpConfig {
    size_t max_header_size;
    size_t max_body_size;
    std::string maintenance_error = "Maintenance mode requires the active access point";
};

class NetworkHttp {
public:
    NetworkHttp(AuthHttp& auth, NetworkPort& port, NetworkHttpConfig config)
        : auth_(auth), port_(port), config_(std::move(config)) {}
    static bool handles(const std::string& path);
    esp_err_t handle(httpd_req_t* request, const std::string& path, uint64_t now_ms);
private:
    AuthHttp& auth_;
    NetworkPort& port_;
    NetworkHttpConfig config_;
};
}
