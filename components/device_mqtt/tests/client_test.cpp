#include <device_mqtt/client.hpp>

#include "fake_mqtt_port.hpp"

#include <cstdlib>
#include <string>

namespace {
using namespace device_mqtt;

void expect(bool condition)
{
    if (!condition) std::abort();
}

Config config()
{
    return {"broker.local", 1883, "user", "secret", "controller", "availability", "offline", 2, 2, 1, 256};
}

PublishRequest request()
{
    return {"availability", "online", true, 1};
}

void rejects_invalid_input_without_exposing_credentials()
{
    test::FakeMqttPort port;
    Client client(port);
    auto invalid = config();
    invalid.host.clear();
    expect(client.start(invalid) == StartResult::Invalid);
    expect(port.start_calls == 0);
    expect(client.publish(request()) == PublishResult::Stopped);

    auto invalid_request = request();
    invalid_request.topic = "availability/#";
    expect(client.publish(invalid_request) == PublishResult::Invalid);
    expect(client.diagnostics().last_error == Error::None);
}

void rejects_malformed_utf8_wildcards_and_non_qos_one_messages()
{
    for (const auto& value : {std::string("\xc2"), std::string("\xc0\x80"), std::string("\xe0\x80\x80"), std::string("\xed\xa0\x80"), std::string("\xf4\x90\x80\x80")}) {
        test::FakeMqttPort port;
        Client client(port);
        auto invalid = config();
        invalid.password = value;
        expect(client.start(invalid) == StartResult::Invalid);
        expect(port.start_calls == 0);
    }

    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    auto invalid = request();
    invalid.topic = "event/+";
    expect(client.publish(invalid) == PublishResult::Invalid);
    invalid = request();
    invalid.qos = 0;
    expect(client.publish(invalid) == PublishResult::Invalid);
    expect(port.enqueue_calls == 0);
}

void starts_once_and_forwards_tcp_outbox_and_lwt()
{
    test::FakeMqttPort port;
    test::FakeWorkerWaker worker;
    Client client(port, worker);
    const auto configured = config();
    expect(client.start(configured) == StartResult::Accepted);
    expect(port.start_calls == 0);
    expect(worker.wake_calls == 1);
    client.run(100);
    const auto native = esp_config(configured);
    expect(port.start_calls == 1);
    expect(native.transport == Transport::Tcp);
    expect(native.outbox_capacity_bytes == 256);
    expect(native.lwt_topic == "availability");
    expect(native.lwt_payload == "offline");
    expect(native.auto_reconnect && native.report_deleted_messages);
}

void public_publish_wakes_sole_owner_worker_and_never_calls_port()
{
    test::FakeMqttPort port;
    test::FakeWorkerWaker worker;
    Client client(port, worker);
    client.start(config());
    expect(client.publish(request()) == PublishResult::Accepted);
    expect(port.start_calls == 0 && port.enqueue_calls == 0);
    expect(worker.wake_calls == 2);
    client.run(100);
    expect(port.start_calls == 1 && port.enqueue_calls == 1);
}

void callback_queue_pressure_coalesces_latest_connection_state_without_deadlock()
{
    test::FakeMqttPort port;
    test::FakeWorkerWaker worker;
    Client client(port, worker);
    client.start(config());
    client.run(1);
    port.callback_during_enqueue = true;
    expect(client.publish(request()) == PublishResult::Accepted);
    std::thread worker_thread([&] { client.run(2); });
    std::thread producer([&] { expect(client.publish(request()) == PublishResult::Accepted); });
    worker_thread.join();
    producer.join();
    for (int id = 1; id <= 17; ++id) port.published(id);
    port.disconnected();
    client.run(3);
    expect(!client.diagnostics().connected);
    expect(port.start_calls == 1);
}

void retains_a_synchronous_connection_notice()
{
    test::FakeMqttPort port;
    port.connect_during_start = true;
    Client client(port);
    expect(client.start(config()) == StartResult::Accepted);
    client.poll(100);
    expect(client.diagnostics().connected);
}

void rejects_second_start_and_restart_without_lifecycle_calls()
{
    test::FakeMqttPort port;
    Client client(port);
    expect(client.start(config()) == StartResult::Accepted);
    expect(client.start(config()) == StartResult::Rejected);
    expect(client.restart(config()) == StartResult::Rejected);
    client.run(100);
    expect(port.start_calls == 1);
}

void rejects_absent_broker_without_wrapper_retry()
{
    test::FakeMqttPort port;
    port.start_result = StartResult::Rejected;
    Client client(port);
    expect(client.start(config()) == StartResult::Accepted);
    expect(client.start(config()) == StartResult::Rejected);
    client.run(100);
    expect(port.start_calls == 1);
}

void rejects_synchronous_notice_when_start_fails()
{
    test::FakeMqttPort port;
    port.connect_during_start = true;
    port.start_result = StartResult::Rejected;
    Client client(port);
    expect(client.start(config()) == StartResult::Accepted);
    client.poll(100);
    expect(!client.diagnostics().connected);
}

void records_broker_refusal_without_credentials()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.run(99);
    port.failed(Error::BrokerRejected);
    client.poll(100);
    const auto diagnostics = client.diagnostics();
    expect(diagnostics.last_error == Error::BrokerRejected);
    expect(diagnostics.delivery_errors == 1);
    expect(port.start_calls == 1);
}

