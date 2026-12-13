#include "device_auth/crypto.hpp"
#include "device_auth/kv_storage.hpp"
#include "device_auth/service.hpp"
#include "device_network/owner.hpp"
#include "device_network/persistent_settings.hpp"
#include "device_ota/boot_guard_esp.hpp"
#include "device_ota/kv_audit.hpp"
#include "device_ota/journal_audit.hpp"
#include "device_ota/kv_storage.hpp"
#include "device_ota/recovery.hpp"
#include "device_ota/target_esp.hpp"
#include "device_storage/nvs.hpp"
#include "device_tls/identity_esp.hpp"
#include "device_web/default_page.hpp"
#include "device_web/json.hpp"
#include "device_web/management.hpp"
#include "device_web/journal_store.hpp"
#include "device_web/restart_esp.hpp"
#include "event_journal/codec.hpp"
#include "event_journal/esp_storage.hpp"
#include "event_journal/network_transitions.hpp"
#include "event_journal/publisher.hpp"
#include "esp_app_desc.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "portal_settings.hpp"

#include <memory>
#include <new>

#ifndef MANAGED_DEVICE_PREPARE_RESTART
#define MANAGED_DEVICE_PREPARE_RESTART() true
#endif
#ifndef MANAGED_DEVICE_INITIALIZE
#define MANAGED_DEVICE_INITIALIZE() true
#endif
#ifndef MANAGED_DEVICE_READY
#define MANAGED_DEVICE_READY(settings) ((void)0)
#endif
#ifndef MANAGED_DEVICE_PREPARE_MQTT
#define MANAGED_DEVICE_PREPARE_MQTT(settings) ((void)0)
#endif
#ifndef MANAGED_DEVICE_POLL
#define MANAGED_DEVICE_POLL(now) ((void)0)
#endif
#ifndef MANAGED_DEVICE_EXTENSION
#define MANAGED_DEVICE_EXTENSION std::string_view{}
#endif
#ifndef MANAGED_DEVICE_EXTRA_ROUTES
#define MANAGED_DEVICE_EXTRA_ROUTES 0
#endif
#ifndef MANAGED_DEVICE_REGISTER_EXTRA
#define MANAGED_DEVICE_REGISTER_EXTRA(server, auth) true
#endif

