#include "event_journal/esp_storage.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>

namespace {
std::array<uint8_t, event_journal::kPartitionSize> bytes;
esp_partition_t partition{bytes.size()};
bool missing = false, fail = false;
void require(bool value) { if (!value) std::abort(); }
}
const esp_partition_t* esp_partition_find_first(int type, int subtype, const char* label)
{
    return !missing && type == ESP_PARTITION_TYPE_DATA && subtype == ESP_PARTITION_SUBTYPE_ANY &&
           std::strcmp(label, "audit") == 0 ? &partition : nullptr;
}
esp_err_t esp_partition_read(const esp_partition_t*, size_t offset, void* data, size_t size)
{ if (fail || offset > bytes.size() || size > bytes.size() - offset) return 1; std::memcpy(data, bytes.data() + offset, size); return ESP_OK; }
esp_err_t esp_partition_write(const esp_partition_t*, size_t offset, const void* data, size_t size)
{ if (fail || offset > bytes.size() || size > bytes.size() - offset) return 1; std::memcpy(bytes.data() + offset, data, size); return ESP_OK; }
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t offset, size_t size)
{ if (fail || offset > bytes.size() || size > bytes.size() - offset) return 1; std::fill(bytes.begin() + offset, bytes.begin() + offset + size, 0xff); return ESP_OK; }

int main()
{
    using namespace event_journal;
    EspStorage storage("audit");
    require(storage.size() == kPartitionSize);
    const uint8_t expected = 0x42;
    uint8_t actual = 0;
    require(storage.write(0, &expected, 1) == Result::Ok && storage.read(0, &actual, 1) == Result::Ok && actual == expected);
    require(storage.erase(0, kSectorSize) == Result::Ok && storage.read(0, &actual, 1) == Result::Ok && actual == 0xff);
    fail = true;
    require(storage.read(0, &actual, 1) == Result::Unavailable && storage.write(0, &expected, 1) == Result::Unavailable &&
            storage.erase(0, kSectorSize) == Result::Unavailable);
    missing = true;
    EspStorage unavailable("audit");
    require(unavailable.size() == 0 && unavailable.read(0, &actual, 1) == Result::Unavailable);
}
