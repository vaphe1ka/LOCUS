# LOCUS — Roadmap

This is the single active product roadmap. Current behavior and contracts live in
[GDD](GDD.md), [architecture](ARCHITECTURE.md), [online architecture](ONLINE_ARCHITECTURE.md),
[performance](PERFORMANCE.md) and [OpenAPI](../protocol/openapi.yaml).
Concrete regressions live in GitHub Issues; see [engineering status](REFACTORING_PLAN.md).

## 1. Execution rules

- W0–W6 are historical foundation milestones, not active task lists. W7 onward
  supersedes their remaining product and online acceptance work. Do not reopen
  completed infrastructure or introduce a parallel O-series plan.
- Start at the first incomplete task; work in order within a milestone unless
  independent work can proceed safely. Fix reproducible blockers in their owning
  task; avoid speculative refactoring. Check off only when its acceptance is
  evidenced (commit, CI and manual result where required). Mark manual acceptance
  pending if the developer lacks hardware/accounts; do not claim a pass.
- Each task should deliver a usable end-to-end slice: migration/domain logic,
  API contract, authorization and failure-path tests, native client/UI where
  relevant, and updated documentation in the same change. No placeholder screens
  or API-only completion for player features. Keep main buildable.
- For each milestone, record commit, automated results, manual results, and
  remaining blockers. A manual gate blocks promotion to that release tier,
  not unrelated development. Existing Windows regression is tracked in issue #3.
- Before first release incompatible changes are allowed; update versions, examples,
  migrations and notify the owner. Never silently reinterpret existing scores.
- The offline game remains independent. Network, disk and worker activity must
  not block the render/input/audio path. Prefer measurable improvements.

## 2. Online baseline (implemented, not fully accepted)

[Full acceptance procedure](ACCEPTANCE.md) maps Windows/offline and every
W7–W12 task to a concrete verification and report. It is not a parallel
roadmap; all milestone checkboxes still require their own evidence.

The private native vertical slice includes Keycloak sign-in, PostgreSQL schema
37, searchable catalog, immutable package download, server-issued attempts, replay upload
and C++ verification, editor publication, private score history, ranked revision
leaderboards, public profile and global Ranking V1. Windows/WSL sign-in →
download → HD play → verified 10.7 PP was confirmed once. It is not proof of
all mods, upload/recovery paths or public service safety.

Keep ASP.NET Core/.NET 10, PostgreSQL, Keycloak, IBlobStore and isolated
C++/FFmpeg workers. Use one modular server and separate background processes on
the existing Linux/WSL host. No second scoring engine, mandatory cloud service,
Redis, Kubernetes or microservices for the test release. Scale measured
bottlenecks by adding workers/storage/API replicas after their safety contracts
support it.

## 3. Online product milestones

| Stage | Result a player/operator can actually use |
| --- | --- |
| W7 | Private two-account game: publish, find, download, play, retry, update, withdraw and restore a set |
| W8 | Online library integrated into ordinary PLAY, with persistent downloads and map discovery |
| W9 | Usable competition: every active map has a board, profiles/replays and global ranked PP |
| W10 | Moderated closed alpha: map status transitions, reports, bans and score decisions in-game |
| W11 | Recoverable single-host service: bounded queues/storage, backups, monitoring and security |
| W12 | Public beta: registration, controlled content hosting, supported release and deployment |
| W13+ | Social and multiplayer features, developed separately after the core product |

### W7 — Private playable product and publication lifecycle

Depends on the existing W0–W6 implementation. Use the existing
[Windows/WSL stand](../infra/dev/README.md), two distinct pre-provisioned
accounts and a disposable chart collection. Keep public ingress closed.

- [ ] **W7.1 — Reproduce the baseline and make local operation repeatable.**
  Build current main; document exact start/stop/update/status commands,
  readiness/schema checks and two-account provisioning using the existing stand.
  Fix drift in scripts/docs only when found. Accept: clean stand starts without
  manual SQL or insecure TLS; restart retains DB, files and accounts; A publishes
  a saved set, B finds/downloads it, plays and receives a verified score.
  Exercise NM, HT 75%, DT 125%, server-seeded RD; reject assisted/invalid mods.
  Verify account switch/logout, offline operation, history separation and replay
  retry across client restart after network loss. Record real Windows results.
- [ ] **W7.2 — Owner library and durable publication queue.** Add paginated
  owner-scoped set/detail reads and current publication identity to editor.
  Persist immutable staged archive + request UUID + expected base publication
  in an origin/account-scoped outbox; reconcile GET before retrying PUT, recover
  after restart, show upload/validation/rejection progress and retry/cancel
  semantics (cancel local transfer is not undo of a committed publication).
  Accept: restart during upload/validation, duplicate requests and switching
  accounts neither duplicate publications nor leak staged files/identity.
- [ ] **W7.3 — Update published sets safely.** Use server set/difficulty IDs,
  server-checked ownership and optimistic base-publication precondition checked
  at commit; exact retry returns original receipt, stale competing updates
  conflict without overwriting newer publication. Full snapshot update supports
  adding/removing/renaming difficulties. Distinguish publication/package identity
  from gameplay/competition identity: metadata/artwork-only edits with identical
  authoritative gameplay and audio digest preserve comparable scores; changed
  notes/timing/audio create a new competition revision, unranked by default.
  Never mutate immutable replay input; keep historical package/score links.
  Define mapping/migration explicitly before changing current revision queries.
  Accept: A updates metadata (same board), then notes (new board); removed chart
  is not current; B cannot update A; concurrent stale update fails; an already
  issued attempt against a superseded but visible revision remains bound to it.
- [ ] **W7.4 — Withdraw and restore.** Owner can withdraw set or remove a
  difficulty through editor with confirmation. Separate local deletion from
  server withdrawal; withdraw atomically hides new catalog/download/attempt
  access and excludes active ranking contributions, retains historical immutable
  references and audit actor/reason. Reject new replay reservations for withdrawn
  revisions; already queued jobs recheck visibility before committing. Restoration
  restores access but not silently ranked status or revoked scores. Moderator/
  legal holds cannot be undone by owner. No hard-delete blob API.
  Accept: B cannot fetch/play withdrawn set by direct ID, caches cannot authorize
  online play; owner can restore permitted content; historical results remain
  consistent; wrong-owner mutations fail; races with publish/verify covered.
- [ ] **W7.5 — Attempt lifecycle and client recovery.** Persist request identity
  before issuance; add authenticated idempotent abandonment for unused attempts,
  expiry/retention rules, clear retry/terminal statuses in Results/QUEUE.
  Preserve existing replay outbox; classify transient vs permanent rejection.
  Accept: disconnect before/after issuance, quit mid-play, restart before replay
  upload, duplicate submission, logout/login; no lost accepted score, duplicate
  score, cross-account replay or accumulating abandoned-attempt quota.

**W7 gate — private functional alpha:** two accounts complete the full loop
publish → download → play → verified score → update → withdraw → restore
without database edits or restarting services for ordinary actions. No public
registration or untrusted internet upload yet. The current private operator
ranking commands remain available for trusted testing.

### W8 — Online library in the normal game flow

Depends on W7 stable identity/lifecycle.

- [ ] **W8.1 — Searchable catalog.** Server-side Unicode search across title,
  artist, mapper and tags; filters for status/difficulty, stable sort and keyset
  pagination; map set detail with all current difficulties, metadata, stars,
  owner and safe thumbnail. Native ONLINE MAPS supports loading/empty/error/
  cancellation states. Index actual query patterns; no N+1 or full catalog
  downloads. Accept: multi-page search/filters on seeded 10k sets, deterministic
  ordering, no duplicates with stable data, withdrawn sets excluded; stale
  requests cannot replace a newer search.
- [ ] **W8.2 — Download manager and local installation.** Persistent origin-
  scoped queue with exact size/hash, progress, cancel, resume/retry (restart
  transfer if range support unavailable), bounded concurrency/disk budget;
  atomic verified installation and duplicate avoidance. Cache immutable assets;
  do not overwrite a user's edited local set. Accept: corrupt/truncated transfer,
  restart, insufficient disk, cancellation and repeated install leave previous
  library intact; complete music/background/all difficulties playable.
