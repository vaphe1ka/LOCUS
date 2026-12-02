# LOCUS — Song Sets and data recovery

Song Set `title`, `artist`, `mapper` and `tags[]`, difficulty titles,
source audio filenames and skin-profile names use **UTF-8**. Tags and mapper
belong to the **whole Song Set**; individual difficulty JSON files do not
contain them. Windows filesystem paths use Unicode APIs;
authored-name limits are in Unicode characters rather than arbitrary bytes.

## Installed layout

Permanent songs live in **%LOCALAPPDATA%\LOCUS\Songs**. Each managed Song Set
has one directory containing a shared WAV/MP3/OGG Vorbis, a **set.locus.json** manifest
and any number of independently editable difficulty JSON files. Each set may
also store one optional **shared background image** (PNG/JPEG).

    %LOCALAPPDATA%/LOCUS/
      Songs/
        song-<technical-id>/
          .locus-lock                   OS writer-lock placeholder
          set.locus.json                setId/title/artist/mapper/tags/audioFile/tempoMap/previewStartMs/backgroundFile
          song.mp3                      SHARED, never silently replaced
          background-<id>.png           optional, shared by all difficulties
          Easy.locus.json               difficulty name/turns/absolute note timestamps
          Hard.locus.json
          .locus-history/
            Easy.locus.json.tmp-....bak previous chart versions
      Trash/
        item-<timestamp>-.../
          origin.json                   original relative path
          payload                       deleted chart or whole Song Set

The Song Set manifest stores title, artist and optional `mapper` in UTF-8
(up to 256 Unicode scalar values and 1024 bytes each), and a single `tags`
array (up to 64 nonempty unique tags, maximum 64 Unicode scalar values and
256 bytes each). The editor offers a wrapping multiline tag field: spaces
(and other Unicode whitespace) separate tags, Ctrl+Enter or loss of focus
commits, Esc cancels. Repeated whitespace is ignored. Commas are not valid
within tags. The stored array is unchanged; existing multiword tags remain
readable, but editing the tag list splits words into individual tags.
The RmlUi client packages a pinned OFL Noto Sans fallback collection covering
CJK, Latin, Cyrillic, Greek, Arabic, Hebrew, Indic and other scripts without
depending on OS language packs. All fields accept valid Unicode scalars;
glyph coverage is finite, and the default renderer still lacks full complex
script shaping/bidi and native IME composition integration. Manifest format
version remains 2; the accepted mapper/tag bounds are expanded. New manifest writes
include both fields; existing manifest v2 files without them load as empty
metadata. Library indexing, portable `.locuspack` export/import and direct
Song Set metadata updates preserve these fields without rewriting difficulty
files or recalculating chart ratings. A title edit changes the display title,
not the stable Song Set ID or chart filenames.

Each managed Song Set owns **one shared ordered tempo map**, saved in manifest
version 2. Song Setup has a BPM/OFFSET (MS) table; each row changes tempo at
that absolute song time. The first marker defines beat zero, later markers
start a new local downbeat at their exact timestamp; their tempo lasts until the next row
(or the end of the song). Earlier time uses the first BPM. All difficulties
share the map, and all authored note timestamps stay in song milliseconds.
A BPM change may project multiple distinct millisecond events into one editor tick; all their original timestamps are preserved and they remain separately editable.
Only manifest v2 and chart v4 are supported.

