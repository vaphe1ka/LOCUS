# Narrow lifecycle backport/configuration for the pinned raylib 6.0.
set(_raudio "${raylib_SOURCE_DIR}/src/raudio.c")
file(READ "${_raudio}" _original)
# Git for Windows may check out CRLF source. Match the pinned source
# independently of the user's line-ending settings.
string(REPLACE "\r\n" "\n" _source "${_original}")
function(_locus_raudio_replace old new)
    string(FIND "${_source}" "${new}" _patched)
    if(_patched EQUAL -1)
        string(FIND "${_source}" "${old}" _found)
        if(_found EQUAL -1)
            message(FATAL_ERROR "Pinned raylib audio lifecycle patch no longer matches; review dependency pin.")
        endif()
        string(REPLACE "${old}" "${new}" _source "${_source}")
        set(_source "${_source}" PARENT_SCOPE)
    endif()
endfunction()
_locus_raudio_replace(
    "        ma_mutex_uninit(&AUDIO.System.lock);\n        ma_device_uninit(&AUDIO.System.device);"
    "        // Join the mixer callback before destroying its mutex.\n        ma_device_uninit(&AUDIO.System.device);\n        ma_mutex_uninit(&AUDIO.System.lock);")
_locus_raudio_replace(
    "    result = ma_device_init(&AUDIO.System.context, &config, &AUDIO.System.device);"
    "#if defined(MA_SUPPORT_WASAPI)\n    // LOCUS owns default endpoint recreation; no competing automatic reroute.\n    config.wasapi.noAutoStreamRouting = MA_TRUE;\n#endif\n    result = ma_device_init(&AUDIO.System.context, &config, &AUDIO.System.device);")
if(NOT _source STREQUAL _original)
    file(WRITE "${_raudio}" "${_source}")
endif()
unset(_raudio)
unset(_original)
unset(_source)
