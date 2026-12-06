# TDD Evidence

## 2026-12-06: callback overflow linearization

- RED: after adding the deterministic `after_notice_validation` barrier, the
  component host test aborted: a callback PUBACK overflow advanced the epoch
  after validation and the extracted PUBACK was still committed.
- GREEN: `Client::run()` revalidates after the barrier and rolls back the
  extracted-notice diagnostics and in-flight mutations if the epoch advances
  during application. The test asserts `delivered == 0` after the stale PUBACK.
- Contention evidence: `NativeLockPort` retains its simulated native mutex
  while waiting on a separate gate, emits a callback under that mutex, retains
  the queued publish while disconnected, observes queue pressure, then enqueues
  only after a Connected notice. It asserts one start and no additional
  reconnect count.
- Verification: `device_mqtt` Debug and Release host builds and tests passed.
- Full host matrix status: all non-web component Debug and Release jobs passed;
  `device_web` could not configure because this environment has neither
  `libcjson-dev` nor `ESP_IDF_SOURCE_PATH`.