- [ ] **W8.3 — Integrate into PLAY.** Display installed online origin, update
  availability, status and per-map board in ordinary song selection; offline
  and online scoring mode must be explicit, use the same gameplay pipeline and
  immutable online revision. Provide Update/Play/Leaderboard navigation, keep
  local chart and online identity distinct. Offline remains possible without
  credentials/service; never silently upload offline results. Accept: install,
  play online from PLAY, disconnect and play offline, update and retain local
  edits/history; catalog/download does not stall frames.

**W8 gate — daily usable library:** a second player can discover and install
a multi-difficulty pack, locate it in normal PLAY, update it and play offline
or online without manual filesystem operations.

### W9 — Competition, profiles and replay sharing

Depends on W7 identity semantics; native presentation builds on W8.

- [ ] **W9.1 — Generalize per-map leaderboards.** Implement public/authorized
  read policy for visible active maps including Unranked. Separate verified,
  visible/approved and global-PP eligibility. One best eligible score per player
  per competition revision and category; stable comparator (initially existing
  PP/accuracy/attempt ID), versioned policy, bounded pagination, own rank and
  mod filters. Unranked boards are explicitly non-PP; score visibility policy
  must not be bypassed by direct API. Native PLAY/ONLINE can view and refresh.
  Accept: two players, multiple plays/mods, ties, revoked/withdrawn results,
  historical and metadata-only revisions; no duplicate best rows.
- [ ] **W9.2 — Global ranking and profile projections.** Preserve Ranking V1
  best per stable difficulty, top 100, 0.95 decay until calibrated change.
  Only scores on the active eligible ranked competition revision count;
  metadata-only updates retain eligibility, gameplay changes do not. Keep
  previous ranked revision/score history but exclude obsolete contributions.
  Replace full view refresh per approval with affected-player projection updates
  and indexed rank ordering; versioned rebuild from authoritative data, atomic
  or recoverable invalidation, no stale revoked contribution in published
  snapshot. Profile and board share eligibility/comparator; show aggregate PP,
  rank, best plays and paginated history. Accept: incremental vs full rebuild
  equal on seeded fixtures; new best, lower score, unrank, revoke, ban and
  concurrent submissions correct; no duplicate PP across revisions.
- [ ] **W9.3 — Public score/replay detail.** Add score-ID read, replay descriptor
  and streamed download for permitted visible scores only; bind digest, length,
  immutable revision, rules, mods/rate/seed; install required revision or show
  unavailable reason, verify before replay playback. No private outbox paths or
  tokens exposed. Accept: B watches A's score in game, including historical
  revision when permitted; replay never submits a new result; unauthorized,
  withdrawn, malformed or unsupported replay handled safely.
- [ ] **W9.4 — Calibrate competition rules and versioned recalculation.**
  Current eligibility matrix: [competition policy V1](ONLINE_COMPETITION_POLICY.md).
  Collect real attempts covering speed, rhythm, jacks, diagonals, stamina and
  rates. Publish eligibility matrix for every mod/rate/calibration and score
  format, excluding assisted/failed/test runs and never ranking offline runs
  implicitly. Validate deterministic cross-platform verifier and desktop/media
  decoder parity for supported formats. Keep raw replay, chart and rule versions;
  implement resumable batch recalculation with versioned derived scores and
  atomic switch of active projection, no mixed formula leaderboard. Accept:
  representative corpus and regression fixtures; current/next formula comparisons,
  interrupted rebuild recovery and rollback; human calibration result recorded.

**W9 gate — private competition:** two players can compete on an Unranked map
without affecting global PP; operator-approved Ranked map scores contribute
correctly; profiles and replay viewing work, update/revocation changes ranking.
Until W10, trusted local auto-approval is not competitive anti-cheat.

### W10 — Moderated closed alpha and ranking lifecycle

Depends on W9 eligibility, stable identities and projections.

- [ ] **W10.1 — Authorization and audit.** Define player/owner, moderator,
  ranking reviewer and administrator capabilities (not mutually exclusive
  user types); enforce server-side per-operation and per-object authorization.
  Append actor, target, action, previous/new state, timestamp and reason for
  every privileged action in the same transaction. Add moderator audit reads.
  Accept: deny wrong owner/role, disabled and revoked sessions, no direct API
  bypass; permission and state changes survive restart.
- [ ] **W10.2 — Map status workflow.** Separate publication visibility
  (private/published/withdrawn/archived), moderation hold and competition status
  (Unranked/Pending/Qualified/Ranked/Loved). New public-in-alpha publications
  are Unranked; owner submits/withdraws review, authorized reviewer qualifies/
  ranks/unranks/loves with reason. A gameplay update resets review; equivalent
  metadata update preserves eligibility. Loved has board, no global PP.
  Archived is historical read-only and excluded from active PP. Hold/withdrawal
  overrides all read/play/score eligibility; restoration requires authorized
  release and explicit reranking. Implement transitions, concurrency checks,
  review queue and native editor/moderator UI. Accept: illegal transitions
  fail; all states' catalog, delivery, attempt, board and PP behavior tested.
- [ ] **W10.3 — Reports and score review.** In-game reports for maps, players,
  scores; rate limits, case queue, evidence references, decisions, appeal/
  restoration and audit. Separate mathematical replay verification from
  eligibility and anomaly assessment. Store risk flags; review suspicious
  traces, impossible transitions, timing/rate/mod mismatches and replay reuse.
  Consider richer monotonic/raw-input evidence only with privacy and version
  policy; no claim that valid replay proves human play. Define normal approval
  policy and hold/revoke/restore; local trust override disabled outside test.
  Accept: synthetic forged/invalid examples, flag-review decision, appeal,
  revocation and reproducible leaderboard/PP correction.
- [ ] **W10.4 — Account moderation and closed alpha onboarding.** Operator
  provisions/invites and revokes accounts using supported identity flow;
  native account view shows actionable errors, ban reason where appropriate,
  session expiry/logout. Block new uploads/attempts and active competition
  after ban, enforce on existing queued work and subsequent private reads.
  Accept: third invited account joins, moderator acts without SQL/CLI for
  routine game decisions; bans/reinstatement reconcile projections and audit.

**W10 gate — moderated closed alpha:** trusted invited users can use the
whole product on a controlled network. Routine publication, ranked review,
reports and score/account actions work from the game. Do not expose home PC
directly to untrusted users before W11/W12 security and deployment gates.

### W11 — Durable, measurable service

Depends on concrete W7–W10 workflows. Small enabling changes can be done earlier
in their owning task. Start single-host; do not require distributed machinery
unless deployment/load requires it.

- [ ] **W11.1 — Recoverable background jobs and ingress.** Replace manual-only
  stuck job recovery with durable claims, bounded retries/backoff, leases/
  fencing or equivalent provably exclusive ownership, heartbeats, reconciliation
  of containers/staging and upload reservations. A timed-out job must not be
  able to commit after replacement; do not just clear running flags on timeout.
  Separate publication/replay scheduling budgets to prevent starvation.
  Accept: kill API/scheduler/worker during upload, decode, verification and
  commit; restart automatically recovers or exposes a terminal actionable error;
  no duplicate publication/score, unbounded retry or overlapping unsafe workers.
- [ ] **W11.2 — Storage lifecycle and quotas.** Define retained-job, replay,
  historical revision and account retention; distinguish legal restriction
  from ordinary withdrawal. Enforce actual disk/object byte quotas including
  staging, live references and reservations; reference-aware mark/quarantine/
  sweep with grace period and concurrent writer protection. Implement dry-run,
  reconciliation and bounded cleanup. Never delete bytes needed by permitted
  historical replays or in-flight tasks. Accept: dedup/shared blobs, failed
  uploads, orphan files, full disk, delete/restore races; cleanup reports actual
  reclaim and does not break valid downloads/replays.
- [ ] **W11.3 — Operational deployment and backup.** Reproducible versioned
  configuration, separate runtime identities/least privilege, secrets outside
  repo, pinned worker images, no API Docker socket, bounded isolated media
  parser, TLS and service supervision. Backup PostgreSQL, identity realm/state
  and referenced blobs as a consistent recoverable set; document upgrade/
  rollback and recovery. Accept: restore to fresh host and sign in, download,
  verify replay, compare leaderboard and digests; record actual RPO/RTO.
