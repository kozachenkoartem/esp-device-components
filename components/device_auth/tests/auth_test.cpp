#include "device_auth/service.hpp"
#include "device_auth/kv_storage.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>

namespace {
using namespace device_auth;
void require(bool value, const char* message) { if (!value) { std::cerr << message << '\n'; std::abort(); } }
class Storage final : public CredentialStorage {
public:
    StorageResult load(std::vector<uint8_t>* value) const override
    { if (!present) return StorageResult::NotFound; *value = bytes; return StorageResult::Ok; }
    StorageResult save(const std::vector<uint8_t>& value) override
    { if (!fail || write_before_failure) { bytes = value; present = true; } return fail ? StorageResult::Failed : StorageResult::Ok; }
    std::vector<uint8_t> bytes;
    bool present = false;
    bool fail = false;
    bool write_before_failure = false;
};
class Kv final : public device_storage::KeyValueStore {
public:
    device_storage::Result get(const std::string& key, std::vector<uint8_t>* out) const override {
        if (key != saved_key) return device_storage::Result::NotFound;
        *out = bytes; return device_storage::Result::Ok;
    }
    device_storage::Result put(const std::string& key, const std::vector<uint8_t>& value) override {
        saved_key = key; bytes = value; return fail ? device_storage::Result::Failed : device_storage::Result::Ok;
    }
    device_storage::Result erase(const std::string&) override { return device_storage::Result::Failed; }
    std::string saved_key;
    std::vector<uint8_t> bytes;
    bool fail = false;
};
}

int main()
{
    Kv kv;
    KvCredentialStorage adapter(kv, "custom_auth");
    std::vector<uint8_t> stored;
    require(adapter.load(&stored) == StorageResult::NotFound, "missing credentials distinguished");
    require(adapter.save({1, 2}) == StorageResult::Ok && kv.saved_key == "custom_auth" &&
            adapter.load(&stored) == StorageResult::Ok && stored == std::vector<uint8_t>({1, 2}), "configured key used");
    kv.fail = true;
    require(adapter.save({3}) == StorageResult::Failed, "ambiguous write remains failed despite visible bytes");
    Storage empty;
    StorageFaultLatch empty_latch;
    AuthService requires_bootstrap(empty, empty_latch, "operator");
    require(requires_bootstrap.initialize("", true) == AuthResult::InvalidInput && !empty.present,
            "library never creates implicit bootstrap credentials");
    require(requires_bootstrap.initialize("short", false) == AuthResult::InvalidInput && !empty.present,
            "weak bootstrap cannot skip password change");

    Storage legacy;
    legacy.bytes = {1, 0};
    legacy.bytes.insert(legacy.bytes.end(), 16, 0);
    const std::array<uint8_t, 32> hash = {
        0x95, 0x64, 0xdd, 0x26, 0x06, 0x67, 0x7a, 0x17,
        0x79, 0xbc, 0x9e, 0xdf, 0xa1, 0x10, 0xc9, 0x60,
        0xd1, 0x35, 0x81, 0x94, 0x68, 0xd5, 0xd8, 0x14,
        0x46, 0xb2, 0x98, 0xf5, 0x03, 0x3e, 0x36, 0xc6};
    legacy.bytes.insert(legacy.bytes.end(), hash.begin(), hash.end());
    legacy.present = true;
    StorageFaultLatch boot_latch;
    AuthService auth(legacy, boot_latch, "operator");
    require(auth.initialize("", true) == AuthResult::Ok, "legacy v1 verifier loads without bootstrap");
    Session session;
    require(auth.login("operator", "password", 100, &session) == AuthResult::Ok, "legacy PBKDF2 verifier works");
    AuthService peer(legacy, boot_latch, "operator");
    Session peer_session;
    require(peer.initialize("", true) == AuthResult::Ok &&
            peer.login("operator", "password", 100, &peer_session) == AuthResult::Ok,
            "another service sharing the boot context starts");
    require(auth.authorize(session.token, "wrong", true, false, 101) == AuthResult::Forbidden, "CSRF required");
    legacy.fail = true;
    legacy.write_before_failure = true;
    require(auth.change_password(session.token, session.csrf, "replacement-password", 102) == AuthResult::Unavailable,
            "ambiguous storage failure is unavailable");
    legacy.fail = false;
    require(auth.initialize("", true) == AuthResult::Unavailable &&
            auth.authorize(session.token, session.csrf, true, true, 103) == AuthResult::Unavailable,
            "ambiguous write latches service and revokes sessions");
    require(peer.authorize(peer_session.token, peer_session.csrf, true, true, 103) == AuthResult::Unavailable,
            "boot fault invalidates sessions in other services sharing storage");
    AuthService same_boot(legacy, boot_latch, "operator");
    require(same_boot.initialize("", true) == AuthResult::Unavailable,
            "a second service cannot clear the boot-lifetime fault");
    Storage rebooted_storage;
    rebooted_storage.bytes = legacy.bytes;
    rebooted_storage.present = legacy.present;
    StorageFaultLatch rebooted_latch;
    AuthService rebooted(rebooted_storage, rebooted_latch, "operator");
    require(rebooted.initialize("", true) == AuthResult::Ok &&
            rebooted.login("operator", "replacement-password", 104, &session) == AuthResult::Ok,
            "recreated service reads whichever verifier survived");
}
