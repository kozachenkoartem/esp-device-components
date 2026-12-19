#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { DEVICE_DIAGNOSTICS_INTERVAL_MS = 60000, DEVICE_DIAGNOSTICS_SENSOR_BYTES = 1024,
       DEVICE_DIAGNOSTICS_IDENTITY_BYTES = 128 };

typedef struct {
    bool connected;
    uint64_t last_ms;
} device_diagnostics_schedule_t;

typedef bool (*device_diagnostics_sensor_t)(char *buffer, size_t size, void *context);

typedef struct {
    const char *device_id, *device_type, *mode, *firmware_version, *boot_id, *reset_reason;
    const char *observed_at;
    uint64_t connection_seq, sequence, uptime_ms;
    bool wifi_connected, wifi_rssi_known;
    int wifi_rssi;
    uint64_t wifi_reconnects;
    uint64_t wifi_disconnect_events, wifi_successful_reconnections, wifi_connect_calls, wifi_queue_overflows;
    uint32_t wifi_last_disconnect_reason;
    const char *wifi_power_save;
    bool wifi_power_save_error;
    bool mqtt_connected;
    uint64_t mqtt_errors, mqtt_acks, mqtt_dropped, mqtt_reconnects;
    uint64_t mqtt_enqueued, mqtt_serialization_errors, mqtt_ack_timeouts, mqtt_notice_overflows;
    uint64_t mqtt_connect_events, mqtt_disconnect_events, mqtt_error_events, mqtt_start_errors;
    uint64_t mqtt_enqueue_errors, mqtt_outbox_full, mqtt_connection_timeouts, mqtt_enqueue_stalls, mqtt_teardown_errors;
    bool mqtt_last_error_known, mqtt_outbox_known;
    int mqtt_last_error_type, mqtt_last_error_code, mqtt_outbox_bytes;
    uint32_t mqtt_pending;
    bool last_mqtt_enqueue_known;
    uint64_t last_mqtt_enqueue_ms;
    bool last_mqtt_ack_known;
    uint64_t last_mqtt_ack_ms;
    uint32_t free_heap, minimum_free_heap, largest_free_block;
    device_diagnostics_sensor_t sensor;
    void *sensor_context;
} device_diagnostics_snapshot_t;

bool device_diagnostics_due(device_diagnostics_schedule_t *schedule, bool connected, uint64_t now_ms);
bool device_diagnostics_encode(const device_diagnostics_snapshot_t *snapshot, char *buffer, size_t size);

#ifdef __cplusplus
}
#endif
