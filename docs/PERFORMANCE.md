# Performance V2 — experimental local PP

Performance estimates physical execution of an individual completed attempt.
It is distinct from chart stars (Difficulty V5), judgement rules and future
server ranking eligibility. All constants are provisional, not fitted to
player data.

For a completed run, let S be the effective physical star rating, N the
number of physical key judgements (two for a diagonal), A the weighted
accuracy as a fraction from zero to one, and M the number of missed keys.

```text
PP = 1.2 * S^2.2 * A^6 * (1 - M/N)^2 * min(1, sqrt(N/200)) * E
E = 0.65 with EZ, otherwise 1
```

HT/DT recalculate physical stars at the actual fixed rate; RD applies its
recorded deterministic seed to the source chart; MR preserves physical
strain. HD, FL, HR, SD and PF receive no direct multiplier in this version.
EZ widens windows and receives a provisional penalty. READ, route geometry,
skin, combo and UR do not add PP. The short-chart factor saturates at 200
physical presses; the difficulty estimator itself still measures sustained
strain. All-miss results yield zero. Partial, assisted, failed and
unsupported-rule attempts do not qualify; the built-in demo is excluded
from local PP. Online Ranking V1 is defined separately below.

The portable core calculator accepts authoritative chart and score data.
The desktop saves optional `performanceDifficulty` inputs (difficulty
version, effective stars, physical key count) inside Results v3, captured
once at completion, outside the per-frame judging path. PP is derived, not
stored as a permanent score. Native Results displays local V2 PP when the
inputs are supported. Existing v3 files without this optional field remain
readable but unrated. If difficulty versions change, recomputation requires
the exact chart revision and timing; do not silently reinterpret old stars.
A server must calculate these inputs from its own published chart and
verified replay, never accept a client's snapshot as authoritative.

The pure profile projection `SummarizePlayerPerformance` accepts one owner
and a collection of attempts. It reports play count, physical-key-weighted
accuracy across valid unique attempts, and the sum of the best PP from each
stable set/difficulty key, sorted descending and weighted by 0.95^i
(zero-based). Rates, mods and old authored revisions compete for the same
slot. Other owners and conflicting repeated attempt IDs are excluded; identical
projection inputs count once. No extra bonus for retries or play count.
The short-chart confidence factor can increase with extra notes below its
200-key saturation point; test padding sensitivity during calibration. This projection
is fed by a full owner-scoped background scan of committed summaries, without opening replays or requiring installed maps. Home displays a compact local PP, play count and weighted accuracy line. The scan is requested on Home, invalidated by new saves, and never publishes cancelled or incomplete snapshots. Click the Home profile line to open the paginated local best scores view; Escape returns Home. Each difficulty has one best result with accuracy, mods and PP. A typed snapshot carries the weighted contribution separately from raw PP.
Local profile policy is not the final competitive leaderboard policy.

Next: collect representative charts and real human runs, calibrate PP and
mod eligibility, then define server-owned ranking eligibility and the profile API.

## Online Ranking V1

For each active player, select the best positive rank-approved Performance V2 score per stable server difficulty ID across published ranked revisions (PP, accuracy, attempt UUID). Sort descending, then sum the first 100 contributions as PP[i] × 0.95^i, i=0…99. Round aggregate PP to six decimal places, order descending then player UUID. No retry, play-count or participation bonus. Provisional, distinct from live per-revision profile count and the local unlimited projection. The durable materialized ranking is refreshed atomically by supported private moderation commands; out-of-band edits require explicit refresh. Public readiness requires incremental refresh, moderation authorization and calibration.

Private rank policy: published deliverable current-rule revisions are explicitly ranked by an operator, and verified server-issued current-rule attempts are individually approved/revoked. Trusted local scheduler auto-approval is opt-in only; no competitive anti-cheat decision is implied. Approval and Ranking V1 refresh commit atomically. Unranking excludes scores without erasing approval flags; ranking again restores them. Existing scores require explicit approval.

### Library refresh and preview ownership

The main loop captures the selection bookmark only after the scan future is ready. It does not allocate path/ID snapshots while a scan is running. Superseded menu audio candidates are released immediately, and retiring the preview or switching to the built-in demo releases its encoded file bytes and stream. Replacing a pending preview does not restart the ongoing fade. Decoder creation for a new preview still runs on the owner thread; measure it separately before claiming an end-to-end nonblocking browser.

Menu music now separates cancellable encoded-file reads from owner-thread decoder adoption. Rapid navigation waits for a 60 ms dwell before starting a single in-flight read, drops obsolete results, and retains the current music until the new selection is ready. File reading does not block the frame loop; device/decoder creation still runs on the owner thread to preserve raylib ownership. A superseded fade restores its current gain continuously, and leaving the menu cancels pending reads.

