#pragma once

#include "device_tls/identity.hpp"

namespace device_tls {
class EspBackend final : public Backend {
public:
    bool generate(const std::string& hostname, const std::string& organization,
                  std::vector<uint8_t>* certificate, std::vector<uint8_t>* key) override;
    bool validate(const std::vector<uint8_t>& certificate, const std::vector<uint8_t>& key) override;
};
}
