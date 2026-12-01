#include "device_web/network_http.hpp"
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
}

bool NetworkHttp::handles(const std::string& path)
{
    return path == "/api/wifi" || path == "/api/acknowledge" || path == "/api/network/recovery" ||
        path == "/api/network/ap-password" || path == "/api/maintenance";
}

esp_err_t NetworkHttp::handle(httpd_req_t* request, const std::string& path, uint64_t now_ms)
{
    using namespace device_network;
    if (!handles(path)) return ESP_FAIL;
    const bool maintenance = path == "/api/maintenance";
    if (request->method != HTTP_POST && !(maintenance && (request->method == HTTP_GET || request->method == HTTP_DELETE)))
        return ESP_FAIL;
    const bool mutation = request->method != HTTP_GET;
    if (request->method == HTTP_POST && !auth_.same_origin(request))
        return json_response(request, "403 Forbidden", "{\"error\":\"Cross-origin request denied\"}");
    const auto access = auth_.authorize(request, mutation, false, now_ms);
    if (access != device_auth::AuthResult::Ok) return auth_.reject_access(request, access);
    if (maintenance && request->method == HTTP_GET) return json_response(request, "200 OK", port_.maintenance_json());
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
        const std::vector<std::string> allowed = path == "/api/wifi" ? std::vector<std::string>{"ssid", "password"} :
            path == "/api/network/ap-password" ? std::vector<std::string>{"password"} : std::vector<std::string>{};
        if (!parse_json(header(request, "Content-Type", config_.max_header_size), body, allowed, config_.max_body_size, &fields))
            return json_response(request, "400 Bad Request", "{\"error\":\"Expected a JSON object with known string fields\"}");
    }
    const auto operation = path == "/api/wifi" ? NetworkOperation::Configure :
        path == "/api/acknowledge" ? NetworkOperation::Acknowledge :
        path == "/api/network/recovery" ? NetworkOperation::Recovery :
        path == "/api/network/ap-password" ? NetworkOperation::ApPassword :
        request->method == HTTP_POST ? NetworkOperation::MaintenanceStart : NetworkOperation::MaintenanceStop;
    if (maintenance && !port_.maintenance_allowed(request))
        return json_response(request, "403 Forbidden", "{\"error\":" + json_quote(config_.maintenance_error) + "}");
    const WifiCredentials credentials = operation == NetworkOperation::Configure ? WifiCredentials{fields["ssid"], fields["password"]} : WifiCredentials{};
    if ((operation == NetworkOperation::Configure && !valid_wifi_credentials(credentials)) ||
        (operation == NetworkOperation::ApPassword && !valid_ap_password(fields["password"]))) {
        port_.report(false);
        return json_response(request, "400 Bad Request", "{\"error\":\"Invalid Wi-Fi settings; AP password must be 8 to 63 printable ASCII bytes\"}");
    }
    const uint32_t id = port_.reserve(operation, credentials, operation == NetworkOperation::ApPassword ? fields["password"] : "");
    if (!id) {
        port_.report(false);
        return json_response(request, "503 Service Unavailable", "{\"error\":\"Network operation busy or unavailable in current state\"}");
    }
    port_.report(true);
    const auto sent = json_response(request, "202 Accepted", "{\"command_id\":" + std::to_string(id) + "}");
    port_.finish_response(id, sent == ESP_OK);
    return sent;
}
}
