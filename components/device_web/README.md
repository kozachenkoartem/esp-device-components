# device_web

A shared HTTPS layer for authentication, network commands and OTA. `AuthHttp`
and `NetworkHttp` use `device_auth` and `device_network`; `Management` registers
common routes on an already running ESP-IDF HTTPS server. `default_page()`
returns the built-in page; an application may supply its own page and register
additional handlers.

Before login the common page shows only the login form; afterward it provides
network, OTA, journal and account sections. When `ManagementConfig::time` and
`ManagementConfig::mqtt` are supplied, Time and MQTT sections are also available;
without the corresponding port their buttons are hidden and the route returns
404. `rssi_dbm` in `/api/status` JSON is displayed as Signal in dBm, with an
indicative label: at least -60 is strong, -75 through -61 is weak, and below
-75 is very weak. Unknown values show neither the numeric value nor a label.

An application may supply a static `ManagementConfig::extension_script`: its
`globalThis.deviceExtension(root, call, show)` function is called after login and
may return a cleanup function called on logout or session expiry. Optional
`globalThis.deviceEventLabel(event)` and `globalThis.deviceEventSource(event)`
provide labels for application event codes and sources. The script is accessible
before login and must not contain device data or secrets; application APIs must
enforce authorization themselves. `default_stylesheet()` returns the shared dark
style; pass it in `ManagementConfig::stylesheet` if the page loads
`/device/style.css`. Colors use `--device-*` CSS variables, and active buttons
provide visual feedback. Styles are embedded in firmware and need no network.
Set `max_uri_handlers` to at least `Management::kRouteCount` plus the number of
application routes.

Optional `ManagementConfig::time` takes a process-lifetime `TimePort`. The common
page then shows Time and uses authenticated `GET /api/time` and `POST /api/time`
with JSON `{"server":"..."}`. Writes check origin and CSRF. The application
validates and saves the server; `time_status()` returns `TimeStatus`: `server`,
boolean `available`, `synchronized`, `settings_error`, `reboot_required`, and
`attempt_age_ms`, `utc_ms` and `last_sync_age_ms` (numbers or null). When
`synchronized=false` the page shows waiting, then no response after 30 seconds;
late synchronization is possible. Without a port the endpoint returns 404 and
the section is hidden. After a save returns `RestartRequired`, the handler calls
`finish_response` after attempting to send the response; the application is
responsible for a safe reboot.

Optional `JournalPort` serves authenticated `GET /api/device/events` in pages
of up to 32 records using an opaque `?after=epoch:sequence` cursor. The common
portal uses `?before=0:0` for the newest page and `?before=<next_before>` for
older events. Custom adapters must implement `JournalPort::read_before` to
support this mode. A stale cursor returns 409 and an unavailable journal returns
503. `JournalStorePort` adapts v1 `event_journal::Store`. JSON includes only
specified typed fields; `subject` and `slot` are emitted only for codes in
`journal_subject_allowlist`. Invalid UTF-8 and oversized `subject` values are
not emitted. `elapsed_ms` is null when uptime is unknown. The application chooses
which fields may be published and must not put passwords, tokens or other secrets
in them. The portal displays values as text only. Optional `mdns_esp.hpp`
advertises HTTPS with configurable hostname, name and port; applications using
it must separately include the ESP-IDF `mdns` component. Advertisement failure
need not stop HTTPS.

The application creates process-lifetime objects, passes `AuthHttp`,
`NetworkHttp`, `ManagementPort` and `ManagementConfig`, then calls
`register_routes(server)`. The context, page, TLS certificate and private key
must live until the server stops and all handlers finish. Do not destroy objects
or stop the server from their callbacks. On registration failure the component
tries to unregister previously added routes; if unregistration fails, keep the
object alive until the server stops. During normal shutdown, stop accepting
requests, wait for handlers and unregister routes before freeing the context.

All callbacks are synchronous and run in the HTTP server task. They must not
hold a mutex while waiting for the network owner or re-enter an HTTP handler.
`NetworkPort::reserve` reserves a command; `finish_response` activates it only
after a successful response. `ManagementPort::confirm_baseline` must check boot
state and acquire a network hold. `OtaPort` acquires a hold before writing and
releases it after abort; after selection or an uncertain result the hold remains
until reboot. The restart task must not reference an `OtaPort` destroyed after
request handling.

`restart_task` takes a process-lifetime `RestartPolicy`, waits for OTA to finish,
allows bounded time to send the response and retries the safe-preparation
callback until reboot succeeds. The application owns output safety, device state
and watchdog handling. `device_ota::KvAudit` stores one latest OTA attempt with
an idempotent outcome; use it with only one serialized journal and do not replace
the record until the previous journal is cleared. An audit write error blocks it
until reboot. This bounded storage does not replace a full event history.

```sh
cmake -S components/device_web -B /tmp/device-web-build -DESP_IDF_SOURCE_PATH="$IDF_PATH"
cmake --build /tmp/device-web-build
ctest --test-dir /tmp/device-web-build --output-on-failure
```

On the host, `libcjson-dev` can be installed instead of ESP-IDF cJSON. See
`examples/managed_device` for a complete ESP32-C3 example.
