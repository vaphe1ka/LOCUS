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

add_library(locus_osu_source STATIC ../src/app/osu_source.cpp)
target_link_libraries(locus_osu_source PUBLIC locus_core PRIVATE miniz)
set_target_properties(locus_osu_source PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(locus_osu_source PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(locus_osu_source PRIVATE -Wall -Wextra -Wpedantic)
endif()
add_library(LOCUS::OsuSource ALIAS locus_osu_source)
