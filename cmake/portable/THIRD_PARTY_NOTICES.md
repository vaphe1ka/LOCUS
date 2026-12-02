# LOCUS third-party software notices

LOCUS's own license and required original-creator notice are in LICENSE.
Third-party software retains its respective license and copyrights; the
LOCUS license does not supersede them.

| Direct dependency | Pinned source revision | Notice |
| --- | --- | --- |
| nlohmann/json | 55f93686c01528224f448c19128836e7df245f72 | licenses/nlohmann-json-MIT.txt |
| utf8proc | 79cdd5ab40c79afa559f689ffc13b76812dee1ac | licenses/utf8proc.txt |
| PicoSHA2 | 161cb3fc4170fa7a3eca9e582cebd27cc4d1fe29 | licenses/PicoSHA2.txt |
| raylib | dbc56a87da87d973a9c5baa4e7438a9d20121d28 | licenses/raylib.txt |
| FreeType | 42608f77f20749dd6ddc9e0536788eaad70ea4b5 | licenses/FreeType/ |
| RmlUi | ba95ffe8bfb6370efb2cdcca927eaad4710c5413 | licenses/RmlUi.txt |
| miniz | 293d4db1b7d0ffee9756d035b9ac6f7431ef8492 | licenses/miniz.txt |
| SoundTouch | b281fda49645c158c2085e1f2e0c3b82c84379ac | licenses/SoundTouch.txt; soundtouch-source/ |

This product uses the FreeType library. Portions of this software are
copyright © The FreeType Project (www.freetype.org). All rights reserved.
FreeType is used under the FreeType License (FTL).

Noto Sans and Noto Sans CJK fonts: see accompanying OFL licenses in
assets/fonts. Microsoft runtime redistributables retain their applicable
redistribution terms. Raylib source is built with LOCUS's documented audio
lifecycle and device-routing changes (cmake/raylib_audio_lifecycle.cmake
in the LOCUS repository), not an unmodified upstream build.
Raylib's bundled codecs, windowing and other third-party code retain
their own terms and notices in the pinned raylib source.

## SoundTouch library replacement

Windows packages include locus_soundtouch.dll, full pinned upstream source
(https://github.com/stenzek/soundtouch/tree/b281fda49645c158c2085e1f2e0c3b82c84379ac)
and the actual CMake target recipe used by LOCUS. The library's own license
in licenses/SoundTouch.txt and upstream/COPYING.TXT governs it.

With a compatible Windows x64 MSVC toolchain:

    cmake -S soundtouch-source -B soundtouch-build -G "Visual Studio 17 2022" -A x64
    cmake --build soundtouch-build --config Release
    cmake --install soundtouch-build --config Release --prefix soundtouch-rebuilt

Close LOCUS before replacing its DLL with an ABI-compatible rebuilt
library. Back up the original DLL. This does not require changing
LOCUS game files. The game license does not restrict exercising rights
to modify or debug modifications to the separately licensed library.

This inventory covers direct source dependencies and font notices;
review bundled/transitive dependencies, redistributable terms and complete
release license obligations before public distribution.
