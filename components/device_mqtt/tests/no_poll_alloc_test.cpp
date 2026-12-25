#include <device_mqtt/client.hpp>

#include <cstdlib>
#include <new>

namespace {
bool reject_allocations = false;
}

void* operator new(std::size_t size)
{
    if (reject_allocations) throw std::bad_alloc();
    if (void* value = std::malloc(size)) return value;
    throw std::bad_alloc();
}

void operator delete(void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }

class Port final : public device_mqtt::MqttPort {
public:
    device_mqtt::StartResult start(const device_mqtt::Config&, Listener&) override
    { return device_mqtt::StartResult::Accepted; }
    device_mqtt::EnqueueResult enqueue(const device_mqtt::PublishRequest&) override
    { std::abort(); }
};

int main()
{
    Port port;
    device_mqtt::Client client(port);
    device_mqtt::Config config{"broker.local", 1883, "user", "secret", "controller", "availability", "offline", 2, 2, 1, 256};
    config.transport = device_mqtt::Transport::Tls;
    config.ca_certificate.assign(1024, 'x');
    if (client.start(config) != device_mqtt::StartResult::Accepted) return 1;
    client.run(0);
    reject_allocations = true;
    try { client.run(1000); }
    catch (const std::bad_alloc&) { return 2; }
    reject_allocations = false;
}
