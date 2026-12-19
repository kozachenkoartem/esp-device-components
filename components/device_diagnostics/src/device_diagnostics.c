#include "device_diagnostics.h"
#include "cJSON.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

bool device_diagnostics_due(device_diagnostics_schedule_t *schedule, bool connected, uint64_t now_ms)
{
    if (!schedule) return false;
    if (!connected) { schedule->connected = false; return false; }
    if (!schedule->connected || now_ms < schedule->last_ms || now_ms - schedule->last_ms >= DEVICE_DIAGNOSTICS_INTERVAL_MS) {
        schedule->connected = true;
        schedule->last_ms = now_ms;
        return true;
    }
    return false;
}

static bool add_u64(cJSON *object, const char *key, uint64_t value)
{
    char text[21];
    snprintf(text, sizeof(text), "%" PRIu64, value);
    return cJSON_AddStringToObject(object, key, text) != NULL;
}

static bool bounded_string(const char *text)
{
    return text && memchr(text,0,DEVICE_DIAGNOSTICS_IDENTITY_BYTES) != NULL;
}

static bool bounded_depth(const char *text, const char *end)
{
    enum { max_depth = 8 };
    unsigned depth = 0;
    bool string = false, escaped = false;
    for (const char *p=text; p<end; ++p) {
        if (string) {
            if (escaped) escaped=false;
            else if (*p=='\\') escaped=true;
            else if (*p=='"') string=false;
        } else if (*p=='"') string=true;
        else if (*p=='{' || *p=='[') { if (++depth>max_depth) return false; }
        else if (*p=='}' || *p==']') { if (!depth) return false; --depth; }
    }
    return !depth && !string;
}