- [ ] **W11.4 — Observability and performance acceptance.** Structured logs
  without secrets, request/job IDs, readiness, queue age, upload failures,
  verifier duration, disk/CPU/RAM, API p50/p95/p99 and ranking lag. Add alerts
  and repeatable load/abuse tests; document hardware, dataset and target
  concurrency before measurement. Initial acceptance targets on declared test
  host: 10 concurrent API users, 10k sets/100k scores, indexed metadata/ranking
  reads p95 <= 250 ms excluding transfer/auth, no unbounded memory or queue,
  verified replay p95 <= 10 s excluding backlog/transfer for representative
  short charts; report queue delay separately. No gameplay frame blocking.
  If target missed, profile and fix bottleneck or document measured capacity
  and explicit revised release budget, never silently change target.
- [ ] **W11.5 — Security and scaling boundary.** Test auth/authorization,
  hostile archives/media/replays, oversized payload, rate limits, quota races,
  path traversal, replay/cursor enumeration, worker timeouts and secret leakage.
  Ensure durable admission remains correct before enabling parallel replicas.
  Keep IBlobStore contract; add S3-compatible implementation only if deployment
  requires it, test same digest/visibility/lifecycle semantics. Scale worker
  pool separately only after safe per-job isolation and claim tests.
  Accept: no high-severity known findings, bounded resource behavior and
  documented capacity; test host can run and recover without constant operator
  intervention. Production deployment must use real security boundaries.

**W11 gate — service candidate:** fresh deploy, fault recovery, backup restore,
security and load evidence recorded. A single host is sufficient if measured
capacity meets the intended beta population.

### W12 — Public beta / first supported online release

Depends on W10 moderation and W11 operational acceptance. The offline release
may proceed independently if its own Windows acceptance passes.

- [ ] **W12.1 — Production identity and account lifecycle.** Supported
  registration (invite or verified email initially), uniqueness/Unicode policy,
  recovery, email verification, session revoke, rate limits, account settings
  and privacy/export/deletion request workflow. Keycloak remains authority;
  bind stable issuer/subject, never link by email alone. Native onboarding
  and account errors must be usable; no manual DB provisioning for beta users.
  Accept: new user registers, signs in, recovers account and revokes session;
  banned/disabled user cannot re-enter via stale token or account link.
- [ ] **W12.2 — Content hosting and privacy gates.** Keep complete playable
  packs including music as intended; require uploader rights confirmation,
  actual report/takedown and appeal contact/workflow, repeat-infringer policy,
  moderation evidence retention, privacy notice and applicable terms. Set
  retention/erasure rules and restrict historical download when required.
  Choose hosting jurisdiction/operator and obtain appropriate legal review;
  documentation alone is not compliance. Accept: simulate complaint through
  removal, direct-ID delivery denial, score/PP correction and appeal; no public
  upload until owner confirms these operational processes.
- [ ] **W12.3 — Deploy public service.** Select supported Linux host/domain,
  real HTTPS issuer and API, network/firewall, secrets, storage and quotas
  using W11 capacity evidence. Configure native trusted production origins;
  no insecure TLS or developer trust flags. Protect downloads and revocation
  (short-lived controlled URLs/CDN only if required; do not promise revocation
  of bytes already downloaded). Canary/rollback and status/maintenance notice.
  Accept: fresh external client, two external accounts and full W7–W10 journey;
  restore/restart preserves data, alerts work, no private operator endpoints
  exposed. Do not expose the disposable localhost harness as production.
- [ ] **W12.4 — Release client and beta operations.** Complete relevant
  [Windows acceptance](WINDOWS_ACCEPTANCE.md), clean-machine portable ZIP,
  tagged reproducible build, dependency notices, version/compatibility policy,
  changelog and support/report channels. Verify native UI/Unicode/DPI,
  timing/latency measurements and memory/frame budgets. Run limited beta,
  monitor real queue/load/abuse and adjust capacity. Accept: all public gates
  signed off with commit, deployment, tests, known limitations and rollback;
  only then open registration/uploads to the intended audience.

**W12 gate — public product:** ordinary user can install the game, create an
account, publish/download/update maps, compete, view profiles/replays, and
report issues; operator can moderate, monitor, recover and support the service.
Public release is an explicit owner decision, not a feature flag enabled by CI.

### W13+ — Extensions after core online product

Future directions, not blockers or a second active backlog. Specify concrete
tasks and acceptance only when starting each milestone.

- W13: friends/follows, presence, notifications, favorites, profile customization;
  privacy and blocking semantics.
- W14: mapping collaboration, nominations, comments/discussions, map ratings,
  collections and richer discovery.
- W15: real-time rooms, multiplayer synchronization, chat and live spectator.
  Use an authenticated real-time channel (e.g. SignalR) when required, not for
  ordinary catalog/scoring requests; define authoritative room state, reconnect,
  latency and moderation independently of ranked solo verification.
- W16: tournaments, web portal consuming the same API, community tooling,
  optional CDN/multi-node deployment when usage justifies it.

## 4. Gameplay and mapping (parallel product work)

- Calibrate Difficulty V7 and Performance V4 on matched-density patterns and
  real attempts (streams, jacks, alternating keys, diagonals, stamina).
  Reading remains a separate diagnostic. W9.4 owns competitive sign-off.
- Play representative osu!taiko conversions and improve comfort/diversity
  from observed problems. Preserve every original hit and its timestamp.
- Validate dense route rendering, feedback, HUD, waveform and metronome on
  real recordings and displays. Improve tools and visuals from player and
  mapper feedback, not speculative rewrites.
- Build a representative local chart collection and validate progression.
- Offline release: follow [Windows acceptance](WINDOWS_ACCEPTANCE.md);
  clean-machine ZIP, onboarding, notices and reproducible tagged build.

## 5. Acceptance record

W7.1 implementation in progress: new disposable bootstrap generates two
distinct credentials and provisions both player identities. The stand has
a read-only status command; the private stand guide includes restart/update
and two-account acceptance. Existing single-account stands use manual B
provisioning. Automated checks: bootstrap fixture and real Keycloak CI
cover both identities; CI result and physical Windows acceptance pending.
W7.2 implementation in progress: owner-scoped current set list and detail
API expose stable server IDs and current publication identity; OpenAPI and
authenticated integration checks added. Native SET shows the current server
set/publication identity for the signed-in owner via an exact local identity
lookup, with bounded refresh and stale result rejection; portable protocol and
session tests added. Portable publication outbox storage implemented: one immutable staged archive
and request/base identity per origin/owner, atomic pending/retired directories,
exclusive disk mutation, pause marker, integrity and crash-leftover tests.
Native SET now automatically recovers the owner's queue, provides durable
local pause/resume and same-UUID reconciliation, and retires only on terminal
server receipts. Schema 11 permits up to three bounded upload reservations
for the same digest, including a real interrupted-body integration test.
Schema 12 also freezes explicit create/update target identity and verifies
it under the set lock. Success receipt and new pointers commit atomically.
Physical W7.1/W7.2 acceptance and full CI remain pending.
W7.3 implementation in progress: wrong-owner/stale-base rejection and
idempotent exact request retries are implemented. Schema 13 separates
immutable package revisions from competition identity, preserves equivalent
gameplay across metadata-only updates, excludes obsolete competitions from
global PP atomically, and retains historical attempts. Existing scores are
not merged retroactively. Real-worker integration exercises metadata versus
gameplay updates, historical attempt verification, adding/renaming/removing
difficulties and explicit restoration of historical bytes as a new publication
(schema 14). CI/manual acceptance remains pending.
W7.4 set lifecycle slice: owner-scoped withdrawal/restore with version and
base checks, atomic revision visibility/rank changes, audit, hold protection
and attempt/publication generation invalidation (schema 15). Owner read
endpoints retain hidden current identities. SET has explicit WITHDRAW ONLINE /
RESTORE ONLINE actions with confirmation; local files stay untouched.
Integration tests cover withdrawal, direct-ID access, ranking, queued work,
foreign owners and restoration. Schema 16 makes omission from a replacement snapshot revoke all published
revisions of the removed difficulty, with an audit record. Archives containing
a removed chart are no longer publicly deliverable; verified history is retained.
SET confirms the full replacement and warns that omitted difficulties are
withdrawn; local trash actions explicitly do not modify the online set.
Physical acceptance and latest CI remain pending.
W7.5 implementation: schemas 17–18 add owner-scoped idempotent abandonment
and opaque pre-issuance tombstones; expired, revoked and abandoned unused
attempts release active quota. Daily request caps preserve bounded admission.
The native account worker saves an immutable attempt intent before issuance,
reconciles it after restart/account return and prioritizes a durable replay
instead of abandonment. Exclusive owner/origin leases prevent competing
processes from mutating the same journal. QUEUE exposes recovery errors and
terminal states; transport/ambiguous errors preserve the request identity.
Portable recovery tests cover preemptive cancellation, an accepted replay,
corrupt local data and owner isolation. Latest full CI and physical W7.5
acceptance pending. Permanent retention/storage policy belongs to W11.
All three CI workflows passed at `2a4ce8a` (Windows 46766937827,
portable 46766937708, backend 46766937790). Physical W7 acceptance is still
open; no W7 task is marked complete.

