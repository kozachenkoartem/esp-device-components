#pragma once

#include <cstddef>
#include <cstdint>

namespace device_auth {
class SecureRandom final {
public:
    static constexpr size_t kMaxGenerationCalls = 1000000;
    // До вызова никакая задача не должна использовать RF или ADC.
    static bool initialize_before_radio();
    static bool fill(uint8_t* output, size_t size);
};
}
