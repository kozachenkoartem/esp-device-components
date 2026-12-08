#include "device_web/settings_http.hpp"
#include "device_web/json.hpp"
#include <charconv>
#include <map>

namespace device_web {
namespace {
esp_err_t respond(httpd_req_t* request, const char* status, const std::string& body)
{
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, body.data(), body.size());
}

bool read_body(httpd_req_t* request, size_t maximum, std::string* body)
{
    if (!request || request->content_len <= 0 || static_cast<size_t>(request->content_len) > maximum) return false;
    body->assign(request->content_len, '\0');
    size_t received = 0;
    while (received < body->size()) {
        const int count = httpd_req_recv(request, body->data() + received, body->size() - received);
        if (count <= 0) return false;
        received += static_cast<size_t>(count);
    }
    return true;
}

bool content_type(httpd_req_t* request, std::string* value)
{
    const auto size = httpd_req_get_hdr_value_len(request, "Content-Type");
    if (!size || size > 128) return false;
    value->resize(size + 1);
    if (httpd_req_get_hdr_value_str(request, "Content-Type", value->data(), value->size()) != ESP_OK) return false;
    value->resize(size);
    return true;
}

std::string time_json(const TimeStatus& value)
{
    return "{\"server\":" + json_quote(value.server) + ",\"available\":" + (value.available ? "true" : "false") +
        ",\"synchronized\":" + (value.synchronized ? "true" : "false") + ",\"settings_error\":" +
        (value.settings_error ? "true" : "false") + ",\"reboot_required\":" + (value.reboot_required ? "true" : "false") +
        ",\"utc_ms\":" + (value.utc_ms ? std::to_string(*value.utc_ms) : "null") + ",\"attempt_age_ms\":" +
        (value.attempt_age_ms ? std::to_string(*value.attempt_age_ms) : "null") + ",\"last_sync_age_ms\":" +
        (value.last_sync_age_ms ? std::to_string(*value.last_sync_age_ms) : "null") + "}";
}

std::string mqtt_json(const MqttStatus& value)
{
    return "{\"enabled\":" + std::string(value.enabled ? "true" : "false") + ",\"host\":" + json_quote(value.host) +
        ",\"port\":" + std::to_string(value.port) + ",\"username\":" + json_quote(value.username) +
        ",\"password_configured\":" + (value.password_configured ? "true" : "false") + ",\"topic_prefix\":" +
        json_quote(value.topic_prefix) + ",\"configured\":" + (value.configured ? "true" : "false") + ",\"connected\":" +
        (value.connected ? "true" : "false") + ",\"last_error\":" + json_quote(value.last_error) + ",\"reconnect_count\":" +
        std::to_string(value.reconnect_count) + ",\"delivery_errors\":" + std::to_string(value.delivery_errors) + ",\"dropped\":" + std::to_string(value.dropped) + "}";
}
}

bool SettingsHttp::handles(const std::string& path) { return path == "/api/time" || path == "/api/mqtt"; }

