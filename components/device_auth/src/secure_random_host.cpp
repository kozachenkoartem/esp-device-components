#include "device_auth/secure_random.hpp"

#include <limits>
#include <openssl/rand.h>

namespace device_auth {
bool SecureRandom::initialize_before_radio() { return true; }

bool SecureRandom::fill(uint8_t* output, size_t size)
{
    if (!output || !size) return false;
    if (size <= static_cast<size_t>(std::numeric_limits<int>::max()) && RAND_bytes(output, static_cast<int>(size)) == 1) return true;
    volatile uint8_t* bytes = output;
    while (size--) *bytes++ = 0;
    return false;
}
}
