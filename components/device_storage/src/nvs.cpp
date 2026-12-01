#include "device_storage/nvs.hpp"
#include "nvs.h"
#include "nvs_flash.h"

namespace device_storage {
namespace {
Result convert(esp_err_t error)
{
    if (error == ESP_OK) return Result::Ok;
    if (error == ESP_ERR_NVS_NOT_FOUND) return Result::NotFound;
    if (error == ESP_ERR_NVS_INVALID_LENGTH || error == ESP_ERR_NVS_INVALID_HANDLE) return Result::Corrupt;
    return Result::Failed;
}

esp_err_t open(const std::string& partition, const std::string& name_space, nvs_open_mode_t mode, nvs_handle_t* handle)
{
    return partition.empty() ? nvs_open(name_space.c_str(), mode, handle) :
        nvs_open_from_partition(partition.c_str(), name_space.c_str(), mode, handle);
}
}

Result NvsStore::initialize()
{
    return convert(partition_.empty() ? nvs_flash_init() : nvs_flash_init_partition(partition_.c_str()));
}

Result NvsStore::get(const std::string& key, std::vector<uint8_t>* value) const
{
    if (!value) return Result::Corrupt;
    nvs_handle_t handle = 0;
    auto error = open(partition_, namespace_, NVS_READONLY, &handle);
    if (error != ESP_OK) return convert(error);
    size_t size = 0;
    error = nvs_get_blob(handle, key.c_str(), nullptr, &size);
    if (error == ESP_OK) {
        value->resize(size);
        error = nvs_get_blob(handle, key.c_str(), value->data(), &size);
    }
    nvs_close(handle);
    return convert(error);
}

Result NvsStore::put(const std::string& key, const std::vector<uint8_t>& value)
{
    nvs_handle_t handle = 0;
    auto error = open(partition_, namespace_, NVS_READWRITE, &handle);
    if (error != ESP_OK) return convert(error);
    error = nvs_set_blob(handle, key.c_str(), value.data(), value.size());
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return convert(error);
}

Result NvsStore::erase(const std::string& key)
{
    nvs_handle_t handle = 0;
    auto error = open(partition_, namespace_, NVS_READWRITE, &handle);
    if (error != ESP_OK) return convert(error);
    error = nvs_erase_key(handle, key.c_str());
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return convert(error);
}
}
