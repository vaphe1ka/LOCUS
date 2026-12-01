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

Local/replay/online HT/DT and Editor TEST with preserved pitch prepare a seekable PCM decoder on a worker. Owner-thread adoption creates the SoundTouch stream; only bounded blocks are decoded for playback. The same decoder and encoded source are reused for retries and same-source launches. NC/DC skip pitch preparation. The worker reports preparation failure before launch. MP3 index construction is not interruptible mid-codec call; explicit editor preview may still prepare synchronously.

Cold background library scans optionally persist compact chart summaries to `Songs/.locus-index`. Cache version and difficulty version, bounded input size, payload checksum and schema validation guard reuse. Every chart still requires current file size, timestamp, full content fingerprint and authoritative tempo-map agreement; the cache never adds a chart not enumerated on disk. Live manifest metadata and audio paths are revalidated. Missing/corrupt caches are regenerated, and cache write failure is nonfatal. No authored chart or Song Set format changed. Synchronous library operations do not write the cache.

Catalog publication includes prebuilt reverse indices for canonical file paths, Song Set IDs and difficulty IDs. ChartCount, launch lookup, replay identity resolution and bookmark restoration no longer scan the entire library. Shared tempo edits update positions only within their re-sorted Song Set. Index construction happens before publication; background refresh swaps the catalog and its indices together.

Launch cancellation also checks the disk mutation epoch, not just the published catalog revision. Decoder handoff prepares tempo metadata before swapping and stops the previous transport before adoption. Local/online transaction tests use independent contexts and the exact indexed audio path.

The first-pass manifest cache records negative lookups too: even an unmanaged folder with thousands of chart-like JSON files triggers only one manifest read. A fully reused persistent cold cache is not rewritten. Incomplete rating summaries are not serialized into the cache.

Local library gameplay and saved replay launches verify the actual encoded audio bytes before decoder reuse. Equal files retain the immutable source and prepared decoder; same-path edits invalidate both. The disk reader compares against a retained candidate on the same handle using 64 KiB of scratch space, allocating a new track only when the size or contents differ. Local PLAY and saved replay do this on their preparation worker.

Saved replay preparation now shares the cancellable gameplay worker with local PLAY. It reads the replay sidecar, reproduces the stored score against the verified chart and prepares audio off the frame thread. Result identity, catalog revision and disk mutation epoch guard the commit. Built-in demo replays use the same verification job without loading an external audio file.

Online PLAY now takes its authorized immutable revision lease before a cancellable CPU preparation step. The worker reads encoded music and prepares a seekable pitch decoder when needed; the frame thread only adopts the prepared source, validates device duration and commits the transport. Cancellation or logout cannot delete a lease while the reader is active. The attempt becomes active only after successful owner-thread adoption. Device stream creation and validation remain on the owner thread.

Pitch preservation no longer retains a full-song PCM Wave. Local/replay/online preparation transfers the seekable decoder and the existing shared encoded bytes to the transport. MP3 builds a bounded seek index; runtime scratch is two 2048-frame blocks (up to eight input channels and two output channels), plus codec/DSP state. First-time editor preview may still construct the decoder synchronously; refill now runs independently of the frame.

Music refill no longer depends on rendering FPS in the normal path. The ordinary raylib decoder, demo and bounded SoundTouch decoder each use a lazily started refill worker, parked during pause/stop and joined before unloading. The hardware callback never executes SoundTouch. Device API locking was checked against the pinned raylib 6 source; exceptional worker failure falls back to frame servicing. Explicit seeks and initial buffer priming still execute on the owner thread; no physical underrun benchmark has been run.

Editor TEST now snapshots the unsaved chart, exact cursor, preview rate and audio source identity, validates on a worker and prepares a seekable pitch decoder there if needed. The owner commits only while the same editor workspace, route revision, selection, rate and audio generation remain current. Navigation, modal and edit changes discard stale plans without joining on the frame thread. Explicit editor preview start/rate changes remain separate synchronous paths.

### Editor file transactions

Ordinary editor Save, Save As, Save All, automatic first Song Set creation, active-title auto-save, and save-before-navigation/close-pane/quit snapshot only authored charts, compact indexed metadata, document fingerprints and audio identity. Validation, backup, serialization, copy/rename and catalog refresh run on an isolated worker. A non-cancellable modal excludes conflicting workspace edits and navigation while still rendering. Parked documents are saved directly without switching focus or modifying the active pane's cursor/history. The worker stops at the first failed write, scans once after partial or complete publication, and the owner adopts each committed document and the verified index. Library selection and pending actions are resolved by stable identity. Original confirmation remains pending on failure; only successful completion resumes navigation or quit.

