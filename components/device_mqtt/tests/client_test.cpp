#include <device_mqtt/client.hpp>

#include <cstdlib>
#include <cstdint>
#include <string>
#include <vector>

namespace {
using namespace device_mqtt;

class FakePort final : public MqttPort {
public:
    StartResult start(const Config&, Listener& listener, uint64_t generation) override
    {
        ++start_calls;
        listener_ = &listener;
        generation_ = generation;
        if (connect_during_start) listener_->on_connected(generation_);
        return start_result;
    }

    void stop() override { ++stop_calls; }

    PublishResult enqueue(const PublishRequest&) override
    {
        ++enqueue_calls;
        return publish_result;
    }

    void connected() const { listener_->on_connected(generation_); }
    void failed(Error error) const { listener_->on_error(generation_, error); }

    StartResult start_result = StartResult::Accepted;
    PublishResult publish_result = PublishResult::Accepted;
    bool connect_during_start = false;
    uint32_t start_calls = 0;
    uint32_t stop_calls = 0;
    uint32_t enqueue_calls = 0;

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

std::vector<std::string> invalid_strings()
{
    return {
        "",
        std::string("a\0b", 3),
        "\xc2",
        "\xc0\x80",
        "\xc3\x28",
        "\xe0\x9f\x80",
        "\xed\xa0\x80",
        "\xf0\x8f\xbf\xbf",
        "\xf4\x90\x80\x80",
    };
}

void validates_configuration_strings()
{
    struct Field {
        std::string Config::*member;
        size_t maximum;
    };
    const Field fields[] = {
        {&Config::host, 255},
        {&Config::client_id, 128},
        {&Config::lwt_topic, 256},
        {&Config::lwt_payload, 1024},
    };

    for (const auto& field : fields) {
        for (const auto& value : invalid_strings()) {
            FakePort port;
            Client client(port);
            auto config = valid_config();
            config.*field.member = value;
            expect(client.start(config) == StartResult::Invalid);
            expect(port.start_calls == 0);
        }

        FakePort port;
        Client client(port);
        auto config = valid_config();
        config.*field.member = std::string(field.maximum, 'a');
        expect(client.start(config) == StartResult::Accepted);
        expect(port.start_calls == 1);

        FakePort multibyte_port;
        Client multibyte_client(multibyte_port);
        config = valid_config();
        config.*field.member = "\xc3\xa9";
        expect(multibyte_client.start(config) == StartResult::Accepted);
        expect(multibyte_port.start_calls == 1);

        FakePort overlong_port;
        Client overlong_client(overlong_port);
        config = valid_config();
        config.*field.member = std::string(field.maximum + 1, 'a');
        expect(overlong_client.start(config) == StartResult::Invalid);
        expect(overlong_port.start_calls == 0);
    }
}

void validates_credential_strings()
{
    struct Field {
        std::string Config::*member;
        size_t maximum;
    };
    const Field fields[] = {
        {&Config::username, 128},
        {&Config::password, 256},
    };

    for (const auto& field : fields) {
        for (const auto& value : invalid_strings()) {
            if (value.empty()) continue;
            FakePort port;
            Client client(port);
            auto config = valid_config();
            config.*field.member = value;
            expect(client.start(config) == StartResult::Invalid);
            expect(port.start_calls == 0);
        }

        for (const auto& value : {std::string(), std::string(field.maximum, 'a'), std::string("\xc3\xa9")}) {
            FakePort port;
            Client client(port);
            auto config = valid_config();
            config.*field.member = value;
            expect(client.start(config) == StartResult::Accepted);
            expect(port.start_calls == 1);
        }

        FakePort overlong_port;
        Client overlong_client(overlong_port);
        auto config = valid_config();
        config.*field.member = std::string(field.maximum + 1, 'a');
        expect(overlong_client.start(config) == StartResult::Invalid);
        expect(overlong_port.start_calls == 0);
    }
}

void rejects_invalid_lwt_topics_before_starting_port()
{
    for (const char* topic : {"status/#", "status/+"}) {
        FakePort port;
        Client client(port);
        auto config = valid_config();
        config.lwt_topic = topic;
        expect(client.start(config) == StartResult::Invalid);
        expect(port.start_calls == 0);
    }
}

void validates_publish_requests_before_enqueuing()
{
    struct Field {
        std::string PublishRequest::*member;
        size_t maximum;
    };
    const Field fields[] = {
        {&PublishRequest::topic, 256},
        {&PublishRequest::payload, 1024},
    };

    FakePort port;
    Client client(port);
    expect(client.start(valid_config()) == StartResult::Accepted);

    for (const auto& field : fields) {
        for (const auto& value : invalid_strings()) {
            auto request = valid_request();
            request.*field.member = value;
            const auto enqueue_calls = port.enqueue_calls;
            expect(client.publish(request) == PublishResult::Invalid);
            expect(port.enqueue_calls == enqueue_calls);
        }

        auto request = valid_request();
        request.*field.member = std::string(field.maximum, 'a');
        expect(client.publish(request) == PublishResult::Accepted);

        request = valid_request();
        request.*field.member = "\xc3\xa9";
        expect(client.publish(request) == PublishResult::Accepted);

        request = valid_request();
        request.*field.member = std::string(field.maximum + 1, 'a');
        const auto enqueue_calls = port.enqueue_calls;
        expect(client.publish(request) == PublishResult::Invalid);
        expect(port.enqueue_calls == enqueue_calls);
    }

    for (const char* topic : {"status/#", "status/+"}) {
        auto request = valid_request();
        request.topic = topic;
        const auto enqueue_calls = port.enqueue_calls;
        expect(client.publish(request) == PublishResult::Invalid);
        expect(port.enqueue_calls == enqueue_calls);
    }

    for (uint8_t qos : {static_cast<uint8_t>(0), static_cast<uint8_t>(2)}) {
        auto request = valid_request();
        request.qos = qos;
        const auto enqueue_calls = port.enqueue_calls;
        expect(client.publish(request) == PublishResult::Invalid);
        expect(port.enqueue_calls == enqueue_calls);
    }

    auto non_retained = valid_request();
    non_retained.retain = false;
    expect(client.publish(non_retained) == PublishResult::Accepted);
    expect(port.enqueue_calls == 5);
}

void preserves_synchronous_connection_and_clears_rejected_replacement()
{
    FakePort port;
    port.connect_during_start = true;
    Client client(port);

    expect(client.start(valid_config()) == StartResult::Accepted);
    expect(client.diagnostics().connected);

    port.start_result = StartResult::Rejected;
    expect(client.start(valid_config()) == StartResult::Rejected);
    const Diagnostics diagnostics = client.diagnostics();
    expect(!diagnostics.connected);
    expect(diagnostics.last_error == Error::ClientRejected);
    expect(port.stop_calls == 1);
}

void reports_port_outcomes_and_diagnostics()
{
    FakePort port;
    Client client(port);
    expect(client.publish(valid_request()) == PublishResult::Stopped);
    expect(client.start(valid_config()) == StartResult::Accepted);
    expect(client.publish(valid_request()) == PublishResult::Accepted);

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
    expect(port.stop_calls == 1);
    expect(client.publish(valid_request()) == PublishResult::Stopped);
}
}

int main()
{
    validates_configuration_strings();
    validates_credential_strings();
    rejects_invalid_lwt_topics_before_starting_port();
    validates_publish_requests_before_enqueuing();
    preserves_synchronous_connection_and_clears_rejected_replacement();
    reports_port_outcomes_and_diagnostics();
}
