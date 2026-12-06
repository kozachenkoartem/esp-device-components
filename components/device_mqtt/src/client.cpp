#include <device_mqtt/client.hpp>

#include <algorithm>

namespace device_mqtt {
namespace {
constexpr size_t kNoticeCapacity = 16;
}

Client::Client(MqttPort& port) : port_(port) {}

StartResult Client::start(const Config& config)
{
    if (!valid(config)) return StartResult::Invalid;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (start_attempted_) return StartResult::Rejected;
        start_attempted_ = true;
        config_ = config;
    }
    const auto result = port_.start(config_, *this);
    if (result == StartResult::Accepted) {
        std::lock_guard<std::mutex> lock(mutex_);
        started_ = true;
    } else {
        std::lock_guard<std::mutex> lock(mutex_);
        notices_.clear();
        notice_overflow_ = false;
    }
    std::lock_guard<std::mutex> diagnostics_lock(diagnostics_mutex_);
    if (result == StartResult::Accepted) {
        diagnostics_.configured = true;
        diagnostics_.last_error = Error::None;
    } else {
        diagnostics_.last_error = Error::ClientRejected;
    }
    return result;
}

StartResult Client::restart(const Config&) { return StartResult::Rejected; }

PublishResult Client::publish(const PublishRequest& request)
{
    if (!valid(request)) return PublishResult::Invalid;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_) return PublishResult::Stopped;
    if (requests_.size() == config_.queue_capacity) {
        record_drop(Error::ClientRejected);
        return PublishResult::QueueFull;
    }
    requests_.push_back(request);
    return PublishResult::Accepted;
}

void Client::poll(uint64_t now_ms)
{
    std::vector<Notice> notices;
    bool overflow = false;
    std::vector<PublishRequest> requests;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        notices.swap(notices_);
        overflow = notice_overflow_;
        notice_overflow_ = false;
        requests.swap(requests_);
    }
    if (overflow) notices.clear();

    {
        std::lock_guard<std::mutex> diagnostics_lock(diagnostics_mutex_);
        if (overflow) {
            ++diagnostics_.notice_overflows;
            diagnostics_.last_error = Error::NoticeOverflow;
        }
        for (const auto& notice : notices) {
            switch (notice.type) {
            case NoticeType::Connected: diagnostics_.connected = true; break;
            case NoticeType::Disconnected:
                diagnostics_.connected = false;
                diagnostics_.last_error = Error::ConnectionLost;
                ++diagnostics_.reconnect_count;
                break;
            case NoticeType::Error:
                diagnostics_.last_error = notice.error;
                ++diagnostics_.delivery_errors;
                break;
            case NoticeType::Published: {
                const auto it = std::find_if(inflight_.begin(), inflight_.end(), [&](const auto& entry) {
                    return entry.first == notice.message_id;
                });
                if (it != inflight_.end()) {
                    inflight_.erase(it);
                    ++diagnostics_.delivered;
                }
                break;
            }
            case NoticeType::Deleted: {
                const auto it = std::find_if(inflight_.begin(), inflight_.end(), [&](const auto& entry) {
                    return entry.first == notice.message_id;
                });
                if (it != inflight_.end()) {
                    inflight_.erase(it);
                    ++diagnostics_.delivery_errors;
                    ++diagnostics_.dropped;
                    diagnostics_.last_error = Error::OutboxDeleted;
                }
                break;
            }
            }
        }

        for (const auto& request : requests) {
            if (inflight_.size() == config_.inflight_capacity) {
                ++diagnostics_.delivery_errors;
                ++diagnostics_.dropped;
                diagnostics_.last_error = Error::ClientRejected;
                continue;
            }
            const auto result = port_.enqueue(request);
            if (result.result == PublishResult::Accepted && result.message_id > 0) {
                inflight_.push_back({result.message_id, now_ms});
            } else {
                ++diagnostics_.delivery_errors;
                ++diagnostics_.dropped;
                diagnostics_.last_error = Error::ClientRejected;
            }
        }

        for (auto it = inflight_.begin(); it != inflight_.end();) {
            if (now_ms - it->second >= static_cast<uint64_t>(config_.inflight_timeout_seconds) * 1000) {
                it = inflight_.erase(it);
                ++diagnostics_.delivery_errors;
                ++diagnostics_.dropped;
                diagnostics_.last_error = Error::InflightTimeout;
            } else {
                ++it;
            }
        }
    }
}

Diagnostics Client::diagnostics() const
{
    std::lock_guard<std::mutex> lock(diagnostics_mutex_);
    return diagnostics_;
}

bool Client::valid_utf8(const std::string& value)
{
    for (size_t index = 0; index < value.size();) {
        const auto byte = static_cast<unsigned char>(value[index]);
        if (byte < 0x80) {
            if (!byte) return false;
            ++index;
            continue;
        }
        const size_t length = byte >= 0xc2 && byte <= 0xdf ? 2 : byte >= 0xe0 && byte <= 0xef ? 3 :
                              byte >= 0xf0 && byte <= 0xf4 ? 4 : 0;
        if (!length || index + length > value.size()) return false;
        for (size_t offset = 1; offset < length; ++offset)
            if ((static_cast<unsigned char>(value[index + offset]) & 0xc0) != 0x80) return false;
        if ((byte == 0xe0 && static_cast<unsigned char>(value[index + 1]) < 0xa0) ||
            (byte == 0xed && static_cast<unsigned char>(value[index + 1]) >= 0xa0) ||
            (byte == 0xf0 && static_cast<unsigned char>(value[index + 1]) < 0x90) ||
            (byte == 0xf4 && static_cast<unsigned char>(value[index + 1]) >= 0x90)) return false;
        index += length;
    }
    return true;
}

bool Client::valid_string(const std::string& value, size_t maximum, bool empty_allowed)
{
    return (empty_allowed || !value.empty()) && value.size() <= maximum && valid_utf8(value);
}

bool Client::valid_topic(const std::string& value)
{
    return valid_string(value, 256) && value.find_first_of("#+") == std::string::npos;
}

bool Client::valid(const Config& config)
{
    return valid_string(config.host, 255) && config.port && valid_string(config.username, 128, true) &&
           valid_string(config.password, 256, true) && valid_string(config.client_id, 128) &&
           valid_topic(config.lwt_topic) && valid_string(config.lwt_payload, 1024) && config.queue_capacity &&
           config.inflight_capacity && config.inflight_timeout_seconds && config.outbox_capacity_bytes &&
           config.transport == Transport::Tcp;
}

bool Client::valid(const PublishRequest& request)
{
    return request.qos == 1 && valid_topic(request.topic) && valid_string(request.payload, 1024);
}

void Client::add_notice(Notice notice)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (notices_.size() == kNoticeCapacity) {
        notice_overflow_ = true;
        return;
    }
    notices_.push_back(notice);
}

void Client::record_drop(Error error)
{
    std::lock_guard<std::mutex> diagnostics_lock(diagnostics_mutex_);
    ++diagnostics_.delivery_errors;
    ++diagnostics_.dropped;
    diagnostics_.last_error = error;
}

void Client::on_connected() { add_notice({NoticeType::Connected}); }
void Client::on_disconnected() { add_notice({NoticeType::Disconnected}); }
void Client::on_error(Error error) { add_notice({NoticeType::Error, error}); }
void Client::on_published(int message_id) { add_notice({NoticeType::Published, Error::None, message_id}); }
void Client::on_deleted(int message_id) { add_notice({NoticeType::Deleted, Error::None, message_id}); }
}