Disk-only creation returns the exact committed filename, fingerprint and difficulty ID, not a later observed generation. Reopen and index publication check those bytes and identity. New difficulty creation and copy into an explicit Song Set require the opened ID and authoritative tempo map under the write lock; a stale draft cannot silently reproject onto changed timing. A regression fixture verifies that a disk-only receipt leaves the live catalog unchanged and rejects a different parseable file generation. Committed-but-unindexed failures are surfaced in the original save/quit confirmation.

Ordinary Open, Attach Audio, New Difficulty, SET Open, Library EDIT and EDIT from Results share cancellable file-read preparation. The worker verifies chart payloads, selected set identity/timing where applicable, and shared-audio constraints. A cancelled or superseded catalog generation cannot publish. The old editor survives until owner-thread adoption. Native file dialogs, decoder creation, final chart validation and attachment history copy still run on the owner thread. Shared metadata/tempo, structural SET operations, inactive rename and first comparison focus use the workers described below. First-time editor pitch preview still contains synchronous work; prioritize concrete I/O paths and measured bottlenecks, not blanket asynchronous rewrites.

Metadata-only Song Set transactions can use a compact one-set snapshot and publish only that set's updated records, without a catalog-wide copy, disk scan or lookup rebuild. Publication checks original catalog generation, root, set identity and exact chart membership/fingerprints; tempo-induced ordering updates only existing reverse-index entries.

Shared metadata, preview position and artwork (CPU decode and file installation) now run on a non-cancellable one-set transaction worker. The modal excludes other editor writes, and the owner verifies the original catalog revision/epoch before updating only that set's metadata/index. No global catalog scan is required for ordinary metadata updates. Recovery scan is requested if a committed update cannot be adopted.

Managed tempo edits and undo/redo now use the same one-set worker. It validates the captured draft and every installed chart, calculates ratings/revisions and writes the shared manifest before owner adoption. The original authored draft is untouched until normal tempo publication succeeds; a failed history-driven publication reverses the initiating Undo/Redo instead of an unrelated edit. Preview stops before the asynchronous timing transaction, and no competing authoring command can enter until it drains. Final live editor reprojection/history commit remains on the owner thread.

Package export uses the same exclusive background operation owner in read-only mode. It holds the authoritative filesystem snapshot locks during archive creation, but does not increment live catalog/disk generations or publish an index. Import completion queues normal asynchronous document opening instead of decoding the imported audio on the frame thread.

Trash now rejects stale set manifests and changed/new/missing chart generations before moving any payload. All shared metadata writers obey root-before-set lock ordering, so whole-folder deletion can retain the root lock while releasing the inner Windows file handle required for the directory move.

SET Duplicate/Delete Difficulty/Delete Song Set/Restore now share the exclusive background library-operation owner. The worker performs the disk-only transaction, releases writer locks and refreshes a full index using the persistent cache. Only successful disk commits change editor ownership. Deleting the active difficulty retires that document even if the subsequent scan/open fails; duplicate adoption checks the exact receipt and queues ordinary asynchronous open. Restore never replaces the active draft.

Inactive clean difficulty renames now use the ordinary save batch, preserve the filename/ID and validate the captured fingerprint and manifest identity under locks. Dirty parked titles remain draft edits. First focus of an unvisited comparison prepares its exact chart and editor model in the cancellable open worker using the existing audio duration; the owner adopts it only for the same catalog/audio/focus generation. Already parked focus swaps remain immediate and preserve the common cursor and independent histories.

Returning to an unsaved workspace with a different loaded song now uses the existing cancellable open worker, retaining both draft histories, exact cursor and comparison order. Same-source TEST return remains immediate. A wrong old decoder is retired before preparation, preventing Preview/TEST from using unrelated music if restoration fails or is cancelled. Owner verifies the expected duration before adopting the replacement.

COMPARE saved references now capture compact chart metadata on the owner, read/validate/compile on at most two workers, and adopt only the current pane generation. Reset, closing or replacing a pane never joins a running future in the frame; a stale job drains before its slot starts another. Dirty parked drafts remain immediate CPU-only route preparation. Active/parked route compilation and explicit first pitch preview are not blanket async targets absent measured regressions.

Saved COMPARE references are prepared on bounded generation-checked workers; Reset or reference changes invalidate stale results without waiting. Dirty drafts remain authoritative. Restoring a dirty editor workspace with different audio reuses the cancellable open worker and preserves drafts/history/cursor. These paths have regression tests; see CI for results.
