#include "device_web/auth_http.hpp"
#include "device_web/json.hpp"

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

esp_err_t json_response(httpd_req_t* request, const char* status, const std::string& body)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, body.data(), body.size());
}

esp_err_t auth_response(httpd_req_t* request, device_auth::AuthResult result)
{
    using device_auth::AuthResult;
    switch (result) {
    case AuthResult::Ok: return json_response(request, "200 OK", "{\"ok\":true}");
    case AuthResult::Unauthorized: return json_response(request, "401 Unauthorized", "{\"error\":\"Authentication required or invalid credentials\"}");
    case AuthResult::Forbidden: return json_response(request, "403 Forbidden", "{\"error\":\"Invalid CSRF token\"}");
    case AuthResult::PasswordChangeRequired: return json_response(request, "403 Forbidden", "{\"error\":\"Password change required\"}");
    case AuthResult::RateLimited:
        httpd_resp_set_hdr(request, "Retry-After", "60");
        return json_response(request, "429 Too Many Requests", "{\"error\":\"Too many attempts or active sessions. Try later.\"}");
    case AuthResult::InvalidInput: return json_response(request, "400 Bad Request", "{\"error\":\"Invalid input; new password must be 12 to 128 bytes\"}");
    case AuthResult::Unavailable: return json_response(request, "503 Service Unavailable", "{\"error\":\"Secure storage or cryptography unavailable\"}");
    }
    return ESP_FAIL;
}
}

bool AuthHttp::handles(const std::string& path)
{
    return path == "/api/login" || path == "/api/session" || path == "/api/password" || path == "/api/logout";
}

device_auth::AuthResult AuthHttp::authorize(httpd_req_t* request, bool mutation, bool allow_password_change,
                                            uint64_t now_ms, device_auth::Session* session)
{
    const auto token = session_cookie_token(header(request, "Cookie", config_.max_header_size), config_.cookie_name);
    return auth_.authorize(token, header(request, "X-CSRF-Token", config_.max_header_size), mutation,
                           allow_password_change, now_ms, session);
}

bool AuthHttp::same_origin(httpd_req_t* request) const
{
    const auto origin_size = httpd_req_get_hdr_value_len(request, "Origin");
    const auto fetch_size = httpd_req_get_hdr_value_len(request, "Sec-Fetch-Site");
    const auto host_size = httpd_req_get_hdr_value_len(request, "Host");
    const auto origin = header(request, "Origin", config_.max_header_size);
    const auto fetch = header(request, "Sec-Fetch-Site", config_.max_header_size);
    const auto host = header(request, "Host", config_.max_header_size);
    return origin_size <= config_.max_header_size && fetch_size <= config_.max_header_size &&
        (!origin_size || !origin.empty()) && (!fetch_size || !fetch.empty()) &&
        (!origin_size || (host_size && host_size <= config_.max_header_size && !host.empty())) &&
        fetch != "cross-site" &&
        (origin.empty() || origin == "https://" + host);
}

esp_err_t AuthHttp::reject_access(httpd_req_t* request, device_auth::AuthResult result)
{
    observe(AuthEvent::Denied, result);
    return auth_response(request, result);
}

esp_err_t AuthHttp::handle(httpd_req_t* request, const std::string& path, uint64_t now_ms)
{
    using device_auth::AuthResult;
    if (!handles(path) || (path == "/api/session" ? request->method != HTTP_GET : request->method != HTTP_POST)) return ESP_FAIL;
    if (request->method == HTTP_POST) {
        if (!same_origin(request))
            return json_response(request, "403 Forbidden", "{\"error\":\"Cross-origin request denied\"}");
    }
    device_auth::Session session;
    if (path != "/api/login") {
        const auto access = authorize(request, request->method == HTTP_POST, true, now_ms, &session);
        if (access != AuthResult::Ok) return reject_access(request, access);
    }
    std::map<std::string, std::string> fields;
    if (request->method == HTTP_POST) {
        if (request->content_len <= 0 || static_cast<size_t>(request->content_len) > config_.max_body_size) {
            httpd_resp_set_hdr(request, "Connection", "close");
            json_response(request, "413 Payload Too Large", "{\"error\":\"Request body must be 1 to " +
                          std::to_string(config_.max_body_size) + " bytes\"}");
            return ESP_FAIL;
        }
        std::string body(request->content_len, '\0');
        size_t received = 0;
        while (received < body.size()) {
            const int count = httpd_req_recv(request, body.data() + received, body.size() - received);
            if (count <= 0) return ESP_FAIL;
            received += static_cast<size_t>(count);
        }
        const std::vector<std::string> allowed = path == "/api/login" ? std::vector<std::string>{"username", "password"} :
            path == "/api/password" ? std::vector<std::string>{"new_password"} : std::vector<std::string>{};
        if (!parse_json(header(request, "Content-Type", config_.max_header_size), body, allowed, config_.max_body_size, &fields))
            return json_response(request, "400 Bad Request", "{\"error\":\"Expected a JSON object with known string fields\"}");
    }
    if (path == "/api/login") {
        const auto result = auth_.login(fields["username"], fields["password"], now_ms, &session);
        observe(AuthEvent::Login, result);
        if (result != AuthResult::Ok) return auth_response(request, result);
        const std::string cookie = config_.cookie_name + "=" + session.token + "; Path=/; Secure; HttpOnly; SameSite=Strict";
        httpd_resp_set_hdr(request, "Set-Cookie", cookie.c_str());
        return json_response(request, "200 OK", "{\"csrf\":\"" + session.csrf + "\",\"password_change_required\":" +
                             (session.password_change_required ? "true}" : "false}"));
    } else if (path == "/api/password" || path == "/api/logout") {
        const auto token = session_cookie_token(header(request, "Cookie", config_.max_header_size), config_.cookie_name);
        const auto csrf = header(request, "X-CSRF-Token", config_.max_header_size);
        const auto result = path == "/api/password" ? auth_.change_password(token, csrf, fields["new_password"], now_ms) : auth_.logout(token, csrf, now_ms);
        observe(path == "/api/password" ? AuthEvent::PasswordChange : AuthEvent::Logout, result);
        if (result == AuthResult::Ok) {
            const std::string cookie = config_.cookie_name + "=; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=0";
            httpd_resp_set_hdr(request, "Set-Cookie", cookie.c_str());
            return auth_response(request, result);
        }
        return auth_response(request, result);
    }
    return json_response(request, "200 OK", "{\"csrf\":\"" + session.csrf + "\",\"password_change_required\":" +
                         (session.password_change_required ? "true}" : "false}"));
}
}
