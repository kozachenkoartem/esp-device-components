#pragma once

#include <device_mqtt/types.hpp>

#include <cstdint>
#include <mutex>
#include <utility>
#include <vector>

namespace device_mqtt {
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
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;

    StartResult start(const Config& config);
    StartResult restart(const Config& config);
    PublishResult publish(const PublishRequest& request);
    // Вызывается единственной задачей-владельцем MQTT-клиента.
    void poll(uint64_t now_ms);
    Diagnostics diagnostics() const;

private:
    enum class NoticeType { Connected, Disconnected, Error, Published, Deleted };
    struct Notice {
        NoticeType type;
        Error error = Error::None;
        int message_id = 0;
    };

    static bool valid(const Config& config);
    static bool valid(const PublishRequest& request);
    static bool valid_utf8(const std::string& value);
    static bool valid_string(const std::string& value, size_t maximum, bool empty_allowed = false);
    static bool valid_topic(const std::string& value);
    void add_notice(Notice notice);
    void record_drop(Error error);
    void on_connected() override;
    void on_disconnected() override;
    void on_error(Error error) override;
    void on_published(int message_id) override;
    void on_deleted(int message_id) override;

    MqttPort& port_;
    mutable std::mutex mutex_;
    mutable std::mutex diagnostics_mutex_;
    Diagnostics diagnostics_;
    Config config_{};
    std::vector<PublishRequest> requests_;
    std::vector<Notice> notices_;
    std::vector<std::pair<int, uint64_t>> inflight_;
    bool start_attempted_ = false;
    bool started_ = false;
    bool notice_overflow_ = false;
};

class EspMqttPort final : public MqttPort {
public:
    struct State;
    EspMqttPort();
    ~EspMqttPort() override;
    EspMqttPort(const EspMqttPort&) = delete;
    EspMqttPort& operator=(const EspMqttPort&) = delete;

    StartResult start(const Config& config, Listener& listener) override;
    EnqueueResult enqueue(const PublishRequest& request) override;

private:
    State* state_;
};
}
