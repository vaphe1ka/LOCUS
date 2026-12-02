# Shared screen/session actions and library presentation. Main retains
# orchestration, platform polling, and resource lifecycle.

add_library(locus_screen_flow STATIC
    src/app/screen_flow.cpp
)
target_link_libraries(locus_screen_flow PUBLIC locus_core)

add_library(locus_session_actions STATIC
    src/app/app_runtime_policy.cpp
    src/app/play_screen_actions.cpp
    src/app/session_transition.cpp
    src/app/quit_media.cpp
)
target_link_libraries(locus_session_actions PUBLIC locus_game_session locus_screen_flow)

# Shared editor confirmation lifecycle; production and integration tests use
# the same compiled implementation and pure navigation policy.
add_library(locus_editor_navigation STATIC
    src/app/editor_confirmation.cpp
)
target_link_libraries(locus_editor_navigation PUBLIC locus_editor_workspace locus_editor_discard locus_session_actions)

add_library(locus_play_presentation STATIC
    src/app/play_presentation.cpp
)
target_link_libraries(locus_play_presentation PUBLIC locus_core raylib)

add_library(locus_library_activation STATIC
    src/app/library_playback.cpp
)
target_link_libraries(locus_library_activation PUBLIC locus_song_library locus_game_session locus_online_revision
    PRIVATE locus_result_store)

add_library(locus_skin_preview STATIC src/app/skin_preview_session.cpp)
target_link_libraries(locus_skin_preview PUBLIC locus_library_activation locus_play_presentation locus_skin_model)

add_library(locus_library_browser STATIC
    src/app/library_browser.cpp
    src/app/async_library_refresh.cpp
    src/app/library_file_actions.cpp
    src/app/menu_music_preview.cpp
)
target_link_libraries(locus_library_browser PUBLIC locus_library_selection locus_transport raylib
    PRIVATE Threads::Threads)

add_library(locus_brand_assets STATIC
    src/app/home_brand_assets.cpp
    src/app/executable_directory.cpp
)
target_link_libraries(locus_brand_assets PUBLIC locus_core raylib)

# Exclusive Settings keyboard policy is reusable by headless desktop tests.
add_library(locus_settings_input STATIC src/app/settings_input.cpp)
target_link_libraries(locus_settings_input PUBLIC locus_game_settings)
add_library(locus_native_input STATIC
    src/app/native_key_capture.cpp
)
target_link_libraries(locus_native_input PUBLIC locus_core)

add_library(locus_listen_session STATIC src/app/listen_session.cpp)
target_link_libraries(locus_listen_session PUBLIC locus_transport locus_screen_flow)

add_library(locus_skin_profiles STATIC src/app/skin_profile_actions.cpp)
target_link_libraries(locus_skin_profiles PUBLIC locus_skin_model locus_chart_storage locus_platform_dialogs)

if(WIN32)
    target_link_libraries(locus_native_input PRIVATE user32)
endif()
foreach(module IN ITEMS locus_screen_flow locus_session_actions locus_editor_navigation locus_play_presentation locus_library_activation locus_library_browser locus_brand_assets locus_settings_input locus_native_input locus_listen_session locus_skin_profiles locus_skin_preview)
    set_target_properties(${module} PROPERTIES CXX_EXTENSIONS OFF)
    if(MSVC)
        target_compile_options(${module} PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(${module} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()
