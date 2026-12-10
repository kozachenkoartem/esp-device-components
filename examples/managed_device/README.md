# Managed device: ESP32-C3

This example combines persistent NVS network settings, administrator auth,
TLS, a recovery AP and OTA. It targets ESP-IDF 5.5.3 and an ESP32-C3 with 4 MB
flash; its partition table has two OTA slots. NVS initialization does not erase
data automatically. The `dev_example` namespace does not isolate capacity: the
shared NVS partition remains limited.

## Build and configuration

Activate ESP-IDF and set the **Managed device example** options in
`idf.py menuconfig`: hostname, recovery AP SSID and password, administrator
username and initial password. The AP password must be 8–63 printable ASCII
characters. Empty passwords are provided for CI builds: they do not start the
portal on a clean device. The initial administrator password must be changed
at first login.

`sdkconfig` and the built image contain the configured bootstrap credentials;
keep them secret and do not publish them. Before production use, define your own
provisioning, secret storage and flash protection policy. DRBG is initialized
before the radio is enabled; TLS identity is stored in NVS and is not replaced
automatically if its record is corrupt.

```sh
idf.py -C examples/managed_device menuconfig
idf.py -C examples/managed_device build
```

Build and install the example only on a designated board with a compatible
partition table. The standard full-flash command may change the bootloader and
partition table; to preserve an existing device, first establish a separate
flashing and recovery procedure.

Connect to the configured recovery AP, open `https://192.168.4.1/`, sign in,
change the initial password and enter the STA SSID/password. After reboot, the
network connects using NVS settings. HTTPS uses a self-signed certificate. The
status page shows the current OTA slot; on first startup without OTA metadata,
select **Confirm current firmware** before uploading an image. OTA requires
confirmed firmware, retains a network hold and performs boot validation after
reboot. The example stores boot, stable network transition and OTA events in
the `audit` partition. The latest OTA snapshot in NVS is retained for old
firmware compatibility and imported idempotently into history; older attempts
made by old firmware cannot be recovered. The initial connection and intentional
reconfiguration are not treated as connection loss. The example intervals are
starting values and must be measured for the actual device. This example does
not define application APIs for sensors or meter recording.

## Time and MQTT

The authenticated management page includes Time and MQTT settings. The default
time server is `pool.ntp.org`; changing it saves the value in NVS and applies it
without reboot. Time is unknown until synchronization succeeds.

MQTT is disabled until configured. Enter a broker, port, username, password and
topic prefix in the management page. The password is never returned by the API;
leaving it unchanged preserves the saved value. Saving settings restarts the
device after the response, then starts the MQTT transport with those settings.
The configured hostname is used as the MQTT client ID and must be unique at the
broker. The example publishes retained online/offline availability to
`<topic_prefix>/availability`; it does not publish sensor measurements.
MQTT uses unencrypted TCP as described in the `device_mqtt` component README.
The time and MQTT records share the example's NVS namespace with other settings;
storage errors are reported rather than automatically clearing the partition.

The settings codec has a host test:

```sh
cmake -S examples/managed_device/tests -B /tmp/managed-device-tests
cmake --build /tmp/managed-device-tests
ctest --test-dir /tmp/managed-device-tests --output-on-failure
```
