#include "event_journal/esp_storage.hpp"

namespace event_journal {
EspStorage::EspStorage(const char* label)
    : partition_(label ? esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label) : nullptr) {}
size_t EspStorage::size() const { return partition_ ? partition_->size : 0; }
Result EspStorage::read(size_t offset, void* data, size_t size) const
{ return partition_ && esp_partition_read(partition_, offset, data, size) == ESP_OK ? Result::Ok : Result::Unavailable; }
Result EspStorage::write(size_t offset, const void* data, size_t size)
{ return partition_ && esp_partition_write(partition_, offset, data, size) == ESP_OK ? Result::Ok : Result::Unavailable; }
Result EspStorage::erase(size_t offset, size_t size)
{ return partition_ && esp_partition_erase_range(partition_, offset, size) == ESP_OK ? Result::Ok : Result::Unavailable; }
}
