# esp-device-components
Reusable ESP-IDF components for device management, networking, OTA updates, and event logging.

## Components

- [`event_journal`](components/event_journal/README.md) — persistent event storage,
  bounded publishing and subscription, and common event identifiers.
- [`device_time`](components/device_time/README.md) — monotonic and UTC time
  tracking with an ESP-IDF SNTP adapter.
- [`device_network`](components/device_network/README.md) — Wi-Fi station and
  protected provisioning access point with a project-provided settings adapter.
- [`device_auth`](components/device_auth/README.md) — administrator sessions,
  password verification, CSRF tokens and secure random generation.
- [`device_ota`](components/device_ota/README.md) — update transactions,
  recovery journal and ESP-IDF OTA target and boot guard.
- [`device_storage`](components/device_storage/README.md) — configurable
  ESP-IDF NVS blob storage and a portable key/value interface.
- [`device_tls`](components/device_tls/README.md) — persistent TLS identity
  with an ESP-IDF certificate backend.
- [`device_mqtt`](components/device_mqtt/README.md) — MQTT configuration and
  connection transport with bounded delivery handling.
- [`device_web`](components/device_web/README.md) — HTTPS management routes and
  a configurable provisioning, authentication and OTA portal.

## ESP-IDF integration

Set `EXTRA_COMPONENT_DIRS` to this repository's `components` directory before
including ESP-IDF's `project.cmake`. Add the required components to the
application's component dependencies. `event_journal` also needs an
implementation of `event_journal::Storage`. Each component's standalone host
tests are documented in its README.

## Continuous integration

GitHub Actions builds and tests each component independently in Debug and
Release configurations. When adding a component with standalone host tests, add
it to the matrix in `.github/workflows/components.yml`.