bool device_diagnostics_encode(const device_diagnostics_snapshot_t *s, char *buffer, size_t size)
{
    if (!s || !buffer || !size || size > INT32_MAX || !bounded_string(s->device_id) || !bounded_string(s->device_type) ||
        !bounded_string(s->mode) || !bounded_string(s->firmware_version) || !bounded_string(s->boot_id) ||
        !bounded_string(s->reset_reason) || (s->observed_at && !bounded_string(s->observed_at)) ||
        (s->wifi_power_save && !bounded_string(s->wifi_power_save))) return false;
    cJSON *root=cJSON_CreateObject();
    if (!root) return false;
    bool ok = cJSON_AddNumberToObject(root,"schema_version",1) && cJSON_AddStringToObject(root,"kind","heartbeat") &&
        cJSON_AddStringToObject(root,"device_id",s->device_id) && cJSON_AddStringToObject(root,"device_type",s->device_type) &&
        cJSON_AddStringToObject(root,"mode",s->mode) && cJSON_AddStringToObject(root,"firmware_version",s->firmware_version) &&
        cJSON_AddStringToObject(root,"boot_id",s->boot_id) && cJSON_AddStringToObject(root,"reset_reason",s->reset_reason) &&
        add_u64(root,"connection_seq",s->connection_seq) && add_u64(root,"sequence",s->sequence) &&
        add_u64(root,"uptime_ms",s->uptime_ms) && cJSON_AddBoolToObject(root,"clock_synced",s->observed_at != NULL) &&
        (s->observed_at ? cJSON_AddStringToObject(root,"observed_at",s->observed_at) : cJSON_AddNullToObject(root,"observed_at")) &&
        cJSON_AddNullToObject(root,"task_progress");
    cJSON *wifi=ok ? cJSON_AddObjectToObject(root,"wifi") : NULL;
    ok = wifi && cJSON_AddBoolToObject(wifi,"connected",s->wifi_connected) &&
        (s->wifi_rssi_known ? cJSON_AddNumberToObject(wifi,"rssi",s->wifi_rssi) : cJSON_AddNullToObject(wifi,"rssi")) &&
        add_u64(wifi,"reconnects",s->wifi_reconnects) && add_u64(wifi,"disconnect_events",s->wifi_disconnect_events) &&
        add_u64(wifi,"successful_reconnections",s->wifi_successful_reconnections) &&
        add_u64(wifi,"connect_calls",s->wifi_connect_calls) && add_u64(wifi,"queue_overflows",s->wifi_queue_overflows) &&
        cJSON_AddNumberToObject(wifi,"last_disconnect_reason",s->wifi_last_disconnect_reason) &&
        (s->wifi_power_save ? cJSON_AddStringToObject(wifi,"power_save",s->wifi_power_save) : cJSON_AddNullToObject(wifi,"power_save")) &&
        cJSON_AddBoolToObject(wifi,"power_save_error",s->wifi_power_save_error);
    cJSON *mqtt=ok ? cJSON_AddObjectToObject(root,"mqtt") : NULL;
    ok = mqtt && cJSON_AddBoolToObject(mqtt,"connected",s->mqtt_connected) && add_u64(mqtt,"publish_errors",s->mqtt_errors) &&
        add_u64(mqtt,"acknowledgements",s->mqtt_acks) && add_u64(mqtt,"dropped",s->mqtt_dropped) &&
        add_u64(mqtt,"enqueued",s->mqtt_enqueued) && add_u64(mqtt,"serialization_errors",s->mqtt_serialization_errors) &&
        add_u64(mqtt,"ack_timeouts",s->mqtt_ack_timeouts) && add_u64(mqtt,"notice_overflows",s->mqtt_notice_overflows) &&
        add_u64(mqtt,"connect_events",s->mqtt_connect_events) && add_u64(mqtt,"disconnect_events",s->mqtt_disconnect_events) &&
        add_u64(mqtt,"mqtt_error_events",s->mqtt_error_events) && add_u64(mqtt,"start_errors",s->mqtt_start_errors) &&
        add_u64(mqtt,"enqueue_errors",s->mqtt_enqueue_errors) && add_u64(mqtt,"outbox_full",s->mqtt_outbox_full) &&
        add_u64(mqtt,"connection_timeouts",s->mqtt_connection_timeouts) && add_u64(mqtt,"enqueue_stalls",s->mqtt_enqueue_stalls) &&
        add_u64(mqtt,"teardown_errors",s->mqtt_teardown_errors) &&
        (s->mqtt_last_error_known ? cJSON_AddNumberToObject(mqtt,"last_error_type",s->mqtt_last_error_type) : cJSON_AddNullToObject(mqtt,"last_error_type")) &&
        (s->mqtt_last_error_known ? cJSON_AddNumberToObject(mqtt,"last_error_code",s->mqtt_last_error_code) : cJSON_AddNullToObject(mqtt,"last_error_code")) &&
        (s->mqtt_outbox_known ? cJSON_AddNumberToObject(mqtt,"outbox_bytes",s->mqtt_outbox_bytes) : cJSON_AddNullToObject(mqtt,"outbox_bytes")) &&
        add_u64(mqtt,"reconnects",s->mqtt_reconnects) && cJSON_AddNumberToObject(mqtt,"pending",s->mqtt_pending) &&
        (s->last_mqtt_enqueue_known ? add_u64(mqtt,"last_enqueue_uptime_ms",s->last_mqtt_enqueue_ms) : cJSON_AddNullToObject(mqtt,"last_enqueue_uptime_ms") != NULL) &&
        (s->last_mqtt_ack_known ? add_u64(mqtt,"last_ack_uptime_ms",s->last_mqtt_ack_ms) : cJSON_AddNullToObject(mqtt,"last_ack_uptime_ms") != NULL);
    cJSON *memory=ok ? cJSON_AddObjectToObject(root,"memory") : NULL;
    ok = memory && cJSON_AddNumberToObject(memory,"free_heap",s->free_heap) &&
        cJSON_AddNumberToObject(memory,"minimum_free_heap",s->minimum_free_heap) &&
        cJSON_AddNumberToObject(memory,"largest_free_block",s->largest_free_block);
    if (ok && s->sensor) {
        char data[DEVICE_DIAGNOSTICS_SENSOR_BYTES];
        memset(data,0xff,sizeof(data));
        ok = s->sensor(data,sizeof(data),s->sensor_context);
        char *end = ok ? memchr(data,0,sizeof(data)) : NULL;
        cJSON *sensor = end && bounded_depth(data,end) ? cJSON_ParseWithLengthOpts(data,(size_t)(end-data)+1,NULL,true) : NULL;
        if (!cJSON_IsObject(sensor)) { cJSON_Delete(sensor); ok=false; }
        else if (!cJSON_AddItemToObject(root,"sensor",sensor)) { cJSON_Delete(sensor); ok=false; }
    } else if (ok) {
        cJSON *sensor=cJSON_AddObjectToObject(root,"sensor");
        ok = sensor && cJSON_AddStringToObject(sensor,"status","unknown");
    }
    if (ok) ok = cJSON_PrintPreallocated(root,buffer,(int)size,false);
    cJSON_Delete(root);
    return ok;
}
