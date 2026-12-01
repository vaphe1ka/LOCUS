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

[Issue #3](https://github.com/VadimAlekseyevich/LOCUS/issues/3) records the
closure of the refactor program. All three CI workflows passed on
[d3a33f5](https://github.com/VadimAlekseyevich/LOCUS/commit/d3a33f5):
[Windows (73/73)](https://github.com/VadimAlekseyevich/LOCUS/actions/runs/46754146367),
[portable core](https://github.com/VadimAlekseyevich/LOCUS/actions/runs/46754146276),
[private backend](https://github.com/VadimAlekseyevich/LOCUS/actions/runs/46754148493).

The final Windows regression came from persistent catalog summary reuse:
cached generic path spelling could replace the enumerated native chart path
after an inactive rename. The fix preserves native path identity and adds
cache and editor workflow regressions. All scoped engineering tasks are
complete.

The owner confirmed working Bluetooth reconnect/disconnect after the raylib
teardown fix; no repeat of the same manual test is required absent regression.
Physical latency, disk-fault tests, full DPI coverage and clean-machine
packaging are separate [Windows/release acceptance](WINDOWS_ACCEPTANCE.md),
not unfinished general refactoring.

New engineering tasks require a concrete reproducible defect, data-contract
violation, measured bottleneck or product requirement. Product work lives in
[ROADMAP](ROADMAP.md).
