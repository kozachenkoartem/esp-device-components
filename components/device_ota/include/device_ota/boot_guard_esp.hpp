#pragma once

#include <atomic>
#include <cstdint>
#include "esp_task_wdt.h"

namespace device_ota {
class EspBootGuard {
public:
    using PrepareRestart = bool (*)(void* context);
    EspBootGuard(uint32_t required, uint64_t deadline_ms, PrepareRestart prepare_restart, void* context)
        : required_(required), deadline_ms_(deadline_ms), prepare_restart_(prepare_restart), context_(context) {}
    bool start();
    void ready(uint32_t flags) { ready_.fetch_or(flags); }
    void fail() { failed_.store(true); }
    bool pending() const { return pending_.load(); }
    bool baseline_ready() const;
    void baseline_confirmed();
private:
    static void task_entry(void* context);
    void task();
    void reject_pending();
    uint32_t required_;
    uint64_t deadline_ms_;
    PrepareRestart prepare_restart_;
    void* context_;
    std::atomic<uint32_t> ready_{0};
    std::atomic<bool> failed_{false};
    std::atomic<bool> pending_{false};
    std::atomic<bool> baseline_recovery_{false};
    std::atomic<bool> started_{false};
    esp_task_wdt_user_handle_t guard_user_ = nullptr;
};
}
