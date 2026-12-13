#include <device_mqtt/client.hpp>

#include "fake_mqtt_port.hpp"

#include <cstdlib>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <string>

namespace {
using namespace device_mqtt;

void expect(bool condition)
{
    if (!condition) std::abort();
}

class CapturingEspMqttSdk final : public EspMqttSdk {
public:
    esp_mqtt_client_handle_t init(const esp_mqtt_client_config_t& config) override
    {
        transport = config.broker.address.transport;
        certificate = config.broker.verification.certificate;
        skip_name_check = config.broker.verification.skip_cert_common_name_check;
        auto_reconnect = !config.network.disable_auto_reconnect;
        outbox_limit = config.outbox.limit;
        lwt_qos = config.session.last_will.qos;
        lwt_retain = config.session.last_will.retain;
        lwt_topic = config.session.last_will.topic;
        lwt_payload = config.session.last_will.msg;
        return reinterpret_cast<void*>(1);
    }
    esp_err_t register_event(esp_mqtt_client_handle_t, esp_mqtt_event_id_t event, EspMqttEventHandler value, void* context) override
    { registered_event = event; handler = value; handler_context = context; return ESP_OK; }
    esp_err_t unregister_event(esp_mqtt_client_handle_t, esp_mqtt_event_id_t, EspMqttEventHandler) override { return ESP_OK; }
    esp_err_t start(esp_mqtt_client_handle_t) override { return ESP_OK; }
    esp_err_t destroy(esp_mqtt_client_handle_t) override { return ESP_OK; }
    int enqueue(esp_mqtt_client_handle_t, const char*, const char*, int, int, int, bool) override { return 1; }
    void deleted(int message_id)
    {
        esp_mqtt_event_t event{};
        event.msg_id = message_id;
        handler(handler_context, nullptr, MQTT_EVENT_DELETED, &event);
    }

