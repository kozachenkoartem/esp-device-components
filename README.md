# esp-device-components
Reusable ESP-IDF components for device management, networking, OTA updates, and event logging.

## Components

- [`event_journal`](components/event_journal/README.md) — persistent event storage,
  bounded publishing and subscription, and common event identifiers.

## ESP-IDF integration

Set `EXTRA_COMPONENT_DIRS` to this repository's `components` directory before
including ESP-IDF's `project.cmake`. Add `event_journal` to the application's
component dependencies and provide an implementation of `event_journal::Storage`.
The component's standalone host tests are documented in its README.