W8.1 implementation: schema 20 persists mapper and tags from validated
package metadata and maintains an NFC/case-normalized search projection with
partial trigram and ordering indexes (`5325d4e`). Historical publications
have empty mapper/tags until republished. Both map list endpoints support
literal substring search, rank/star filters, stable ID or star ordering,
and a filter-bound live cursor. Authenticated set detail returns all current
visible difficulties in one bounded response (`9951ad1`, `9e99c4b`). The
native ONLINE screen has search, filter, sort, set detail and generation-
checked cancellation (`8c80e7c`, `7afe031`). `5a4e774` adds the seeded 10k-set
HTTP/pagination and index-plan regression and direct-ID visibility checks.
Schema 22 adds publication-bound 192×108 RGB24 thumbnails generated in the
isolated media worker (protocol 2), with digest verification and authenticated
delivery for visible current publications. The native renderer uses verified
fixed-size pixels without decoding an untrusted image in the client.
Older publications need republishing to obtain thumbnails. Backend CI passed
at `0066a44` (run 46773005942), including the catalog and media checks.
Physical Windows acceptance remains open; W8.1 implementation is complete
but the acceptance checkbox stays open.

W8.2 implementation slice: explicit DOWNLOAD freezes the immutable revision
and archive identity in a durable owner/origin journal before archive transfer.
RETRY DOWNLOAD reauthorizes the same revision; DISCARD REQUEST removes only
the pending request, not installed content. Transfer progress, verifying
state, cancellation, restart recovery, exclusive per-origin transfer lock and
8 GiB / 4096 archive cache admission are implemented. The verified temporary
archive is adopted without an extra full copy. Portable and account tests
cover stale descriptors, recovery, cancellation and scoped discard.
Worker-only installed publication inventory now groups immutable revision receipts
by publication, checks archive presence and size, and rejects inconsistent receipts.
It is not online authorization or full archive verification. Tests cover inventory
and preservation of the prior snapshot on malformed receipts.
The archive-digest keyed derived inventory now persists metadata for every
validated difficulty at install time, and reconstructs old/missing indexes
from verified archives on the worker. Server revision IDs are attached only
from actual matching receipts; unknown IDs stay empty. An offline-only worker
preparation lease now selects any authored difficulty from a verified archive
without network or a sibling server ID; tests cover cancellation, unknown IDs,
withdrawn server access and corrupted archives. ONLINE catalog now marks cached
revisions on worker-side receipt/size checks, including all current siblings
in set detail, and updates the visible page after a completed download.
This is a presence indicator only, not integrity or authorization. Portable CI
at b5bf24c passed the online revision contract (31/32 total; independent Taiko
failure). The subsequent offline cancellation test initially omitted its stop
flag; fixed the fixture and added real cache annotation checks. The PLAY footer
now opens ONLINE discovery directly, preserving the original return screen
across online attempts. Signed-out users receive an explicit sign-in notice.
Inventory V2 stores compact local rating metrics, replay fingerprint and
set search metadata, rebuilding V1 automatically. Existing origin directories
are discoverable without a configured server or signed-in account; failed
origins are isolated. Fixed MSVC JSON/string_view comparison in download
journal (`9525a74`). Downloaded snapshots now appear as read-only entries in the ordinary PLAY
search/tree, using typed origin/publication identities and no writable Songs
path. Offline launch and saved replay preparation use the existing asynchronous
library worker and reverify the selected archive; local results are scoped to
the exact downloaded publication. Modified ratings share one extraction per
pack. Set detail now includes the stable authoring difficulty ID, with strict
client parsing and exact installed-publication matching tests. This changes
that response contract; client and server must be updated together. Native direct online launch/update controls are described below. Full CI is blocked by the independent
Taiko conversion regression; physical acceptance remains pending.
Use the private stand and Windows acceptance guides as execution procedures,
not separate roadmaps. For each completed task record in this section (or link
to its GitHub issue with evidence): task ID, commit, CI/test command and result,
manual scenario/environment/result, unresolved defects. Keep the checklist
current; do not duplicate finished history in future plans.

W8.3 installed online entry: PLAY ONLINE submits a signed-in, origin-scoped
current-set lookup using the selected publication and authored difficulty ID;
only an exact match may automatically prepare/issue an attempt, with a second
verified gameplay-digest check before issue. SERVER SET opens the current set
without launching; changed publication/removed difficulty is shown explicitly,
with Download Update and existing leaderboard navigation. Older installed
snapshots and offline history remain immutable. Account/portable tests exercise
foreign origin, changed publication and digest mismatch. Menu preview now uses the same bounded asynchronous reader for downloaded
sets: verified extraction, encoded audio and decoded artwork, with the
extraction released on the worker. A stable publication key avoids reopening
when selecting sibling difficulties. Inventory V3 adds previewStartMs and
rebuilds older derived indexes. Physical desktop acceptance remains open.

W9.1 first slice: schema 23 separates board approval from global rank approval.
Existing rank-approved scores remain public, but previously unapproved scores
are not retrospectively exposed. Trusted private auto-approval publishes eligible
verified scores on Unranked maps without granting global PP; operator `ranking
score UUID publish` grants board-only visibility, `revoke` removes both approvals.
The map board API returns explicit ranked/policy/row approval fields; native
ONLINE supports both ranked and unranked maps. Bounded pagination, live category-bound best-score cursor, optional public
player position and exact rate/mod filters are implemented server/client/UI.
Physical competition acceptance remains open. Update server/client together.

W9.2 first slice: schema 24 replaces the full-refresh materialized ranking
with a rebuildable indexed table and canonical ranked-best/formula views.
Verification and score moderation update one affected player; competition,
publication and set-visibility changes recalculate only owners with affected
approved scores in the same mutation transaction. The operator rebuild remains
atomic and uses the same canonical view. Profile best/count uses that same
positive-PP eligibility. Migration and real-worker tests compare incremental
and full projections. Profile now includes global PP and rank in one snapshot with top scores; public history mode lists visible board-approved current-formula attempts with a bounded
cursor, separate from ranked bests. Native profile exposes BEST/HISTORY/NEXT.
Physical competition/load acceptance remains pending.

W9.3 first slice: signed-in score detail and replay delivery by public attempt ID
use one live eligibility lookup (board approval, verified attempt, active owner,
visible deliverable immutable package and current rules). Replay length and digest
are bound to the exact score; object bytes are verified before streaming, with
visibility rechecked before headers and shared download slots. Real HTTP tests
cover cross-account access, revoked/private results, authentication and Range
rejection. Native replay preparation/playback and physical acceptance remain open.

W9.3 portable client descriptor/verification slice: strict current-rule public
score parser with replay format/size/digest and attempt/revision binding;
replays re-evaluate the authoritative prepared chart through the shared judge,
matching grades, combo and accuracy before spectator activation. No attempt
receipt or submission capability is created. Native download/activation remains open.

Spectator worker now streams to a disposable origin stage, verifies the exact
map and replay, reauthorizes the detail after verification, and returns a
credential-free prepared spectator payload without attempt issuance.

W9.3 native WATCH buttons on map boards and profiles bind the selected attempt
and snapshot to the account worker. The existing immutable launch/media lease
now carries either a real issued attempt or a spectator payload, never both.
Replay launch bypasses issuance entirely; capture rejects spectator leases.
The shared GameSession replay mode displays the original server result and
never persists/submits a new score. Physical two-player acceptance remains open.

W9.4 schema 25: immutable PP/stars recalculation generations for supported
current judgement/difficulty/performance versions; operator start/run-one/status/
activate/discard. The isolated production verifier replays retained immutable
assets and rejects changed grades/combo; incomplete generations cannot activate.
Atomic pointer + canonical ranking rebuild, rollback to original or sealed
generation, and live moderation retained across switches. A new formula/worker
version, mixed-version deployment and real-player calibration remain open.

