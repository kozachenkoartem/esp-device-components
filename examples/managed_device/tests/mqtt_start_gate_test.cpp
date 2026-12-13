#include "mqtt_start_gate.hpp"

#include <cassert>

int main()
{
    managed_example::MqttStartGate tls;
    tls.arm(true);
    assert(!tls.take(false));
    assert(!tls.take(false));
    assert(tls.take(true));
    assert(!tls.take(true));
    managed_example::MqttStartGate tcp;
    tcp.arm(false);
    assert(tcp.take(false));
    assert(!tcp.take(true));
}