Best grades reuse the profile worker's owner-scoped scan and shared immutable rank index. Visible chart identity and membership use cached reverse positions and borrowed stable ID/revision views, rather than copying strings or scanning matching charts each frame. History and rank lookups use the same revision-aware identity.

Performance V2 uses difficulty V5 and reduces the PP coefficient tenfold from 12 to 1.2. The former V4 difficulty snapshots remain readable but cannot contribute current PP. Existing server publications with V4 ratings must be republished for current-version verified play. Database migration 010 preserves historical rows and rebuilds the ranking projection on V5/PP V2 only. The chart JSON and replay formats are unchanged.

PP now requests the stars-only core path: identical V5 stars and key counts without geometry, per-skill section sorting or density telemetry. Library ratings retain full diagnostics; three retired successful modifier matrices are cached for the current catalog revision, and Mirror shares the unreflected rating key. Returning to a cached configuration publishes immediately. A catalog revision invalidates all retired matrices.

Song artwork uses one in-flight CPU decode worker, with generation-checked publication. Obsolete decoded pixels are released, an empty selection invalidates any pending work, and texture upload remains on the graphics owner thread. The encoded JPEG/PNG dimensions are checked before decoder allocation. Explicit teardown joins the current decode (including online workspace release); GPU upload and teardown are not claimed to be nonblocking.

Local completion builds a compact provisional score immediately and moves the captured replay plus an optional chart snapshot into a bounded serial result writer. PP calculation, replay encoding and atomic file publication run off the game thread. Only the matching live Results ticket can adopt its saved record; all successful commits invalidate local history/profile. Normal shutdown drains accepted jobs. A full 16-attempt backlog or worker/storage failure is reported rather than silently discarding the score. The GPU and device clocks are unaffected.

Modifier batches materialize each chart against a single parsed manifest per Song Set, rather than reopening the same file for each difficulty. Each chart still checks its exact content fingerprint and authoritative gameplay revision.

Editor undo/redo retains at most 64 edits and an estimated 16 MiB of owned history payload per document, dropping the oldest transactions first. The newest complete edit is always retained even if it alone exceeds the estimate; transient allocations and allocator overhead are not included. Undo and redo transfer existing patches rather than duplicating them. Results timing histograms are cached by rendered data, not provisional persistence IDs.

Local library PLAY stages chart parsing/fingerprint verification and encoded audio reads in one cancellable worker. Selection, catalog revision or modal changes invalidate pending launches. Only the current request can adopt audio on the owner thread; same-source playback reuses the decoder. The screen stays responsive until the candidate is ready. Replay/online CPU preparation is now asynchronous as well; device stream creation and initial seek/prime remain owner-thread operations.

Local/replay/online HT/DT and Editor TEST with preserved pitch prepare a seekable PCM decoder on a worker. Owner-thread adoption creates the SoundTouch stream; only bounded blocks are decoded for playback. The same decoder and encoded source are reused for retries and same-source launches. NC/DC skip pitch preparation. The worker reports preparation failure before launch. MP3 index construction is not interruptible mid-codec call; explicit editor preview still may prepare synchronously.

Cold background library scans optionally persist compact chart summaries to `Songs/.locus-index`. Cache version and difficulty version, bounded input size, payload checksum and schema validation guard reuse. Every chart still requires current file size, timestamp, full content fingerprint and authoritative tempo-map agreement; the cache never adds a chart not enumerated on disk. Live manifest metadata and audio paths are revalidated. Missing/corrupt caches are regenerated, and cache write failure is nonfatal. No authored chart or Song Set format changed. Synchronous library operations do not write the cache.

Catalog publication includes prebuilt reverse indices for canonical file paths, Song Set IDs and difficulty IDs. ChartCount, launch lookup, replay identity resolution and bookmark restoration no longer scan the entire library. Shared tempo edits update positions only within their re-sorted Song Set. Index construction happens before publication; background refresh swaps the catalog and its indices together.

Launch cancellation also checks the disk mutation epoch, not just the published catalog revision. Decoder handoff prepares tempo metadata before swapping and stops the previous transport before adoption. Local/online transaction tests use independent contexts and the exact indexed audio path.

The first-pass manifest cache records negative lookups too: even an unmanaged folder with thousands of chart-like JSON files triggers only one manifest read. A fully reused persistent cold cache is not rewritten. Incomplete rating summaries are not serialized into the cache.

Local library gameplay and saved replay launches verify the actual encoded audio bytes before decoder reuse. Equal files retain the immutable source and prepared decoder; same-path edits invalidate both. The disk reader compares against a retained candidate on the same handle using 64 KiB of scratch space, allocating a new track only when the size or contents differ. Local PLAY and saved replay do this on their preparation worker.

