# LOCUS — Roadmap

Current gameplay, formats and ownership are described in [GDD](GDD.md),
[architecture](ARCHITECTURE.md), [chart format](CHART_FORMAT.md) and
[Difficulty V5](CHART_DIFFICULTY.md). The [engineering backlog](REFACTORING_PLAN.md)
tracks concrete remaining defects. The game is pre-release.

## 1. Targeted stability and release QA

The local game, editor, native menus, compact Song Set catalog, recovery,
portable packages, exact-time route and per-key judgement are implemented.
Finish the small active [engineering backlog](REFACTORING_PLAN.md) and
continue product development. The checks below are release/ranked readiness
work, not prerequisites for ordinary development or reasons to repeat a
broad refactor:

- [ ] Real Windows input/audio timing at 100/50/125% PLAY and 10% editor preview, calibration, seek, pause,
  end-of-song and first slow-playback startup; see [timing contract](TIMING_CONTRACT.md).
- [ ] Disk-full, permissions, interrupted publication/import and recovery on Windows.
- [ ] Native screen usability, Unicode text, keyboard focus, resize/DPI and
  editor comparison on physical displays; verify native transitions and canvas alignment.
- [ ] Profile full frame, dense editor operations, large catalog and PCM
  memory on the same hardware/build. Change only measured bottlenecks.
- [ ] Clean-machine portable ZIP acceptance without build tools, dependency
  notices, version and a reproducible tagged build.

## 2. Gameplay presentation

Keep exact input timestamps, authoritative route and grading independent of rendering.

- [ ] **G01. Route rendering:** shared antialiased tapered ribbon and outline
  are implemented. Validate physical GPU output, overlaps, reversals,
  repeated straight notes and outer joins at multiple scales.
- [ ] **G02. Player and junction materials:** tune readability and restrained
  feedback; use the same materials in gameplay and skin preview.
- [ ] **G03. Playfield and HUD:** current combo/accuracy and right-gutter
  grade counts are implemented. Validate narrow windows and contrast.
- [ ] **G04. Judgement feedback:** evaluate distinct effects, timing feedback,
  and optional hitsounds without changing judgement windows prematurely.
  The optional hit error bar, persistent timing histogram, global background dim and custom skin WAV/MP3/OGG hitsounds are implemented;
  validate their readability and timing with physical devices.
- [ ] **G05. Sight-reading:** test dense patterns with players. Route reading
  should communicate input, not dominate physical execution difficulty.

## 3. Mapping and difficulty

- [ ] Calibrate [Difficulty V5](CHART_DIFFICULTY.md) against matched-density
  streams, jacks, alternating keys, diagonal transitions and real attempts.
  Reading remains a separate diagnostic, not a ranking factor.
- [x] Display cached physical-strain timeline in the ROUTE chart editor overview only.
- [x] Toggle the cached waveform in the upper note ruler independently of difficulty.
- [ ] Validate the waveform and variable-tempo metronome on real recordings;
  improve authoring tools based on mapper feedback. Shared tempo maps, exact unsnapped
  note placement, pattern transforms and pitch-preserving practice already exist.
- [ ] Build a representative local chart collection and validate progression
  from approachable to demanding physical input patterns.
- [x] Native osu!taiko/OSZ import, Musical/Flow/Classic conversion, adjustable
  weights, repeated motif composition, and independent difficulty generation.
  See [Song Sets](SONG_SETS.md).
- [ ] Taiko V1 acceptance: play representative real maps on Windows, verify
  import/export, comfort and conversion performance. Freeze feature scope;
  fix observed defects rather than expanding the generator vocabulary.

## 4. Release and community

- [ ] First public Windows release: run the relevant
  [Windows release checks](WINDOWS_ACCEPTANCE.md), package and onboarding,
  known limitations and licensing notices.
- [x] Record deterministic scoring replays and provide local spectator playback
  for matching revisions in native Results.
