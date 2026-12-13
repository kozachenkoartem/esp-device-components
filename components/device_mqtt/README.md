# device_mqtt

`device_mqtt` is a generic publish-only MQTT 3.1.1 component. The consuming
firmware owns the `Client`, ESP adapter, callback context, and queue for the
entire board boot. It validates one immutable boot configuration and starts
exactly one ESP-MQTT client. A second `start()` or any `restart()` is
rejected.

After a successful start, the adapter never stops, destroys, reconfigures, or
explicitly reconnects the ESP-MQTT client. ESP-MQTT native automatic reconnect
handles Wi-Fi, network, and broker interruptions. Runtime settings must be
persisted for the next reboot; they cannot modify active credentials, broker,
or topic configuration.

The callback only places bounded notices on the client queue. Each overflow
advances a notice epoch; the owner discards the extracted and queued notices
from the older epoch, so a late callback cannot carry stale delivery results
into a later worker run. Overflow is recorded in diagnostics without recreating
the client. The owner task calls `poll()` to process notices, drain the bounded RAM
publish queue, and expire in-flight messages. QoS is always 1. A PUBACK proves
broker receipt, not exactly-once or downstream persistence; consumers should
deduplicate event IDs and recover missing history using REST.

ESP builds require `CONFIG_MQTT_REPORT_DELETED_MESSAGES`; deleted native outbox
entries are reported as delivery failures. `EspMqttWorker` is the dedicated
FreeRTOS owner of `Client::run()` and the MQTT port. Host tests use the
`WorkerWaker` seam and call `run()` deterministically.

The native outbox and in-flight tracking are bounded and lossy. Queue pressure,
outbox deletion, and timeout increment diagnostics; no offline queue is
persisted. The retained QoS 1 LWT is configured from boot settings. TCP remains
the default; an application can explicitly select TLS and supply a PEM CA
certificate. The adapter retains the CA for the client lifetime and leaves
server hostname validation enabled. An experimental VFD application has connected
to a broker on an ESP32-C3; reconnect and failure paths still require device
testing. Credentials are accepted only as configuration and are
never returned by diagnostics or logged by this component.

This component is publish-only: it registers no subscription or control
callback. Its application must define a per-device topic prefix, broker ACL,
and recovery path. A QoS 1 PUBACK proves only broker receipt, so consumers must
deduplicate stable application event IDs and obtain missed history from the
application's authoritative event API. Runtime configuration remains immutable
for the active client; persist a validated replacement and restart safely to
apply it.

An application may install a process-lifetime `EspMqttEventTap` before start.
The tap runs synchronously on the ESP-MQTT event thread and must not block or
retain event pointers; it must immediately copy bounded data into its own queue.
This hook alone does not subscribe, configure TLS or change publish-only defaults.
