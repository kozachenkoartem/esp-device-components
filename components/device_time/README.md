# Device time

This component provides monotonic time since boot, a UTC synchronization flag
and an ESP-IDF SNTP adapter. UTC is unknown until the first SNTP notification;
afterward the current system time is used, including corrections. The age of the
last synchronization is measured using the monotonic clock.

## Using ESP-IDF

After initializing ESP-NETIF and the event loop, call
`device_time::SntpService::instance().start()`. The default server is
`pool.ntp.org`; pass another server string to `start` if needed. Startup does
not wait for synchronization. `snapshot()` returns uptime, optional UTC and
optional synchronization age in milliseconds.

`SntpService` is the sole process-lifetime owner of ESP-NETIF SNTP. Repeated
startup with the same server is idempotent; another server and concurrent startup
during initialization are rejected. If other code already owns SNTP,
initialization fails without stopping it. Other subsystems must not change or
stop SNTP after this component starts successfully. `reconfigure(server)` stops
the previous client and starts another without rebooting; previously known UTC
is retained. `attempt_synchronized()` indicates a synchronization notification
after the latest configuration; `attempt_age_ms()` reports its age using the
monotonic clock. The application stores the server address and passes it to
`start()` on the next boot. `device_time::valid_server()` in
`device_time/server.hpp` validates hostnames and IPv4 addresses.
Neither `start` nor `reconfigure` waits for a response; synchronization may occur
after a timeout. When changing DNS servers quickly, ESP-IDF's SNTP client may
accept a delayed response from the previous server. Other SNTP owners must
coordinate initialization with this service: checking for an already running
client is not an inter-module lock.

SNTP does not authenticate the network time source. The component does not
manage time zones or use UTC for hardware control timers.

ESP32-C3 example: `idf.py -C examples/time_smoke build`. The application needs a
network interface and connection; the example does not configure Wi-Fi itself.

## Tests without ESP-IDF

```sh
cmake -S components/device_time -B /tmp/device-time-build
cmake --build /tmp/device-time-build
ctest --test-dir /tmp/device-time-build --output-on-failure
```

Tests run the production SNTP adapter with substitute ESP functions; no network
requests are made.
