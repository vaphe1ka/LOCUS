# Input and audio-clock contract

This is the runtime contract for PLAY and Editor TEST. It describes **current**
sources of truth and the checks required before making timing changes. Neither
FPS nor visual easing may influence scored time.

## Time domains

| Domain | Authoritative source | Consumers |
| --- | --- | --- |
| OS keyboard event | Windows `GetMessageTime()` (queue timestamp, uptime milliseconds) | `native_close.cpp` → `native_key_capture.cpp` → `direction_input_events.h` |
| Application monotonic | `steady_clock`, same origin as `MonotonicSeconds()` | `SongClock`, `GameSession` |
| Authoritative song time | `DemoTransport::SongSeconds` or `ChartPlayback::AudioSeconds` | Raw input to calibration, `ChartClockFrame::judgeSeconds` |
| Rendered song time | `ChartClockFrame::visualSeconds` | Avatar, camera, route presentation only |
| Musical beat | Song milliseconds through `tempoMap` and `ticksPerBeat` | Route and editor grid |
| Judgement time | `CalibratedSongSeconds(rawSongTime, effectiveOffsetMs, practiceRate)` | `TurnJudge::PressHeading` / `Advance` |

The audio backend may report only its current consumed position, even when
queried with a historical OS timestamp. `GameSession` therefore captures a
single `SampledSongTime` (monotonic time, audio cursor, practice rate) per
frame and projects each individual key press back to its original monotonic
timestamp. At 50% speed, two physical presses 7 ms apart become 3.5 ms apart
in chart time; they do **not** collapse into one decoder-buffer cursor. The
original judgement windows are unchanged. During the silent tail the
end-of-audio anchor is used instead.

The Windows backend receives each keydown/keyup in the **same WndProc** used
to guard window close. It converts the 32-bit message uptime to the application
monotonic origin with `GetTickCount64()` and a sampled steady-clock anchor.
An event is sorted by its original timestamp and capture-order sequence ID.
`GameSession` converts each timestamp, not the later render-frame boundary,
to calibrated song time. At a physical press/release/re-press burst all edges
remain separate. Native Windows event timestamps have a nominal **1 ms unit**
but **no demonstrated 1 ms physical-key latency accuracy**. Windows timer
granularity, queued-message scheduling, USB keyboard scanning and the
audio-output delay still require measurement.

On platforms without the Windows event adapter, raylib's frame-level
`IsKeyPressed` is explicitly a less-precise fallback; it does not preserve
every transition between two frames.

## Playback source selection

- **Custom chart during silent preroll:** `ChartPlayback` advances a
  `SongClock` only before physical audio starts. Negative song time is
  impossible to obtain from a decoder cursor.
- **Custom chart at 100% after audio starts:** `ChartPlayback` delegates to
  `LocalMusic::SongSeconds()`, which uses its anchored monotonic rate clock
  at normal speed. Switching from a delayed slow consumed cursor back to
  normal rate preserves the song position rather than jumping to the
  independent preroll clock. This is not a measured hardware cursor.
- **Custom chart at a non-native rate:** after the audio stream begins,
  `ChartPlayback::AudioSeconds()` requests `LocalMusic::SongSeconds()`.
  `LocalMusic` prefers the raylib consumed cursor when using the ordinary
  pitch-shifted stream and the backend supports that cursor. SoundTouch's
  pitch-preserving branch currently uses a synthetic rate clock, **not**
  verified sample-accurate hardware presentation time. If no usable consumed
  cursor is present, it also falls back to the rate clock.
- **Built-in demo:** `DemoTransport::SongSeconds()` supplies the authoritative
  audio-time domain.
- **Visuals:** `ChartPlayback::Snapshot()` samples the judge cursor first,
  then interpolates only `visualSeconds` with
  `PlaybackCursorSmoother` at non-native rates (HT/DT, including DC/NC).
  Its audio-quantization allowance scales up for faster playback. NEVER feed the interpolated visual position to
  `TurnJudge`.
