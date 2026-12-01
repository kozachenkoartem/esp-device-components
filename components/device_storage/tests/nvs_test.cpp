#include "device_storage/nvs.hpp"
#include "fake_nvs.hpp"

#include <cstdlib>
#include <vector>

namespace {
void require(bool ok) { if (!ok) std::abort(); }
}

int main()
{
    using namespace device_storage;
    fake_nvs::reset();
    NvsStore one("project_a");
    NvsStore other("project_b");
    require(one.initialize() == Result::Ok);
    require(fake_nvs::initialized_partition().empty());
    std::vector<uint8_t> value;
    require(one.get("wifi", &value) == Result::NotFound);
    require(one.put("wifi", {1, 2, 3}) == Result::Ok);
    require(one.put("empty", {}) == Result::Ok && one.get("empty", &value) == Result::Ok && value.empty());
    require(other.get("wifi", &value) == Result::NotFound);
    NvsStore reloaded("project_a");
    require(reloaded.get("wifi", &value) == Result::Ok && value == std::vector<uint8_t>({1, 2, 3}));
    NvsStore alternate("project_a", "custom_nvs");
    require(alternate.initialize() == Result::Ok && fake_nvs::initialized_partition() == "custom_nvs");
    require(alternate.get("wifi", &value) == Result::NotFound);
    require(alternate.put("wifi", {9}) == Result::Ok);
    require(one.get("wifi", &value) == Result::Ok && value == std::vector<uint8_t>({1, 2, 3}));
    fake_nvs::fail_next_commit(true);
    require(one.put("wifi", {4}) == Result::Failed);
    require(one.get("wifi", &value) == Result::Ok && value == std::vector<uint8_t>({4}));
    fake_nvs::fail_next_commit(false);
    require(one.erase("wifi") == Result::Failed);
    require(one.get("wifi", &value) == Result::Ok && value == std::vector<uint8_t>({4}));
    require(one.erase("wifi") == Result::Ok && one.get("wifi", &value) == Result::NotFound);
    require(one.get("wifi", nullptr) == Result::Corrupt);
    fake_nvs::fail_initialize();
    require(one.initialize() == Result::Failed);
    require(alternate.get("wifi", &value) == Result::Ok && value == std::vector<uint8_t>({9}));
}
