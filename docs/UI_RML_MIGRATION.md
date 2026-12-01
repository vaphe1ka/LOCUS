# LOCUS — UI architecture

## Runtime boundaries

| Screen | Native RmlUi responsibility | raylib responsibility |
| --- | --- | --- |
| HOME | Responsive menu and buttons | Brand texture/background |
| PLAY menu | Search, virtualized Song Set/chart tree, history, footer commands and MODS overlay | Artwork/background |
| EDIT | Song Setup (metadata, audio/tempo table, difficulty list), Chart Editor tools, direction pad, transport, comparison picker | Route preview, upper note ruler and whole-song overview |
| SETTINGS | Responsive settings, key bindings and calibration controls | None |
| SKINS | Skin profiles, colors/settings fields and actions | Hue/SV graphics and live gameplay preview |
| RESULTS | Score summary, actions, virtualized saved history | Artwork/background |
| Scored PLAY / TEST | None | Entire gameplay, camera, route, input timing, HUD and spectator timeline |

RML and RCSS live in `assets/ui/rml`. `common.rcss` is the component styling
foundation. `design/ui/v2` is the Nightbloom visual reference, not a runtime
dependency. `NativeMenuUi` owns the RmlUi context and documents; page-specific
NativePlayUi, NativeEditorUi, NativeSettingsUi, NativeSkinUi and NativeResultsUi
present state and emit semantic commands. SongLibrary, ChartEditor, editor
workspace, GameSettings and Skin remain authoritative.

## Ownership and lifecycle rules

1. Raylib polls platform input once per frame; RmlUi receives the relevant
   events and emits semantic actions. Native controls must not synthesize
   legacy-coordinate clicks. Canvas input uses the published layout snapshot;
   inactive fallback controls must not receive input.
2. Native text fields commit through their established focus/blur or explicit
   confirmation contracts. Esc cancels the current edit before navigating
   back. Exclusive rebinding/calibration takes precedence over menu commands.
3. Modal confirmation and comparison overlays own their input. Outside
   clicks cannot activate an underlying editor note or button. Hidden/recycled
   elements retire their focus before destruction.
4. Native layout uses the real context and density-independent pixels, not
   a fixed 960×540 letterbox. Canvas coordinates map through the measured
   editor layout; resize/DPI layout is refreshed before hit-testing.
5. Native screens omit persistent navigation headers. Esc returns from Chart Editor to Song Setup and otherwise navigates back subject to text focus and guards. Editor layout uses measured snapshots and maximum available equal square previews. SKINS owns rename on the first profile tab, and every skin tab shares one preview rectangle.
6. Generated flex buttons use a `button-label` span. `UpdateRmlText`
   mutates existing text nodes and escapes user-controlled content when a
   wrapper must be restored. Stable controls are not rebuilt on text changes.
7. Published catalog revision and cached frame views separate structural
   changes from selection. PLAY, RESULTS, SET and COMPARE materialize only
   their visible rows plus overscan. Commands retain stable IDs/paths or
   verified model indices, never viewport-local row numbers.
8. Gameplay and editor route previews consume exact-time prepared geometry.
   Menu animations and UI navigation do not change scored input time.
   Skin previews may draw independently; scored gameplay never uses RmlUi.

## Graphics and resources

