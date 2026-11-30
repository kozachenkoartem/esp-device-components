#pragma once
#include <cstddef>
inline constexpr size_t MBEDTLS_CTR_DRBG_MAX_REQUEST = 1024;
struct mbedtls_ctr_drbg_context {
    int (*entropy)(void*, unsigned char*, size_t) = nullptr;
    void* entropy_context = nullptr;
    size_t entropy_len = 0;
    size_t nonce_len = 1;
    int reseed_interval = 0;
};
void mbedtls_ctr_drbg_init(mbedtls_ctr_drbg_context* context);
void mbedtls_ctr_drbg_free(mbedtls_ctr_drbg_context* context);
void mbedtls_ctr_drbg_set_entropy_len(mbedtls_ctr_drbg_context* context, size_t length);
int mbedtls_ctr_drbg_set_nonce_len(mbedtls_ctr_drbg_context* context, size_t length);
void mbedtls_ctr_drbg_set_reseed_interval(mbedtls_ctr_drbg_context* context, int interval);
int mbedtls_ctr_drbg_seed(mbedtls_ctr_drbg_context* context, int (*entropy)(void*, unsigned char*, size_t),
                          void* state, const unsigned char* personal, size_t size);
int mbedtls_ctr_drbg_random(void* context, unsigned char* output, size_t size);
