# device_diagnostics

Transport-independent heartbeat encoder and monotonic scheduler for ESP devices.
The caller supplies a device-specific bounded-buffer sensor callback and sends the
result through its existing MQTT owner; the component creates no connections,
tasks, queues, commands, watchdogs or restart policy.

`device_diagnostics_due` emits immediately on connection, every 60 seconds while
connected, and immediately after reconnect. Offline heartbeats are not queued.
The caller supplies a boot-local heartbeat sequence independent of measurement
sequences. `device_diagnostics_encode` uses a caller-owned output buffer, returns
failure if serialization or the sensor callback fails, and releases cJSON data.
The sensor JSON has a maximum size of 1024 bytes and metadata strings are limited
to 127 bytes. The callback must bound its own execution and allocations and must
not emit credentials or other secrets. The encoder validates a complete JSON object.

Schema v1 contains identity, boot/session/sequence, uptime, UTC or explicit null,
reset reason, Wi-Fi, MQTT, heap, optional task progress and the device sensor
object. All uint64 fields use decimal strings. `last_enqueue_uptime_ms` records
enqueue acceptance and `last_ack_uptime_ms` records broker PUBACK; neither proves
downstream storage. `dropped` records messages abandoned without a processed
PUBACK; if a notification was lost, a dropped message may actually have reached
the broker. Notification overflow has its own counter and is not itself a drop.
Unknown time or acknowledgement is null. A sensor callback
owns sensor validity and freshness; absence of a callback yields `status: unknown`.

Consumers must configure a per-device topic and ACL, bound in-flight messages,
invalidate observations across sessions, and tolerate QoS 1 duplicates.
