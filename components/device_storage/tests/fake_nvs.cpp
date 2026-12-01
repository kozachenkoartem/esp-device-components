#include "fake_nvs.hpp"
#include "nvs.h"

#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {
using Values = std::map<std::string, std::vector<uint8_t>>;
struct Handle { std::string space; std::string key; std::vector<uint8_t> value; bool pending = false, erase = false; };
std::map<std::string, Values> spaces;
std::map<nvs_handle_t, Handle> handles;
nvs_handle_t next_handle = 1;
bool fail_commit = false, persist_on_failure = false, fail_init = false;
std::string initialized;
}
namespace fake_nvs {
void reset() { spaces.clear(); handles.clear(); next_handle = 1; fail_commit = persist_on_failure = fail_init = false; initialized.clear(); }
void fail_next_commit(bool persist) { fail_commit = true; persist_on_failure = persist; }
void fail_initialize() { fail_init = true; }
std::string initialized_partition() { return initialized; }
}
esp_err_t nvs_flash_init() { initialized.clear(); return fail_init ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_flash_init_partition(const char* part) { initialized = part; return fail_init ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_open_from_partition(const char* part, const char* ns, nvs_open_mode_t mode, nvs_handle_t* result)
{
    const std::string space = std::string(part) + "/" + ns;
    if (mode == NVS_READONLY && spaces.count(space) == 0) return ESP_ERR_NVS_NOT_FOUND;
    if (mode == NVS_READWRITE) spaces[space];
    *result = next_handle++;
    handles[*result].space = space;
    return ESP_OK;
}
esp_err_t nvs_open(const char* ns, nvs_open_mode_t mode, nvs_handle_t* result)
{ return nvs_open_from_partition("default", ns, mode, result); }
esp_err_t nvs_get_blob(nvs_handle_t handle, const char* key, void* data, size_t* size)
{
    if (!handles.count(handle)) return ESP_ERR_NVS_INVALID_HANDLE;
    auto& values = spaces[handles[handle].space];
    const auto item = values.find(key);
    if (item == values.end()) return ESP_ERR_NVS_NOT_FOUND;
    if (!data) { *size = item->second.size(); return ESP_OK; }
    if (*size < item->second.size()) return ESP_ERR_NVS_INVALID_LENGTH;
    std::memcpy(data, item->second.data(), item->second.size());
    *size = item->second.size();
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t handle, const char* key, const void* data, size_t size)
{
    if (!handles.count(handle)) return ESP_ERR_NVS_INVALID_HANDLE;
    auto& h = handles[handle];
    h.key = key; h.value.clear();
    if (size) h.value.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    h.pending = true; h.erase = false;
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t handle, const char* key)
{
    if (!handles.count(handle)) return ESP_ERR_NVS_INVALID_HANDLE;
    auto& h = handles[handle];
    if (!spaces[h.space].count(key)) return ESP_ERR_NVS_NOT_FOUND;
    h.key = key; h.pending = true; h.erase = true;
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t handle)
{
    if (!handles.count(handle)) return ESP_ERR_NVS_INVALID_HANDLE;
    auto& h = handles[handle];
    const bool fail = fail_commit;
    if (h.pending && (!fail || persist_on_failure)) {
        if (h.erase) spaces[h.space].erase(h.key);
        else spaces[h.space][h.key] = h.value;
    }
    fail_commit = false;
    return fail ? ESP_FAIL : ESP_OK;
}
void nvs_close(nvs_handle_t handle) { handles.erase(handle); }
