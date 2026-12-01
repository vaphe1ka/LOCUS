# Runtime performance and worker ownership

This document records current scheduling, memory and publication contracts, not
an optimization backlog. Domain rules: [architecture](ARCHITECTURE.md),
[timing](TIMING_CONTRACT.md), [PP](PERFORMANCE.md). The latest Windows test
status is in [engineering status](REFACTORING_PLAN.md).

## Library and menu preview

The main loop captures the selection bookmark only after the scan future is ready. It does not allocate path/ID snapshots while a scan is running. Superseded menu audio candidates are released immediately, and retiring the preview or switching to the built-in demo releases its encoded file bytes and stream. Replacing a pending preview does not restart the ongoing fade. Decoder creation for a new preview still runs on the owner thread; measure it separately before claiming an end-to-end nonblocking browser.

Home and Song Select share a single menu preview transport. Menu music separates cancellable encoded-file reads from owner-thread decoder adoption. Rapid navigation waits for a 60 ms dwell before starting a single in-flight read, drops obsolete results, and retains the current music until the new selection is ready. File reading does not block the frame loop; device/decoder creation still runs on the owner thread to preserve raylib ownership. A superseded fade restores its current gain continuously, and leaving the menu cancels pending reads.

Best grades reuse the profile worker's owner-scoped scan and shared immutable rank index. Visible chart identity and membership use cached reverse positions and borrowed stable ID/revision views, rather than copying strings or scanning matching charts each frame. History and rank lookups use the same revision-aware identity.

PP requests the stars-only core path: identical V7 stars and key counts without geometry, per-skill section sorting or density telemetry. Library ratings retain full diagnostics; three retired successful modifier matrices are cached for the current catalog revision, and Mirror shares the unreflected rating key. Returning to a cached configuration publishes immediately. A catalog revision invalidates all retired matrices.

Song artwork uses one in-flight CPU decode worker, with generation-checked publication. Obsolete decoded pixels are released, an empty selection invalidates any pending work, and texture upload remains on the graphics owner thread. The encoded JPEG/PNG dimensions are checked before decoder allocation. Explicit teardown joins the current decode (including online workspace release); GPU upload and teardown are not claimed to be nonblocking.

Modifier batches materialize each chart against a single parsed manifest per Song Set, rather than reopening the same file for each difficulty. Each chart still checks its exact content fingerprint and authoritative gameplay revision.

Cold background library scans optionally persist compact chart summaries to `Songs/.locus-index`. Cache version and difficulty version, bounded input size, payload checksum and schema validation guard reuse. Every chart still requires current file size, timestamp, full content fingerprint and authoritative tempo-map agreement; the cache never adds a chart not enumerated on disk. Cached summary reuse always takes the current enumerated native chart path, never the serialized generic relative path spelling. Live manifest metadata and audio paths are revalidated. Missing/corrupt caches are regenerated, and cache write failure is nonfatal. No authored chart or Song Set format changed. Synchronous library operations do not write the cache.

Catalog publication includes prebuilt reverse indices for canonical file paths, Song Set IDs and difficulty IDs. ChartCount, launch lookup, replay identity resolution and bookmark restoration no longer scan the entire library. Shared tempo edits update positions only within their re-sorted Song Set. Index construction happens before publication; background refresh swaps the catalog and its indices together.

The first-pass manifest cache records negative lookups too: even an unmanaged folder with thousands of chart-like JSON files triggers only one manifest read. A fully reused persistent cold cache is not rewritten. Incomplete rating summaries are not serialized into the cache.

## Playback preparation and audio

Local library PLAY stages chart parsing/fingerprint verification and encoded audio reads in one cancellable worker. Selection, catalog revision or modal changes invalidate pending launches. Only the current request can adopt audio on the owner thread; same-source playback reuses the decoder. The screen stays responsive until the candidate is ready. Replay/online CPU preparation is asynchronous as well; device stream creation and initial seek/prime remain owner-thread operations.

Local/replay/online HT/DT and Editor TEST with preserved pitch prepare a seekable PCM decoder on a worker. Owner-thread adoption creates the SoundTouch stream; only bounded blocks are decoded for playback. The same decoder and encoded source are reused for retries and same-source launches. NC/DC skip pitch preparation. The worker reports preparation failure before launch. MP3 index construction is not interruptible mid-codec call; explicit editor preview may still prepare synchronously.

