#pragma once

namespace device_network {
enum class NetworkIndication { Idle, AccessPoint, Connecting, Connected, Failed };
struct NetworkNotification {
    NetworkIndication indication = NetworkIndication::Idle;
    bool ap_active = false;
};
using NetworkObserver = void (*)(void* context, const NetworkNotification& notification);
}
