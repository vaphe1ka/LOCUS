# LOCUS — Current architecture

This is a map of the *current* code and its remaining boundaries, not a
chronicle of earlier refactors. The chart, song-set and skin formats are
pre-release; incompatible changes are allowed but must be called out.

## Owners and data flow

| Owner | Responsible for | Must not own |
| --- | --- | --- |
| `src/core` | Chart timestamps, musical-grid editing, exact-time `TimedRoute` index, eight-way headings, judgement, difficulty and chart JSON | GPU, native dialogs, filesystem library policies |
| `ChartEditor` | Mutable authoring document, selection, revisioned undo/redo | Saved-file selection, playback device, render UI |
| `EditorComparisonCache` | Revision-cached routes for one focused draft and up to two parked/library difficulties; frame-local read-only render snapshot | Audio transport, chart mutations, persistence |
| `SongLibrary` / `song_set_storage` | Installed Song Sets, authoritative shared tempo map, file transactions, recovery, cache/index | Gameplay scoring or editor keyboard state |
| `ChartPlayback` / `GameSession` | Audio-time transport, per-arrow judgement and spectator dispatch | Screen rendering, camera, skin settings |
| `SkinPreviewSession` | Own autoplay chart, audio, timeline, selection snapshot and `PlayPresentation` | Active PLAY/EDIT session, result history and online attempts |
| `core/replay` / `core/score_verification` | Deterministic replay codec/cursor and completed score derivation from a trusted chart and offset | Storage, UI, audio, online trust |
| `locus_result_model` | Portable local attempt snapshot, validation and comparison with core scoring | Filesystem, account authentication, server IDs |
| `locus_player_profile` | Atomically created persistent local player identity; separate from authenticated user identity | Account login, profile switching |
| `RunResultsStore` | Owner-scoped result v3 JSON and lazily loaded sidecars; assigns random attempt ID/time | UI, audio, online trust |
| `PlayPresentation` | Presentation-only camera lag, musical breaks, outro and adjustment notice | Authoritative song time or note results |
| `path_mesh` / `route_renderer` / `gameplay_ui` | Project sampled route into a clipped square, draw ribbons, turn targets and marker | Loading files or changing gameplay state |
| Screen controllers | Play, editor, library, skin and modal commands | Other screens' storage or render internals |
| `OnlineScreenController` | Catalog command dispatch, signed-in entry, cancellation on exit, launch feedback and attempt-result presentation | Credentials, HTTP transport, RmlUi elements or gameplay activation |
| `OnlineAttemptSession` | Main-thread ownership of the authorized prepared-map lease, transactional activation callback, one-shot replay capture, owner-bound result and lease return | HTTP, rendering, navigation or audio device internals |
| `app_runtime_policy` | Exclusive editor input and attempt-origin navigation rules, independent of platform polling | Widget coordinates, account credentials or disk writes |
| `main.cpp` | Stable resource lifetime and cross-screen composition | Another all-purpose service layer |

Play: physical input → `GameSession`/`TurnJudge` → read-only
`GameplayView` prepared by `PlayPresentation` → route/marker rendering.
Editor: authoring input → `ChartEditor` revision → one compiled editable route;
other open Song Set documents retain their own editor histories under `EditorFileActions`, while `EditorComparisonCache` prepares read-only render previews. Saved reference routes are loaded, validated and compiled on bounded generation-checked workers; open drafts take precedence over disk references. Returning to a dirty workspace with a different audio source uses the cancellable editor open worker without replacing its drafts or histories.
All one-to-three panes consume one shared audio-time cursor, and their
editor-only view speed and lookahead from GameSettings; neither opening a reference nor navigating
its picker edits notes. The upper editor note ruler uses BPM/snap ticks and
its own zoom. The bottom whole-song overview is an independent audio-seconds
projection over `ChartEditor::SongDurationSeconds()`, supporting fast
seek without note mutation. All BPM markers read the canonical Song Set
tempo map (fallback: the current draft), rather than individual chart notes.
The tempo map in `core/tempo_map.h` anchors a new local downbeat at each BPM marker; the upper ruler scrolls in fixed song seconds and changes subdivision density locally. Notes retain their exact `timeMs` during reprojection. Song Setup selects a difficulty on the first click and opens it on the second click (or Enter), retaining unsaved-change confirmation.
TEST borrows a prepared draft without writing it. Library: disk → validated
Song Set index → explicit chart/audio activation. Audio streams are unloaded
before the shared audio device; GPU textures before the window.