namespace {
constexpr char kLogTag[] = "managed_device";
constexpr char kNamespace[] = "dev_example";
constexpr uint32_t kStorageReady = 1U << 0;
constexpr uint32_t kAuthReady = 1U << 1;
constexpr uint32_t kNetworkReady = 1U << 2;
constexpr uint32_t kWebReady = 1U << 3;
constexpr uint32_t kRequired = kStorageReady | kAuthReady | kNetworkReady | kWebReady;
constexpr uint64_t kBootDeadlineMs = 60000;
constexpr uint64_t kRecoveryPeriodMs = 5000;
constexpr uint64_t kNetworkObservationMs = 1000;
constexpr uint64_t kNetworkSettleMs = 10000;
constexpr uint64_t kNetworkEventIntervalMs = 60000;
constexpr uint8_t kSystemEventType = 6;
constexpr uint8_t kAcceptedEventResult = 2;
constexpr uint8_t kDeviceEventSource = 3;
constexpr size_t kEventQueueCapacity = 16;
constexpr TickType_t kPollPeriod = pdMS_TO_TICKS(10);
constexpr uint32_t kRestartStack = 4096;
constexpr UBaseType_t kRestartPriority = 4;
constexpr device_ota::JournalPolicy kOtaPolicy{0x1d0000, 0x10, 0x11};
constexpr device_web::OtaUploadConfig kUploadConfig{kOtaPolicy.maximum_image_size, 4096, 1024, 300000, 10000};
using EventPublisher = event_journal::Publisher<event_journal::Record, event_journal::Store,
                                                event_journal::Page, event_journal::Cursor, event_journal::Result>;

event_journal::Record system_event(event_journal::CommonEvent code, uint16_t reason, uint64_t now)
{
    event_journal::Event event;
    event.type = kSystemEventType;
    event.result = kAcceptedEventResult;
    event.source = kDeviceEventSource;
    event.event_code = static_cast<uint16_t>(code);
    event.reason_code = reason;
    event.elapsed_ms = now;
    return event_journal::encode_event(event);
}

bool prepare_restart(void*) { return MANAGED_DEVICE_PREPARE_RESTART(); }
device_web::RestartPolicy restart_policy{prepare_restart, nullptr, 30000, 1000, 500};
device_ota::EspBootGuard boot_guard(kRequired, kBootDeadlineMs, prepare_restart, nullptr);

class RequestOta final : public device_web::OtaPort {
public:
    RequestOta(device_network::NetworkOwner& network, device_ota::Journal& journal, device_ota::TargetAudit& audit)
        : network_(network), target_(journal, audit) {}
    bool pending_verification() override { return boot_guard.pending(); }
    bool acquire_hold() override { token_ = network_.begin_hold(); return token_ != 0; }
    void release_hold() override { if (token_) network_.end_hold(token_); }
    device_ota::OtaTarget& ota_target() override {
#ifdef MANAGED_DEVICE_OTA_TARGET
        return MANAGED_DEVICE_OTA_TARGET;
#else
        return target_;
#endif
    }
    uint64_t now_ms() override { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }
    void inhibit(bool) override {}
    bool start_restart() override {
        return xTaskCreate(device_web::restart_task, "ota_restart", kRestartStack, &restart_policy, kRestartPriority, &task_) == pdPASS;
    }
    void cancel_restart() override { notify(device_web::RestartCommand::Cancel); }
    void finalized() override { notify(device_web::RestartCommand::Finalized); }
    void response_finished() override { notify(device_web::RestartCommand::ResponseSent); }
private:
    void notify(device_web::RestartCommand command) { xTaskNotify(task_, static_cast<uint32_t>(command), eSetValueWithOverwrite); }
    device_network::NetworkOwner& network_;
    device_ota::EspOtaTarget target_;
#ifdef MANAGED_DEVICE_OTA_MEMBER
    MANAGED_DEVICE_OTA_MEMBER
#endif
    uint32_t token_ = 0;
    TaskHandle_t task_ = nullptr;
};

class Application final : public device_web::NetworkPort, public device_web::ManagementPort {
public:
    Application(device_network::NetworkOwner& network, device_ota::Journal& journal, device_ota::KvAudit& legacy_audit,
                device_ota::MirroredJournalAudit& audit, EventPublisher& events, bool history_ready)
        : network_(network), journal_(journal), legacy_audit_(legacy_audit), audit_(audit), events_(events), history_ready_(history_ready) {}
    std::string maintenance_json() override { return "{\"enabled\":false}"; }
    bool maintenance_allowed(httpd_req_t*) override { return false; }
    uint32_t reserve(device_network::NetworkOperation operation, const device_network::WifiCredentials& credentials,
                     const std::string& password) override { return network_.reserve(operation, credentials, password); }
    void finish_response(uint32_t id, bool sent) override { network_.finish_response(id, sent); }
    void report(bool) override {}
    std::string status_json() override {
        const auto snapshot = network_.snapshot();
        const auto& status = snapshot.status;
        return "{\"state\":" + device_web::json_quote(status.state) + ",\"message\":" + device_web::json_quote(status.message) +
            ",\"rssi_dbm\":" + (snapshot.rssi_dbm ? std::to_string(*snapshot.rssi_dbm) : "null") +
            ",\"sta_ip\":" + device_web::json_quote(status.sta_ip) + ",\"ssid\":" + device_web::json_quote(status.ssid) +
            ",\"hostname\":" + device_web::json_quote(snapshot.hostname) + ",\"ap_ip\":" + device_web::json_quote(device_network::NetworkOwner::kApAddress) +
            ",\"ap_ssid\":" + device_web::json_quote(snapshot.ap_ssid) + ",\"ap_active\":" + (status.ap_active ? "true" : "false") +
            ",\"trial\":" + (status.trial ? "true" : "false") + ",\"last_trial\":" + device_web::json_quote(status.last_trial) +
            ",\"ap_closing\":" + (status.ap_closing ? "true" : "false") +
            ",\"maintenance\":" + (status.maintenance ? "true" : "false") +
            ",\"network_command\":{\"id\":" + std::to_string(snapshot.command_id) + ",\"result\":" + device_web::json_quote(snapshot.command_result) +
            "},\"audit\":{\"dropped\":" + std::to_string(events_.dropped_count()) + ",\"failed\":" +
            std::to_string(events_.failed_count() + (history_ready_ && audit_.healthy() ? 0U : 1U)) + "}}";
    }
    std::string ota_status_json() override {
        device_ota::JournalEntry entry;
        const auto result = journal_.load(&entry);
        const auto* running = esp_ota_get_running_partition();
        const auto* selected = esp_ota_get_boot_partition();
        esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
        const bool valid = running && esp_ota_get_state_partition(running, &state) == ESP_OK && state == ESP_OTA_IMG_VALID;
        const char* status = result == device_ota::StorageResult::NotFound ? "idle" : result == device_ota::StorageResult::Ok ? "reconciling" : "unavailable";
        device_ota::AuditSnapshot event;
        const auto audit_status = legacy_audit_.snapshot(&event);
        const std::string audit = audit_status == device_storage::Result::Ok ?
            "{\"attempt_id\":" + device_web::json_quote(std::to_string(event.attempt_id)) +
            ",\"prepared\":" + (event.prepared ? "true" : "false") +
            ",\"failed\":" + (event.failed ? "true" : "false") +
            ",\"confirmed\":" + (event.confirmed ? "true" : "false") +
            ",\"recovery_unconfirmed\":" + (event.recovery_unconfirmed ? "true}" : "false}") : "null";
        const auto* app = esp_app_get_description();
        return "{\"status\":" + device_web::json_quote(status) + ",\"version\":" + device_web::json_quote(app ? app->version : "unknown") +
            ",\"running\":" + device_web::json_quote(running ? running->label : "unknown") +
            ",\"selected\":" + device_web::json_quote(selected ? selected->label : "unknown") + ",\"baseline_ready\":" +
            (valid ? "true" : "false") + ",\"can_confirm_baseline\":" + (boot_guard.baseline_ready() ? "true" : "false") +
            ",\"pending_verification\":" + (boot_guard.pending() ? "true" : "false") + ",\"audit\":" + audit + "}";
    }
    bool confirm_baseline() override {
        if (!history_ready_ || !audit_.healthy() || !boot_guard.baseline_ready()) return false;
        const auto token = network_.begin_hold();
        if (!token) return false;
        const auto* running = esp_ota_get_running_partition();
        const auto* selected = esp_ota_get_boot_partition();
        esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
        const auto result = running ? esp_ota_get_state_partition(running, &state) : ESP_FAIL;
        bool ok = result == ESP_OK && state == ESP_OTA_IMG_VALID;
        if (!ok && running && running == selected &&
            (result == ESP_ERR_NOT_FOUND || (result == ESP_OK && state == ESP_OTA_IMG_UNDEFINED)))
            ok = esp_ota_set_boot_partition(running) == ESP_OK && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK;
        if (ok) boot_guard.baseline_confirmed();
        network_.end_hold(token);
        return ok;
    }
    std::unique_ptr<device_web::OtaPort> create_ota_port() override {
        if (!history_ready_ || !audit_.healthy()) return {};
        return std::unique_ptr<device_web::OtaPort>(new (std::nothrow) RequestOta(network_, journal_, audit_));
    }
    uint64_t now_ms() override { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }
    void reconcile() {
        if (!history_ready_ || !audit_.healthy() || boot_guard.pending() || !network_.begin_background_work()) return;
        device_ota::JournalEntry entry;
        if (journal_.load(&entry) == device_ota::StorageResult::Ok) {
            const auto* running = esp_ota_get_running_partition();
            const auto* selected = esp_ota_get_boot_partition();
            const auto* target = esp_partition_find_first(ESP_PARTITION_TYPE_APP,
                static_cast<esp_partition_subtype_t>(entry.target_subtype), nullptr);
            if (running && selected && target) {
                esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
                auto observed = device_ota::BootState::Unknown;
                if (esp_ota_get_state_partition(target, &state) == ESP_OK) {
                    if (state == ESP_OTA_IMG_PENDING_VERIFY) observed = device_ota::BootState::PendingVerification;
                    else if (state == ESP_OTA_IMG_VALID) observed = device_ota::BootState::Valid;
                    else if (state == ESP_OTA_IMG_INVALID || state == ESP_OTA_IMG_ABORTED) observed = device_ota::BootState::Invalid;
                }
                const auto result = device_ota::reconcile(journal_, audit_, running->subtype, selected->subtype, observed, now_ms());
                if (result == device_ota::RecoveryResult::RestartRequired && prepare_restart(nullptr)) esp_restart();
            }
        }
        network_.end_background_work();
    }
private:
    device_network::NetworkOwner& network_;
    device_ota::Journal& journal_;
    device_ota::KvAudit& legacy_audit_;
    device_ota::MirroredJournalAudit& audit_;
    EventPublisher& events_;
    bool history_ready_;
};
}