- **Output latency compensation:** positive effective device offset (fallback `globalOffsetMs`) subtracts
  `effectiveOffsetMs / 1000 * practiceRate` from raw song time; it must never mutate
  chart event timestamps or tempo markers.

## Transport transitions

| Transition | Rule |
| --- | --- |
| Start with a note at song 0 | `ScoredChartStartSeconds` chooses a negative start at least one second ahead of the note, rounded to musical measures |
| Silent preroll | Same continuous, rate-scaled `SongClock` and authored route. No audio stream or scoring-time shift |
| Crossing song time 0 | Start the physical audio stream once; preserve the overshoot and existing clock anchor |
| Pause | Freeze the last sampled authoritative song position, even if a driver cursor changes while paused; do not judge newly pressed keys or build up pending input |
| Resume | Exclude paused wall time; no new origin for chart timestamps |
| Change editor preview rate | Preserve the exact song position while changing slope; a rate change while paused must remain paused. PLAY and replay use a fixed rate from launch. |
| Seek / retry | Explicit new origin and clear the presentation cursor. Replay/AT seek with Left/Right or the bottom timeline, preserving pause and reconstructing judge state without skipped hitsounds. Normal scored PLAY cannot seek except its pre-note intro skip. |
| Final audio frame | `GameSession` retains a short **silent judgement tail** so late inputs can finish the last note's standard window |
| Results | Save only completed eligible scored attempts, never Editor TEST, replay, Autoplay, failed or abandoned attempts. Spectators wait until audio end. |

## Acceptance and known evidence gaps

`locus_precise_direction_input_events` replays identical recorded physical
events under frame batches at 30, 60, 144 and 240 FPS and after an extended
frame, comparing scores and signed errors. `locus_win32_message_time_and_key_mapping`
uses the production Win32 translator and tests key repeat, focus loss, and
numpad vs navigation identity. `locus_editor_to_play_to_results_journey`
exercises the real controllers, completed-outro transition, persistence and
a 7 ms inter-key diagonal. `locus_chart_clock_transport_contract` checks
preroll, tempo changes, 100/50/10% editor/transport rates, pause, rate change while paused,
seek, completion and missing audio output with a deterministic output backend.

SoundTouch uses the seekable CPU PCM decoder and bounded input/output blocks, not a decoded full-song Wave. MP3 preparation builds a bounded seek table. Encoded source bytes still remain resident; decoder and DSP allocations are not measured by the application scratch counter. Physical loopback and RSS measurements remain necessary.

**These are logical checks, not a sound-card latency benchmark.** Physical timing cannot be
fully accepted without Windows loopback or an external audio recording that
correlates the audible click to hardware key events at 100/50/125% PLAY and 10% editor preview, including
startup, pause, seek and the first slowdown's SoundTouch decode latency /
peak resident memory. Record the device model, sample rate, buffer size,
OS timer resolution, playback rate, number of samples, median, P95 and worst
absolute error. Do not declare the DSP cursor to be consumed-sample based
until those measurements confirm it.

### Output-specific calibration

Settings v3 adds optional `audioDeviceOffsetsMs` and `audioOffsetProfile`.
The old `globalOffsetMs` is the fallback until a device has a saved value.
AUTO keys profiles by stable endpoint identity; manual SPEAKERS / HEADPHONES
profiles support hardware that exposes one shared endpoint. Offset edits and
metronome calibration target the selected profile. Each new attempt snapshots
its effective offset; switching outputs cannot shift an ongoing score clock.

On Windows `AudioOutputMonitor` listens to MMDevice default render endpoint
notifications on its own COM worker. The UI only consumes changed snapshots;
no device queries, audio restarts or settings writes occur per frame. A change
cancels any open offset edit/calibration. Automatic mode follows the Windows
system default output, not app-specific routing overrides; use manual profiles
when the same endpoint represents both connectors or an override is active.