## Invariants worth keeping

- Scoring reads the unsmoothed authoritative transport cursor, never rendered frame count. Its actual backend (monotonic rate clock or supported consumed cursor) is specified in [Timing contract](TIMING_CONTRACT.md).
  Smoothing and the camera are **presentation only**.
- A diagonal is an authored two-arrow event; each physical arrow receives
  its own timestamp and judgement. Renderer and difficulty calculation must
  agree on the number of physical inputs.
- An authored chart remains unchanged on miss or wrong input. No artificial
  coordinate offsets for reversals; the route is infinite and eight-way.
  The desktop client rejects immediate 180-degree heading changes (including
  diagonal opposites) in authoring commands and before PLAY, TEST, replay and
  online/offline activation. Old charts remain readable and editable for repair;
  the shared codec, geometry and chart format are unchanged. The restriction
  is a client policy until the converter and server are migrated separately.
  Random mod seeds that generate reversals are rejected before launch;
  its deterministic transformation and replay semantics are not changed.
  New publication staging also rejects reversals in every saved difficulty;
  ordinary import/export remains available for legacy data recovery.
- Editor draft, active gameplay chart and library cache have different
  lifetimes. Library refresh may invalidate indexed song/chart pointers;
  comparison selection stores filesystem identities, never raw pointers
  across frames. Editor revisions invalidate only the active compiled route.
- Write failures must never discard an unsaved draft or silently overwrite
  another difficulty's audio. A Song Set manifest owns shared timing.
- `SKIN` controls appearance, including fixed visual speed and optional
  camera lag. Chart files do not store skin choices.

## Runtime contracts and implementation

### Exact-time gameplay geometry and indexed route

`core::TimedRoute` compiles exact `TurnEvent.timeMs` timestamps into
cumulative run positions and explicit turn events. No gameplay corner is
projected onto the nearest editor tick. `PositionAt` is logarithmic in
the number of events and `Window` visits only visible runs. `PlayPresentation`
compiles once per chart activation and lends the immutable route to camera,
path mesh and junction renderer. The outro captures the completion timestamp without recompiling the chart. The visible tail has a fixed endpoint and fade origin; the camera settles independently at the final click, while the avatar follows the remaining exact-time route and fades with the ribbon at unchanged marker radius and marker-side stroke width before the results blackout.
Difficulty V7 uses exact timestamps, weighted execution density and continuous rhythm/recovery strain; its independent READ diagnostic approximates local geometry (45-degree turns weighted above 90-degree turns, a 135-degree angular ceiling and overlap) and never contributes to overall.

The world-space scale still uses ticks-per-beat as a *unit conversion*:
the camera applies its inverse, so screen motion is based on real elapsed
song seconds and is independent of snap resolution or BPM. Authoring
`core::RoutePositionAt` and editor grid navigation intentionally remain
tick-based; they are not a second scoring clock. Saved chart version 4 stores exact timestamps plus an explicit tempo map;
Song Set manifest v2 is authoritative for every difficulty.

Distinct authored timestamps can occupy one projected editor tick. Exact-time selection, placement, copy/paste and playback preserve both events; duplicate absolute timestamps are not allowed.

### One read-only route snapshot per frame

`RoutePreviewFrame` prepares the marker, exact-time spans and the upcoming
turn window once per PLAY frame and once per comparison pane. The route
ribbon, junctions and camera consume the same source geometry. Marker order
is far-to-near, even when two authored notes occupy the same coordinate.
`TimedRoute::Window` supports caller-owned reusable buffers to avoid repeated
per-frame allocations in gameplay. Standalone/SKIN rendering retains its
convenience overloads.

Any future changes to marker sizing, route symbols, directional hints or
other visible gameplay elements require explicit design approval. SKIN remains
the owner of marker sizes. Rendering must not change scoring or drop events.

### Raw and visual transport snapshots

`ChartPlayback::Snapshot` samples the authoritative audio cursor once
and exposes `judgeSeconds`, smoothed `visualSeconds`, practice rate and
transport flags. PLAY and editor rendering consume that frame; per-key
judgement still uses its own captured physical event time. The same visual
timestamp feeds camera, ribbon and turn markers.