Saved replay preparation now shares the cancellable gameplay worker with local PLAY. It reads the replay sidecar, reproduces the stored score against the verified chart and prepares audio off the frame thread. Result identity, catalog revision and disk mutation epoch guard the commit. Built-in demo replays use the same verification job without loading an external audio file.

Online PLAY now takes its authorized immutable revision lease before a cancellable CPU preparation step. The worker reads encoded music and prepares a seekable pitch decoder when needed; the frame thread only adopts the prepared source, validates device duration and commits the transport. Cancellation or logout cannot delete a lease while the reader is active. The attempt becomes active only after successful owner-thread adoption. Device stream creation and validation remain on the owner thread.

Pitch preservation no longer retains a full-song PCM Wave. Local/replay/online preparation transfers the seekable decoder and the existing shared encoded bytes to the transport. MP3 builds a bounded seek index; runtime scratch is two 2048-frame blocks (up to eight input channels and two output channels), plus codec/DSP state. First-time editor preview may still construct the decoder synchronously; refill now runs independently of the frame.

Music refill no longer depends on rendering FPS in the normal path. The ordinary raylib decoder, demo and bounded SoundTouch decoder each use a lazily started refill worker, parked during pause/stop and joined before unloading. The hardware callback never executes SoundTouch. Device API locking was checked against the pinned raylib 6 source; exceptional worker failure falls back to frame servicing. Explicit seeks and initial buffer priming still execute on the owner thread; no physical underrun benchmark has been run.

Editor TEST now snapshots the unsaved chart, exact cursor, preview rate and audio source identity, validates on a worker and prepares a seekable pitch decoder there if needed. The owner commits only while the same editor workspace, route revision, selection, rate and audio generation remain current. Navigation, modal and edit changes discard stale plans without joining on the frame thread. Explicit editor preview start/rate changes and editor file save/open remain separate synchronous paths.

Ordinary editor Save and Save As now snapshot only the current authored chart, indexed difficulty metadata, document fingerprint and audio identity. The same disk transaction serves synchronous confirmation saves and the background focused-save path. Validation, backup, serialization, copy/rename and catalog refresh run on the isolated worker; the UI adopts the saved document/index only after completion. A non-cancellable saving modal excludes conflicting workspace edits and navigation while still rendering. Save All/confirmation saves, automatic SET creation and open/attach paths remain synchronous. The transaction tracks a committed destination even if reopen or indexing fails; it never rolls a successful content write back as a mere rename.

Ordinary editor Open and library EDIT now read the exact chart payload and encoded audio on a cancellable worker. The existing editor and transport are retained until a valid owner-thread adoption; a cancelled or superseded catalog generation cannot publish. Native file dialogs, decoder creation and final chart validation still run on the owner thread. Attach Audio uses the same worker to check the shared-audio constraint and read encoded bytes. The owner validates the actual decoder duration against a temporary copy of the focused editor, preserving its undo history and the current document on failure. New Difficulty and secondary SET/COMPARE opens retain synchronous paths.

Save All and close-pane saves now serialize parked documents directly without moving edit focus, copying UI state or reloading a comparison. Partial writes retain the active pane and unsaved parked history. Renamed parked files update their workspace reference; pending SET actions re-resolve by stable difficulty identity before executing after a save.

Save All, save-before-navigation, close-pane save and Save + Quit now use the same background batch as Ctrl+S. Each parked draft is captured independently; installed writes share a final catalog refresh. The original prompt remains pending on partial failure, and only successful completion can resume navigation or quit. A failed disk write cannot silently discard the remaining dirty drafts. New-difficulty creation still includes its own index verification scan.

New Difficulty now shares cancellable editor audio preparation from both the library and SET. The worker verifies the selected Song Set's ID, shared audio filename and complete tempo map before reading; a cancelled or stale job never replaces the existing draft. Decoder adoption and final editor model construction remain owner-thread operations.

Creation now returns a disk-publication receipt (filename, exact fingerprint and difficulty ID) separately from index refresh. Editor save/copy reopens only that exact generation; the batch verifies that every successful publication is still indexed under its recorded ID and bytes. New difficulty creation no longer adds a redundant full scan to the asynchronous save batch.

A regression fixture verifies that a disk-only receipt leaves the live catalog unchanged and rejects a different file generation even if the bytes still parse; committed-but-unindexed failures are surfaced in the original save/quit confirmation.

Explicit editor creation/copy carries the opened set identity through the write transaction. The target manifest ID and authoritative tempo map must still match under the write lock; a stale draft cannot silently create a difficulty in a replacement set or on changed timing.

SET opening, active-title auto-save, automatic first Song Set creation and EDIT from Results now route through the existing cancellable open/save workers. First creation enters ROUTE only on successful index adoption. The SET command dispatcher rejects additional mutations while a job owns the workspace. Inactive rename, duplicate/delete/restore, shared tempo updates and comparison focus still have synchronous filesystem paths.