esp_err_t SettingsHttp::handle(httpd_req_t* request, const std::string& path)
{
    if (!request || !handles(path)) return ESP_FAIL;
    if (path == "/api/time") {
        if (!time_) return respond(request, "404 Not Found", "{\"error\":\"Time settings unavailable\"}");
        if (request->method == HTTP_GET) return respond(request, "200 OK", time_json(time_->time_status()));
        if (request->method != HTTP_POST) return ESP_FAIL;
        if (request->content_len <= 0 || static_cast<size_t>(request->content_len) > config_.max_body_size) {
            httpd_resp_set_hdr(request, "Connection", "close");
            respond(request, "413 Payload Too Large", "{\"error\":\"Invalid request size\"}");
            return ESP_FAIL;
        }
        std::string body, type; std::map<std::string, std::string> fields;
        if (!read_body(request, config_.max_body_size, &body)) { httpd_resp_set_hdr(request, "Connection", "close"); return ESP_FAIL; }
        if (!content_type(request, &type) ||
            !parse_json(type, body, {"server"}, config_.max_body_size, &fields) || fields.size() != 1 || !fields.count("server"))
            return respond(request, "400 Bad Request", "{\"error\":\"Expected server string\"}");
        const auto result = time_->save(fields.at("server"));
        if (result == TimeSaveResult::Invalid) return respond(request, "400 Bad Request", "{\"error\":\"Invalid time server\"}");
        if (result == TimeSaveResult::Busy) return respond(request, "409 Conflict", "{\"error\":\"Device busy\"}");
        if (result == TimeSaveResult::Failed) return respond(request, "503 Service Unavailable", "{\"error\":\"Time settings unavailable\"}");
        auto status = time_->time_status();
        status.reboot_required = result == TimeSaveResult::RestartRequired;
        const auto response = respond(request, result == TimeSaveResult::RestartRequired ? "202 Accepted" : "200 OK", time_json(status));
        if (result == TimeSaveResult::RestartRequired) time_->finish_response(response == ESP_OK);
        return response;
    }
    if (!mqtt_) return respond(request, "404 Not Found", "{\"error\":\"MQTT settings unavailable\"}");
    if (request->method == HTTP_GET) return respond(request, "200 OK", mqtt_json(mqtt_->mqtt_status()));
    if (request->method != HTTP_POST) return ESP_FAIL;
    if (request->content_len <= 0 || static_cast<size_t>(request->content_len) > config_.max_body_size) {
        httpd_resp_set_hdr(request, "Connection", "close");
        respond(request, "413 Payload Too Large", "{\"error\":\"Invalid request size\"}");
        return ESP_FAIL;
    }
    std::string body, type; std::map<std::string, std::string> fields;
    if (!read_body(request, config_.max_body_size, &body)) { httpd_resp_set_hdr(request, "Connection", "close"); return ESP_FAIL; }
    if (!valid_utf8(body) || !content_type(request, &type) ||
        !parse_json(type, body, {"enabled", "host", "port", "username", "password", "topic_prefix"}, config_.max_body_size, &fields) ||
        !fields.count("enabled") || !fields.count("host") || !fields.count("port") || !fields.count("username") || !fields.count("topic_prefix"))
        return respond(request, "400 Bad Request", "{\"error\":\"Invalid MQTT settings\"}");
    unsigned port = 0;
    const auto parsed = std::from_chars(fields["port"].data(), fields["port"].data() + fields["port"].size(), port);
    if ((fields["enabled"] != "true" && fields["enabled"] != "false") || parsed.ec != std::errc{} || parsed.ptr != fields["port"].data() + fields["port"].size() || !port || port > UINT16_MAX)
        return respond(request, "400 Bad Request", "{\"error\":\"Invalid MQTT settings\"}");
    MqttUpdate update{fields["enabled"] == "true", fields["host"], static_cast<uint16_t>(port), fields["username"], {}, fields["topic_prefix"]};
    if (const auto password = fields.find("password"); password != fields.end()) update.password = password->second;
    const auto result = mqtt_->save(update);
    if (result == MqttSaveResult::Invalid) return respond(request, "400 Bad Request", "{\"error\":\"Invalid MQTT settings\"}");
    if (result == MqttSaveResult::Busy) return respond(request, "409 Conflict", "{\"error\":\"Device busy\"}");
    if (result == MqttSaveResult::Failed) return respond(request, "503 Service Unavailable", "{\"error\":\"MQTT settings unavailable\"}");
    std::string response_body = mqtt_json(mqtt_->mqtt_status());
    response_body.pop_back();
    response_body += result == MqttSaveResult::RestartRequired ? ",\"reboot_required\":true}" : ",\"reboot_required\":false}";
    const auto response = respond(request, result == MqttSaveResult::RestartRequired ? "202 Accepted" : "200 OK", response_body);
    if (result == MqttSaveResult::RestartRequired) mqtt_->finish_response(response == ESP_OK);
    return response;
}
}