- [x] Seekable replay and Autoplay playback with scoring reconstruction.
- [ ] Validate spectator playback on physical Windows devices, including seek while paused, rate mods and end-of-song.
- [x] Shared portable score contracts, cryptographic content identity and experimental [Performance V2](PERFORMANCE.md) with local per-attempt PP.
- [x] Connect owner-wide history to the profile projection and build the local profile UI.
- [ ] Calibrate PP and ranking policy.
- [x] Private backend identity, native sign-in, isolated package preparation, durable content storage and operator-only transactional map publication.
- [x] Private authenticated map ingress, durable admission and independent publication scheduler.
- [x] Server-issued attempts and authenticated idempotent replay admission.
- [x] Independent scheduled replay verification and transactional score persistence (rank approval remains separate).
- [x] Private authenticated revision descriptors and immutable archive delivery API.
- [x] Native bounded streaming download transport with independent SHA-256 verification.
- [x] Strict revision descriptor parsing, content-addressed local archive installs and immutable revision receipts.
- [x] Native account-worker map fetching, origin-scoped cache reuse and cancellation.
- [x] Authenticated downloadable catalog API and native paginated account-worker model.
- [x] Native responsive ONLINE catalog, revision selection, download and cancel controls.
- [x] Verified prepared-revision lease and transactional online chart/audio activation adapter.
- [x] Strict client attempt request/receipt contract, cryptographic request IDs and authenticated JSON PUT.
- [x] Authenticated account-worker preparation/issuance, in-memory idempotent retry and one-shot launch handoff.
- [x] Native online launch, server settings, one-shot navigation and resource cleanup; no local score mixing.
- [x] Portable immutable owner/origin-scoped replay outbox and matching server-receipt removal contract.
- [x] Authenticated bounded binary replay PUT, GET reconciliation and Windows backend outbox adapters.
- [x] Bounded replay upload retry admission with immutable digest/size, client reconciliation and operator crash recovery.
- [x] Completed online replay capture, worker persistence and automatic owner-scoped outbox resumption/submission.
- [x] Strict owner-bound live score polling, native verified PP/grades/timing and separate rank approval.
- [x] Native online mod selection using shared PlayMods and modifier registry; fixed rates and server-issued Random seed.
- [x] Owner-scoped native replay queue view, explicit retry and confirmed local discard.
- [x] Private playtest harness, playable original sample pack and independent queue supervisor.
- [x] Disposable playtest bootstrap with unique TLS/credentials and idempotent initial provisioning/demo admission.
- [x] First physical Windows/WSL private playtest: sign-in, catalog/download, HD gameplay, replay submission and server-verified result (10.7 PP).
- [ ] Complete the remaining [private stand](../infra/dev/README.md) manual acceptance cases.
- [x] Native bounded file-backed HTTPS upload transport for map publication.
- [x] Native authenticated map publication request/status contract and account-worker operation, same-request reconciliation.
- [x] Native editor SET publication action, background saved-set export, status polling and explicit private upload opt-in.
- [ ] Physically test publication from editor, catalog delivery and a second account; durable publication recovery after restart.
- [x] Private authenticated verified-score history API with best-first keyset pagination.
- [x] Native ONLINE / SCORES tab with authenticated verified-score pages.
- [x] Native per-revision ranked leaderboard: top 50, best approved PP per active player, explicit refresh/cancel.
- [x] Public online profile with ranked revision count and top 10 approved scores, native self/profile-from-leaderboard navigation.
- [x] Global Ranking V1 formula, indexed persistent ranking snapshot and bounded HTTP endpoint.
- [x] Native global ranking screen with top 50, snapshot timestamp, profile navigation and refresh/cancel.
- [x] Private operator ranked revision/score commands and opt-in auto-approval of newly verified ranked attempts, atomic ranking refresh.
- [ ] Incremental ranking projection, moderator authorization/audit/anomaly review, physical ranked acceptance before public hosting. See [online architecture](ONLINE_ARCHITECTURE.md). Before hosting,
  implement the actual rights/reporting workflow described in the [README](../README.md#community-chart-packs-with-music--future-hosting-policy).

No pre-release compatibility guarantee: report every incompatible format
change, update examples and the corresponding contract in the same commit.
Prioritize performance, scalable ownership and non-hacky solutions.