Each Song Set also stores **previewStartMs** (default 0), independent of
BPM/offset. In **Song Setup → AUDIO & TIMING**, enter an exact whole-millisecond position
(0..3,600,000), or Ctrl+V to paste a value copied by clicking the TIME display on ROUTE. Enter saves,
Esc cancels, and no increment/decrement buttons are used. PLAY only reads it.
A separate menu audio decoder fades the old song out before the newly
selected song fades in. Song Set previews start from their own saved position. Home selects a random installed set after the initial catalog scan, and Home and Song Select share the selected preview transport and artwork. See [runtime performance](RUNTIME_PERFORMANCE.md#library-and-menu-preview).

In EDIT, open a chart belonging to a **managed Song Set**, return to Song Setup
and choose **ADD BACKGROUND** (or replace the existing image) to attach a PNG or JPEG.
Use **REMOVE BG** to clear it. Image data must successfully decode before
LOCUS installs a copy; invalid files leave the previous background untouched.
The original is untouched and all difficulties share the same background. It appears in Song Select, EDIT, PLAY and Results, with its aspect
ratio preserved: the image fills the physical window and any excess is
center-cropped at the edges, never stretched. A dark overlay keeps routes and
labels legible; artwork never changes BPM, note timestamps or scores.

The `backgroundFile` manifest field stores a safe flat filename or an empty string.
Portable `.locuspack` archives
include referenced backgrounds and validate their type, extension, size
(maximum 24 MiB) and path before publishing. Bad/missing artwork must not
make an otherwise valid chart disappear. Folders without a current Song Set manifest are ignored by the song library.

The files on disk are authoritative. The library index is rebuilt at startup
or on explicit rescan (also after imports/deletion). Unchanged chart files,
identified by last-write time, size and content fingerprint, reuse compact metadata and difficulty results. Full note vectors are materialized on demand and verified against the indexed fingerprint. Asynchronous scans publish complete revisions with reverse lookup indices. The optional `Songs/.locus-index` stores derived summaries, not authored notes; it can be deleted without losing any Song Set. Cold reuse still checks the current files and manifest, and an invalid cache is rebuilt. Changing the Song Set's BPM or offset refreshes
musical-grid projections but does not change difficulty for unchanged note timestamps; timestamp
changes in an individual chart invalidate only that chart. A shared timing
edit refuses to publish if difficulty files were externally changed or added
after the last scan: refresh first. Export is different: it enumerates and validates the saved files under the writer locks and does not require a fresh catalog. Within each Song Set, difficulties are displayed in
ascending calculated V5 rating (easiest first), using title and filename only
to break ties. A Song Set's technical ID stays independent of its
visible title.

When editing an installed difficulty, changing its title and pressing Ctrl+S
also renames its .locus.json file within that Song Set. A conflicting filename
receives a numeric suffix rather than overwriting another difficulty. Save
failure attempts to restore the original filename; successful saves keep the
editor and library selection attached to the new path. The chart format is
unchanged. Song Setup -> OPEN FOLDER opens that Song Set in Windows Explorer.
SKIN -> SKINS -> OPEN FOLDER opens the personal Profiles directory.

## Everyday workflow

1. **Create a song:** Home -> EDIT -> ATTACH AUDIO (WAV/MP3/OGG Vorbis), select and open the draft. This installs the initial Song Set if it is not already managed. Return to Song Setup to edit shared metadata, artwork or timing. Author the chart and Ctrl+S to save the difficulty.
2. **Create difficulty:** PLAY -> select an installed song -> Song Setup ->
   NEW, then Ctrl+S. No duplicate external authoring copy is created.
3. **Edit difficulty:** select it -> EDIT -> rename/edit notes and Ctrl+S.
   BPM/offset belong to the entire song, not a single chart.
   Ctrl+Shift+S creates a separate difficulty without overwriting the original.
   TEST is in-memory; Esc/H returns to the same unsaved draft.
4. **Copy difficulty:** Song Setup -> select difficulty -> DUPLICATE.
5. **Share a complete set:** Song Setup -> EXPORT creates a
   `.locuspack` archive. This is a standard store-only ZIP, with metadata,
   shared audio, optional background art and all valid saved chart JSONs. Export reads live disk files, checks set identity, unique difficulty IDs, shared audio and timing; unsaved edits are not included. Song Setup -> IMPORT installs `.locuspack` archives as whole
   Song Sets. An existing `setId` merges into its installed folder:
   matching `difficultyId` values update in place, new IDs add difficulties,
   and missing IDs in the package do not delete installed difficulties.
   Identical charts are not rewritten. Existing set metadata, shared tempo
   and audio remain authoritative; different audio bytes are rejected.
   A current chart without an installed ID may be repaired at the exact
   matching package filename and title inside the same set.
6. **Import charts:** Song Setup -> IMPORT creates/finds a managed Song Set
   or adds a difficulty to the current Set if its audio bytes match.
   A persistent difficulty ID resolves its installed chart even after
   renaming or moving the source; an ID-less draft uses its original source
   path. Reimport updates rather than duplicating; explicit COPY still
   creates a new identity. If an ID matches multiple sets, select the target.
   Changed files are backed up; batches are validated before writing and
   attempt rollback on a publication failure.
   Song Setup is the single import entry point; its dialog accepts multiple packs/JSON or osu! files via Ctrl/Shift. PLAY contains only library browsing, Edit, Mods and Rescan actions. Each file is processed independently; a failed file does not undo other successful imports, and one final library refresh publishes the batch. The summary distinguishes failed imports from saved-but-unindexed files. The first failure is shown in the notice; individual failures are logged.
7. **Delete:** Song Setup has separate DELETE CHART (selected difficulty) and
   DELETE SET (entire song) buttons. Y confirms, N/Esc cancels. You cannot
   delete the final difficulty alone: delete the whole Set instead.
   ROUTE uses Backspace/Delete or the center DEL button for selected notes;
   Ctrl+Z restores a removed note.
8. **Restore:** Song Setup -> RESTORE restores the newest item from the LOCUS
   Trash, including after an application restart.

An external chart opened through Ctrl+O is installed into the library when
saved. LOCUS does not silently overwrite the external source.

## Recovery and safety

- **Saving:** JSON is validated and written to a temporary file, flushed,
  then the previous JSON is backed up to .locus-history before an atomic
  on-volume replacement. If validation, backup or replacement fails, the old
  chart remains available.
- **Import:** audio is first copied to a temporary file. Existing Set audio
  is compared byte-for-byte; changing it without explicit remapping is
  rejected to avoid breaking other difficulties.
- **Deletion:** song folders or chart files are atomically renamed into
  LOCUS/Trash with an origin journal. Restoring refuses to overwrite an
  occupied original path.
- **Package integrity:** LOCUS checks ZIP entry names, file counts, total
  size, CRC-32 and central directory consistency; unsafe paths and malformed
  packages are rejected. Only uncompressed ZIP entries are accepted for now. Package filenames must be valid UTF-8, flat and portable across Windows and Linux; normalized name collisions, reserved device names and unsafe characters are rejected. Chart audio references and manifest asset filenames must match package entry names exactly, including case. The manifest is bounded to 64 KiB, chart JSON to 8 MiB; duplicate keys and excessive JSON depth are rejected. The portable structural validator is shared by desktop import and headless builds. Full media decoding and server publication are separate concerns.
  A failed extraction stays outside the library and is removed.
- **Concurrency:** imports and managed editor saves hold a library-wide OS
  write lock and then a per-Set lock. Crashes release those locks automatically;
  the harmless .locus-lock files may remain.
- **Backups:** To restore a specific previous chart version manually, close
  LOCUS and copy its corresponding .bak over the original .locus.json.
- **Interruptions:** aborted imports may leave unreferenced staging files.
  LOCUS avoids guessing which files are safe to erase. Do not remove Trash or
  staging files while relying on recovery.

Back up **%LOCALAPPDATA%\LOCUS** before changing chart/storage formats.

## Pre-release compatibility

Before the first public release, **backwards compatibility is not promised**.
Current formats and ownership are listed in [local data and formats](LOCAL_DATA.md). Unsupported chart/manifest versions are rejected.

## Remaining limitations

There is no built-in previous-chart-version backup browser, archive compression, support for generic
Deflate-compressed ZIP imports, or automatic staging-file garbage collection yet. Physical Windows testing
for device timing, denial of filesystem writes and sudden power loss is still
required.


## Import osu!taiko difficulty

In Song Setup choose **IMPORT**, select native mode-1 `.osu` or `.osz` files,
and choose the conversion settings once for the batch. Click each setting or
press **S** (style), **G** (grid), **R** (motif repeats), then **Y** to import.
**N / Esc** cancels. The editor remembers the last accepted configuration for
the next batch in the same session. Cancel discards edits to that configuration.

**Adjust weights** opens the following Musical controls. Each slider covers
zero to twice its own default (capped at 10), in 0.01 increments. Numeric fields
accept finite values from 0 to 10, including values above the slider and finer
fractional precision. The default
appears in parentheses. Single-coefficient terms show their actual value (e.g.
cardinal jack 2.00, diagonal jack 2.80, cardinal reversal 1.40, diagonal reversal
2.60, overall comfort 1.20); composite terms use a relative multiplier (default
1.00). Gesture weights express preferences. A gesture can still win when it fits the rhythm especially
well. Zero diagonal accents removes chord salience; with normal diagonal frequency this gives a single-key chart. Zero mid-phrase gesture
changes keeps each phrase on one gesture. Flow shows the controls it uses.
Classic uses its fixed cycle and grouping pulse.

| Group | Adjustable influences |
| --- | --- |
| Gesture preferences | Streams, pendulums, echoes and doublets, anchors, contours, gradual turns, two drum voices |
| Accent sources | Diagonals, strong taiko hits, audio attacks, metrical accents, audio texture |
| Hand comfort | Overall comfort, fast finger reuse, chord coordination, recovery, hand alternation, four-key balance |
| Route readability | Cardinal and diagonal jacks, cardinal and diagonal reversals, crossings and overlaps |
| Phrase structure | Motif resemblance, mid-phrase gesture changes |
| Pattern distribution | Diagonals, jacks, reversals, trills, anchors, four-key streams |

Distribution weights are independent of musical preferences and comfort.
1.00 is neutral, positive values below it discourage the event and larger
values reward it logarithmically, without enforcing percentage quotas.
Zero forbids the event. Classification uses actual consecutive headings,
including phrase boundaries: same direction (jack), opposite direction
(reversal), ABAB (trill), ABAC or BACA with distinct answers (anchor),
four distinct cardinal directions (stream), and each diagonal. Categories
can overlap. Increasing diagonal frequency above one also considers chords
on unaccented hits. A final constrained search checks hard bans; if it cannot
find an allowed route it reports an error without exporting invalid notes.
Bans can override motif geometry, including Literal repeats.
Classic's fixed cycle does not use these controls.

There are no fixed absolute-density tiers for choosing a gesture or chord.
Reference times, exponents and objective weights define continuous response
curves, not required rates. Discrete choices remain for source snap/meter,
timbre/voice identification, evidence for repeated motifs and search budgets;
these are musical classification or bounded work, not a physical difficulty
cutoff. Explicit user bans are the only pattern occurrence constraints in
Musical/Flow.

**Reset to defaults** restores Musical, automatic grouping, rotation and reflection,
and every coefficient to its individual default. Tab or Shift+Tab selects controls. The left and right
arrow keys adjust the focused slider. All configurations preserve source hit times.
When Musical considers changing gestures inside a phrase, a gap that is long
relative to both neighbouring intervals favours the transition. Cutting between
the taps of an isolated doublet costs extra.

- **Musical** uses the source meter, timing changes, pauses, hit colours,
  strong hits and the recording. It groups hits into bounded phrases, recognises
  repeated rhythms and altered endings, and chooses streams, pendulums, echoes,
  anchors, contours or drifting streams. The fastest occurrence of a motif
  informs its first layout. An isolated double can stay on one key. Finger
  retrigger, chord coordination and hand workload have continuous costs;
  input impulses share physical-strain primitives with the difficulty calculator (`core/input_strain_primitives.h`); this conversion objective is not the final V7 rating. Reading combines
  invisible turns (same heading), reversals, diagonal transitions, and
  local geometric clutter. For cardinal notes an invisible turn costs more
  than a reversal at equal timing; diagonal weights are unchanged.
  Corner contacts are less costly than extended
  overlapping segments; the contribution of older segments fades smoothly.
  The geometry term is bounded, and actual repeated heading/rhythm cycles
  receive a partial reading discount. Closing a shape is not forbidden.
  A bounded articulation search considers cardinal and both adjacent
  diagonal forms for accented hits. Accent salience competes with strain,
  reading and preparation/recovery on both sides without a minimum chord
  interval or cooldown. Preparation cost is kept separate from actual shared-key
  retrigger and is half the previous amount. In sustained Musical streams, the
  up to eight surrounding intervals estimate the mean absolute note gap.
  Density response is 1/(1+(meanGap/.18)^4), with a continuous beat pulse;
  .18 seconds is a half-response scale, not a rate threshold. Chart edges
  have proportionally less evidence. Optional inferred accents are discounted
  by the recent coordination load (reward fraction 1/(1+recoveredLoad));
  actual strong-hit/audio rewards remain intact. This discourages chord spam
  without imposing any percentage target, cooldown or minimum NPS.
  The existing Diagonals, metrical accent and recovery controls scale
  these terms; the hard occurrence ban still applies.
  These weights are authoring preferences, not
  gameplay limits. A shared comfort weight of 1.20 scales physical and reading
  costs relative to musical rewards throughout candidate and orientation search.
  Reading does not affect stars. The physical-key tally
  spans the entire chart. Its balance cost sums the four deviations from the
  mean press count, so simultaneous overuse of two keys is visible. For a phrase
  with recurring don and kat voices, Musical can give each voice its own pair of
  adjacent directions, alternating within each pair. A rotation or reflection
  moves both pairs together. This competes with the existing gestures under
  the same strain and reading costs. Evenly distributed totals with a remainder
  (for example, 11/10/10/10) incur zero balance cost. In Musical, a chord or
  a rapid shared-key retrigger leaves a decaying coordination load. A following
  demanding hit costs more while that load persists. When adjacent hits both
  carry a strong source accent, beat and bar position give a small preference
  to a metrically prominent hit. Offbeat hits retain their source and audio
  evidence. Ordinary alternating taps
  and rests let it subside across phrase boundaries. After the route is oriented,
  a bounded pass revisits marked accents only in independent phrases. Recognised
  motifs keep their complete eight-direction articulation, not just cardinal
  geometry. Before orientation, the shared motif is selected using the aggregate
  cost of all exact occurrences, including the surrounding hand state and exit
  transition; the search compares up to six common normalized proposals plus
  a cardinal fallback. No first-occurrence accent is privileged. If chords are
  too costly, the same motif can remain cardinal everywhere. Musical also considers two-part compositions for
  new motifs of at least six hits. Candidate split locations are ranked by
  local rhythmic fit, with a central alternative. Each part can use its own
  gesture and orientation. A bounded prefix search carries physical/reading
  history into the second part; both compete with unsplit and inherited
  shapes under the same note objective, including balance costs.
  A small composition cost discourages needless changes. The combined
  eight-direction gesture is retained as the motif, not two independently rotated motifs.
- **Flow** uses the same motif analysis, favours alternating streams and
  uses only source strong-hit evidence for optional diagonals. It needs no audio analysis.
- **Classic** uses the original cycle NE, W, SE, N, SW, E, NW, S. Off-grid hits
  inherit the preceding virtual slot.

**Auto grid** in Musical and Flow estimates the pulse separately for each
source measure (or tempo section boundary). The shortest repeated binary
interval takes precedence over isolated ornaments; isolated binary intervals
are used if no interval repeats. Measures without binary evidence use the
source eighth. Classic retains the shortest consecutive binary-snap interval
per tempo section. Triplets keep their exact hit times and do not set the
grid speed. **Half grid** is an optional manual override that doubles the
automatically selected interval. In the musical styles this changes the
grouping pulse. **Rotate + mirror** first establishes the musical gestures,
then uses a deterministic, bounded beam search (16 surviving states) across
the full sequence of phrases. For an independent, single-use Musical motif,
the first pass retains up to three distinct skeleton families, including the
local winner, modulo rotation/reflection. This includes composed candidates.
Each can be evaluated in eight orientations, with its musical prior relative
to the first-pass winner. Repeated motifs and any motif serving as an
inheritance reference keep their established full gesture, as do theme-linked
boundaries. The search prioritizes explicit occurrence bans, then shared orientation
of recognized multi-phrase themes, then transition strain, decaying per-key
workload and total physical-key balance. The original
solution is retained if the search cannot improve the same ordered objective. Exact
note times never change; independent motifs may change shape and articulation. **Literal repeats**
keeps a recognised motif's orientation and bypasses the orientation search.
Both rotation/reflection and Literal repeats preserve the same chord positions
and relative chord direction. Strong-hit and audio evidence influence the
shared articulation, but do not change the rhythm/voice motif identity.

Musical recognizes small variations of an established motif, not just identical
interval sequences. Its index uses beat-normalized onset positions relative
to the first hit and source/audio voices, ignoring accent decoration. With
at least four matching hits it can align one inserted, omitted, shifted or
changed-voice hit without shifting the rest of the correspondence. Matching
positions inherit the complete reference gesture modulo a single square symmetry,
including diagonal positions and their directions. Only unmatched hits are newly
articulated. Common prefixes use the same rule. Exact motifs take precedence;
Flow also shares full exact motifs, and Classic retains its fixed cycle.
Exact rhythmic/voice repetitions preserve articulation even at neutral or zero
motif preference. Setting motif preference to zero opts out of inherited
variation anchors and multi-phrase theme constraints. Explicit occurrence bans
take precedence over motif identity; the constrained
fallback can alter individual notes rather than violate a user prohibition. This index is bounded by phrase length (24 hits),
not by all pairs of phrases.

Musical also searches for recurring sequences of two to eight distinct-in-context
phrases, using the motif identities and beat-normalized gaps between phrases.
Longer non-overlapping matches take precedence; uniform streams do not create
themes. Compatible matching boundaries preserve the same relative orientation
as the reference theme, independent of its absolute rotation or reflection.
The orientation beam minimizes explicit ban violations, then theme breaks,
then the remaining physical and musical cost. A theme break is not bought by
lower local strain or better key balance. The theme comparison uses the full
eight-direction gesture. Flow and Literal repeats bypass this multi-phrase
orientation search.

For a loose map added to a saved Song Set, Musical reads the set's current
WAV/MP3/OGG Vorbis. New sets use the referenced audio, analysed once for all difficulties.
A 10 ms envelope follows rises in low, middle and high band energy. Distinct
attacks can accent a mapped note or distinguish two recurring voices within a
single-colour phrase. A second streaming analysis uses native-rate Hann-window
FFT every 40 ms, combining channel powers (not mono downmix). Six spectral
power bands, RMS and normalized positive log-magnitude spectral flux describe
the recording's texture. Each phrase summarizes spectral motion, transient
activity, bass share and signal confidence. Stable textures gently favor
streams; changing textures can favor contours, alternating voices or echoes
when supported by the mapped rhythm. This affects gesture selection, not note
times or mandatory difficulty; physical and reading costs remain independent.
Exact repeated motifs retain their complete eight-direction articulation. In addition, each
spectral frame carries twelve pitch-class features from interpolated spectral
peaks. Musical can compare the ordered harmonic, spectral and dynamic context
over two source beats around a phrase start, normalized for overall gain.
An approximate index uses four coarse keys and at most 32 retrieved entries;
nearby overlapping contexts and stationary/silent contexts are excluded or
given little confidence. If there is no exact or near-exact rhythm/voice
match, a non-overlapping audio recurrence may suggest a previous motif even
when several hit colours or notes differ. At least three matching beat
positions, covering half of both phrases, are needed. The confidence scales
the soft inheritance cost; the independent shape still competes on physical
and reading costs. This is local musical recurrence, not full song-form
classification or guaranteed melody transcription. If analysis is
unavailable or silent, the texture contribution vanishes. Every difficulty is generated independently using its own source notes,
timing and local motif history. The track is analyzed once through EOF (up to
the supported duration limit), irrespective of the selected difficulties.
Only immutable audio features and the chosen conversion settings are reused.
Adding, removing or reordering charts cannot change another chart's generated
headings. The Song Set still owns its shared audio, background and tempo map.

Foreign PNG/JPEG backgrounds are identified by their byte signatures and saved
with the matching canonical extension, even when the osu! filename is wrong.
Native packages continue to require matching signatures and extensions.

All styles keep one note per source object at its exact start time, including
rolls and spinners. Duplicate timestamps are rejected. The output is a normal
editable LOCUS difficulty with a new identity. Use **TEST** to play it.

## Foreign osu! sets

The OSZ conversion storage path creates a new Song Set with every native taiko
difficulty, shared audio, first supported referenced background, metadata and
uninherited timing markers from the first taiko map in sorted archive filename
order. Each difficulty uses its own source timing for direction inference.
Mixed-mode OSZ archives skip non-taiko difficulties. Maps using different audio
references are rejected. Only WAV/MP3/OGG Vorbis and PNG/JPEG are supported. The archive
is bounded and only referenced assets are materialized under fixed safe names.
Publication is atomic after package validation. Loose osu files can also be
converted to a new set using their sibling audio and background files.


The editor's single IMPORT dialog accepts native JSON, locuspack, osu and osz.
The conversion settings apply to all selected osu! files.
A loose osu map adds a difficulty to the current saved set; otherwise it
creates a new set with sibling assets. OSZ always creates a new set. Clean
editors open the imported osu! set; dirty workspaces are preserved.

## Concurrency and generation checks

Shared Song Set metadata, preview, artwork and tempo updates revalidate the complete manifest against the indexed snapshot under the folder writer lock, including apparent no-op requests. Stale editors must refresh before writing. A failed artwork copy never removes a destination whose ownership was not established.

Each open editor document (including parked comparison drafts) retains the fingerprint of the exact chart bytes it opened or saved. Saving an installed chart rechecks that baseline and authoritative Song Set timing under the writer locks before any rename or overwrite. Refreshing the library cannot advance a dirty document's baseline. Conflicts preserve the draft and external file; reopen or save a copy. Successful saves record the fingerprint of the published bytes and verify that same generation when reopening.

Editor New Difficulty and Save As preserve the opened Song Set identity. Disk publication under the root/set locks rejects a different set ID or authoritative tempo map rather than silently reprojecting authored notes into a replaced set. Disk-only creation returns its exact file fingerprint and difficulty ID for subsequent index verification.

Managed metadata, preview, artwork and tempo writers acquire library root then Song Set locks, matching chart creation/import/delete. Trash validates the opened manifest and every indexed chart fingerprint/membership under those locks, so a stale catalog cannot delete a newer chart or an externally modified set. Whole-folder deletion releases the inner lock before the Windows move while retaining the root lock. Restore remains no-clobber.

Duplicate, Trash and Restore expose disk-only operations separately from catalog refresh. A successful disk move is distinguishable from a failed subsequent scan; compatibility wrappers report committed-but-unindexed operations explicitly. The root lock no longer covers the catalog refresh after these transactions. Duplicate retains the exact source Song Set identity/timing and returns a generation receipt.

Shared Taiko articulation is re-auditioned after chart-wide orientation.
Independent accent proposals are reconciled into one complete motif before
emission; contiguous repetitions carry the candidate's actual finger/coordination
history rather than reusing the old state at each boundary. The strongest common
accent supplies both possible chord-side candidates to the existing objective,
without requiring any fixed number of diagonal hits.

For repeated Musical motifs, common inferred metrical accents also contribute
shared evidence. The continuous confidence approaches one as repetitions
accumulate, falls with partial support, and follows the motif weight. Only
inferred salience receives this additional term: explicit strong/audio accents
are not doubled. The cardinal alternative remains available and hard bans
still precede every musical reward.

Musical phrase segmentation retains a complete metrically accented group
when it consists of exact repeated smaller rhythmic cells with differing
metrical salience. This allows the shared articulation to distinguish
stronger and weaker beats without independently decorating repetitions.
Flow retains the smaller rhythm-only cell. No new note or forced chord
is introduced; the existing shared candidate objective decides articulation.