Outro presentation advances along the same compiled `TimedRoute` as live
play; its explicit end-extension policy continues the final run without
fabricating a scored event. The marker and ribbon use one route window before,
through and after the endpoint, not a separately drawn straight line.

ChartPlayback now builds the shared TempoProjection once at Configure and performs indexed lookups rather than scanning the tempo map on every tick query. Exact authored event times and judgement rules are unchanged. A native input queue overflow is surfaced as lost input integrity for the active attempt; the truncated event batch cannot be scored as a saved local or submitted online result. Retry resets this flag. Suppression tracks keys pressed during the overflow until all physical keys release.

Pause snapshots the consumed position before stopping output. Resume reanchors the fallback rate clock to that position. A rate change at EOF preserves the completed cursor. Deterministic fake-driver regressions cover these transitions; physical device timing is not yet validated.

Window focus loss resets held keys but retains an input-loss marker if overflow or unprocessed press edges would otherwise disappear. A coincident pause command also retains input loss from an active attempt; restart begins a new attempt. This does not claim improved physical timestamp accuracy.

Native input expiry uses a conservative queue watermark sampled in the Windows message-time domain before the previous window event pump. Scored key events still use their individual timestamps; automatic Miss expiry cannot advance past the drained queue. When the source clock exposes EOF overshoot, the silent tail is anchored to that crossing rather than the delayed frame. Regression fixtures cover queued late hits during long updates and across EOF. These are logical timing guarantees, not measured hardware latency.

Pitch-preserving audio now streams through the pinned CPU decoders (WAV/MP3/Vorbis). CPU preparation constructs a single-owner seekable decoder, and launch transfers it without reopening or decoding the complete song. Fixed 2048-frame scratch blocks replace the full-song float Wave. The DSP still runs on the caller during prime/refill; its own FIFO and the encoded track are not included in the scratch counter. Native mono/stereo is unchanged, and multichannel input is projected to normalized stereo.

Ordinary local music, built-in demo and SoundTouch now service raylib's refill APIs from an independently scheduled worker. Pause/seek/stop and destruction suspend/drain that stream's worker before mutating decoder state. Raylib's pinned PlayAudioStream resets both buffers; startup now plays, pauses, primes, then resumes instead of throwing away pre-play data. Owner-thread clock reads remain unchanged; this is not a hardware presentation timestamp. Worker scheduling, device period sizing, initial priming latency and underrun behaviour still need loopback measurements. Worker creation/refill failure logs an explicit frame fallback.

Windows default-output changes now schedule a debounced (250 ms) owner-thread device recreation. All stream refill workers drain and all device-owned music buffers/voices are unloaded before closing raylib; encoded sources, CPU pitch decoder and paused song cursor remain resident. Reopen recreates streams without rereading music; menu preview resumes automatically, authoring/listen and interrupted scored playback remain paused. Failed reopen retries at one-second intervals; an interrupted scored attempt is ineligible for persistence/submission until retry. The native device close/init itself is an exceptional synchronous owner-thread operation. Real Bluetooth reconnect behaviour still requires the owner's hardware verification; endpoint notifications alone do not prove audio delivery.

Owner report at `1de3572`: two successful WASAPI close/reopen cycles followed by Windows access violation `0xC0000005` immediately after both demo streams were unloaded. No native stack was available. The pinned raylib 6.0 source destroys the mixer mutex before stopping/joining the audio callback; the guarded CMake lifecycle backport reverses that order. In addition, the miniaudio WASAPI automatic rerouting option is disabled because LOCUS has its own endpoint notification and recovery owner. No change of audio backend, sample rate or buffer policy. Reconnect still needs physical retest.

Owner confirmed normal Bluetooth operation after the lifecycle backport (`93c8f18`, 01.12.2026). Close the functional reconnect/crash defect; do not infer physical timestamp accuracy from this confirmation.
