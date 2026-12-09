# Event journal

This component stores a bounded event journal and manages cursors, rotation,
queueing and subscription. Its core is independent of Finger Gate, HTTPS,
tokens, ESP-IDF and specific event types. ESP-IDF integration is provided through
`CMakeLists.txt`; the application supplies a `Storage` implementation.

## Data and compatibility

The current storage profile uses 4096-byte sectors, 512-byte records and a
67-sector partition. Each record has a `Cursor` and a byte array. The core
reserves bytes `0–5` (format identifier and version), `12–23` (cursor) and
`508–511` (CRC); the application encodes its fields in the remaining bytes.
Metadata and record format are compatible with existing Finger Gate firmware.
If metadata is unrecognized, initialization checks the entire partition: a
nonempty partition returns `Corrupt` without erasing it, while a new empty
partition is initialized. Older firmware versions could erase a partition with
unrecognized metadata; an upgrade does not change the behavior of an already
installed old version after rollback.

`Store::append_once` searches and writes under one lock. A duplicate is detected
only among retained records in the current epoch; the previous record may no
longer exist after rotation or clearing. A write error does not guarantee that
the event was not stored. A successful duplicate does not send another notice.

`visit_after` delivers records one at a time without a second copy of the full
page. Its callbacks run under the store lock and must not call store methods.
`visit_before` reads newest to oldest; a zero cursor starts at the end.
`retained_bounds` and `tail_cursor` return boundaries without loading full records.
`snapshot` captures an index and boundaries; `visit_snapshot_after` reads bounded
pages from it. A record moved by rotation is located again; reading fails if it
has been evicted or the epoch has changed. `visit_snapshot_after` callbacks also
run under the lock: perform network sends after the method returns.
`Publisher` callbacks may unsubscribe, but must not synchronously re-enter
publication, clearing or subscription registration.

Common event and OTA reason codes are defined in `include/event_journal/events.hpp`.
Their numeric values are stable. Application-specific events are defined by the
application and are not component dependencies.

`codec.hpp` provides a Finger Gate-compatible v1 codec; unknown extension
versions are ignored without losing base fields. `kUnknownElapsedMs` means uptime
is unknown, for example when importing an old OTA snapshot. Old firmware that
displayed uptime without checking this value cannot show such a record as
unknown. Do not use imports with this marker when an older device version reads
the journal and must display imported records correctly.

`EspStorage` uses the specified ESP-IDF partition name and does not erase it on
creation. `NetworkTransitions` detects stable transitions with configurable
delay and minimum interval. The first connection and intentional network
operations do not create a connection-loss event. Pass `intentional=true` for a
known reconfiguration; the caller writes to flash outside network callbacks.
Choose intervals appropriate for flash wear and the application.

## Host tests

```sh
cmake -S components/event_journal -B /tmp/event-journal-build
cmake --build /tmp/event-journal-build
ctest --test-dir /tmp/event-journal-build --output-on-failure
```
