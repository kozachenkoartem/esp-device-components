# esp-device-components
Reusable ESP-IDF components for device management, networking, OTA updates, and event logging.

## Components

- [`event_journal`](components/event_journal/README.md) — persistent event storage,
  bounded publishing and subscription, and common event identifiers.
- [`device_time`](components/device_time/README.md) — monotonic and UTC time
  tracking with an ESP-IDF SNTP adapter.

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