Launch cancellation also checks the disk mutation epoch, not just the published catalog revision. Decoder handoff prepares tempo metadata before swapping and stops the previous transport before adoption. Local/online transaction tests use independent contexts and the exact indexed audio path.

Local library gameplay and saved replay launches verify the actual encoded audio bytes before decoder reuse. Equal files retain the immutable source and prepared decoder; same-path edits invalidate both. The disk reader compares against a retained candidate on the same handle using 64 KiB of scratch space, allocating a new track only when the size or contents differ. Local PLAY and saved replay do this on their preparation worker.

Saved replay preparation shares the cancellable gameplay worker with local PLAY. It reads the replay sidecar, reproduces the stored score against the verified chart and prepares audio off the frame thread. Result identity, catalog revision and disk mutation epoch guard the commit. Built-in demo replays use the same verification job without loading an external audio file.

Online PLAY takes its authorized immutable revision lease before a cancellable CPU preparation step. The worker reads encoded music and prepares a seekable pitch decoder when needed; the frame thread only adopts the prepared source, validates device duration and commits the transport. Cancellation or logout cannot delete a lease while the reader is active. The attempt becomes active only after successful owner-thread adoption. Device stream creation and validation remain on the owner thread.

Pitch preservation no longer retains a full-song PCM Wave. Local/replay/online preparation transfers the seekable decoder and the existing shared encoded bytes to the transport. MP3 builds a bounded seek index; runtime scratch is two 2048-frame blocks (up to eight input channels and two output channels), plus codec/DSP state. First-time editor preview may still construct the decoder synchronously; refill runs independently of the frame.

Music refill does not depend on rendering FPS in the normal path. The ordinary raylib decoder, demo and bounded SoundTouch decoder each use a lazily started refill worker, parked during pause/stop and joined before unloading. The hardware callback never executes SoundTouch. Device API locking was checked against the pinned raylib 6 source; exceptional worker failure falls back to frame servicing. Explicit seeks and initial buffer priming still execute on the owner thread; no physical underrun benchmark has been run.

Editor TEST snapshots the unsaved chart, exact cursor, preview rate and audio source identity, validates on a worker and prepares a seekable pitch decoder there if needed. The owner commits only while the same editor workspace, route revision, selection, rate and audio generation remain current. Navigation, modal and edit changes discard stale plans without joining on the frame thread. Explicit editor preview start/rate changes remain separate synchronous paths.

## Editor file transactions

Editor undo/redo retains at most 64 edits and an estimated 16 MiB of owned history payload per document, dropping the oldest transactions first. The newest complete edit is always retained even if it alone exceeds the estimate; transient allocations and allocator overhead are not included. Undo and redo transfer existing patches rather than duplicating them. Results timing histograms are cached by rendered data, not provisional persistence IDs.

Ordinary editor Save, Save As, Save All, automatic first Song Set creation, active-title auto-save, and save-before-navigation/close-pane/quit snapshot only authored charts, compact indexed metadata, document fingerprints and audio identity. Validation, backup, serialization, copy/rename and catalog refresh run on an isolated worker. A non-cancellable modal excludes conflicting workspace edits and navigation while still rendering. Parked documents are saved directly without switching focus or modifying the active pane's cursor/history. The worker stops at the first failed write, scans once after partial or complete publication, and the owner adopts each committed document and the verified index. Library selection and pending actions are resolved by stable identity. Original confirmation remains pending on failure; only successful completion resumes navigation or quit.

Disk-only creation returns the exact committed filename, fingerprint and difficulty ID, not a later observed generation. Reopen and index publication check those bytes and identity. New difficulty creation and copy into an explicit Song Set require the opened ID and authoritative tempo map under the write lock; a stale draft cannot silently reproject onto changed timing. A regression fixture verifies that a disk-only receipt leaves the live catalog unchanged and rejects a different parseable file generation. Committed-but-unindexed failures are surfaced in the original save/quit confirmation.

Ordinary Open, Attach Audio, New Difficulty, SET Open, Library EDIT and EDIT from Results share cancellable file-read preparation. The worker verifies chart payloads, selected set identity/timing where applicable, and shared-audio constraints. A cancelled or superseded catalog generation cannot publish. The old editor survives until owner-thread adoption. Native file dialogs, decoder creation, final chart validation and attachment history copy still run on the owner thread. Shared metadata/tempo, structural SET operations, inactive rename and first comparison focus use the workers described below. First-time editor pitch preview still contains synchronous work; prioritize concrete I/O paths and measured bottlenecks, not blanket asynchronous rewrites.

