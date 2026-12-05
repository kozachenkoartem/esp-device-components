#include "device_time/sntp.hpp"
#include "esp_netif_sntp.h"
#include "esp_netif.h"

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace {
void require(bool value) { if (!value) std::abort(); }
std::atomic<int> calls{0};
std::atomic<int> deinits{0};
std::atomic<int64_t> fake_elapsed_us{500000};
std::atomic<int64_t> fake_utc_ms{1800000000000};
std::string mode;
void (*callback)(timeval*) = nullptr;
const char* server_pointer = nullptr;
std::mutex gate_mutex;
std::condition_variable gate;
bool entered = false;
bool release_init = false;
bool clock_entered = false;
bool init_returning = false;
bool release_clock = false;
thread_local bool in_blocking_callback = false;
std::thread callback_thread;

void fire()
{
    timeval tv{1700000000, 0};
    if (callback) callback(&tv);
}
}

extern "C" int __wrap_gettimeofday(timeval* value, void*) noexcept
{
    const auto now = fake_utc_ms.load();
    value->tv_sec = now / 1000;
    value->tv_usec = (now % 1000) * 1000;
    return 0;
}

int64_t esp_timer_get_time()
{
    if (in_blocking_callback) {
        std::unique_lock<std::mutex> lock(gate_mutex);
        clock_entered = true;
        gate.notify_all();
        gate.wait(lock, [] { return release_clock; });
    }
    return fake_elapsed_us.load();
}
bool esp_sntp_enabled() { return mode == "foreign_low"; }
esp_err_t esp_netif_tcpip_exec(esp_netif_callback_fn callback, void* context) { return callback(context); }
void esp_netif_sntp_deinit() { ++deinits;callback = nullptr; }

esp_err_t esp_netif_sntp_init(const esp_sntp_config_t* config)
{
    ++calls;
    require(!config->wait_for_sync);
    require(config->servers[0] && config->sync_cb);
    if (mode == "foreign") return ESP_ERR_INVALID_STATE;
    server_pointer = config->servers[0];
    callback = config->sync_cb;
    if (mode == "inline" || mode == "retry") fire();
    if (mode == "threaded") { std::thread worker(fire); worker.join(); }
    if (mode == "threaded_failure") {
        callback_thread = std::thread([] { in_blocking_callback = true; fire(); });
        std::unique_lock<std::mutex> lock(gate_mutex);
        gate.wait(lock, [] { return clock_entered; });
        init_returning = true;
        gate.notify_all();
        return ESP_FAIL;
    }
    if (mode == "concurrent") {
        std::unique_lock<std::mutex> lock(gate_mutex);
        entered = true;
        gate.notify_one();
        gate.wait(lock, [] { return release_init; });
    }
    return mode == "retry" ? ESP_FAIL : ESP_OK;
}

int main(int argc, char** argv)
{
    require(argc == 2);
    mode = argv[1];
    auto& service = device_time::SntpService::instance();
    require(!service.available() && !service.snapshot().timestamp_ms);
    require(!service.start(nullptr) && !service.start("") && calls == 0);
    if (mode == "reconfigure") {
        require(service.start("old.example"));
        fire();require(service.snapshot().timestamp_ms.has_value());
        require(service.reconfigure("new.example"));
        require(deinits == 1 && calls == 2 && service.snapshot().timestamp_ms.has_value());
        require(!service.attempt_synchronized());
        fire();require(service.attempt_synchronized());
        require(std::strcmp(server_pointer, "new.example") == 0);
        return 0;
    }
    if (mode == "reconfigure_failure") {
        require(service.start("old.example"));
        fire();require(service.snapshot().timestamp_ms.has_value());
        const char* previous_pointer = server_pointer;
        mode = "retry";
        require(!service.reconfigure("replacement-server.example"));
        require(server_pointer == previous_pointer && std::strcmp(previous_pointer, "replacement-server.example") == 0);
        require(!service.available() && service.snapshot().timestamp_ms.has_value() && !service.attempt_synchronized());
        fire();require(!service.attempt_synchronized());
        return 0;
    }
    if (mode == "delayed") {
        require(service.start("pool.ntp.org") && service.available());
        require(!service.snapshot().timestamp_ms && !service.snapshot().last_sync_age_ms);
        fire();
        require(service.snapshot().timestamp_ms && service.snapshot().last_sync_age_ms == 0);
        return 0;
    }
    if (mode == "foreign_low") {
        require(!service.start("pool.ntp.org"));
        require(calls == 0 && !service.available() && !callback);
        return 0;
    }
    if (mode == "threaded_failure") {
        bool started = true;
        std::thread starter([&] { started = service.start("old.example"); });
        {
            std::unique_lock<std::mutex> lock(gate_mutex);
            gate.wait(lock, [] { return clock_entered && init_returning; });
            release_clock = true;
        }
        gate.notify_all();
        starter.join();
        callback_thread.join();
        require(!started && !service.available() && !service.snapshot().timestamp_ms);
        mode = "inline";
        require(service.start("new.example") && service.snapshot().timestamp_ms == fake_utc_ms.load());
        return 0;
    }
    if (mode == "foreign") {
        require(!service.start("pool.ntp.org"));
        require(!service.available() && !service.snapshot().timestamp_ms && !callback);
        return 0;
    }
    if (mode == "retry") {
        require(!service.start("old.example"));
        require(!service.available() && !service.snapshot().timestamp_ms);
        fire();
        require(!service.snapshot().timestamp_ms);
        mode = "inline";
        require(service.start("new.example"));
        require(service.available() && service.snapshot().timestamp_ms);
        require(calls == 2);
        return 0;
    }
    if (mode == "concurrent") {
        bool first = false;
        std::thread worker([&] { first = service.start("pool.ntp.org"); });
        {
            std::unique_lock<std::mutex> lock(gate_mutex);
            gate.wait(lock, [] { return entered; });
        }
        require(!service.start("other.example"));
        {
            std::lock_guard<std::mutex> lock(gate_mutex);
            release_init = true;
        }
        gate.notify_one();
        worker.join();
        require(first && calls == 1);
        fire();
        require(service.snapshot().timestamp_ms.has_value());
        return 0;
    }
    char name[] = "clock.example";
    require(service.start(name));
    name[0] = 'X';
    require(std::strcmp(server_pointer, "clock.example") == 0);
    require(service.available() && service.snapshot().timestamp_ms == 1800000000000LL);
    require(service.snapshot().last_sync_age_ms == 0);
    fake_elapsed_us = 2500000;
    fake_utc_ms = 1700000000000LL;
    require(service.snapshot().last_sync_age_ms == 2000 && service.snapshot().timestamp_ms == 1700000000000LL);
    require(service.start("clock.example") && calls == 1);
    require(!service.start("different.example") && calls == 1);
}
