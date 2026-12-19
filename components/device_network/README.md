# Device network

This component manages connection to a saved Wi-Fi network and a protected
setup and recovery access point. It is independent of the device application,
HTTP interface, journal, OTA and sensors.

## Usage

The application supplies `NetworkSettings`: loading and saving credentials and
the AP password are synchronous and may include recovery of an interrupted
transaction. `NotFound`, corruption and storage errors are distinguished; the
component does not write defaults on error. The application sets the AP password.

`PersistentSettings` implements this interface using `device_storage::KeyValueStore`.
Key names and the initial AP password are supplied through
`PersistentSettingsConfig`. All adapters for one store must share a
`StorageFaultLatch` for the duration of a boot and serialize transactions. By
default, an ambiguous write or erase blocks access until reboot; a remaining
guard then restores the previous connection. If the guard has already been
removed, the new settings remain. `LegacyReadback` is only for existing formats
with the old policy: matching readback after an error does not prove durability
across reboot.

Create one process-lifetime `NetworkOwner`. One task calls `start()` and `poll()`
serially; after a partial `start` failure, retry and resource release are not
supported. The component creates the default event loop and STA/AP interfaces
and is the sole Wi-Fi owner in the process. An existing default event loop is
currently treated as an initialization error. The application initializes the
NVS required by ESP-IDF Wi-Fi beforehand; initialization failure does not require
automatically erasing NVS.

Configuration specifies the hostname, SSID and AP client limit (1–4); the
password comes from `NetworkSettings`. The AP always uses WPA2 and address
`192.168.4.1/24`. The hostname is exposed through the snapshot for application
mDNS; the component does not configure mDNS. SSID/hostname and password are
validated before the radio starts. Passwords are excluded from snapshots,
observers and logs. `WifiStatus::intentional_reconnect` marks station recovery
after intentional reconfiguration or lost network events and clears on IP
acquisition. It can suppress false connection-loss events.

`NetworkConfig::disable_power_save` defaults to false and preserves the SDK
setting for existing consumers. When explicitly enabled, the owner requests
`WIFI_PS_NONE` after each radio start. Snapshots report the queried actual mode
or unknown and separately report a failed request; a failure does not erase
settings or start a second owner. `NetworkDiagnostics` distinguishes raw driver
events from accepted, lost and discarded queue events, actual connect calls and
IP transitions. A disconnect boundary is an observed gate transition, not proof
that the device deliberately caused the event. Reason counters and timestamps
describe observations rather than confirmed causes.

`IP_EVENT_STA_LOST_IP` can be delayed. The owner checks the current station IP,
event sequence and queue before reconciling; an unavailable netif query remains
unknown and is retried. A valid current address is not disconnected merely due
to the delayed event. A pending reconciliation prevents granting a network hold.

An optional observer is registered at creation and outlives the owner. It runs
after snapshot publication and outside the mutex, including for the initial
state. It may read the snapshot, but must not block the owner, call `poll`,
acquire a hold or destroy the object. Its network data is limited to indicator
state and whether the AP is running.

`reserve` reserves a network command; `finish_response` activates it only after
the response is successfully sent. `begin_hold` issues a token when the radio is
stable and blocks network transitions; call `end_hold` with the same token when
finished. A stale token cannot release a newer hold. Wi-Fi event processing and
the recovery AP lifetime are suspended during a hold.
`begin_background_work`/`end_background_work` provide mutual exclusion with a
hold and must be called in the owner task outside `poll`.

## Tests

```sh
cmake -S components/device_network -B /tmp/device-network-build
cmake --build /tmp/device-network-build
ctest --test-dir /tmp/device-network-build --output-on-failure
```

Host tests run the production owner with substitute ESP-IDF/FreeRTOS functions.
`examples/network_smoke` demonstrates ESP-IDF integration. Set an AP password
in `menuconfig` before running on a board; the example does not start the AP
with an invalid default password. It does not include a web setup interface.
