#include "device_web/management.hpp"
#include "device_web/json.hpp"

namespace device_web {
namespace {
struct Route { const char* path; httpd_method_t method; };
constexpr Route kRoutes[] = {
    {"/", HTTP_GET}, {"/device/style.css", HTTP_GET}, {"/api/login", HTTP_POST}, {"/api/session", HTTP_GET},
    {"/api/password", HTTP_POST}, {"/api/logout", HTTP_POST}, {"/api/status", HTTP_GET},
    {"/api/wifi", HTTP_POST}, {"/api/acknowledge", HTTP_POST}, {"/api/network/recovery", HTTP_POST},
    {"/api/network/ap-password", HTTP_POST}, {"/api/maintenance", HTTP_GET},
    {"/api/maintenance", HTTP_POST}, {"/api/maintenance", HTTP_DELETE}, {"/api/ota", HTTP_GET},
    {"/api/ota/baseline", HTTP_POST}, {"/api/ota/upload", HTTP_POST}, {"/api/device/events", HTTP_GET},
    {"/device/extension.js", HTTP_GET}, {"/api/time", HTTP_GET}, {"/api/time", HTTP_POST}
};
static_assert(sizeof(kRoutes) / sizeof(kRoutes[0]) == Management::kRouteCount);

esp_err_t json_response(httpd_req_t* request, const char* status, const std::string& body)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, body.data(), body.size());
}
}

esp_err_t Management::register_routes(httpd_handle_t server)
{
    if (!server || server_) return ESP_FAIL;
    server_ = server;
    for (size_t i = 0; i < registered_.size(); ++i) {
        const httpd_uri_t route = {.uri = kRoutes[i].path, .method = kRoutes[i].method, .handler = dispatch, .user_ctx = this};
        if (httpd_register_uri_handler(server_, &route) != ESP_OK) {
            unregister_routes();
            return ESP_FAIL;
        }
        registered_[i] = true;
    }
    return ESP_OK;
}

