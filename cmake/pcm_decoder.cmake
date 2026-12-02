# Tag 6.0: https://github.com/raysan5/raylib/tree/6.0
# Verified tag target: dbc56a87da87d973a9c5baa4e7438a9d20121d28
FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG dbc56a87da87d973a9c5baa4e7438a9d20121d28
    SOURCE_SUBDIR locus-codec-only
)

FetchContent_MakeAvailable(raylib)

# Share the pinned Vorbis implementation between native playback and the
# CPU-only decoder. stb's header-only switch is a supported upstream API;
# no source patch or duplicate externally visible codec symbols is needed.
add_library(locus_vorbis STATIC "${raylib_SOURCE_DIR}/src/external/stb_vorbis.c")
if(UNIX AND NOT APPLE)
    target_link_libraries(locus_vorbis PRIVATE m)
endif()

# Decoder configuration uses the pinned codec headers, but does not link
# the raylib graphics/device target.
add_library(locus_pcm_decoder STATIC ../src/app/pcm_decoder.cpp)
target_include_directories(locus_pcm_decoder SYSTEM PRIVATE "${raylib_SOURCE_DIR}/src/external")
target_link_libraries(locus_pcm_decoder PUBLIC locus_core PRIVATE locus_vorbis)
set_target_properties(locus_pcm_decoder PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(locus_pcm_decoder PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(locus_pcm_decoder PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_library(LOCUS::PcmDecoder ALIAS locus_pcm_decoder)
