#include "device_diagnostics.h"
#include "cJSON.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int allocation_limit, allocation_count, active_allocations;
static void *test_malloc(size_t size)
{
    if (allocation_count++ >= allocation_limit) return NULL;
    void *result=malloc(size);
    if (result) ++active_allocations;
    return result;
}
static void test_free(void *value)
{
    if (value) --active_allocations;
    free(value);
}

static bool sensor(char *buffer, size_t size, void *context)
{
    (void)context;
    int count=snprintf(buffer,size,"{\"status\":\"valid\",\"pulse_total\":\"42\"}");
    return count>0 && (size_t)count<size;
}

static bool sensor_failure(char *buffer, size_t size, void *context)
{
    (void)buffer;
    (void)size;
    (void)context;
    return false;
}

static bool sensor_deep(char *buffer, size_t size, void *context)
{
    (void)context;
    if (size<64) return false;
    strcpy(buffer,"{\"x\":[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]}");
    return true;
}

int main(void)
{
    device_diagnostics_schedule_t schedule = {0};
    assert(!device_diagnostics_due(&schedule, false, 0));
    assert(device_diagnostics_due(&schedule, true, 0));
    assert(!device_diagnostics_due(&schedule, true, 59999));
    assert(device_diagnostics_due(&schedule, true, 60000));
    assert(!device_diagnostics_due(&schedule, false, 90000));
    assert(!device_diagnostics_due(&schedule, false, UINT64_MAX));
    assert(device_diagnostics_due(&schedule, true, 1));
    assert(!device_diagnostics_due(&schedule, true, 1));

    device_diagnostics_snapshot_t snapshot = {
        .device_id="meter-test", .device_type="electricity_meter", .mode="test",
        .firmware_version="1.0", .boot_id="abcdef", .reset_reason="power_on",
        .connection_seq=42, .sequence=UINT64_MAX, .uptime_ms=60000,
        .wifi_connected=true, .wifi_rssi_known=true, .wifi_rssi=-64, .wifi_reconnects=8,
        .mqtt_connected=true, .mqtt_errors=2, .mqtt_acks=4, .mqtt_dropped=1,
        .last_mqtt_ack_known=false, .free_heap=50000, .minimum_free_heap=30000,
        .sensor=sensor,
    };
    char buffer[2048];
    assert(device_diagnostics_encode(&snapshot, buffer, sizeof(buffer)));
    cJSON *root=cJSON_Parse(buffer); assert(root);
    assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(root, "observed_at")));
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(root,"sequence")->valuestring,"18446744073709551615"));
    assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root,"mqtt"),"last_ack_uptime_ms")));
    assert(!strcmp(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(root,"sensor"),"pulse_total")->valuestring,"42"));
    cJSON_Delete(root);
    assert(!device_diagnostics_encode(&snapshot, buffer, 16));
    snapshot.sensor=sensor_failure;
    assert(!device_diagnostics_encode(&snapshot, buffer, sizeof(buffer)));
    snapshot.sensor=sensor;
    char oversized[512];memset(oversized,'x',sizeof(oversized)-1);oversized[sizeof(oversized)-1]=0;
    snapshot.device_id=oversized;
    assert(!device_diagnostics_encode(&snapshot, buffer, sizeof(buffer)));
    snapshot.device_id="meter-test";snapshot.sensor=sensor_deep;
    assert(!device_diagnostics_encode(&snapshot, buffer, sizeof(buffer)));
    snapshot.sensor=sensor;
    cJSON_Hooks hooks={test_malloc,test_free};cJSON_InitHooks(&hooks);
    for (allocation_limit=0;allocation_limit<100;++allocation_limit) {
        allocation_count=active_allocations=0;
        (void)device_diagnostics_encode(&snapshot,buffer,sizeof(buffer));
        assert(active_allocations==0);
    }
    cJSON_InitHooks(NULL);
    return 0;
}
