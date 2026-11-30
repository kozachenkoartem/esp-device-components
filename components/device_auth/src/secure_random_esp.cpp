#include "device_auth/secure_random.hpp"

#include <mutex>
#include "bootloader_random.h"
#include "esp_random.h"
#include "mbedtls/ctr_drbg.h"

namespace device_auth {
namespace {
constexpr size_t kEntropyBytes = 48;
constexpr int kReseedInterval = static_cast<int>(SecureRandom::kMaxGenerationCalls);
enum class Phase { Uninitialized, Ready, Failed };

struct RandomState {
    std::mutex mutex;
    mbedtls_ctr_drbg_context generator{};
    Phase phase = Phase::Uninitialized;
    bool initialized = false;
    bool entropy_window = false;
    size_t generated = 0;
    ~RandomState() { if (initialized) mbedtls_ctr_drbg_free(&generator); }
};

RandomState& state()
{
    static RandomState value;
    return value;
}

void wipe(uint8_t* output, size_t size)
{
    if (!output) return;
    volatile uint8_t* bytes = output;
    while (size--) *bytes++ = 0;
}

int entropy(void* context, unsigned char* output, size_t size)
{
    const auto* value = static_cast<RandomState*>(context);
    if (!value || !value->entropy_window) return -1;
    esp_fill_random(output, size);
    return 0;
}
}

bool SecureRandom::initialize_before_radio()
{
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    if (value.phase == Phase::Ready) return true;
    if (value.phase == Phase::Failed) return false;
    mbedtls_ctr_drbg_init(&value.generator);
    value.initialized = true;
    mbedtls_ctr_drbg_set_entropy_len(&value.generator, kEntropyBytes);
    if (mbedtls_ctr_drbg_set_nonce_len(&value.generator, 0) != 0) {
        mbedtls_ctr_drbg_free(&value.generator);
        value.initialized = false;
        value.phase = Phase::Failed;
        return false;
    }
    bootloader_random_enable();
    value.entropy_window = true;
    const int result = mbedtls_ctr_drbg_seed(&value.generator, entropy, &value, nullptr, 0);
    value.entropy_window = false;
    bootloader_random_disable();
    if (result != 0) {
        mbedtls_ctr_drbg_free(&value.generator);
        value.initialized = false;
        value.phase = Phase::Failed;
        return false;
    }
    mbedtls_ctr_drbg_set_reseed_interval(&value.generator, kReseedInterval);
    value.phase = Phase::Ready;
    return true;
}

bool SecureRandom::fill(uint8_t* output, size_t size)
{
    if (!output || size == 0) return false;
    auto& value = state();
    std::lock_guard<std::mutex> lock(value.mutex);
    if (value.phase != Phase::Ready || size > MBEDTLS_CTR_DRBG_MAX_REQUEST || value.generated >= kMaxGenerationCalls) {
        wipe(output, size);
        return false;
    }
    if (mbedtls_ctr_drbg_random(&value.generator, output, size) != 0) {
        wipe(output, size);
        value.phase = Phase::Failed;
        return false;
    }
    ++value.generated;
    return true;
}
}