The RmlUi adapter uses raylib's white texture for untextured geometry and
premultiplied-alpha blending. Song artwork is shown only when the selected
Song Set supplies a valid image. Required RML, RCSS and brand resources are
declared in `cmake/ui_assets_manifest.cmake` and staged beside the executable.
The normal desktop RmlUi build requires every screen document, including
PROFILE, ONLINE and the separate confirmation context. Initialization is
all-or-nothing: a missing document or font produces a startup error and
releases graphics resources before closing the window, rather than silently
switching individual screens to raylib menus. RmlUi is now mandatory for the
desktop build; use LOCUS_BUILD_APP=OFF for a headless portable core. The legacy
menu input dispatcher has been removed. Settings key capture, signed offset
editing and calibration use an exclusive keyboard policy with the original
gameplay key timestamps; RmlUi owns all Settings button clicks.
SettingsRuntime applies persistent settings and owns the dedicated calibration
transport, which is stopped on navigation, quit prompts and before audio shutdown. Screen transitions are opacity-only: the destination screen owns rendering
immediately. A page awaiting presenter synchronization uses a black surface,
never a duplicate menu. The result reveal covers the complete native document.
EditorNavigation dispatches one confirmation decision per frame, in the same
priority order as the displayed prompt. Import cancellation drains the worker
before global quit, and Save + Quit cannot discard an unsaved skin or
uncommitted native chart/metadata field. The production coordinator is
exercised by the on-disk editor workflow test.
Global and editor confirmations are drawn and receive all input in the
isolated native context. The editor character queue is never consumed by
canvas input while a Taiko tuning prompt is open.
Raylib retains gameplay, Listen and measured editor/skin canvases.
The editor renderer requires measured native regions and prepared comparison
frames; it no longer compiles routes or draws fallback toolbars, forms or
popups. Hidden route previews are not prepared in Song Setup. Legacy editor
input branches and old geometry test fixtures remain for subsequent cleanup.
Comparison selection is reconciled in place, and native idle/note frames do
not copy tempo maps merely to check whether a tempo edit occurred. Explicit
cursor navigation uses the measured canvas regions rather than old hitboxes.
Comparison picker selection and dismissal accept semantic commands only;
raw pointer clicks are reserved for the actual route preview canvas.
SET metadata, difficulty selection and menu-preview time use native semantic
commands; their legacy coordinate dispatcher and text buffers are retired.
Tempo marker edits also validate direct native commands without retaining a
second text buffer or processing a hidden five-row tempo table.
The canvas pointer router has no legacy overlay mode: a native comparison
modal captures clicks and scroll through dismissal, even above a canvas.
SKINS no longer maintains legacy input buffers or fixed control hitboxes.
The global quit guard checks the actual focused native field for unapplied edits.

## Validation and remaining work

Windows CTest exercises production RML documents, viewport layout, bindings,
native event handling, virtual lists and editor workflows. CI checks the
standalone ZIP from a Unicode path outside the checkout. Headless tests do
not establish GPU rasterization quality, physical key latency, audio sync
or actual usability. Manual testing remains necessary on 16:9, 16:10,
ultrawide and narrow displays, including scrolling, keyboard focus and
comparison panes. See [Windows acceptance](WINDOWS_ACCEPTANCE.md) for validation
criteria. These UI boundaries do not change chart, skin, results or Song Set
formats.

### International text input

The shared RmlUi host forwards Unicode scalars as UTF-8, not physical key
identifiers. Raylib's character queue is bounded at 8192 scalars to avoid
truncating ordinary multi-character IME commits. A pinned Noto fallback
inventory is loaded once for the context and reused across screens; glyphs
are generated on demand by RmlUi. The standard font engine does not yet
implement full OpenType shaping, bidirectional layout or platform IME
composition/candidate positioning. Physical input and rendering tests on
Windows remain necessary; valid metadata must never be rejected just because
a glyph is unavailable.

Settings binding rows are generated only on group changes; rebind/capture
updates existing buttons and preserves focus. The production presenter is
linked into the RML layout test rather than duplicating its markup.
Taiko tuning uses direct semantic weight edits, with no legacy compact
selector. Slider ranges are derived from individual defaults; numeric input
has a shared upper bound of ten.

Retired the fixed-coordinate Home, library and Settings menu geometry and
its `locus_menu_canvas` target. Home commands use a typed enum; Home state
contains only profile/account data. Layout regression checks use actual RML
instead of unused raylib rectangles.

Editor playback uses one numeric rate command (1–150%) and typed transport
commands. The removed five-preset rate popup, fixed footer hitboxes and
legacy speed index no longer participate in input or tempo handling.

Editor text input is exclusively native. The retired raylib field buffers,
UTF-8 input polling, and field dispatcher are deleted. New difficulties request
native title focus without copying text into the editor model. Navigation
uses frame-local native keyboard ownership; global quit still checks actual
uncommitted DOM values.

Only ROUTE and SET remain as editor tabs. Deleted nativeChrome, the old
coordinate-based toolrail/compass/snap/setup controls and synthetic file
commands. Raw pointer input is reserved for the canvas; tests issue the
same typed controls as the native presenter.

Song Setup selection now stores only stable difficulty ID; removed the legacy
numeric fallback, five-row scroll state and positional selection command.
Native virtualization owns its scroll offset. Stale IDs cannot activate an
unrelated row after catalog resorting.

