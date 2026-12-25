#include <device_mqtt/client.hpp>

#include <algorithm>

namespace device_mqtt {
namespace {
class NullWorkerWaker final : public WorkerWaker {
public:
    void wake() override {}
};
NullWorkerWaker kNullWorkerWaker;
}

Client::Client(MqttPort& port) : Client(port, kNullWorkerWaker) {}
Client::Client(MqttPort& port, WorkerWaker& worker) : port_(port), worker_(&worker) {}

StartResult Client::start(const Config& config)
{
    if (!valid(config)) return StartResult::Invalid;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (start_attempted_) return StartResult::Rejected;
        start_attempted_ = true;
        start_pending_ = true;
        config_ = config;
        diagnostics_.configured = true;
        diagnostics_.last_error = Error::None;
    }
    wake_worker();
    return StartResult::Accepted;
}

StartResult Client::restart(const Config&) { return StartResult::Rejected; }

PublishResult Client::publish(const PublishRequest& request)
{
    if (!valid(request)) return PublishResult::Invalid;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!start_attempted_) return PublishResult::Stopped;
        if (requests_.size() == config_.queue_capacity) {
            ++diagnostics_.delivery_errors;
            ++diagnostics_.dropped;
            diagnostics_.last_error = Error::ClientRejected;
            return PublishResult::QueueFull;
        }
        if (!reserve_completion(request.correlation)) return PublishResult::TrackingFull;
        requests_.push_back(request);
    }
    wake_worker();
    return PublishResult::Accepted;
}

Completion Client::consume_completion(uint32_t correlation)
{
    if (!correlation) return Completion::Unknown;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : completions_) {
        if (entry.first != correlation) continue;
        if (entry.second == Completion::Delivered || entry.second == Completion::Dropped) {
            const auto completion = entry.second;
            entry = {};
            return completion;
        }
        return entry.second;
    }
    return Completion::Unknown;
}

void Client::release_completion(uint32_t correlation)
{
    if (!correlation) return;
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& entry : completions_)
        if (entry.first == correlation) {
            entry = {};
            return;
        }
}

void Client::poll(uint64_t now_ms) { run(now_ms); }

void Client::run(uint64_t now_ms)
{
    bool start = false;
    std::array<Notice, 16> notices{};
    size_t notice_count = 0;
    uint64_t notice_epoch = 0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        start = start_pending_;
        start_pending_ = false;
        notice_count = notice_count_;
        std::copy_n(notices_.begin(), notice_count, notices.begin());
        notice_count_ = 0;
        notice_epoch = notice_epoch_.load();
    }
    worker_->after_notice_extraction();

    if (start) {
        // После принятого start конфигурация неизменна до уничтожения клиента.
        const auto result = port_.start(config_, *this);
        std::lock_guard<std::mutex> lock(mutex_);
        started_ = result == StartResult::Accepted;
        if (!started_) { diagnostics_.last_error = Error::ClientRejected; notice_count_ = 0; latest_connection_ = 0; }
    }

    const auto latest_connection = latest_connection_.exchange(0);
    const bool overflow = notice_overflow_.exchange(false);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto discard_stale_notices = [&] {
            ++diagnostics_.notice_overflows;
            diagnostics_.last_error = Error::NoticeOverflow;
            notice_count = 0;
            notice_count_ = 0;
            notice_overflow_.exchange(false);
        };
        bool stale_notices = overflow || notice_epoch != notice_epoch_.load();
        if (!stale_notices) {
            worker_->after_notice_validation();
            stale_notices = notice_epoch != notice_epoch_.load();
        }
        if (stale_notices) discard_stale_notices();
        if (latest_connection == 1) { connection_seen_ = true; diagnostics_.connected = true; }
        if (latest_connection == 2) { connection_seen_ = true; diagnostics_.connected = false; diagnostics_.last_error = Error::ConnectionLost; ++diagnostics_.reconnect_count; }
        diagnostics_.connection_generation = connection_generation_.load();
        if (!stale_notices) {
            const auto diagnostics = diagnostics_;
            const auto inflight = inflight_;
            const auto completions = completions_;
            for (size_t index = 0; index < notice_count; ++index) {
                const auto& notice = notices[index];
                if (notice.type == NoticeType::Error) { diagnostics_.last_error = notice.error; ++diagnostics_.delivery_errors; }
                if (notice.type == NoticeType::Published || notice.type == NoticeType::Deleted) {
                    const auto it = std::find_if(inflight_.begin(), inflight_.end(), [&](const auto& entry) { return entry.message_id == notice.message_id; });
                    if (it == inflight_.end()) continue;
                    const auto correlation = it->correlation;
                    inflight_.erase(it);
                    if (notice.type == NoticeType::Published) { ++diagnostics_.delivered; set_completion(correlation, Completion::Delivered); }
                    else { ++diagnostics_.delivery_errors; ++diagnostics_.dropped; diagnostics_.last_error = Error::OutboxDeleted; set_completion(correlation, Completion::Dropped); }
                }
            }
            if (notice_epoch != notice_epoch_.load()) {
                diagnostics_ = diagnostics;
                inflight_ = inflight;
                completions_ = completions;
                discard_stale_notices();
            }
        }
    }
    std::vector<PublishRequest> requests;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (started_ && (!connection_seen_ || diagnostics_.connected)) requests.swap(requests_);
    }
    for (const auto& request : requests) {
        bool enqueue = false;
        { std::lock_guard<std::mutex> lock(mutex_); enqueue = started_ && inflight_.size() < config_.inflight_capacity; if (!enqueue) { ++diagnostics_.delivery_errors; ++diagnostics_.dropped; set_completion(request.correlation, Completion::Dropped); } }
        if (!enqueue) continue;
        const auto result = port_.enqueue(request);
        std::lock_guard<std::mutex> lock(mutex_);
        if (result.result == PublishResult::Accepted && result.message_id > 0) inflight_.push_back({result.message_id, now_ms, request.correlation});
        else { ++diagnostics_.delivery_errors; ++diagnostics_.dropped; set_completion(request.correlation, Completion::Dropped); }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = inflight_.begin(); it != inflight_.end();) {
        if (now_ms - it->started_at >= static_cast<uint64_t>(config_.inflight_timeout_seconds) * 1000) {
            set_completion(it->correlation, Completion::Dropped);
            it = inflight_.erase(it); ++diagnostics_.delivery_errors; ++diagnostics_.dropped; diagnostics_.last_error = Error::InflightTimeout;
        } else ++it;
    }
}