Further work: document and measure a bounded visual/judgement drift contract
on real Windows audio hardware and make seek/restart generation explicit
if the existing smoother resets prove insufficient.

### State and lifecycle ownership

The online attempt owner is created after its account manager and returns the lease after media consumers stop. Failed or throwing activation returns it to the worker before another attempt can begin. `main.cpp` still coordinates screen transitions, volume fades, backgrounds,
active vs draft skin, audio resources and file paths. Most per-screen actions
already have owners. Avoid replacing it with a huge mutable
`Application` object. Extract a coordinator only when a new feature needs
a narrower lifetime or makes two screen policies disagree.

Camera lag has one runtime control: SKIN camera lag = 0 restores fixed
centering. No build-time experimental switch is needed.

### Persistence and cache boundaries

`SongLibrary::Refresh` now reuses parses only when size, write timestamp
**and a full-file noncryptographic content fingerprint** match. Song Set
tempo publication verifies the same bytes under its writer lock, so an
external same-size/same-timestamp edit cannot silently reuse stale notes.
Known-new or modified chart files are parsed and fingerprinted from the same bytes; unchanged candidates use a streaming fingerprint to avoid parsing and rating again. The published catalog retains compact metadata, ratings and fingerprints rather than note vectors, materializing verified payloads on selection. AsyncLibraryRefresh publishes complete revisions together with reverse path and stable-ID indices and cancels stale scans. Its optional persistent `.locus-index` cache seeds cold scans without skipping current fingerprints or manifest validation; Unicode search and tree projections are cached, and result history uses a separate cancellable worker. CI exercises 8,193 charts and a dense 786,432-note catalog.

The editor is the single entry point for importing local maps; the Play browser has no import command or duplicate file picker.
Local PLAY and saved replay share a cancellable `AsyncLibraryPlay` worker for chart verification, replay reproduction, encoded audio and the seekable pitch decoder. Online preparation runs under the taken authorized lease, with cancellation before owner-thread adoption. Editor TEST snapshots its unsaved document and prepares a validated plan on a worker; workspace/audio generation guards publication. Device stream creation, explicit initial priming and final session adoption remain owner-thread operations.

Editor imports run in an owned background job with a private compact catalog,
immutable paths/settings and a cooperative cancellation token. The editor modal
prevents concurrent in-process writes; the frame thread alone publishes the
completed index and opens an imported chart only if drafts are clean. Older
library scans are invalidated at start and finish. Cancellation is checked at file and OSZ
commit boundaries. Atomic disk commits are not interrupted. Completed earlier
files are retained, and cancelled imports do not navigate away from the editor.
Catalog publication also checks the captured live revision and mutation epoch;
a newer index is never replaced with an older one. The same selection bookmark
contract is used by imports and library refreshes.

Export enumerates the saved Song Set under writer locks and validates live chart files independently of the cached catalog. Multi-file import has independent outcomes and one final index refresh; failed index publication is distinguished from failed disk writes.

Continue physical Windows fault testing for permissions, interrupted
replacement and disk-full recovery. A file fingerprint is not a substitute
for a transactional filesystem or a cryptographic authenticity check.

### Build boundaries and QA

The storage targets in `cmake/storage_targets.cmake` share production code with tests:
`locus_file_io` (byte reads) → `locus_chart_storage` (chart and manifest transactions, archives) → `locus_song_library` (catalog/metadata/materialization) → `locus_library_selection` (headless tree/search model). All depend on the independently linkable `locus_core`; none require raylib or RmlUi. Low-level byte IO is also used by audio without linking the catalog. `locus_pcm_decoder` is a CPU-only seekable native-rate interleaved-float WAV/MP3/Vorbis decoder. Its codec versions follow the pinned raylib source; Vorbis implementation is compiled once in `locus_vorbis` and shared with raylib playback. Song Library and editor waveform consumers link the decoder rather than graphics. Waveforms aggregate bounded PCM blocks directly into their multi-resolution envelope; no full-track PCM Wave is allocated. `LocalMusic` publishes an immutable shared encoded-source snapshot (bytes and format). The waveform worker retains it without copying the compressed track, cancels stale source revisions at PCM block boundaries, and joins on editor-session destruction. Pitch preservation reuses this codec boundary and fixed PCM scratch blocks. The ordinary and SoundTouch playback refill paths run independently of render frames; their cursor accuracy and physical output timing remain subject to device measurement. The application owns orchestration, while tests link only the modules they exercise.