Metadata-only Song Set transactions can use a compact one-set snapshot and publish only that set's updated records, without a catalog-wide copy, disk scan or lookup rebuild. Publication checks original catalog generation, root, set identity and exact chart membership/fingerprints; tempo-induced ordering updates only existing reverse-index entries.

Shared metadata, preview position and artwork (CPU decode and file installation) run on a non-cancellable one-set transaction worker. The modal excludes other editor writes, and the owner verifies the original catalog revision/epoch before updating only that set's metadata/index. No global catalog scan is required for ordinary metadata updates. Recovery scan is requested if a committed update cannot be adopted.

Managed tempo edits and undo/redo use the same one-set worker. It validates the captured draft and every installed chart, calculates ratings/revisions and writes the shared manifest before owner adoption. The original authored draft is untouched until normal tempo publication succeeds; a failed history-driven publication reverses the initiating Undo/Redo instead of an unrelated edit. Preview stops before the asynchronous timing transaction, and no competing authoring command can enter until it drains. Final live editor reprojection/history commit remains on the owner thread.

Package export uses the same exclusive background operation owner in read-only mode. It holds the authoritative filesystem snapshot locks during archive creation, but does not increment live catalog/disk generations or publish an index. Import completion queues normal asynchronous document opening instead of decoding the imported audio on the frame thread.

Trash rejects stale set manifests and changed/new/missing chart generations before moving any payload. All shared metadata writers obey root-before-set lock ordering, so whole-folder deletion can retain the root lock while releasing the inner Windows file handle required for the directory move.

SET Duplicate/Delete Difficulty/Delete Song Set/Restore share the exclusive background library-operation owner. The worker performs the disk-only transaction, releases writer locks and refreshes a full index using the persistent cache. Only successful disk commits change editor ownership. Deleting the active difficulty retires that document even if the subsequent scan/open fails; duplicate adoption checks the exact receipt and queues ordinary asynchronous open. Restore never replaces the active draft.

Inactive clean difficulty renames use the ordinary save batch, preserve the filename/ID and validate the captured fingerprint and manifest identity under locks. Dirty parked titles remain draft edits. First focus of an unvisited comparison prepares its exact chart and editor model in the cancellable open worker using the existing audio duration; the owner adopts it only for the same catalog/audio/focus generation. Already parked focus swaps remain immediate and preserve the common cursor and independent histories.

Returning to an unsaved workspace with a different loaded song uses the existing cancellable open worker, retaining both draft histories, exact cursor and comparison order. Same-source TEST return remains immediate. A wrong old decoder is retired before preparation, preventing Preview/TEST from using unrelated music if restoration fails or is cancelled. Owner verifies the expected duration before adopting the replacement.

COMPARE saved references capture compact chart metadata on the owner, read/validate/compile on at most two workers, and adopt only the current pane generation. Reset, closing or replacing a pane never joins a running future in the frame; a stale job drains before its slot starts another. Dirty parked drafts remain immediate CPU-only route preparation. Active/parked route compilation and explicit first pitch preview are not blanket async targets absent measured regressions.

## Local result publication

Local completion builds a compact provisional score immediately and moves the captured replay plus an optional chart snapshot into a bounded serial result writer. PP calculation, replay encoding and atomic file publication run off the game thread. Only the matching live Results ticket can adopt its saved record; all successful commits invalidate local history/profile. Normal shutdown drains accepted jobs. A full 16-attempt backlog or worker/storage failure is reported rather than silently discarding the score. The GPU and device clocks are unaffected.

## Measurement boundaries

The portable core CI and editor benchmark measure CPU-side models, not the
Windows GPU frame, hardware key latency or physical audio delay. The Windows
route preview benchmark measures CPU mesh preparation for fixed dense charts.
Use [Windows acceptance](WINDOWS_ACCEPTANCE.md) for reproducible full-frame,
RSS, catalog, disk-fault and device measurements. Native dialogs, GPU uploads,
initial stream priming, explicit seeks and first pitch preview may run on the
owner thread. Optimize concrete measured bottlenecks, not file counts.