W10.1 schema 26: independent administrator/moderator/ranking-reviewer
capabilities, operator bootstrap with explicit reason, authenticated capability
management and ranking decisions, paginated private audit. Role and identity
are checked again in the mutation transaction; positive self-review denied.
Existing operator ranking CLI also writes the same audit. HTTP integration tests
cover forged claims, stale states, self-review and live grant/revoke. Native
moderation surface and remaining privileged actions are not yet complete.

W10.2 first slice (schema 27): canonical review state per competition,
owner submit/withdraw, independent reviewer qualify/rank/love/reject/unrank,
moderator negative decisions, optimistic version and current-revision checks,
bounded review queue. Ranked bit is a transactional projection of status;
metadata-only publication retains the state, removed/withdrawn competitions
reset and new gameplay starts Unranked. Loved stays non-PP. Direct HTTP rank
bypass removed; explicit private operator override remains audited. Native UI,
moderation hold/archival and physical acceptance remain open.

W10.2 native review integration: ONLINE COMPETITION reads exact selected map,
REVIEWS opens authorized pending/qualified queue, decisions require a human
reason and a live rendered version; strict bounded role/state/page parsing,
account-worker cancellation and refresh-only recovery after ambiguous writes.
Protocol and account-worker tests cover capabilities, stale selection and
logout. Hold/archival, native audit/account/report operations and physical
acceptance remain open.

W10.2 moderation holds (schema 28): independent hold/release authorization,
publication/version preconditions, held-set queue and both audit journals;
release restores owner visibility but not rank. Native hold administration
and archival remain open.

W10.3 schema 29: durable private reports against visible map revisions, players
and scores; request UUID idempotency, one unresolved case per reporter/target,
rolling 24h admission limit, moderator queue, versioned decisions and one
reporter appeal. Immutable evidence references are captured by the server.
Reviewer-only verified score evidence and pending score queue expose a replay
reuse indicator, not a cheating verdict. Case resolution is separate from
punitive actions. Native reports/evidence UI and richer risk assessment remain open.

W10.4 server slice (schema 30): moderator account suspend/reinstate, independent
account version, user-visible own status, atomic ranking correction and audited
capability removal. A monotonic account epoch binds attempts/publication jobs;
pre-suspension queued or running work cannot commit after reinstatement. Native
account moderation and invited third-account acceptance remain open.

Native moderation: typed held-set, suspended-account, report and verified-score
queues use the existing cancelable account worker and render bounded evidence.
Map hold/account decisions, case resolution and score publish/approve/revoke
bind to rendered versions/state; score PUT acknowledgement is followed by a
single read, never automatic write retry. Native report submission still open.

W10.3 native player reporting: map/profile/score selection is bound to the
rendered generation, reason entry and worker-generated request UUID; own
report list and appeal are supported. Transport ambiguity is reconciled by
GET, with server-side idempotency. Physical acceptance remains open.

W10.4 hardening: suspension retires queued/retryable jobs, upload finalization
serializes with account changes, and reconciled running work rejects stale
epochs. Existing active workspace owners are never replaced during a ban.

Native account status now distinguishes a confirmed suspension from a generic
403 and shows the bounded server reason on the account view, with ordinary
credential cleanup and no session activation.

W11.1 ownership hardening: the single-host scheduler locks the private input
folder inode for the entire workspace lifetime, independently of PostgreSQL
connection loss. Publication commits now use the same nonpooled advisory-lock
connection as their claim and check the exact run counter. An interrupted or
superseded scheduler cannot reconnect on a pooled connection to commit.

W11.1 supervisor reconciliation: both scratch directories are kernel-locked;
`queues run` reconciles on startup and after bounded infrastructure backoff
(4/8/16 seconds), with existing durable three-run limits. `queues reconcile`
is a single explicit recovery pass. A clean dedicated workspace or validated
flat partial files can be recovered automatically, but unknown inputs, links,
nested entries and any labeled Docker container stop recovery. Manual run-one
continues to fail closed. No lease stealing, upload-reservation recovery or
multi-host scheduling is claimed.

W11.1 HTTP ingress: a shared kernel lock on the object-root inode spans each
map/replay HTTP reservation through finalization. The exclusive supervisor
recovery pass releases interrupted slots only when all writers are absent;
consumed runs and digest identity survive, and existing deduplicated content
is not treated as proof of a completed upload. `queues run` checks every 30s
between job cycles; `queues reconcile-ingress` is an explicit pass. Manual
abort commands also require exclusive ownership. Stale partial object files
are retained pending reference-aware storage lifecycle work (W11.2).

Taiko regression diagnosis at 95cf5c3: portable CI measured 0/128 inferred
metrical chords after shared motif articulation. Keep the 1..32 regression
assertion. Re-audition shared proposals after orientation, preserve one canonical
shape per motif and carry actual candidate histories across adjacent repetitions.

W11.2 first slice: all object puts (including CLI and worker assets) share the
root writer lease. `object inventory` reports logical bytes and filesystem
capacity; `object reap-pending --apply` validates the complete bounded layout
and cleans up to 256 stale partial files older than one hour under an exclusive
lock, without removing committed content. Free-space reserve and preallocation
reject low disk capacity before streaming. Reference-aware committed-object
GC and aggregate reservation quotas remain open.

The first Taiko re-audition pass (cc2ecb7) still produced 0/128; the regression
assertion remains unchanged. Shared recurring inferred accents now contribute
continuous support-weighted musical evidence to the shared candidate objective,
without adding mandatory chords or a fixed NPS threshold.

W11.2 `object reference-audit`: bounded read-only filesystem/SQL inventory
covers all historical archives/assets/thumbnails and retained raw jobs/replays.
Distinguishes missing required objects from optional failed ingress, conflicting
lengths and unreferenced bytes. Root writer ownership now spans publication
and trusted enqueue reference commits, not just individual file writes.
No committed-object deletion policy has been enabled.

W11.2 integrity scrub: the private object CLI hashes bounded pages (64 objects,
512 MiB) in a selected shard with an exclusive digest cursor, sharing the
root writer lease so ordinary writes remain possible. Failed digests are
reported without deleting or repairing content. Storage integration tests
cover same-size corruption, cursor continuation and maintenance exclusion.
Periodic sweep orchestration and CI acceptance remain open.

W11.4 first operator diagnostics: `queues status` returns a single SQL
snapshot of publication/replay work by active state, logical reserved bytes
and oldest activity timestamp, ranking refresh timestamp and local volume
capacity. It has no job or player identities and does not lock the scheduler.
The private stand exposes this snapshot and object maintenance commands.
Real queue integration tests assert depths and bytes during admission and
recovery. Exact queue latency, metrics export, alerts, load testing and
physical acceptance remain open.

W11.2 reference audit also protects historical replay digest identities without
recorded byte lengths; unknown sizes are not reported as mismatches. Missing
legacy objects are optional. The regression fixture exercises present and
missing legacy bytes. CI remains pending.

CI scheduling now supersedes older runs of the same workflow and push/PR ref;
manual dispatches remain independent. Test coverage and path filters are unchanged.

W11.2 orphan lifecycle: explicit dry-run quarantine/sweep with 24h canonical
age, separate seven-day quarantine grace, bounded 256-file mutation and
fresh all-history SQL references under exclusive root ownership. Missing
required objects or length inconsistency blocks mutation; newly referenced
quarantine is protected. Verified no-replace restore is available. Private
enqueue-file holds the same lease across bytes and SQL admission. Retained
job/score policy, aggregate reservations and physical fault acceptance remain
open. The private object layout now recognizes quarantine filenames.

W11.3 first backup slice: generated private stand has an exclusive offline
backup lease covering supported API/scheduler/operator processes; the
identity volume must be stopped cleanly and DB must have no other client
sessions. A custom PostgreSQL dump, stopped identity volume, immutable
object archive and private bootstrap are sealed with version/image metadata
and SHA-256, with independent object-content validation and atomic output.
Manifest corruption/path/permission tests run in backend CI. No public
deployment, hot backup or fresh-host restore acceptance is claimed.

W11.3 fresh-stand restore implementation: verify bundle and object content,
reject unsafe tar members, extract only into an empty private root, rebase
the generated bootstrap's literal configuration, refuse preexisting Compose
projects/volumes, require exact Keycloak image, restore the PostgreSQL 17
logical dump transactionally and audit live object references. The restored
identity/API/scheduler remain stopped until explicit operator startup.
Portable backup tests cover relocation, wrong checkout and existing-root
refusal. Actual fresh-host restore and RPO/RTO evidence remain open.