`cmake/runtime_targets.cmake` defines `locus_transport` (device/decoder/clock and pitch-preserving playback), `locus_game_session` (scored session consuming transport), `locus_result_store` (persistent and async result history, no graphics), and separate `locus_path_mesh` / `locus_route_renderer` targets (CPU geometry vs GPU submission). Transport tests inject the existing MusicOutputBackend rather than compiling an alternative implementation. The CPU ribbon profiler links the mesh target without the GPU renderer.

Editor targets in `cmake/editor_targets.cmake` separate authoring input/commands, comparison preparation, canvas rendering, document IO, multi-document workspace, and TEST/preview session. Platform picker/folder adapters, settings and skin model are also shared with tests. Native editor, library/results and skin presenters are RmlUi targets; no RmlUi dependency flows into document editing, transport or core. In the normal desktop build all native screen documents and the modal context must initialize together, before loading user data. Partial native/legacy runtime mode is no longer a startup fallback. Desktop builds require RmlUi; the legacy menu input dispatcher is removed. `locus_settings_input` owns exclusive key capture, offset entry and calibration keyboard policy; the native presenter owns pointer commands. Screen fades apply opacity to the live destination, and native menus no longer use duplicate raylib rendering. The result reveal covers the native document; only custom canvases and Listen retain raylib drawing. The desktop executable retains screen composition. Shared screen flow, session actions, play presentation, library activation/browser and menu/brand rendering targets are defined in `cmake/application_targets.cmake`. A configure-time ownership check rejects duplicate first-party implementation source assignments and emits `locus-source-ownership.csv` for both desktop and portable builds.

The `locus_skin_preview` module owns a non-scored `GameSession`, transport and `PlayPresentation`. It reuses asynchronous library activation, including downloaded revisions, or retains the immutable encoded audio and chart snapshot from the last launch. Selection changes supersede that snapshot. SKINS and PLAY draw through `DrawPlayGridInViewport` with identical logical gameplay geometry and separate viewport transforms. SKINS fits a miniature of the actual window aspect ratio within its wider preview panel, using the same artwork cover crop and skin-owned background dim. Independent hit/miss sample pools are presentation-only. Scrubbing uses an immutable prefix of cardinal input counts and binary search to display the route/HUD at the target without repeatedly reopening the audio decoder; committing the seek reconstructs the isolated autoplay judge. The preview stops when leaving SKINS, participates in audio output recovery, and cannot publish a result or create a server attempt.

The portable `LOCUS_BUILD_APP=OFF` configuration fetches JSON, utf8proc and PicoSHA2, builds `locus_core`, `locus_package`, `locus_result_model` and optionally the same portable tests/editor benchmark as the desktop build. `cmake/core_tests.cmake` is the single registration source for these tests. Linux CI exercises this configuration; it is not a Linux desktop port.

The Windows CI and headless domain tests are valuable, but cannot establish
actual motion readability, acoustic sync or screen-tearing behavior.
The optional headless `locus_route_preview_bench` executable profiles
1,024/60,000 event charts at 4/20 NPS with one/four simultaneous preview
panes and reports compile time, per-frame snapshot time, CPU ribbon p50/p95/p99, scratch capacity growth and a geometry checksum. Windows
CI runs all four cases and uploads the output. This gives repeatable CPU-side
numbers, **not GPU frame rate or input latency**. Verify the camera and glyph
legibility on a real Windows display before introducing visual crossings
masks or a supplementary action queue. Add regression
tests only for contracts or failures they can actually detect.

## Online readiness

