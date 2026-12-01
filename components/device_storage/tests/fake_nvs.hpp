#pragma once
#include <string>
namespace fake_nvs {
void reset();
void fail_next_commit(bool persist);
void fail_initialize();
std::string initialized_partition();
}