extern "C" void app_main()
{
    boot_guard.start();
    if (!device_auth::crypto::initialize_entropy_before_radio()) { boot_guard.fail(); return; }
    static device_storage::NvsStore storage(kNamespace);
    if (storage.initialize() != device_storage::Result::Ok) { boot_guard.fail(); return; }
    if (!MANAGED_DEVICE_INITIALIZE()) { boot_guard.fail(); return; }
    boot_guard.ready(kStorageReady);
    static device_auth::KvCredentialStorage credentials(storage, "admin_auth");
    static device_auth::StorageFaultLatch auth_latch;
    static device_auth::AuthService auth(credentials, auth_latch, CONFIG_MANAGED_DEVICE_ADMIN_USERNAME);
    if (auth.initialize(CONFIG_MANAGED_DEVICE_BOOTSTRAP_PASSWORD, true) != device_auth::AuthResult::Ok) { boot_guard.fail(); return; }
    boot_guard.ready(kAuthReady);
    static device_network::StorageFaultLatch network_latch;
    static device_network::PersistentSettings settings(storage, network_latch,
        {"wifi", "wifi_rollback", "ap_password", CONFIG_MANAGED_DEVICE_AP_PASSWORD});
    static device_network::NetworkOwner network(settings);
    if (network.start({CONFIG_MANAGED_DEVICE_HOSTNAME, CONFIG_MANAGED_DEVICE_AP_SSID}) != ESP_OK) { boot_guard.fail(); return; }
    boot_guard.ready(kNetworkReady);
    static managed_example::PortalSettings portal_settings(storage, network, restart_policy, CONFIG_MANAGED_DEVICE_HOSTNAME);
    MANAGED_DEVICE_PREPARE_MQTT(portal_settings);
    portal_settings.start();
    MANAGED_DEVICE_READY(portal_settings);
    static device_tls::StorageFaultLatch tls_latch;
    static device_tls::EspBackend tls_backend;
    static device_tls::Identity identity(tls_backend, tls_latch);
    if (!identity.initialize(storage, {"tls_identity", std::string(CONFIG_MANAGED_DEVICE_HOSTNAME) + ".local", "Managed Device"})) {
        boot_guard.fail(); return;
    }
    ESP_LOGI(kLogTag, "Main task minimum free stack: %u bytes", static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    static device_ota::KvJournalStorage journal_storage(storage, "ota_attempt");
    static device_ota::JournalFaultLatch journal_latch;
    static device_ota::Journal journal(journal_storage, journal_latch, kOtaPolicy);
    static device_ota::AuditFaultLatch audit_latch;
    static device_ota::KvAudit legacy_audit(storage, audit_latch, "ota_audit");
    static event_journal::EspStorage event_storage("audit");
    static event_journal::Store event_store(event_storage);
    static EventPublisher events(event_store, kEventQueueCapacity);
    static device_ota::JournalAudit history_audit(event_store);
    static device_ota::MirroredJournalAudit audit(legacy_audit, history_audit);
    bool history_ready = event_store.initialize() == event_journal::Result::Ok && audit.import_latest();
    if (history_ready) {
        auto startup = system_event(event_journal::CommonEvent::Startup, static_cast<uint16_t>(esp_reset_reason()),
                                    static_cast<uint64_t>(esp_timer_get_time() / 1000));
        history_ready = event_store.append(&startup) == event_journal::Result::Ok;
    }
    if (!history_ready) { ESP_LOGE(kLogTag, "Event journal unavailable"); boot_guard.fail(); }
    static device_web::JournalStorePort journal_port(event_store);
    static Application app(network, journal, legacy_audit, audit, events, history_ready);
    static device_web::AuthHttp auth_http(auth, {"__Host-device_session", 1024, 1024});
    static device_web::NetworkHttp network_http(auth_http, app, {1024, 1024});
    static device_web::Management management(auth_http, network_http, app,
                                               {device_web::default_page(), 1024, kUploadConfig, device_web::default_stylesheet(),
                                                history_ready ? &journal_port : nullptr, {}, MANAGED_DEVICE_EXTENSION, &portal_settings, &portal_settings});
    httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
    config.httpd.max_uri_handlers = device_web::Management::kRouteCount + MANAGED_DEVICE_EXTRA_ROUTES;
    config.httpd.max_open_sockets = 2;
    config.httpd.max_resp_headers = 12;
    config.httpd.stack_size = 12288;
    config.servercert = identity.certificate().data();
    config.servercert_len = identity.certificate().size();
    config.prvtkey_pem = identity.private_key().data();
    config.prvtkey_len = identity.private_key().size();
    httpd_handle_t server = nullptr;
    if (httpd_ssl_start(&server, &config) != ESP_OK) { boot_guard.fail(); return; }
    if (management.register_routes(server) != ESP_OK) { httpd_ssl_stop(server); boot_guard.fail(); return; }
    if (!MANAGED_DEVICE_REGISTER_EXTRA(server, auth_http)) { httpd_ssl_stop(server); boot_guard.fail(); return; }
    boot_guard.ready(kWebReady);
    ESP_LOGI(kLogTag, "HTTPS management ready");
    uint64_t next_recovery = 0;
    uint64_t next_network_observation = 0;
    event_journal::NetworkTransitions transitions(kNetworkSettleMs, kNetworkEventIntervalMs);
    for (;;) {
        network.poll();
        portal_settings.poll();
        const auto now = static_cast<uint64_t>(esp_timer_get_time() / 1000);
        MANAGED_DEVICE_POLL(now);
        if (history_ready && now >= next_network_observation) {
            const auto state = network.snapshot().status;
            const bool intentional = state.trial || state.maintenance || state.maintenance_entering || state.ap_closing ||
                                     state.intentional_reconnect;
            const auto transition = transitions.observe(state.connected, intentional, now);
            if (transition != event_journal::NetworkTransition::None)
                events.publish(system_event(transition == event_journal::NetworkTransition::Lost ? event_journal::CommonEvent::NetworkLost :
                                                                                                   event_journal::CommonEvent::NetworkRestored, 0, now));
            next_network_observation = now + kNetworkObservationMs;
        }
        if (history_ready) events.drain(1);
        if (now >= next_recovery) { app.reconcile(); next_recovery = now + kRecoveryPeriodMs; }
        vTaskDelay(kPollPeriod);
    }
}