The `LOCUS_BUILD_APP=OFF` build supplies the portable chart/judge/replay/difficulty engine and `EvaluateCompletedReplay`, the shared scoring consistency verifier. The portable `locus_package` target contains the ZIP codec, manifest codec and staged package structural validator, shared by desktop import and headless tests, plus SHA-256 publication content descriptors. `locus_result_model` builds eligible local attempt snapshots without disk access; the store remains responsible for persistence. The desktop catalog and other filesystem adapters are not a portable server storage layer: `ReadLocalFileBytes` and `OpenChartWithAudioPath` have Windows-only implementations. The private ASP.NET Core/PostgreSQL backend owns published revisions, authenticated attempts, verified scores and ranking eligibility; native Windows integration runs on the account worker. The portable C++ worker verifies gameplay using the same core, and separate media workers validate uploaded media. The private stand is runnable; public deployment and production moderation remain pending. See [online architecture](https://github.com/vaphe1ka/LOCUS-Online/blob/main/docs/ONLINE_ARCHITECTURE.md).

## Difficulty and runtime ownership

V7 maintains independent histories of the four keys, short/slow decay states,
rhythm history and sorted section peaks. The editor caches ratings by route
revision; the catalog caches verified summaries. See [formulas](CHART_DIFFICULTY.md).
READ is purely diagnostic. The renderer reuses PathRibbonWorkspace across
PLAY and comparison panes; TempoProjection indexes musical-time conversions;
cached direction counts, SET views and virtualized lists avoid repeated
full-document work in stable frames.

Prioritize measured issues: audio cursor accuracy/PCM memory, filesystem
fault recovery, full-frame profiling, keyboard focus and real-window usability.
Keep changes feature-driven rather than refactoring by file length.
See [Windows acceptance](WINDOWS_ACCEPTANCE.md) for hardware and release checks, and [engineering status](REFACTORING_PLAN.md) for concrete defects.

Audio output profile discovery is isolated in `AudioOutputMonitor` (transport
target). Windows endpoint notifications wake a COM worker; the main thread
consumes a nonblocking change snapshot. `SettingsRuntime` resolves the stored
calibration and cancels stale edits; `GameSession` snapshots it on attempt start.

`EditorSession::SampleRenderClock` is the editor's single projection of an
audio snapshot into display seconds and local chart ticks. Native input-time
presentation and the post-update render pass use the same policy; a render
frame shares its result across all comparison panes and the ruler.

The headless library selection module owns the exact modified-difficulty service. `LibraryDifficultyWorker` calculates a complete modifier-keyed catalog snapshot after MODS closes, cancelling superseded batches between charts, with no RmlUi or raylib dependency. Only one chart payload is loaded at a time. The presenter only reads the current rating/pending state; synchronous reference calculations do not retain another payload in selection state.

The route window uses exact double song seconds for both the frozen fade origin and terminal endpoint. Live play extends only the current lookahead along the last heading; editor and spectator route windows remain clamped. Spectator flags are supplied before the presentation snapshot is prepared. The last successful hit flash remains visible and fades with the avatar.

Detailed worker, publication and memory contracts: [runtime performance](RUNTIME_PERFORMANCE.md). For versioned local files see [local data](LOCAL_DATA.md); the native and server interfaces are described in [UI architecture](UI_RML_MIGRATION.md) and [online architecture](https://github.com/vaphe1ka/LOCUS-Online/blob/main/docs/ONLINE_ARCHITECTURE.md).

### Musical break presentation

PLAY uses adjacent exact-time turn events to identify gaps that can fit a full visual departure, empty interval and return. The camera settles on the preceding note, the marker and forward ribbon leave the clipped square at the configured movement speed, and the route preview is then empty. The camera relocates along the same straight run while the field is empty; the ribbon leads the marker in from the opposite edge. Normal camera following resumes on a whole-measure lead-in at least one real second before the next note (including practice rate and tempo changes). Gaps too short for the viewport, skin extents and lookahead retain normal gameplay. Phases are sampled from song time, so seeks, pausing and replay use the same presentation without modifying chart geometry, transport or scoring. The outro retains the avatar radius and marker-side ribbon width while fading alpha; the fixed tail endpoint and results blackout are unchanged.

## Shared SDK

`sdk/CMakeLists.txt` can be configured directly with CMake 3.25+. It
provides `LOCUS::Core` for chart, timing, judgement, replay, Difficulty,
PP and verification and `LOCUS::Package` for the native manifest and
pack codec. `LOCUS_SDK_MEDIA` adds CPU PCM decoding and
`LOCUS_SDK_OSU_SOURCE` adds bounded OSU/OSZ file access.

External repositories use FetchContent with an immutable game commit and
`SOURCE_SUBDIR sdk`. For a coordinated change, publish the game SDK commit
first, update the consumer pins and verify all three revisions together.
For local changes, use `FETCHCONTENT_SOURCE_DIR_LOCUS_SDK` to point to a
neighboring checkout.
