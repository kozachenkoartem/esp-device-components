#include "device_ota/boot_health.hpp"

namespace device_ota {

OtaHealthDecision OtaBootHealth::evaluate(uint64_t now_ms) const
{
    if (failed_ || now_ms < started_ms_ || now_ms - started_ms_ >= deadline_ms_) return OtaHealthDecision::Reject;
    if ((ready_ & required_) == required_) return OtaHealthDecision::Confirm;
    return OtaHealthDecision::Wait;
}

}