Diagnostics Client::diagnostics() const { std::lock_guard<std::mutex> lock(mutex_); return diagnostics_; }
bool Client::valid_utf8(const std::string& value) { for (size_t i = 0; i < value.size();) { const auto c = static_cast<unsigned char>(value[i]); if (c < 0x80) { if (!c) return false; ++i; continue; } const size_t n = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0; if (!n || i + n > value.size()) return false; for (size_t j = 1; j < n; ++j) if ((static_cast<unsigned char>(value[i + j]) & 0xc0) != 0x80) return false; const auto next = static_cast<unsigned char>(value[i + 1]); if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) || (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false; i += n; } return true; }
bool Client::valid_string(const std::string& value, size_t maximum, bool empty_allowed) { return (empty_allowed || !value.empty()) && value.size() <= maximum && valid_utf8(value); }
bool Client::valid_topic(const std::string& value) { return valid_string(value, 256) && value.find_first_of("#+") == std::string::npos; }
bool Client::valid(const Config& c) { return valid_string(c.host,255) && c.port && valid_string(c.username,128,true) && valid_string(c.password,256,true) && valid_string(c.client_id,128) && valid_topic(c.lwt_topic) && valid_string(c.lwt_payload,1024) && c.queue_capacity && c.inflight_capacity && c.inflight_timeout_seconds && c.outbox_capacity_bytes && (c.transport == Transport::Tcp || (c.transport == Transport::Tls && valid_string(c.ca_certificate,8192))); }
bool Client::valid(const PublishRequest& r) { return r.qos == 1 && valid_topic(r.topic) && valid_string(r.payload,1024); }
void Client::add_notice(Notice notice) { if (!mutex_.try_lock()) { notice_epoch_.fetch_add(1); notice_overflow_ = true; wake_worker(); return; } if (notice_count_ == notices_.size()) { ++notice_epoch_; notice_overflow_ = true; notice_count_ = 0; } else notices_[notice_count_++] = notice; mutex_.unlock(); wake_worker(); }
void Client::wake_worker() { worker_->wake(); }
bool Client::reserve_completion(uint32_t correlation)
{
    if (!correlation) return true;
    for (auto& entry : completions_) {
        if (entry.first == correlation) return false;
        if (entry.first == 0) {
            entry = {correlation, Completion::Pending};
            return true;
        }
    }
    return false;
}

void Client::set_completion(uint32_t correlation, Completion completion)
{
    if (!correlation) return;
    for (auto& entry : completions_)
        if (entry.first == correlation) {
            entry.second = completion;
            return;
        }
}
void Client::on_connected() { ++connection_generation_; latest_connection_ = 1; add_notice({NoticeType::Connected}); }
void Client::on_disconnected() { latest_connection_ = 2; add_notice({NoticeType::Disconnected}); }
void Client::on_error(Error e) { add_notice({NoticeType::Error, e}); }
void Client::on_published(int id) { add_notice({NoticeType::Published, Error::None, id}); }
void Client::on_deleted(int id) { add_notice({NoticeType::Deleted, Error::None, id}); }
}
