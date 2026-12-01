# LOCUS — Roadmap

LOCUS is pre-release. This document contains upcoming product work, not a
history of completed implementation. Current behavior and contracts live in
[GDD](GDD.md), [architecture](ARCHITECTURE.md), [difficulty](CHART_DIFFICULTY.md)
and [online architecture](ONLINE_ARCHITECTURE.md). Concrete regressions are
tracked in GitHub Issues; see [engineering status](REFACTORING_PLAN.md).

## 1. Gameplay and mapping

- Calibrate Difficulty V5 and Performance V2 on matched-density patterns and
  real attempts (streams, jacks, alternating keys, diagonals, stamina).
  Reading remains a separate diagnostic.
- Play representative osu!taiko conversions and improve comfort/diversity
  from observed problems. Preserve every original hit and its timestamp.
- Validate dense route rendering, feedback, HUD, waveform and metronome on
  real recordings and displays. Improve tools and visuals from player and
  mapper feedback, not speculative rewrites.
- Build a representative local chart collection and validate progression.

## 2. Private online playtest and ranking

The native private vertical slice is implemented: sign-in, catalog, map
download, server-issued play, replay upload and verified scores; editor
publication, score history, revision leaderboards, profiles and global
ranking are also available. The first Windows/WSL sign-in → download →
HD play → verified result succeeded (10.7 PP).

- Complete the remaining [private stand acceptance](../infra/dev/README.md):
  rates, RD, retry/outbox across restarts, editor publication, second account,
  ranked approval and profile/leaderboard updates.
- Calibrate PP and eligibility; add incremental ranking projection when
  justified, moderator authorization, audit and anomaly review.
- Keep the offline game independent and keep the online workflow in the game.

## 3. Release and public service

- Complete the relevant [Windows acceptance](WINDOWS_ACCEPTANCE.md): measured
  input/audio timing, disk-fault recovery, physical DPI/Unicode and GUI
  usability, full-frame/memory profiling, clean-machine portable ZIP.
- First public Windows release: onboarding, known limitations, dependency
  notices, version and reproducible tagged build.
- Before public online hosting: production identity, quotas, storage
  reconciliation/GC, backup, monitoring, abuse/security tests, moderation,
  privacy and actual [copyright/reporting workflows](../README.md#community-chart-packs-with-music--future-hosting-policy).
  Public hosting is not enabled by the private playtest.

Release/ranked acceptance is not a prerequisite for ordinary feature
development. Optimize measured bottlenecks and fix reproducible defects.
Before the first release, incompatible data changes are allowed; report
them and update the contract and examples in the same commit.