SET tempo presentation borrows the authoritative tempo map (stack fallback for
an implicit marker), caches formatted values, and retains existing input rows.
Rejected edits are restored after blur even if the authoritative map did not
change; focused native text remains untouched.

Removed unused raylib menu widgets, text buffer, focus chain, animation
tracks, editor glyph drawing and obsolete quit/editor modal hitboxes.
The specialized Listen and gameplay pause controls retain their existing
visual styles. Confirmation pointer tests now exercise actual RmlUi event
routing in five viewport sizes (including portrait and high DPI).

Song Setup status/feedback is now native text with RmlUi clipping and error
styling, not an estimated-character-count raylib label. The editor layout
snapshot contains only actual custom canvas regions.

The PLAY speed rows keep Daycore beside the HT slider and Nightcore beside
DT. The pitch variants share the same fixed rate preferences; the native
presenter regression checks their row geometry and real pointer activation.

PLAY compares typed summary/history revisions instead of serializing cache
keys each frame. Its modifiers overlay uses the shared native modal visibility
contract, releasing focus even when closed by an external model transition.

Removed PLAY model fields for the retired fixed eight-row browser, slider drag,
search editing and history scroll. Native viewport geometry owns scrolling;
the selection model owns only catalog identity, filters and revisions.

PLAY modifiers trap Tab within the active overlay, activate its focused
button on Enter/Space and retain native range keyboard controls. Dismissal
consumes background shortcuts before the library becomes interactive again.

The built-in demo has one lazily initialized unmodified difficulty rating,
shared by its row and summary instead of recalculating it on virtual row
rebuilds. The modifiers Close button is the stable modal focus target.

PLAY filters use normalized field-specific text (title, artist, mapper, tags,
difficulty name or all fields), optional inclusive difficulty bounds,
and ascending/descending order by title, artist, mapper, difficulty, chart name or BPM. Cached matching indices and reverse row positions
preserve virtualization independently of sorting. A Song Set click chooses
its first visible difficulty; keyboard navigation skips parent rows. Hold an
arrow for repeated movement or drag the list with the right mouse button.
Every chart row and the selected summary share the exact modified ratings;
catalog sorting/filter bounds use the complete modified publication.

Closing MODS schedules one asynchronous catalog-wide batch using compact
catalog records and one chart payload at a time. Superseded batches cancel
between charts; complete results publish only for the current catalog and
modifier identity. The previous complete rating publication (or indexed base ratings) remains
visible while a new batch is pending; its sort/filter order is retained until
publication. Returning to base rate is immediate.

PLAY also supports left-button drag scrolling: a small motion remains a tap,
a pan captures the gesture through release, and the real native scrollbar
keeps its own input. Selection visibility is retried after layout when a
new virtual list initially has stale scroll extents.

The search index stores one normalized record per set (including the demo),
without concatenating duplicated metadata or normalizing the same fields
again. Reverse match positions and the aggregate chart count are computed
on query changes only. Keyboard movement traverses cached matching charts,
not the expanded DOM projection; multi-step movement never builds temporary
trees, and moving backwards enters the previous set at its last difficulty.

The exact rating worker and its identity/cache are owned by the headless
library module, not by the RmlUi presenter. Headless regression coverage
checks superseded rates, base-rate restoration and empty selections.

Only the difficulty identity is selectable; the redundant parent-focus flag
is removed. Launch, artwork, menu preview and history use visible selection.
Stale history rows cannot activate while the new chart history is pending;
empty filters retire the preview and do not silently launch a hidden chart.

PLAY supports grouped packs and a flat individual-chart view. Difficulty and
chart-name sorting always use the global chart order, never a pack maximum.
Flat rows include song and difficulty names, and navigation follows that order.

The same published matrix drives every chart row, the selected summary,
global difficulty sorting and inclusive bounds. Failed ratings are unknown,
not silently replaced with base values; unknowns sort last.

Chart rows reserve a grade slot immediately before the difficulty stars in
both grouped and flat views. The owner-scoped profile scan publishes a shared
compact best-grade index, including unrated completed runs, keyed by stable
chart identity and current gameplay revision/judgement rules. Best grade is
independent of PP, rate and selected mods. Unplayed charts leave the slot
empty; publication updates existing virtual rows without rebuilding them.
