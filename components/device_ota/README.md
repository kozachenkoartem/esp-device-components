# device_ota

Reusable OTA transaction, version-1 journal and recovery, boot health policy,
and ESP-IDF update target and boot guard. Applications provide storage, audit,
safe-restart and transport adapters. The journal policy defines the image size
limit and two allowed partition subtypes; the guard takes a readiness mask and
deadline. The 48-byte journal encoding is stable and independent of storage key.

Keep the journal storage, fault latch, target audit and target alive for the
entire transaction. Serialize journal access and OTA/recovery operations in the
application. Share one fault latch across every journal for the same persistent
store until reboot. A failed write or erase is ambiguous, even if a read returns
the expected value: the latch blocks further operations until storage has been
reinitialized after reboot. The audit adapter must durably deduplicate records
before reporting success. `EspBootGuard` and its restart callback context must
remain alive for the whole process, including its asynchronous task.
The boot guard retries the restart callback until it succeeds, feeding its
watchdog user while waiting. The callback should inhibit actuators before it
returns failure and complete within the configured watchdog timeout.
An ESP target is single-use, including when its first `begin` fails; create a
new one for each attempt. Call `EspBootGuard::start` at most once per instance.

`JournalAudit` writes OTA events idempotently to `event_journal`.
`MirroredJournalAudit` first imports the latest `KvAudit` snapshot, then writes
to the legacy KV store and the history. A history write failure blocks the
adapter until reboot; import can be retried after reboot. The caller must
serialize these operations with the OTA journal and reconciliation. The old
`KvAudit` retains only the latest attempt: earlier attempts cannot be recovered
after rollback to older firmware. Imported records have unknown time; use import
only where the old firmware does not read the journal or correctly displays
`event_journal::kUnknownElapsedMs`.
When an OTA slot has no recorded state, the guard keeps OTA blocked while
allowing a readiness-gated baseline recovery. After independently validating
and durably confirming the running slot, the application must call
`baseline_confirmed()`. Other state-read errors stay blocked for the boot.

The caller owns transport cleanup, network hold, actuator inhibition and restart
coordination. Keep the hold until restart for either selection outcome, including
an uncertain result. `OtaTransaction` must be destroyed before releasing the
hold so an incomplete flash operation is aborted first.

Host tests:

```sh
cmake -S components/device_ota -B build/device_ota -DCMAKE_BUILD_TYPE=Debug
cmake --build build/device_ota
ctest --test-dir build/device_ota --output-on-failure
```

`examples/ota_smoke` demonstrates component integration without writing flash.