W11.2 capacity admission: a private empty allocation-directory inode gates
all cross-process filesystem allocations. A real Linux fallocate reservation
precedes streaming and a second free-space check preserves the configured
reserve for cooperating writers. The kernel enforces the dedicated volume
limit; unrelated volume writers are unsupported. Existing digest uploads
still hash incoming and stored bytes without allocating a duplicate.
Storage tests exercise forced low capacity, invalid reserve, allocation
exclusion and deduplication. No per-request full-store inventory is added.
Private object layout includes the allocation gate; server tools must match.

Taiko regression candidate: Musical segmentation keeps a complete metrical
group of exact smaller cells when their metrical accents differ, so a
shared articulation can express a sparse recurring accent rather than
all-or-none on each short cell. The existing 1..32/128 and repeated 8-hit
placement assertions remain unchanged. CI must confirm the fix.

W11.4 read-load fixture: existing 10k catalog is extended by 1,000 synthetic
players and 100k synthetic verified score rows on 50 visible ranked maps.
The actual ranking rebuild and six public/authenticated metadata read paths
are exercised with ten concurrent persistent HTTP connections, 120 measured
requests per path, warmup outside sampling and bounded response checks.
CI publishes p50/p95/p99/max and target misses as a JSON artifact with
runner CPU/memory and dataset metadata. Timings are local CI diagnostics,
not the declared release-host sign-off; transfer, verification/queue latency,
alerts and real-host measurements remain open.

Portable core CI passed after the Taiko metrical-group change (`5ae422c`,
run 46910198213); the prior sustained accent and motif regression assertions
remain unchanged. Windows acceptance and playtesting remain pending.

W11.4 API logging: JSON console output and one route-template request
completion event with method, status, elapsed milliseconds, request ID and
cancellation indicator. Suppress default verbose hosting request path/query
logs and duplicate endpoint execution logs. The event never includes raw URL,
query, headers, tokens or bodies; unrelated framework/exception logs still
need production configuration review. Integration tests assert safe matched
and unmatched route logging and non-disclosure of test query/token values.

W11.2 schema 31 separates successful immutable history from raw admission.
New HTTP publication UUIDs retain a 128 global / eight per-owner rolling
daily cap; unresolved/unsuccessful raw jobs still have their independent
count/byte cap. Successful publication receipts and verified attempts/replays
remain fully retained but no longer exhaust lifetime upload/attempt quotas.
Physical allocation and existing active/daily limits still apply. Partial
indexes support recent/raw admission; HTTP regression fixtures exceed the
old lifetime limits without deleting successful history. Failed/raw retention
and account/legal erasure remain separate unresolved policy decisions.

W11.4 measured local CI on 4 logical CPUs/16 GiB with 10k sets, 100k scores,
1k players, 10 clients: p95 catalog 10.672 ms, search 204.226, global
ranking 9.141, map board 63.401, profile 54.257, history 3039.917 (miss).
Profile history now restricts to indexed owner attempts before the
effective score lookup and keeps visibility/cursor/snapshot semantics.
Repeat measurement required; the 250 ms budget is unchanged.
The unmatched-route log test checks fallback authorization
(anonymous 401, authenticated 404), not an auth bypass.

W11.2 schema 32: bounded dry-run/apply raw release keeps receipts and
identity while expiring old retryable uploads and releasing failed/rejected
references after seven terminal days. Migration starts grace conservatively
for existing failed replays. No score or successful publication is released;
quarantine/sweep still checks all live references. Private policy only;
legal holds, account erasure and real-host operational acceptance remain open.

W11.2/W11.4 schema 33: scheduler processes bounded raw expiry/release
hourly without physical GC, retry admission enforces the map age deadline,
and exact new queued/running timestamps distinguish upload time, queue
wait and execution. Historical timing is nullable. Structured stderr job
events retain unchanged stdout CLI contracts; real verifier integration
reports execution p50/p95 and queue-wait p95 as a separate artifact.
Representative verification load and operational alerting remain open.

W11.5 first HTTP resource boundary: fixed-memory process-wide concurrency
and token-bucket admission before JWT/database authorization, bounded
Kestrel connections/headers/HTTP2 streams/default body, no waiting queue.
429 includes Retry-After; liveness remains available within transport limits.
Private integration probes hold a partial JSON request and burst across
spoofed forwarded IPs, then check recovery. Distributed/per-client edge
controls and production security acceptance remain open.

W11.4 private operational check: queue status exposes exact timing
coverage and storage reserve; queues check emits aggregate host load/RAM,
disk headroom and queue/running-age alerts, with nonzero threshold exit.
Defaults are 300 s queue / 540 s running; unknown historical clocks and
clock skew remain visible. Tests force low-capacity and aged-job alerts.
Stand status invokes the probe. Actual external alert routing and
production-host monitoring acceptance remain open.

W11.4 repeat CI (9f57d96, run 46917703387): all six read paths reached
p95 <= 250 ms on 4 logical CPUs, ~15.3 GiB RAM, 10k sets/100k scores,
ten concurrent clients. History p95 fell from 3039.917 to 35.444 ms;
catalog 10.516, search 187.913, global ranking 10.872, board 55.674,
profile 29.407 ms. Three real short replay samples measured execution
p95 205.520 ms and queue wait p95 542.388 ms. CI failed subsequently
in the HTTP concurrency test: the first probe won admission before
the holding PUT. Synchronize on the actual HTTP 100 Continue before
probing saturation. No limiter assertion or threshold relaxed.

W12.1 schema 34: closed-beta operator-issued, seven-day invitations bound
to the configured issuer and exact signed subject. Explicit native sign-in
redeems the invite with one atomic player/binding/consumption transaction.
No new player on refresh, expiry, revocation, suspension or unlink of a
consumed invitation. Case-insensitive ASCII handle policy remains shared
with trusted provisioning. Real Keycloak second-account login and synthetic
expiry/reissue/concurrent redemption fixtures cover the boundary.
Disabled by default; SMTP, recovery, account settings and privacy
workflow remain open. No public registration is enabled.

W12.2 schema 35: editor publication confirmation explicitly declares rights
to distribute the whole pack, including music/artwork; server rejects a
missing/unknown/duplicate rights=1 before admission and records immutable
rights_version with the original job/owner/digest. Receipt includes version;
pre-existing/operator content remains 0. Local outbox v2 rejects v1 records
rather than inventing consent. Protocol and migration tests exercise the
new declaration boundary. Legal terms, actual rights review, takedown and
appeals/erasure acceptance are still open; public uploads remain disabled.

Contract hygiene: repaired pre-existing malformed OpenAPI regex lines and
duplicated suffixes (including repeated components sections); preserved
every distinct documented path and the complete latest schema definitions.
Backend CI now rejects duplicate YAML keys, unresolved local references,
invalid regex, duplicate operation IDs and invalid path parameters. This
is a structural contract check, not a substitute for HTTP integration.

W12.1 schema 36: private signed-subject export/deletion request receipts,
including inactive linked identities; per-kind generation, one pending
request, exact retry, 24-hour post-resolution cooldown and local operator
inbox/terminal attestation. Not accessible through moderation or public
profiles. Tests cover cross-account isolation and concurrent confirmation.
Actual exports, erasure decisions, secure delivery and provider recovery
remain operator responsibilities. The prior invitation test now checks a
still-linked subject rather than the deliberately unlinked alpha fixture.

W12.1 native account-data panel now displays the two private receipt states,
explicitly requests export/deletion and refreshes after ambiguous errors
without automatic write replay. All requests use the existing single
account worker, captured owner/generation and cancellation on logout.
No network call on the frame thread. Inactive signed-subject API access
exists, but the current native suspended-account view cannot retain a
normal session; an independent support/identity path remains required.

W12.1 operator export: read-only repeatable-read metadata snapshot scoped
to a pending export UUID, explicit SQL projection, 100k-row/64 MiB fail-
closed budget, owner-only atomic file and digest receipt. No automatic
delivery/fulfillment or raw/provider/private evidence export. Human
review and secure completion remain required. Native privacy tests now
cover stale owner/generation, logout during request and ambiguous writes;
home panel avoids repeat layout updates and preserves Back navigation.

W12.1 account settings: native account panel opens the trusted configured
Keycloak realm account console from a worker, including signed-out users.
No credentials in URL and no arbitrary discovered redirect. Password,
email and provider sessions remain provider-owned. Real-provider refresh
revocation test added. SMTP/verified email, actual recovery delivery and
immediate per-session access-token invalidation remain open; the fixture
realm stays invite-only without password reset enabled.

