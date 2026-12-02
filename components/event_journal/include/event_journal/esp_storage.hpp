#pragma once

#include "event_journal/store.hpp"
#include "esp_partition.h"

namespace event_journal {
class EspStorage final : public Storage {
public:
    explicit EspStorage(const char* label);
    size_t size() const override;
    Result read(size_t offset, void* data, size_t size) const override;
    Result write(size_t offset, const void* data, size_t size) override;
    Result erase(size_t offset, size_t size) override;
private:
    const esp_partition_t* partition_ = nullptr;
};
}
