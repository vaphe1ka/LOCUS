# LOCUS — Engineering status

The broad T01–T16 refactor audit is retired. Its original criteria and
implementation history remain available in [Git history](https://github.com/VadimAlekseyevich/LOCUS/blob/7aee1f32/docs/REFACTORING_PLAN.md).
Do not reopen the audit as a perpetual refactoring project.

The last two scoped implementation tasks are complete:

- Saved COMPARE references are prepared on bounded generation-checked
  workers ([c94505d](https://github.com/VadimAlekseyevich/LOCUS/commit/c94505d)).
- Returning to a dirty editor workspace restores audio on the cancellable
  open worker without discarding drafts, cursor or history
  ([fc16d1a](https://github.com/VadimAlekseyevich/LOCUS/commit/fc16d1a)).

[Issue #3](https://github.com/VadimAlekseyevich/LOCUS/issues/3) is the
authoritative closure record: close it only after Windows, portable core
and backend CI succeed on the relevant code. Implementation completion
does not establish test success.

Current code `c94505d`: portable core and private backend passed; [Windows CI](https://github.com/VadimAlekseyevich/LOCUS/actions/runs/46744783753) failed (72/73). `locus_editor_to_play_to_results_journey` first fails at `Song Setup > Easy switches standalone chart`; later assertions fail too. This also fails on `0d04fc5` and `fc16d1a`. The asynchronous inactive rename scans a fresh catalog using the persistent cache; reused records could retain generic slash-separated paths instead of the native path from current enumeration. The scan now adopts the enumerated chart path even when reusing summary metadata. Dedicated cache and editor workflow regressions check native path identity. Keep #3 open until Windows, portable and backend CI verify the fix.

The owner confirmed working Bluetooth reconnect/disconnect after the raylib
teardown fix; no repeat of the same manual test is required absent regression.
Physical latency, disk-fault tests, full DPI coverage and clean-machine
packaging are separate [Windows/release acceptance](WINDOWS_ACCEPTANCE.md),
not unfinished general refactoring.

New engineering tasks require a concrete reproducible defect, data-contract
violation, measured bottleneck or product requirement. Product work lives in
[ROADMAP](ROADMAP.md).
