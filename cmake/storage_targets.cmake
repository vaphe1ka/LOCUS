# Device-independent installed chart storage and catalog.
# Each implementation is compiled once, and shared by the application,
# headless tests and optional benchmarks. No RmlUi or live audio device needed.

add_library(locus_file_io STATIC
    src/app/local_file_io.cpp
)
target_link_libraries(locus_file_io PUBLIC locus_core)

add_library(locus_chart_storage STATIC
    src/app/chart_file.cpp
    src/app/chart_save.cpp
    src/app/song_set_storage.cpp
)
target_link_libraries(locus_chart_storage PUBLIC locus_package locus_core
    PRIVATE locus_file_io nlohmann_json::nlohmann_json)

# Foreign OSZ ZIP reader; native locuspack keeps its strict store-only codec.
FetchContent_Declare(miniz
    GIT_REPOSITORY https://github.com/richgel999/miniz.git
    GIT_TAG 293d4db1b7d0ffee9756d035b9ac6f7431ef8492)
# The pinned miniz predates CMake 4, which rejects policy versions below 3.5.
# Apply CMake's third-party policy override only while configuring miniz.
# Keep the source pin, user cache, and LOCUS's own policy settings unchanged.
block(SCOPE_FOR VARIABLES)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL "4.0" AND
       (NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM OR
        CMAKE_POLICY_VERSION_MINIMUM VERSION_LESS "3.5"))
        set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
    endif()
    FetchContent_MakeAvailable(miniz)
endblock()
# The scoped third-party policy must not hide the source location from
# the portable dependency notice installer.
FetchContent_GetProperties(miniz SOURCE_DIR miniz_SOURCE_DIR)

add_library(locus_song_library STATIC
    src/app/library_chart_payload.cpp
    src/app/song_library.cpp
    src/app/song_library_scan.cpp
    src/app/song_library_cache.cpp
    src/app/song_library_metadata.cpp
    src/app/song_library_packages.cpp
    src/app/editor_import_job.cpp
    src/app/osu_set_import.cpp
    src/app/taiko_audio.cpp
    src/app/song_library_install.cpp
    src/app/song_library_trash.cpp
)
target_link_libraries(locus_song_library PUBLIC locus_chart_storage PRIVATE miniz locus_pcm_decoder locus_online_revision Threads::Threads nlohmann_json::nlohmann_json)

add_library(locus_library_selection STATIC
    src/app/library_selection.cpp
    src/app/library_difficulty.cpp
)
target_link_libraries(locus_library_selection PUBLIC locus_song_library locus_result_model PRIVATE Threads::Threads)

foreach(module IN ITEMS locus_file_io locus_chart_storage locus_song_library locus_library_selection)
    set_target_properties(${module} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${module} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${module} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
if(WIN32)
    target_link_libraries(locus_chart_storage PRIVATE shell32)
endif()