    int transport = 0;
    const char* certificate = nullptr;
    bool skip_name_check = true;
    bool auto_reconnect = false;
    size_t outbox_limit = 0;
    int lwt_qos = 0;
    bool lwt_retain = false;
    std::string lwt_topic;
    std::string lwt_payload;
    esp_mqtt_event_id_t registered_event = 0;
    EspMqttEventHandler handler = nullptr;
    void* handler_context = nullptr;
};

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

void tls_requires_a_trust_anchor()
{
    test::FakeMqttPort port;
    Client client(port);
    auto settings = config();
    settings.transport = Transport::Tls;
    expect(client.start(settings) == StartResult::Invalid);
    settings.ca_certificate = std::string("invalid\0pem", 11);
    expect(client.start(settings) == StartResult::Invalid);
    settings.ca_certificate = "-----BEGIN CERTIFICATE-----\ntest\n-----END CERTIFICATE-----\n";
    expect(client.start(settings) == StartResult::Accepted);
}

void tls_port_owns_the_certificate_and_checks_the_hostname()
{
    CapturingEspMqttSdk sdk;
    EspMqttPort port(sdk);
    class Listener final : public MqttPort::Listener {
    public:
        void on_connected() override {}
        void on_disconnected() override {}
        void on_error(Error) override {}
        void on_published(int) override {}
        void on_deleted(int) override {}
    } listener;
    auto invalid = config();
    invalid.transport = Transport::Tls;
    expect(port.start(invalid, listener) == StartResult::Rejected);
    {
        auto settings = config();
        settings.transport = Transport::Tls;
        settings.ca_certificate = std::string(512, 'x');
        expect(port.start(settings, listener) == StartResult::Accepted);
    }
    expect(sdk.transport == MQTT_TRANSPORT_OVER_SSL);
    expect(sdk.certificate && std::string(sdk.certificate) == std::string(512, 'x'));
    expect(!sdk.skip_name_check);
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
    expect(port.start_calls == 1);
}

void esp_port_passes_the_exact_native_tcp_reconnect_lwt_and_outbox_configuration()
{
    CapturingEspMqttSdk sdk;
    EspMqttPort port(sdk);
    class Tap final : public EspMqttEventTap {
    public:
        void on_mqtt_event(int32_t id, const esp_mqtt_event_t* event) override
        { last_id = id; last_message_id = event ? event->msg_id : 0; ++calls; }
        int32_t last_id = 0;
        int last_message_id = 0;
        unsigned calls = 0;
    } tap;
    expect(port.set_event_tap(&tap));
    class Listener final : public MqttPort::Listener {
    public:
        void on_connected() override {}
        void on_disconnected() override {}
        void on_error(Error) override {}
        void on_published(int) override {}
        void on_deleted(int) override { ++deleted_calls; }
        int deleted_calls = 0;
    } local_listener;
    expect(port.start(config(), local_listener) == StartResult::Accepted);
    expect(sdk.transport == MQTT_TRANSPORT_OVER_TCP);
    expect(sdk.auto_reconnect);
    expect(sdk.outbox_limit == 256);
    expect(sdk.lwt_qos == 1 && sdk.lwt_retain);
    expect(sdk.lwt_topic == "availability" && sdk.lwt_payload == "offline");
    expect(sdk.registered_event == MQTT_EVENT_ANY);
    expect(!port.set_event_tap(nullptr));
    sdk.deleted(42);
    expect(local_listener.deleted_calls == 1);
    expect(tap.calls == 1 && tap.last_id == MQTT_EVENT_DELETED && tap.last_message_id == 42);
}

void discards_an_extracted_puback_when_callback_overflow_follows_validation()
{
    test::FakeMqttPort port;
    test::FakeWorkerWaker worker;
    Client client(port, worker);
    client.start(config());
    client.run(1);
    port.connected();
    client.run(2);
    client.publish(request());
    client.publish(request());
    client.run(3);
    port.published(7);
    std::mutex barrier_mutex;
    std::condition_variable barrier;
    bool validation_reached = false;
    bool callback_complete = false;
    worker.after_validation = [&] {
        std::unique_lock<std::mutex> lock(barrier_mutex);
        validation_reached = true;
        barrier.notify_all();
        barrier.wait(lock, [&] { return callback_complete; });
    };
    std::thread callback([&] {
        std::unique_lock<std::mutex> lock(barrier_mutex);
        barrier.wait(lock, [&] { return validation_reached; });
        lock.unlock();
        port.published(8);
        lock.lock();
        callback_complete = true;
        barrier.notify_all();
    });
    client.run(4);
    callback.join();
    expect(client.diagnostics().notice_overflows == 1);
    expect(client.diagnostics().delivered == 0);
    client.run(5);
    expect(client.diagnostics().delivered == 0);
}

void worker_owns_native_lock_while_disconnected_publications_wait_for_native_reconnect()
{
    test::NativeLockPort port;
    test::FakeWorkerWaker worker;
    Client client(port, worker);
    auto limited = config();
    limited.queue_capacity = 1;
    client.start(limited);
    client.run(1);
    port.disconnected();
    client.run(2);
    expect(client.publish(request()) == PublishResult::Accepted);
    client.run(3);
    expect(port.enqueue_calls == 0);
    expect(client.publish(request()) == PublishResult::QueueFull);
    port.connected();
    std::thread owner([&] { client.run(4); });
    port.wait_for_worker();
    expect(client.publish(request()) == PublishResult::Accepted);
    auto publisher = std::async(std::launch::async, [&] { return client.publish(request()); });
    expect(publisher.wait_for(std::chrono::milliseconds(100)) == std::future_status::ready);
    expect(publisher.get() == PublishResult::QueueFull);
    port.release();
    owner.join();
    expect(port.enqueue_calls == 1);
    expect(port.start_calls == 1);
    expect(client.diagnostics().reconnect_count == 1);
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

void counts_each_connected_callback_even_when_the_latest_state_is_connected()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.run(99);
    port.connected();
    client.poll(100);
    const auto generation = client.diagnostics().connection_generation;
    port.disconnected();
    port.connected();
    client.poll(101);
    expect(client.diagnostics().connection_generation == generation + 1);
}

void tracks_each_publication_completion_by_its_correlation()
{
    test::FakeMqttPort port;
    Client client(port);
    client.start(config());
    client.run(99);
    port.connected();
    client.poll(100);
    auto availability = request();
    availability.correlation = 31;
    auto state = request();
    state.correlation = 32;
    expect(client.publish(availability) == PublishResult::Accepted);
    expect(client.publish(state) == PublishResult::Accepted);
    client.poll(101);
    port.published(7);
    client.poll(102);
    expect(client.consume_completion(31) == Completion::Delivered);
    expect(client.consume_completion(32) == Completion::Pending);
    port.deleted(8);
    client.poll(103);
    expect(client.consume_completion(32) == Completion::Dropped);
    expect(client.consume_completion(32) == Completion::Unknown);
}

void applies_backpressure_until_a_tracked_completion_is_released()
{
    test::FakeMqttPort port;
    Client client(port);
    auto configured = config();
    configured.queue_capacity = 32;
    client.start(configured);
    for (uint32_t correlation = 1; correlation <= 16; ++correlation) {
        auto tracked = request();
        tracked.correlation = correlation;
        expect(client.publish(tracked) == PublishResult::Accepted);
    }
    auto blocked = request();
    blocked.correlation = 17;
    expect(client.publish(blocked) == PublishResult::TrackingFull);
    client.release_completion(1);
    expect(client.publish(blocked) == PublishResult::Accepted);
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
    tls_requires_a_trust_anchor();
    tls_port_owns_the_certificate_and_checks_the_hostname();
    rejects_malformed_utf8_wildcards_and_non_qos_one_messages();
    starts_once_and_forwards_tcp_outbox_and_lwt();
    esp_port_passes_the_exact_native_tcp_reconnect_lwt_and_outbox_configuration();
    public_publish_wakes_sole_owner_worker_and_never_calls_port();
    callback_queue_pressure_coalesces_latest_connection_state_without_deadlock();
    discards_an_extracted_puback_when_callback_overflow_follows_validation();
    worker_owns_native_lock_while_disconnected_publications_wait_for_native_reconnect();
    retains_a_synchronous_connection_notice();
    rejects_second_start_and_restart_without_lifecycle_calls();
    rejects_absent_broker_without_wrapper_retry();
    rejects_synchronous_notice_when_start_fails();
    records_broker_refusal_without_credentials();
    disconnect_uses_native_reconnect_without_lifecycle_calls();
    counts_each_connected_callback_even_when_the_latest_state_is_connected();
    tracks_each_publication_completion_by_its_correlation();
    applies_backpressure_until_a_tracked_completion_is_released();
    callback_overflow_is_diagnosed_without_recreating_client();
    tracks_connect_puback_deletion_and_timeout_without_restart();
    bounds_request_queue_and_native_outbox_rejection();
}
