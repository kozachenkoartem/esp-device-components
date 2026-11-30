#include "device_auth/secure_random.hpp"
#include "mbedtls/ctr_drbg.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

namespace {
void require(bool value) { if (!value) std::abort(); }
bool source_enabled = false;
unsigned enables = 0, disables = 0, seed_bytes = 0, frees = 0;
std::atomic<unsigned> generations{0};
std::string scenario;
}

void bootloader_random_enable() { require(!source_enabled); source_enabled = true; ++enables; }
void bootloader_random_disable() { require(source_enabled); source_enabled = false; ++disables; }
void esp_fill_random(void* output, size_t size)
{
    require(source_enabled);
    seed_bytes += size;
    std::fill_n(static_cast<unsigned char*>(output), size, 0xa5);
}
void mbedtls_ctr_drbg_init(mbedtls_ctr_drbg_context* context) { *context = {}; }
void mbedtls_ctr_drbg_free(mbedtls_ctr_drbg_context*) { ++frees; }
void mbedtls_ctr_drbg_set_entropy_len(mbedtls_ctr_drbg_context* context, size_t size) { context->entropy_len = size; }
int mbedtls_ctr_drbg_set_nonce_len(mbedtls_ctr_drbg_context* context, size_t size) { context->nonce_len = size; return 0; }
void mbedtls_ctr_drbg_set_reseed_interval(mbedtls_ctr_drbg_context* context, int value) { context->reseed_interval = value; }
int mbedtls_ctr_drbg_seed(mbedtls_ctr_drbg_context* context, int (*entropy)(void*, unsigned char*, size_t),
                          void* state, const unsigned char*, size_t)
{
    require(source_enabled && context->entropy_len == 48 && context->nonce_len == 0);
    context->entropy = entropy;
    context->entropy_context = state;
    std::array<unsigned char, 48> seed{};
    if (entropy(state, seed.data(), seed.size()) != 0 || scenario == "seed_failure") return -1;
    return 0;
}
int mbedtls_ctr_drbg_random(void* opaque, unsigned char* output, size_t size)
{
    auto* context = static_cast<mbedtls_ctr_drbg_context*>(opaque);
    require(!source_enabled && context->reseed_interval > 0);
    ++generations;
    if (scenario == "reseed_failure") {
        unsigned char entropy = 0;
        return context->entropy(context->entropy_context, &entropy, 1);
    }
    if (scenario == "partial_failure") { if (size) output[0] = 0x5a; return -1; }
    std::fill_n(output, size, 0x42);
    return 0;
}

int main(int argc, char** argv)
{
    require(argc == 2);
    scenario = argv[1];
    std::array<uint8_t, 32> output;
    output.fill(0x55);
    if (scenario == "uninitialized") {
        require(!device_auth::SecureRandom::fill(output.data(), output.size()));
        require(std::all_of(output.begin(), output.end(), [](uint8_t b) { return b == 0; }));
        return 0;
    }
    const bool seeded = device_auth::SecureRandom::initialize_before_radio();
    require(enables == 1 && disables == 1 && !source_enabled && seed_bytes == 48);
    if (scenario == "seed_failure") {
        require(!seeded && frees == 1 && !device_auth::SecureRandom::initialize_before_radio());
        require(!device_auth::SecureRandom::fill(output.data(), output.size()) && enables == 1);
        return 0;
    }
    require(seeded && device_auth::SecureRandom::initialize_before_radio() && enables == 1);
    if (scenario == "reseed_failure" || scenario == "partial_failure") {
        require(!device_auth::SecureRandom::fill(output.data(), output.size()));
        require(std::all_of(output.begin(), output.end(), [](uint8_t b) { return b == 0; }));
        require(!device_auth::SecureRandom::fill(output.data(), output.size()) && generations == 1);
        return 0;
    }
    if (scenario == "oversized") {
        std::vector<uint8_t> huge(MBEDTLS_CTR_DRBG_MAX_REQUEST + 1, 0x55);
        require(!device_auth::SecureRandom::fill(huge.data(), huge.size()));
        require(std::all_of(huge.begin(), huge.end(), [](uint8_t b) { return b == 0; }));
        require(generations == 0 && device_auth::SecureRandom::fill(output.data(), output.size()));
        return 0;
    }
    if (scenario == "budget") {
        for (size_t i = 0; i < device_auth::SecureRandom::kMaxGenerationCalls; ++i)
            require(device_auth::SecureRandom::fill(output.data(), 1));
        require(!device_auth::SecureRandom::fill(output.data(), 1));
        require(generations == device_auth::SecureRandom::kMaxGenerationCalls);
        return 0;
    }
    if (scenario == "concurrent") {
        std::vector<std::thread> threads;
        for (unsigned i = 0; i < 8; ++i) threads.emplace_back([] {
            std::array<uint8_t, 32> data{};
            for (unsigned j = 0; j < 100; ++j) require(device_auth::SecureRandom::fill(data.data(), data.size()));
        });
        for (auto& thread : threads) thread.join();
        require(generations == 800);
        return 0;
    }
    require(device_auth::SecureRandom::fill(output.data(), output.size()));
    require(std::all_of(output.begin(), output.end(), [](uint8_t b) { return b == 0x42; }));
}
