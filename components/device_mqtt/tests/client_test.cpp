#include <device_mqtt/client.hpp>

#include <cstdlib>
#include <cstdint>
#include <string>

namespace {
using namespace device_mqtt;

class FakePort final : public MqttPort {
public:
    StartResult start(const Config&, Listener& listener, uint64_t generation) override
    {
        listener_ = &listener;
        generation_ = generation;
        return start_result;
    }

    void stop() override { stopped = true; }

    PublishResult enqueue(const PublishRequest&) override { return publish_result; }

    void connected() const { listener_->on_connected(generation_); }
    void failed(Error error) const { listener_->on_error(generation_, error); }

    StartResult start_result = StartResult::Accepted;
    PublishResult publish_result = PublishResult::Accepted;
    bool stopped = false;

private:
    Listener* listener_ = nullptr;
    uint64_t generation_ = 0;
};

Config valid_config()
{
    return {"broker.local", 1883, "user", "secret", "controller", "status", "offline", {1, 60}, 2, 2};
}

PublishRequest valid_request()
{
    return {"status", "online", true, 1};
}

void expect(bool condition)
{
    if (!condition) std::abort();
}

void rejects_invalid_strings()
{
    const auto expected = StartResult::Invalid;
    FakePort port;
    Client client(port);

    auto config = valid_config();
    config.host.clear();
    expect(client.start(config) == expected);
    config = valid_config();
    config.host.assign(256, 'a');
    expect(client.start(config) == expected);
    config = valid_config();
    config.host = "\xc3\x28";
    expect(client.start(config) == expected);
    config = valid_config();
    config.client_id = std::string("bad\0id", 6);
    expect(client.start(config) == expected);
    config = valid_config();
    config.client_id = "\xc3\x28";
    expect(client.start(config) == expected);
    config = valid_config();
    config.lwt_topic = "\xc3\x28";
    expect(client.start(config) == expected);
    config = valid_config();
    config.lwt_payload = std::string("bad\0payload", 11);
    expect(client.start(config) == expected);

    expect(client.start(valid_config()) == StartResult::Accepted);
    auto request = valid_request();
    request.topic.clear();
    expect(client.publish(request) == PublishResult::Invalid);
    request = valid_request();
    request.topic = "devices/#";
    expect(client.publish(request) == PublishResult::Invalid);
    request = valid_request();
    request.topic = "\xc3\x28";
    expect(client.publish(request) == PublishResult::Invalid);
    request = valid_request();
    request.payload.clear();
    expect(client.publish(request) == PublishResult::Invalid);
    request = valid_request();
    request.payload = "\xc3\x28";
    expect(client.publish(request) == PublishResult::Invalid);
    request = valid_request();
    request.payload = std::string("on\0line", 7);
    expect(client.publish(request) == PublishResult::Invalid);
}

void reports_port_outcomes_and_diagnostics()
{
    FakePort port;
    Client client(port);
    expect(client.publish(valid_request()) == PublishResult::Stopped);
    expect(client.start(valid_config()) == StartResult::Accepted);
    expect(client.publish(valid_request()) == PublishResult::Accepted);
    auto non_retained = valid_request();
    non_retained.retain = false;
    expect(client.publish(non_retained) == PublishResult::Accepted);

    port.publish_result = PublishResult::QueueFull;
    expect(client.publish(valid_request()) == PublishResult::QueueFull);
    port.connected();
    port.failed(Error::ClientRejected);

    const Diagnostics diagnostics = client.diagnostics();
    expect(diagnostics.configured);
    expect(diagnostics.connected);
    expect(diagnostics.last_error == Error::ClientRejected);
    expect(diagnostics.reconnect_count == 0);
    expect(diagnostics.delivery_errors == 2);

    client.stop();
    expect(port.stopped);
    expect(client.publish(valid_request()) == PublishResult::Stopped);
}
}

int main()
{
    rejects_invalid_strings();
    reports_port_outcomes_and_diagnostics();
}