W12.3 client release trust: Windows CMake accepts explicit
LOCUS_RELEASE_ISSUER / LOCUS_RELEASE_API as a pair, compiles them into
the executable and rejects invalid configured origins without a fallback
to environment. Ordinary developer builds still start offline unless the
explicit development environment is set. No public defaults, certificate
bypass, endpoint discovery from maps or embedded credentials. Portable
tests cover absent/partial/unsafe pairs and release precedence.

W12.3 read-only maintenance: explicit API startup mode rejects all
mutating API methods before authorization/body processing, returns 503
with bounded Retry-After, preserves reads and advertises a no-store
public service state. Native /me notices maintenance after sign-in or
refresh; paused invitation redemption has a distinct UI error. Integration
tests cover future routes and known mutations. This is not a migration
lock; workers and operator commands must still be drained/stopped.

W12.3 external acceptance probe: infra/release/preflight.py validates
direct HTTPS, public DNS (unless explicit private pilot), exact Keycloak
realm/PKCE/JWKS, expected API schema/mode, catalog and anonymous private
route denial, read-only mutation gate and public admin path denial.
No credentials, redirect following or insecure certificate option.
Deterministic contract regression in server CI. Host/domain selection,
real edge/network/runtime separation and independent external
two-account acceptance remain open; the dev stand stays private.

W12.4 candidate packaging: explicit version/origins query, manual Windows
CI origin selection, package manifest binds exact ZIP digest/size to
checkout and version. Include LOCUS license/creator notice and direct
dependency license files. Windows SoundTouch is a separate DLL with pinned
upstream source and exact shared build recipe in the ZIP; CI rebuilds and
replaces that DLL in the unpacked test copy. No public release, signing or
claim of legal compliance; review transitive dependencies and real-machine
acceptance, and verify candidate before tagging.

W11.5/W12.3 restricted database runtime: owner-only migration, explicit
post-migration runtime grants, no ownership/role inheritance/schema DDL,
TRUNCATE or checksum-ledger writes. Optional deployment startup guard
for API and scheduler. CI tests real PostgreSQL rejection and runs
the backend suite under the restricted role. Runtime game-table DML
remains broad; this is not yet a per-service row/column privilege or
OS/storage isolation boundary.

W11.1/W11.3 supervisor shutdown: SIGTERM follows the existing drain policy
rather than default process termination. Readiness follows reconciliation;
no further operation after the current bounded work, including during
retry backoff. Real publication fixture fences the first commit with the
ranking lock, signals the running supervisor, verifies successful drain,
queued second receipt and clean workspace, then checks idle SIGTERM.
Forced kill remains a separate recoverable fault path.

W11.2 physical capacity contract: optional required dedicated ext4/XFS
mount with configured total-byte ceiling, safe mount flags, no aliases
or nested mounts, enough capacity for a maximum blob plus reserve.
Kernel quota includes all committed/pending/quarantined extents; no
inventory scan in request path. Real ext4 loopback CI exercises actual
exhaustion, dedup and recovery, unsafe/nonmount/alias rejection.
Deployment must provision and monitor the separate database, scratch
and backup budgets; no public host configured.

W11.5/W12.3 rootless worker adapter: explicit fixed owner Unix socket,
rootful-access refusal, daemon rootless/seccomp/cgroup v2 delegation
checks, rootless UID mapping and unchanged container resource/mount
policy. Local worker host-check refuses unknown modes/orphan containers.
No implicit rootful fallback. CI covers rootful and negative selection;
successful rootless real-worker acceptance requires the selected host.
Same-UID game-data trust is not yet a full per-service OS boundary.

Schema 37 binds scheduler DB to rootful/rootless mode under the existing
advisory lock, preventing accidental cross-profile automatic recovery.
Historical claimed jobs bind rootful. Explicit offline rebind checks
expected old mode, clean new daemon/workspace and no running claims;
old-daemon shutdown is a trusted operator attestation. CI tests refusal
of mismatched profile and rebind with an interrupted claim.

W11.1 / W11.5 scheduler follow-up: the SIGTERM integration fixture now
fences publication table writes rather than the shared ingress/ranking advisory
lock, which had blocked the supervisor before its first claim. Initial daemon
binding now requires successful daemon validation and no orphan worker containers;
a failed first selection leaves the binding unset. Regression coverage checks
that refusal and subsequent clean binding. No schema or public contract change;
backend CI and real rootless-host acceptance remain pending.

W11.5 / W12.3 separate database runtime profiles: backend CI run
46957909778 (ab1bca8) passed with initial API/scheduler separation and
real worker publication. The HTTP login cannot access daemon binding;
the scheduler cannot access identity, invitation, privacy, capability or
audit tables. Follow-up limits API audit to append and invitations to
redemption, rejects column-only migration ledger writes and grant-option
escalation, and runs public/authenticated/Keycloak HTTP integration using
the dedicated API login. These follow-up checks await CI. Operators use
separate trusted credentials. Shared game-table DML and same-UID object
storage remain outside this partial isolation boundary. Schema stays 37.

W12.4 candidate verification: a standalone bounded manifest/ZIP verifier
requires independently supplied commit, version and offline/online origins;
checks SHA-256, exact length, required distribution files and rejects ambiguous
Windows archive paths and links. Backend fixture tests malformed manifests,
corruption and unsafe layouts; Windows CI verifies the generated ZIP before
upload. Not a signature or malware scan. New CI acceptance pending.

W11.5 / W12.1 privacy receipt write boundary: API can only insert pending
receipts and read existing ones; cannot modify terminal state, timestamps
or delete history. The signed request and operator resolution serialize
on the same owner row, avoiding an UPDATE grant solely for receipt locks.
SQL denials and effective-column grant rejection join the existing real
HTTP privacy workflow tests. No migration or wire change; CI pending.

W11.4 private metrics export: queues metrics formats the existing bounded
queue/storage/host/alert snapshot as Prometheus-compatible gauges with
fixed label domains and sample timestamp. Alert breaches remain exportable
with successful status; probe failures emit no snapshot. CI exercises real
aged queue and low-storage thresholds; no per-job or player IDs. Deployment
documentation covers atomic textfile publication and stale/absent alerts.
External collector/routing and real-host acceptance remain pending.

Backend CI 46962735540 (b31a780) passed the candidate verifier fixture,
privacy receipt role separation and operational metrics. The Windows
candidate run at 6c0c96e was superseded and is not acceptance evidence.

W11.5 / W12.3 separated object-storage boundary (bb97d50): optional local
Unix socket broker uses the existing immutable FileBlobStore behind
IIngressBlobStore. Separate API UID has read/traverse-only root access
for the existing kernel flock, no direct shard access or standard Docker
socket write access. Independent API lease survives broker loss and protects
SQL finalization; socket root identity prevents accidentally selecting a
different volume. Bounded streaming PUT/verified GET, same digest,
capacity and maintenance contracts, explicit fail-closed startup mode,
private broker ownership and stale socket recovery. Readiness follows
broker availability without making liveness depend on it. Tests exercise
distinct Linux UIDs, denied filesystem access, integrity, lease/restart,
authenticated archive delivery and upload retry after a broker crash.
Private stand remains unchanged. No schema or game protocol change.
CI pending; rootless real-host acceptance, separated deployment backup
procedure, service supervision and further game-table DML separation
remain open.

W11.3 / W12.3 service supervision: versioned systemd target and three
separate service units, distinct UID/DB environments, rootless scheduler,
private loopback API, broker-only environment, bounded restart and ordered
drain. Native sd_notify readiness after actual startup/reconciliation and
four-minute API/broker graceful shutdown budget. CI checks unit contracts
and actual readiness notification on a local socket. Real host/rootless
deployment and offline separated backup remain open.

W11.4 monitoring delivery: atomic private textfile publication, bounded
sample validation, preservation of previous sample after failure, separate
collector group and optional 30-second systemd timer. Regression covers
invalid/truncated output and writable target directories. Host collector
and alert routing still require acceptance.

W11.1 SIGTERM fixture correction: run 46967900895 reached the real worker
publication smoke but failed the drain assertion on digest reuse. Fence the
unconditional song_sets upsert rather than conditional map_publications
writes; require an actual pending PostgreSQL RowExclusiveLock before
sending SIGTERM. This tests deterministic drain without sleeping through
an already completed transaction. CI pending.

