#pragma once

#include "device_auth/service.hpp"
#include "esp_http_server.h"
#include <utility>

namespace device_web {
enum class AuthEvent { Login, Denied, PasswordChange, Logout };
using AuthObserver = void (*)(void* context, AuthEvent event, device_auth::AuthResult result);

struct AuthHttpConfig {
    std::string cookie_name;
    size_t max_header_size;
    size_t max_body_size;
};

class AuthHttp {
public:
    AuthHttp(device_auth::AuthService& auth, AuthHttpConfig config, AuthObserver observer = nullptr, void* context = nullptr)
        : auth_(auth), config_(std::move(config)), observer_(observer), context_(context) {}
    static bool handles(const std::string& path);
    esp_err_t handle(httpd_req_t* request, const std::string& path, uint64_t now_ms);
    bool same_origin(httpd_req_t* request) const;
    esp_err_t reject_access(httpd_req_t* request, device_auth::AuthResult result);
    device_auth::AuthResult authorize(httpd_req_t* request, bool mutation, bool allow_password_change,
                                      uint64_t now_ms, device_auth::Session* session = nullptr);
private:
    void observe(AuthEvent event, device_auth::AuthResult result) const {
        if (observer_) observer_(context_, event, result);
    }
    device_auth::AuthService& auth_;
    AuthHttpConfig config_;
    AuthObserver observer_;
    void* context_;
};
}