esp_err_t Management::unregister_routes()
{
    if (!server_) return ESP_OK;
    bool ok = true;
    for (size_t i = registered_.size(); i > 0; --i) {
        const auto index = i - 1;
        if (registered_[index]) {
            if (httpd_unregister_uri_handler(server_, kRoutes[index].path, kRoutes[index].method) == ESP_OK)
                registered_[index] = false;
            else ok = false;
        }
    }
    if (ok) server_ = nullptr;
    return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t Management::dispatch(httpd_req_t* request)
{
    if (!request || !request->user_ctx) return ESP_FAIL;
    return static_cast<Management*>(request->user_ctx)->handle(request);
}

esp_err_t Management::handle(httpd_req_t* request)
{
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(request, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(request, "Referrer-Policy", "no-referrer");
    const std::string uri = request->uri;
    const auto path = uri.substr(0, uri.find('?'));
    if (path == "/") {
        httpd_resp_set_type(request, "text/html; charset=utf-8");
        httpd_resp_set_hdr(request, "Content-Security-Policy", "default-src 'none'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'");
        return httpd_resp_send(request, config_.page.data(), config_.page.size());
    }
    if (path == "/device/style.css" && request->method == HTTP_GET) {
        httpd_resp_set_type(request, "text/css; charset=utf-8");
        return httpd_resp_send(request, config_.stylesheet.data(), config_.stylesheet.size());
    }
    if (path == "/device/extension.js" && request->method == HTTP_GET) {
        httpd_resp_set_type(request, "application/javascript; charset=utf-8");
        return httpd_resp_send(request, config_.extension_script.empty() ? "" : config_.extension_script.data(), config_.extension_script.size());
    }
    if (AuthHttp::handles(path)) return auth_.handle(request, path, port_.now_ms());
    if (NetworkHttp::handles(path)) return network_.handle(request, path, port_.now_ms());
    const bool mutation = request->method == HTTP_POST || request->method == HTTP_DELETE;
    if (mutation && !auth_.same_origin(request))
        return json_response(request, "403 Forbidden", "{\"error\":\"Cross-origin request denied\"}");
    const auto access = auth_.authorize(request, mutation, false, port_.now_ms());
    if (access != device_auth::AuthResult::Ok) return auth_.reject_access(request, access);
    if (path == "/api/status" && request->method == HTTP_GET) return json_response(request, "200 OK", port_.status_json());
    if (path == "/api/ota" && request->method == HTTP_GET) return json_response(request, "200 OK", port_.ota_status_json());
    if (path == "/api/time") {
        if (!config_.time) return json_response(request, "404 Not Found", "{\"error\":\"Time settings unavailable\"}");
        if (request->method == HTTP_GET) return json_response(request, "200 OK", config_.time->time_status_json());
        if (request->method == HTTP_POST) {
            if (request->content_len <= 0 || static_cast<size_t>(request->content_len) > config_.max_body_size) {
                httpd_resp_set_hdr(request, "Connection", "close");
                json_response(request, "413 Payload Too Large", "{\"error\":\"Invalid request size\"}");
                return ESP_FAIL;
            }
            std::string body(request->content_len, '\0');
            size_t received = 0;
            while (received < body.size()) {
                const int count = httpd_req_recv(request, body.data() + received, body.size() - received);
                if (count <= 0) return ESP_FAIL;
                received += static_cast<size_t>(count);
            }
            const auto size = httpd_req_get_hdr_value_len(request, "Content-Type");
            std::string type;
            if (size && size <= config_.ota.max_header_size) {
                type.resize(size + 1);
                if (httpd_req_get_hdr_value_str(request, "Content-Type", type.data(), type.size()) != ESP_OK) return ESP_FAIL;
                type.resize(size);
            }
            std::map<std::string, std::string> fields;
            if (!parse_json(type, body, {"server"}, config_.max_body_size, &fields) || !fields.count("server"))
                return json_response(request, "400 Bad Request", "{\"error\":\"Expected server string\"}");
            const auto result = config_.time->set_time_server(fields.at("server"));
            if (result == TimeSaveResult::Invalid) return json_response(request, "400 Bad Request", "{\"error\":\"Invalid time server\"}");
            if (result == TimeSaveResult::Busy) return json_response(request, "409 Conflict", "{\"error\":\"Device busy\"}");
            if (result == TimeSaveResult::Failed) return json_response(request, "503 Service Unavailable", "{\"error\":\"Time settings unavailable\"}");
            return json_response(request, "200 OK", config_.time->time_status_json());
        }
    }
    if (path == "/api/device/events" && request->method == HTTP_GET) {
        const auto result = journal_response(uri, config_.journal, config_.journal_subject_allowlist);
        const char* status = result.status == 200 ? "200 OK" : result.status == 400 ? "400 Bad Request" :
                             result.status == 409 ? "409 Conflict" : "503 Service Unavailable";
        return json_response(request, status, result.body);
    }
    if (path == "/api/ota/baseline" && request->method == HTTP_POST) {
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
        const auto size = httpd_req_get_hdr_value_len(request, "Content-Type");
        std::string type;
        if (size && size <= config_.ota.max_header_size) {
            type.resize(size + 1);
            if (httpd_req_get_hdr_value_str(request, "Content-Type", type.data(), type.size()) != ESP_OK) return ESP_FAIL;
            type.resize(size);
        }
        std::map<std::string, std::string> fields;
        if (!parse_json(type, body, {}, config_.max_body_size, &fields))
            return json_response(request, "400 Bad Request", "{\"error\":\"Expected a JSON object with known string fields\"}");
        const bool ok = port_.confirm_baseline();
        return json_response(request, ok ? "200 OK" : "503 Service Unavailable", ok ?
            "{\"status\":\"baseline_ready\"}" : "{\"error\":\"Unable to confirm baseline; USB recovery may be required\"}");
    }
    if (path == "/api/ota/upload" && request->method == HTTP_POST) {
        auto ota = port_.create_ota_port();
        if (!ota) return json_response(request, "503 Service Unavailable", "{\"error\":\"OTA storage unavailable\"}");
        return handle_ota_upload(request, *ota, config_.ota);
    }
    return json_response(request, "404 Not Found", "{\"error\":\"Unknown endpoint\"}");
}
}