W11.5 score integrity boundary: API may only change verified score approval
flags, scheduler may insert/read original verified output but cannot rewrite
or delete it. Score recalculation generations/values/active pointer are
operator-only for both service roles. Visibility/removal audit history is
append-only. Publication snapshot removal can append its required moderation
audit under the scheduler login without reading prior audit rows. Actual
publication updates and replay verification in HTTP CI now use the worker
role rather than a combined fixture login. Schema unchanged; CI pending.

W11.3 separated offline backup: separate versioned manifest binds exact
game commit, identity provider version, PostgreSQL dump and validated
identity/object TAR hashes. Storage owner takes exclusive root lease,
checks no other game DB clients, uses pg_dump and verifies its catalog.
Restore to empty 0750 provisioned volume verifies object digests and
syncs files; interrupted restore leaves a fail-closed startup marker.
Fixture checks private archive layout, locking, corruption and restoration.
Identity snapshot remains an explicit offline provider operation; fresh
host end-to-end backup/restore, RPO/RTO and CI confirmation remain open.

W11.3 backup regression extension: capture records actual PostgreSQL
server version. CI exercises pg_dump and pg_restore to a new disposable
database, compares migration checksums, rejects a live client and
checks the actual backend startup marker with restored object contents.
Fresh production host/provider restore is still separate acceptance.

W11.5 broker startup regression: backend 46970390474 passed worker smoke
and failed broker readiness in the authenticated suite. Use native chmod
for the bound Unix socket with explicit owner/group/type validation,
record fixed startup phase/error class on failure, and move full two-UID
transport checks immediately after backend build (authenticated test still
checks the real HTTP upload and archive path). CI confirmation pending.

W11.5 immutable map identity boundary: HTTP has read-only access to
publication archives, file inventory and stable difficulty identities.
Revision writes are restricted to visibility/current/rank projection
fields; scheduler creates revisions but cannot rewrite gameplay or audio
identity. HTTP changes only set visibility; scheduler updates publication
metadata but cannot directly hide/restore sets. No service DELETE on
these tables; operator-only destructive maintenance. Column ACL
escalation and direct SQL denials are tested. CI pending.

W11.5 broker host isolation: replace default configuration providers and
post-construction mutation with ASP.NET empty builder, explicit Kestrel
core and routing registration. Require the exact single Unix listener
before readiness; CI injects TCP endpoint configuration and checks it
cannot create listeners. Startup failure logs bounded method identities,
not exception messages or configuration. CI pending.

W11.5 / W12.1 account and reports ACL: API cannot rewrite/delete stable
identity bindings, account epoch/creation/name fields, capability history
timestamps, report evidence or attempt tombstones. Actual grant/revoke
and moderation still use allowed columns. Parent-row authorization lock
followed by fresh identity/capability query avoids stale join results
after a concurrent revocation. Trusted identity unlink remains an
offline or explicitly parent-locked operation. Worker cannot read
private reports. Effective ACL escalation and denial tests added.
CI confirmation pending; no schema or wire change.

W11.3 / W11.5 CI evidence: 46972789018 passed separate-UID broker
transport, restart, flock, readiness notification and injected TCP
configuration checks. It then failed the real PostgreSQL backup step.
Require matching pg_dump/pg_restore server major; CI uses the PostgreSQL
17 service image for both client programs and performs migration, backup
and database privilege checks before the expensive native worker build.
New integration result pending.

W12.3 public ingress: generated Nginx 1.24+ configuration for distinct
canonical HTTPS API/identity DNS names, bounded streaming proxy, exact
public route allowlists, default-host/TLS rejection, forwarded-header
replacement and query-free access log. CI exercises actual fixture TLS
and upstream HTTP requests rather than only matching config text.
Production DNS/certificates, firewall, identity configuration and
external acceptance still depend on the selected deployment.

W12.1 / W12.3 production identity configuration: private first-install
realm generation from the native contract, canonical audience, mandatory
email verification and authenticated TLS SMTP recovery settings,
closed invite-only registration, bounded action token lifetime and
password policy. Optimized pinned provider build, dedicated PostgreSQL
environment, loopback-only port, trusted proxy peer setting, private
management health and one-time bootstrap overlay. CI checks secret-file
ownership/no-overwrite and actual Compose expansion. Real SMTP delivery,
provider production-host startup and independent account recovery still
need acceptance; no public provider is started by this change.

W12.3 backend deployment candidate: successful full backend CI now
publishes a bounded framework-dependent Linux ZIP and manifest tied to
the compiled commit/schema, including the monitoring helper. Standalone
verification and atomic no-overwrite immutable staging; fixtures reject
tampering, unsafe paths/links and unexpected configuration. Activation,
worker-image pinning, migration and rollback remain controlled operator
operations. Actual packaged CI and host acceptance pending.

W11.4 alert evaluation: versioned Prometheus rules for collector failure,
missing/stale/future snapshot, fresh operational threshold violations and
textfile read/parse errors. Actual promtool rule evaluation covers healthy,
missing, down, stale and breached hosts, including absence of all targets.
Private receiver selection and real notification/recovery delivery are
acceptance tasks; CI result pending.

W11.3 production provider backup: actual dedicated PostgreSQL identity
dump inside the existing identity.tar envelope, with immutable provider
image, version, realm/user counts and digest. Capture rejects active
clients/game database; restore requires empty database and matching
major, uses transactional pg_restore and validates restored counts.
Production separated backup verifies the typed provider snapshot.
Real PostgreSQL fixture preserves a stable user ID; actual Keycloak
credentials/signing-key continuity on a fresh host remains acceptance.

W12.1 production token policy: explicit 120-second maximum issued JWT
lifetime and verified-email boolean claim required for gameplay and
invite redemption in the systemd API profile. Production realm maps
the flag only; privacy/status retain signed-subject access. CI tests
overlong/future/missing token timestamps and missing/false/string
verification flags. Existing dev realm behavior unchanged. Provider
refresh revocation is bounded by the short access token window, not
instant individual-session JWT invalidation. Actual provider recovery
and production claim acceptance still required.

W12.1/W12.3 production integration: actual optimized Keycloak build,
dedicated PostgreSQL DB/login, trusted proxy peer, generated realm and
TLS edge are exercised together in CI. Browser PKCE, signed production
email/lifetime policy, invite redemption, refresh revocation, provider
health and persisted user/key identity after bootstrap removal are
covered. No external SMTP or public host used; CI result pending.

W12.1/W12.2 offline account retirement: an approved pending deletion
request may be closed locally under trusted operator credentials after
provider disable/revocation and stopped services. It atomically revokes
capabilities, closes unstarted jobs, disables/pseudonymizes the player,
removes linked identity/invitation rows and refreshes ranking; exact
retry does not duplicate audit. Normal moderation cannot reactivate
an unlinked account. Receipt stays pending for external delivery and
reviewed content/evidence/backup disposition. Not automatic complete
erasure. CI adds actual invited-account retirement and stale-token
denial tests. No migration or wire change; CI pending.

Acceptance preparation: unified Windows/gameplay and W7–W12 verification
procedure in ACCEPTANCE.md. At the time of this record, separate-UID
broker, TLS edge, real game/provider PostgreSQL dump/restore, alert rule
evaluation, migration and restricted runtime checks have individually
passed recent CI runs; the new complete candidate has not yet been
confirmed. Do not equate cancelled or pending CI with a passed release
gate. Real rootless host, external identities/SMTP, legal/support and
physical client tests remain acceptance, not claimed evidence.

Backend 46979346967 passed build, broker, edge, alert rules, both
PostgreSQL backup/restore fixtures, ACL and worker smoke, and reached
the retirement guard after the production token tests. The guard
incorrectly filtered pg_stat_activity by backend_type, which can be
hidden for other roles. Retirement and offline backup now reject all
other database backend PIDs, without broad monitoring grants.
A separate-role held-connection regression supplements the live API
test. Full new backend CI pending.

Backend 46982377405 progressed past the cross-role retirement guard
and failed only when starting the separate-UID authenticated HTTP
broker fixture. Give that process a private writable HOME and explicit
copied application content root instead of the runner's inherited
working directory. Retain bounded, credential-redacted startup
diagnostics and check the real separate-UID API/DB/broker readiness
early in runtime-role tests. The exact startup failure was not visible
in the old fixture; new CI is needed to confirm this fix.
