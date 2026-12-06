#pragma once

#include <device_mqtt/client.hpp>

#include <vector>
#include <atomic>
#include <thread>

namespace device_mqtt::test {
class FakeWorkerWaker final : public WorkerWaker {
public:
    void wake() override { ++wake_calls; }
    std::atomic<uint32_t> wake_calls{0};
};

class FakeMqttPort final : public MqttPort {
public:
    StartResult start(const Config& config, Listener& listener) override
    {
        last_config = config;
        listener_ = &listener;
        ++start_calls;
        if (connect_during_start) listener_->on_connected();
        return start_result;
    }

    EnqueueResult enqueue(const PublishRequest& request) override
    {
        if (callback_during_enqueue) listener_->on_connected();
        requests.push_back(request);
        ++enqueue_calls;
        if (enqueue_result.result != PublishResult::Accepted) return enqueue_result;
        return {PublishResult::Accepted, next_message_id++};
    }

    void connected() const { listener_->on_connected(); }
    void disconnected() const { listener_->on_disconnected(); }
    void failed(Error error) const { listener_->on_error(error); }
    void published(int message_id) const { listener_->on_published(message_id); }
    void deleted(int message_id) const { listener_->on_deleted(message_id); }

    StartResult start_result = StartResult::Accepted;
    EnqueueResult enqueue_result = {PublishResult::Accepted, 0};
    int next_message_id = 7;
    bool connect_during_start = false;
    bool callback_during_enqueue = false;
    uint32_t start_calls = 0;
    uint32_t enqueue_calls = 0;
    Config last_config{};
    std::vector<PublishRequest> requests;

private:
    Listener* listener_ = nullptr;
};
}
