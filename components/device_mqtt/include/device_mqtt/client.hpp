#pragma once

#include <device_mqtt/types.hpp>
#include <device_mqtt/esp_mqtt_sdk.hpp>

#include <cstdint>
#include <atomic>
#include <array>
#include <mutex>
#include <utility>
#include <vector>

namespace device_mqtt {
class WorkerWaker {
public:
    virtual ~WorkerWaker() = default;
    virtual void wake() = 0;
    virtual void after_notice_extraction() {}
    virtual void after_notice_validation() {}
};

class MqttPort {
public:
    class Listener {
    public:
        virtual ~Listener() = default;
        virtual void on_connected() = 0;
        virtual void on_disconnected() = 0;
        virtual void on_error(Error error) = 0;
        virtual void on_published(int message_id) = 0;
        virtual void on_deleted(int message_id) = 0;
    };

    virtual ~MqttPort() = default;
    virtual StartResult start(const Config& config, Listener& listener) = 0;
    virtual EnqueueResult enqueue(const PublishRequest& request) = 0;
};

class Client final : private MqttPort::Listener {
public:
    explicit Client(MqttPort& port);
    Client(MqttPort& port, WorkerWaker& worker);
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    StartResult start(const Config& config);
    StartResult restart(const Config& config);
    PublishResult publish(const PublishRequest& request);
    Completion consume_completion(uint32_t correlation);
    void release_completion(uint32_t correlation);
    // Вызывается единственной задачей-владельцем MQTT-клиента.
    void poll(uint64_t now_ms);
    // Вызывается только выделенной задачей-владельцем MQTT-порта.
    void run(uint64_t now_ms);
    Diagnostics diagnostics() const;

private:
    enum class NoticeType { Connected, Disconnected, Error, Published, Deleted };
    struct Notice {
        NoticeType type;
        Error error = Error::None;
        int message_id = 0;
    };
    struct Inflight {
        int message_id;
        uint64_t started_at;
        uint32_t correlation;
    };

    static bool valid(const Config& config);
    static bool valid(const PublishRequest& request);
    static bool valid_utf8(const std::string& value);
    static bool valid_string(const std::string& value, size_t maximum, bool empty_allowed = false);
    static bool valid_topic(const std::string& value);
    void add_notice(Notice notice);
    void wake_worker();
    bool reserve_completion(uint32_t correlation);
    void set_completion(uint32_t correlation, Completion completion);
    void on_connected() override;
    void on_disconnected() override;
    void on_error(Error error) override;
    void on_published(int message_id) override;
    void on_deleted(int message_id) override;

    MqttPort& port_;
    WorkerWaker* worker_ = nullptr;
    mutable std::mutex mutex_;
    Diagnostics diagnostics_;
    Config config_{};
    std::vector<PublishRequest> requests_;
    std::array<Notice, 16> notices_{};
    size_t notice_count_ = 0;
    std::vector<Inflight> inflight_;
    std::array<std::pair<uint32_t, Completion>, 16> completions_{};
    bool start_attempted_ = false;
    bool start_pending_ = false;
    bool started_ = false;
    bool connection_seen_ = false;
    std::atomic<bool> notice_overflow_{false};
    std::atomic<uint64_t> notice_epoch_{0};
    std::atomic<uint64_t> connection_generation_{0};
    std::atomic<int> latest_connection_{0};
};

// Вызов выполняется из контекста ESP-MQTT; данные события действуют только в нём.
class EspMqttEventTap {
public:
    virtual ~EspMqttEventTap() = default;
    virtual void on_mqtt_event(int32_t event_id, const esp_mqtt_event_t* event) = 0;
};

class EspMqttPort final : public MqttPort {
public:
    enum class DiagnosticRole { Generic, Weather, Screen, Shared };
    struct State;
    EspMqttPort();
    explicit EspMqttPort(EspMqttSdk& sdk);
    ~EspMqttPort() override;
    EspMqttPort(const EspMqttPort&) = delete;
    EspMqttPort& operator=(const EspMqttPort&) = delete;

    // Устанавливается только до start; обработчик живёт до аппаратной перезагрузки.
    bool set_event_tap(EspMqttEventTap* tap);
    bool set_diagnostic_role(DiagnosticRole role);
    StartResult start(const Config& config, Listener& listener) override;
    EnqueueResult enqueue(const PublishRequest& request) override;

private:
    State* state_;
};

class EspMqttWorker final : public WorkerWaker {
public:
    struct State;
    EspMqttWorker();
    ~EspMqttWorker() override;
    EspMqttWorker(const EspMqttWorker&) = delete;
    EspMqttWorker& operator=(const EspMqttWorker&) = delete;
    bool start(Client& client);
    void wake() override;

private:
    State* state_;
};
}
