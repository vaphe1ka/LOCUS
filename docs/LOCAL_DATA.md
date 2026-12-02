# Local data and versioned contracts

Windows user data lives under `%LOCALAPPDATA%/LOCUS/`, not the installation
directory. Back up user data before pre-release upgrades. Do not copy
credentials or pending replay queues into public chart archives.

| Data | Current version | Authoritative reference |
| --- | --- | --- |
| Chart JSON | 4 | [Chart format](CHART_FORMAT.md) |
| Song Set manifest | 2 | [Song Sets](SONG_SETS.md) |
| Portable Song Set | .locuspack, store-only ZIP | [Song Sets](SONG_SETS.md) |
| Settings | 3 | [GameSettings](../src/app/game_settings.cpp) |
| Skin | 2 | [Example](../examples/default.locus-skin.json), [serializer](../src/app/skin.cpp) |
| Local player | 1 | [Results](RESULTS.md) |
| Local result summary | 3 | [Results](RESULTS.md) |
| Judgement rules | 1 | [Judgement](../src/core/judgement.h) |
| Scoring replay | LOCREP04 | [Results](RESULTS.md#scoring-replays-locrep04) |
| Pending local run | LOCRUN01 | [Recovery](RESULTS.md#background-publication-and-recovery) |
| Pending online replay | LOCOUT01 | [Online architecture](https://github.com/vaphe1ka/LOCUS-Online/blob/main/docs/ONLINE_ARCHITECTURE.md) |
| Difficulty / PP | 5 / 2 | [Difficulty](CHART_DIFFICULTY.md), [Performance](PERFORMANCE.md) |
| Worker protocol / database schema / global ranking | 1 / 10 / 1 | [Worker](https://github.com/vaphe1ka/LOCUS-Online/blob/main/workers/README.md), [migrations](https://github.com/vaphe1ka/LOCUS-Online/blob/main/server/Migrations), [ranking](PERFORMANCE.md#online-ranking-v1) |

`Songs/` contains authored Song Sets; `Trash/` contains recoverable deletions.
`Songs/.locus-index` is disposable derived data. `player.json` identifies the
local results owner; `Results/<playerId>/` contains committed scores, optional
replays and recovery journals. `Skins/Profiles/`, `Skins/Trash/` and
`Skins/active.locus-skin.json` hold presentation presets. Online account
identity and verified scores are separate from the local owner and history.

## Settings v3

File: `settings.json`. All values below are stored at the root of the JSON.
Settings do not change authored chart timestamps or gameplay rules.

| Field | Default / allowed values |
| --- | --- |
| version | 3 |
| volume / hitSoundVolume / metronomeVolume | 0.7 / 0.5 / 1.0; finite 0–1 |
| globalOffsetMs | 0; integer −1000…1000; fallback |
| audioOffsetProfile | 0 AUTO, 1 SPEAKERS, 2 HEADPHONES |
| audioDeviceOffsetsMs | Empty object; at most 64 entries, nonempty keys up to 256 bytes, integer offsets −1000…1000 |
| hitFlash / fullscreen / vsync / showFps | true / false / true / false |
| fpsLimit | 240; 30, 60, 90, 120, 144, 165, 240 or 0 (unlimited) |
| editorPreviewSpeed | 135; 20–2000 logical px/s |
| editorPreviewLengthMs | 800; 50–10000 song ms |
| bindings | Required object: integer raylib key codes |
| shortcuts | Required object: each value contains integer key and boolean ctrl/shift |

Required binding keys: `up`, `right`, `down`, `left`, `pause`, `retry`,
`home`, `speedUp`, `speedDown`, `previewUp`, `previewDown`.
Required shortcut keys are defined by `kShortcutJson` in
[game_settings.cpp](../src/app/game_settings.cpp). The parser validates
binding conflicts and allowed keys. Optional additive v3 fields default
when absent; version, volume, hitFlash, fullscreen, vsync, fpsLimit, showFps,
bindings and shortcuts remain required.
Runtime endpoint names/IDs are not serialized as active device state.
The effective offset is frozen for a scored attempt; see [timing](TIMING_CONTRACT.md).

## Skin v3

The complete example is [default.locus-skin.json](../examples/default.locus-skin.json).
Skin name: 1–64 Unicode scalars, at most 256 bytes. All numeric values must
be finite and within the ranges below; UI slider ranges may be narrower.

| JSON field | Default | Accepted range |
| --- | --- | --- |
| backgroundDim | 65 | 0–100 percent, gameplay artwork only |
| path.lookaheadMs | 800 | 50–10000 ms |
| path.width | 6 | 0.25–40 |
| path.outlineScale | 1.8 | 1–8 |
| path.fadePower | 1 | 0.1–8 |
| path.opacity | 1 | 0–1 |
| path.junctionRadius | 9.5 | 1–64 |
| path.reverseCapScale | 2 | 0–12 |
| player.radius | 12.5 | 1–80 |
| player.speedPxPerSecond | 135 | 20–2000 |
| player.cameraLagMs | 180 | 0–1500 |
| player.hitFlashScale | 1 | 0.1–8 |
| hud.hitErrorLength | 144 | 40–480 |

Boolean `path.junctionGlow`, `player.glow`, `hud.visible` default to true;
`hud.hitErrorBar` defaults to false. Colors are RGBA arrays of four integers
0–255: background, trajectory, outline, junction, player, playerCore,
hudBackground, hudText, hitFlash, fieldBorder, hitErrorColor. The last color
and hit error HUD fields have defaults for older valid v2 files.

Independent optional `audio.hitSoundFormat` / `audio.hitSoundHex` and
`audio.missSoundFormat` / `audio.missSoundHex` hold the original encoded
WAV/MP3/OGG Vorbis bytes as hex, not PCM; empty hex means silent.
Each sample is bounded to 32 MiB encoded and 256 MiB decoded PCM / estimated
mixed output. Total skin JSON is bounded to 4 × 32 MiB + 65536 bytes.
Skin v2 remains readable with default dim and a silent miss slot; saving
writes v3. Earlier `audio.hitSoundWavHex` and `hud.hitErrorStyle.length`
remain readable. The former global settings dim is ignored; settings v3
keeps all other preferences. The preview uses the same artwork dim as PLAY.
A missing active skin may use the default; explicitly selected missing or
invalid files are errors. Store, Activate, Delete and Undo operate on the
profile library; all gameplay uses the applied active skin. Skin and editor
view settings are independent, and neither affects difficulty or scoring.

## Compatibility

Before first release, backward compatibility is not guaranteed. Do not
change a format without updating its parser, serializer, examples and tests.
Derived ratings/caches can be rebuilt; authored chart times, permanent IDs
and committed result history must not be silently reinterpreted. Unsupported
versions are not a reason to discard the original files.
