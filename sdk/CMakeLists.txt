cmake_minimum_required(VERSION 3.25)
project(LocusSdk LANGUAGES C CXX)

option(LOCUS_SDK_OSU_SOURCE "Build the bounded OSU/OSZ source reader" OFF)
option(LOCUS_SDK_MEDIA "Build the CPU-only audio decoder" OFF)

# The core configuration never fetches graphics, font or audio libraries.
include(../cmake/core_dependencies.cmake)

add_library(locus_core STATIC
    ../src/core/route.cpp
    ../src/core/route_view.cpp
    ../src/core/timed_route.cpp
    ../src/core/judgement.cpp
    ../src/core/replay.cpp
    ../src/core/score_verification.cpp
    ../src/core/song_clock.cpp
    ../src/core/demo_audio.cpp
    ../src/core/music_file.cpp
    ../src/core/chart_json.cpp
    ../src/core/chart_editor.cpp
    ../src/core/chart_difficulty.cpp
    ../src/core/performance.cpp
    ../src/core/unicode_search.cpp
)
target_compile_features(locus_core PUBLIC cxx_std_17)
target_link_libraries(locus_core PRIVATE nlohmann_json::nlohmann_json utf8proc::utf8proc)
set_target_properties(locus_core PROPERTIES
    CXX_EXTENSIONS OFF
)
target_include_directories(locus_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)

if(MSVC)
    target_compile_options(locus_core PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(locus_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# Portable package codec/validation; no desktop or audio dependencies.
add_library(locus_package STATIC
    ../src/app/song_set_manifest.cpp
    ../src/app/song_archive.cpp
    ../src/app/package_validation.cpp
    ../src/app/publication_revision.cpp
)
target_link_libraries(locus_package PUBLIC locus_core PRIVATE nlohmann_json::nlohmann_json)
target_include_directories(locus_package SYSTEM PRIVATE "${picosha2_SOURCE_DIR}")
set_target_properties(locus_package PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(locus_package PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(locus_package PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(LOCUS::Core ALIAS locus_core)
add_library(LOCUS::Package ALIAS locus_package)
# Consumers with their own JSON protocol use the same pinned header target.
add_library(LOCUS::Json ALIAS nlohmann_json)

if(LOCUS_SDK_MEDIA)
    include(../cmake/pcm_decoder.cmake)
endif()

if(LOCUS_SDK_OSU_SOURCE)
    include(../cmake/osu_source.cmake)
endif()
