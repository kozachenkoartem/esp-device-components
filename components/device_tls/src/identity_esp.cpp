#include "device_tls/identity_esp.hpp"
#include "device_auth/crypto.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include "mbedtls/ecp.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"

namespace device_tls {
namespace {
constexpr size_t kMaxPemSize = 2048;
constexpr size_t kMaxHostnameSize = 125;
constexpr size_t kMaxOrganizationSize = 64;

int random_bytes(void*, unsigned char* output, size_t size)
{
    return device_auth::crypto::random_bytes(output, size) ? 0 : -1;
}
}

bool EspBackend::validate(const std::vector<uint8_t>& certificate, const std::vector<uint8_t>& key)
{
    if (certificate.empty() || key.empty() || certificate.back() != 0 || key.back() != 0) return false;
    mbedtls_x509_crt cert;
    mbedtls_pk_context private_key;
    mbedtls_x509_crt_init(&cert);
    mbedtls_pk_init(&private_key);
    const bool valid = mbedtls_x509_crt_parse(&cert, certificate.data(), certificate.size()) == 0 &&
        mbedtls_pk_parse_key(&private_key, key.data(), key.size(), nullptr, 0, random_bytes, nullptr) == 0 &&
        mbedtls_pk_check_pair(&cert.pk, &private_key, random_bytes, nullptr) == 0;
    mbedtls_pk_free(&private_key);
    mbedtls_x509_crt_free(&cert);
    return valid;
}

bool EspBackend::generate(const std::string& hostname, const std::string& organization,
                          std::vector<uint8_t>* certificate, std::vector<uint8_t>* output_key)
{
    const auto dns_char = [](unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                                     (c >= '0' && c <= '9') || c == '-' || c == '.'; };
    const auto subject_char = [](unsigned char c) { return c >= 0x20 && c <= 0x7e && c != ',' && c != '=' && c != '+' && c != '\\'; };
    if (!certificate || !output_key || hostname.empty() || hostname.size() > kMaxHostnameSize ||
        organization.empty() || organization.size() > kMaxOrganizationSize ||
        !std::all_of(hostname.begin(), hostname.end(), dns_char) ||
        !std::all_of(organization.begin(), organization.end(), subject_char)) return false;
    mbedtls_pk_context key;
    mbedtls_x509write_cert cert;
    std::array<unsigned char, 16> serial{};
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&cert);
    const bool serial_ready = device_auth::crypto::random_bytes(serial.data(), serial.size());
    serial[0] = (serial[0] & 0x7f) | 1;
    std::array<unsigned char, kMaxPemSize> cert_pem{};
    std::array<unsigned char, kMaxPemSize> key_pem{};
    const std::string subject = "CN=" + hostname + ",O=" + organization;
    // DER SubjectAlternativeName содержит одно DNS-имя устройства.
    std::vector<unsigned char> san{0x30, static_cast<unsigned char>(hostname.size() + 2), 0x82, static_cast<unsigned char>(hostname.size())};
    san.insert(san.end(), hostname.begin(), hostname.end());
    mbedtls_x509write_crt_set_version(&cert, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&cert, MBEDTLS_MD_SHA256);
    bool ok = serial_ready && mbedtls_pk_setup(&key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) == 0;
    if (ok) ok = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(key), random_bytes, nullptr) == 0;
    if (ok) {
        mbedtls_x509write_crt_set_subject_key(&cert, &key);
        mbedtls_x509write_crt_set_issuer_key(&cert, &key);
        ok = mbedtls_x509write_crt_set_serial_raw(&cert, serial.data(), serial.size()) == 0 &&
             mbedtls_x509write_crt_set_subject_name(&cert, subject.c_str()) == 0 &&
             mbedtls_x509write_crt_set_issuer_name(&cert, subject.c_str()) == 0 &&
             mbedtls_x509write_crt_set_validity(&cert, "20240101000000", "20491231235959") == 0 &&
             mbedtls_x509write_crt_set_basic_constraints(&cert, 0, -1) == 0 &&
             mbedtls_x509write_crt_set_key_usage(&cert, MBEDTLS_X509_KU_DIGITAL_SIGNATURE) == 0 &&
             mbedtls_x509write_crt_set_extension(&cert, MBEDTLS_OID_SUBJECT_ALT_NAME,
                 MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0, san.data(), san.size()) == 0 &&
             mbedtls_x509write_crt_pem(&cert, cert_pem.data(), cert_pem.size(), random_bytes, nullptr) == 0 &&
             mbedtls_pk_write_key_pem(&key, key_pem.data(), key_pem.size()) == 0;
    }
    if (ok) {
        certificate->assign(cert_pem.begin(), cert_pem.begin() + std::strlen(reinterpret_cast<char*>(cert_pem.data())) + 1);
        output_key->assign(key_pem.begin(), key_pem.begin() + std::strlen(reinterpret_cast<char*>(key_pem.data())) + 1);
    }
    mbedtls_pk_free(&key);
    mbedtls_x509write_crt_free(&cert);
    std::fill(key_pem.begin(), key_pem.end(), 0);
    return ok;
}
}