void disconnect_uses_native_reconnect_without_lifecycle_calls()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.run(99);
    port.connected();
    client.poll(100);
    port.disconnected();
    client.poll(101);
    const auto diagnostics = client.diagnostics();
    expect(!diagnostics.connected);
    expect(diagnostics.last_error == Error::ConnectionLost);
    expect(diagnostics.reconnect_count == 1);
    expect(port.start_calls == 1);
}

void callback_overflow_is_diagnosed_without_recreating_client()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.publish(request());
    client.poll(99);
    for (int id = 7; id <= 23; ++id) port.published(id);
    client.poll(100);
    const auto diagnostics = client.diagnostics();
    expect(diagnostics.notice_overflows == 1);
    expect(diagnostics.last_error == Error::NoticeOverflow);
    expect(diagnostics.delivered == 0);
    expect(port.start_calls == 1);
}

void tracks_connect_puback_deletion_and_timeout_without_restart()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.run(99);
    port.connected();
    client.poll(100);
    expect(client.diagnostics().connected);

    expect(client.publish(request()) == PublishResult::Accepted);
    client.poll(101);
    port.published(7);
    port.published(7);
    client.poll(102);
    expect(client.diagnostics().delivered == 1);

    expect(client.publish(request()) == PublishResult::Accepted);
    client.poll(103);
    port.deleted(8);
    port.deleted(8);
    client.poll(104);
    expect(client.diagnostics().dropped == 1);
    expect(client.diagnostics().last_error == Error::OutboxDeleted);

    expect(client.publish(request()) == PublishResult::Accepted);
    client.poll(105);
    client.poll(1105);
    expect(client.diagnostics().dropped == 2);
    expect(client.diagnostics().last_error == Error::InflightTimeout);
    expect(port.start_calls == 1);
}

void bounds_request_queue_and_native_outbox_rejection()
{
    test::FakeMqttPort port;
    Client client(port);
    auto limited = config();
    limited.queue_capacity = 1;
    client.start(limited);
    expect(client.publish(request()) == PublishResult::Accepted);
    expect(client.publish(request()) == PublishResult::QueueFull);
    client.poll(100);
    port.enqueue_result = {PublishResult::QueueFull, 0};
    expect(client.publish(request()) == PublishResult::Accepted);
    client.poll(101);
    const auto diagnostics = client.diagnostics();
    expect(diagnostics.delivery_errors == 2);
    expect(diagnostics.dropped == 2);
    expect(port.start_calls == 1);
}
}

int main()
{
    rejects_invalid_input_without_exposing_credentials();
    rejects_malformed_utf8_wildcards_and_non_qos_one_messages();
    starts_once_and_forwards_tcp_outbox_and_lwt();
    public_publish_wakes_sole_owner_worker_and_never_calls_port();
    callback_queue_pressure_coalesces_latest_connection_state_without_deadlock();
    retains_a_synchronous_connection_notice();
    rejects_second_start_and_restart_without_lifecycle_calls();
    rejects_absent_broker_without_wrapper_retry();
    rejects_synchronous_notice_when_start_fails();
    records_broker_refusal_without_credentials();
    disconnect_uses_native_reconnect_without_lifecycle_calls();
    callback_overflow_is_diagnosed_without_recreating_client();
    tracks_connect_puback_deletion_and_timeout_without_restart();
    bounds_request_queue_and_native_outbox_rejection();
}
