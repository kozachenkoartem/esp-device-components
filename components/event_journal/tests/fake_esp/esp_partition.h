#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0;
constexpr int ESP_PARTITION_TYPE_DATA = 1;
constexpr int ESP_PARTITION_SUBTYPE_ANY = 0xff;
struct esp_partition_t { size_t size; };
const esp_partition_t* esp_partition_find_first(int type, int subtype, const char* label);
esp_err_t esp_partition_read(const esp_partition_t*, size_t offset, void* data, size_t size);
esp_err_t esp_partition_write(const esp_partition_t*, size_t offset, const void* data, size_t size);
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t offset, size_t size);
