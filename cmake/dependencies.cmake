# Pinned, reproducible source dependencies for LOCUS.
# No global package paths or user-specific install locations are required.

include(FetchContent)

# With immutable commit pins, reconfiguration may update an existing source
# if the pin is deliberately changed. Fresh builds remain reproducible.

# Keep the raylib build restricted to what LOCUS needs.
set(BUILD_EXAMPLES OFF CACHE BOOL "Do not build raylib examples" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "Do not build raylib games" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build static raylib" FORCE)

# Tag 6.0: https://github.com/raysan5/raylib/tree/6.0
# Verified tag target: dbc56a87da87d973a9c5baa4e7438a9d20121d28
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG dbc56a87da87d973a9c5baa4e7438a9d20121d28
)

FetchContent_MakeAvailable(raylib)

# raylib 6.0 destroys the mixer mutex before joining the device callback.
# Backport upstream's corrected teardown order. LOCUS also owns default
# endpoint migration explicitly, so disable miniaudio's competing WASAPI
# automatic reroute. Apply exactly once to the pinned source (also on an
# existing FetchContent checkout); fail loudly if a future pin changes it.
include("${CMAKE_CURRENT_LIST_DIR}/raylib_audio_lifecycle.cmake")

# raylib 6 disables JPEG by default, while LOCUS allows JPEG song artwork.
# Set this on the decoder's actual library target, not just our game executable.
target_compile_definitions(raylib PRIVATE SUPPORT_FILEFORMAT_JPG=1 SUPPORT_FILEFORMAT_OGG=1)

# Share the pinned Vorbis implementation between native playback and the
# CPU-only decoder. stb's header-only switch is a supported upstream API;
# no source patch or duplicate externally visible codec symbols is needed.
add_library(locus_vorbis STATIC "${raylib_SOURCE_DIR}/src/external/stb_vorbis.c")
if(UNIX AND NOT APPLE)
    target_link_libraries(locus_vorbis PRIVATE m)
endif()
target_compile_definitions(raylib PRIVATE STB_VORBIS_HEADER_ONLY)
target_link_libraries(raylib PRIVATE $<BUILD_INTERFACE:locus_vorbis>)

# Decoder configuration uses the pinned codec headers, but does not link
# the raylib graphics/device target.
add_library(locus_pcm_decoder STATIC src/app/pcm_decoder.cpp)
target_include_directories(locus_pcm_decoder SYSTEM PRIVATE "${raylib_SOURCE_DIR}/src/external")
target_link_libraries(locus_pcm_decoder PUBLIC locus_core PRIVATE locus_vorbis)
set_target_properties(locus_pcm_decoder PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(locus_pcm_decoder PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(locus_pcm_decoder PRIVATE -Wall -Wextra -Wpedantic)
endif()
# The platform emits Unicode scalars, including multi-character IME commits.
# Raylib's default 16-entry queue silently drops the rest of a single frame.
# Keep a bounded queue larger than the longest metadata edit (4224 scalars).
target_compile_definitions(raylib PRIVATE MAX_CHAR_PRESSED_QUEUE=8192)


# Native responsive menu layer. Source pins are immutable for reproducible CI.
# RmlUi handles menu/editor layout only; raylib still renders scored gameplay.
if(LOCUS_ENABLE_RMLUI)
    set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
    set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        freetype
        GIT_REPOSITORY https://github.com/freetype/freetype.git
        GIT_TAG 42608f77f20749dd6ddc9e0536788eaad70ea4b5
    )
    FetchContent_MakeAvailable(freetype)
    if(NOT TARGET Freetype::Freetype)
        add_library(Freetype::Freetype ALIAS freetype)
    endif()

    set(RMLUI_FONT_ENGINE "freetype" CACHE STRING "" FORCE)
    set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
    set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
    set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        rmlui
        GIT_REPOSITORY https://github.com/mikke89/RmlUi.git
        GIT_TAG ba95ffe8bfb6370efb2cdcca927eaad4710c5413
    )
    FetchContent_MakeAvailable(rmlui)
endif()

# SoundTouch 2.3.3 (LGPL-2.1-or-later), pinned for deterministic builds.
# Compile only the DSP core: the upstream CMake's DLL wrapper isn't needed.
FetchContent_Declare(soundtouch_source
    GIT_REPOSITORY https://github.com/stenzek/soundtouch.git
    GIT_TAG b281fda49645c158c2085e1f2e0c3b82c84379ac
)
FetchContent_GetProperties(soundtouch_source)
if(NOT soundtouch_source_POPULATED)
    FetchContent_Populate(soundtouch_source)
endif()
set(LOCUS_SOUNDTOUCH_SOURCES
    AAFilter.cpp BPMDetect.cpp cpu_detect_x86.cpp FIFOSampleBuffer.cpp
    FIRFilter.cpp InterpolateCubic.cpp InterpolateLinear.cpp
    InterpolateShannon.cpp mmx_optimized.cpp PeakFinder.cpp
    RateTransposer.cpp SoundTouch.cpp sse_optimized.cpp TDStretch.cpp
)
list(TRANSFORM LOCUS_SOUNDTOUCH_SOURCES PREPEND
    "${soundtouch_source_SOURCE_DIR}/source/SoundTouch/")
add_library(locus_soundtouch STATIC ${LOCUS_SOUNDTOUCH_SOURCES})
target_include_directories(locus_soundtouch PUBLIC "${soundtouch_source_SOURCE_DIR}/include")
target_include_directories(locus_soundtouch PRIVATE
    "${soundtouch_source_SOURCE_DIR}/include/soundtouch")
target_compile_definitions(locus_soundtouch PRIVATE SOUNDTOUCH_FLOAT_SAMPLES=1)
