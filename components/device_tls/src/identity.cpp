#include "device_tls/identity.hpp"
#include <algorithm>

namespace device_tls {
namespace {
constexpr size_t kMaxPemSize = 2048;
constexpr size_t kRecordHeader = 3;
constexpr uint8_t kVersion = 1;
}

bool Identity::initialize(device_storage::KeyValueStore& storage, const IdentityConfig& config)
{
    std::fill(key_.begin(), key_.end(), 0);
    key_.clear();
    certificate_.clear();
    if (latch_.failed()) return false;
    std::vector<uint8_t> bytes;
    const auto result = storage.get(config.storage_key, &bytes);
    if (result == device_storage::Result::Ok) {
        if (bytes.size() < kRecordHeader || bytes.size() > 2 * kMaxPemSize + kRecordHeader || bytes[0] != kVersion) return false;
        const size_t cert_size = (static_cast<size_t>(bytes[1]) << 8) | bytes[2];
        if (!cert_size || cert_size > kMaxPemSize || kRecordHeader + cert_size >= bytes.size()) return false;
        std::vector<uint8_t> certificate(bytes.begin() + kRecordHeader, bytes.begin() + kRecordHeader + cert_size);
        std::vector<uint8_t> key(bytes.begin() + kRecordHeader + cert_size, bytes.end());
        if (!backend_.validate(certificate, key)) return false;
        certificate_ = std::move(certificate);
        key_ = std::move(key);
        return true;
    }
    if (result != device_storage::Result::NotFound) return false;
    std::vector<uint8_t> certificate, key;
    if (!backend_.generate(config.hostname, config.organization, &certificate, &key) ||
        certificate.empty() || certificate.size() > kMaxPemSize || key.empty() || key.size() > kMaxPemSize ||
        !backend_.validate(certificate, key)) return false;
    bytes = {kVersion, static_cast<uint8_t>(certificate.size() >> 8), static_cast<uint8_t>(certificate.size())};
    bytes.insert(bytes.end(), certificate.begin(), certificate.end());
    bytes.insert(bytes.end(), key.begin(), key.end());
    if (storage.put(config.storage_key, bytes) != device_storage::Result::Ok) {
        latch_.fail();
        return false;
    }
    certificate_ = std::move(certificate);
    key_ = std::move(key);
    return true;
}
}
