# Pinned Japanese subset (4.5 MB) of Noto Sans CJK 2.004, OFL-1.1.
# Fetch only on native application builds, not portable core/server builds.
# Verify the exact Git blob IDs published in the upstream commit tree;
# use HTTPS and no unpinned branches or system-language-pack dependency.
find_package(Git REQUIRED)
set(_noto_commit 523d033d6cb47f4a80c58a35753646f5c3608a78)
set(_font_dir "${CMAKE_CURRENT_BINARY_DIR}/ui-fonts")
file(MAKE_DIRECTORY "${_font_dir}")
function(locus_noto_file relative filename blob)
    set(dest "${_font_dir}/${filename}")
    if(EXISTS "${dest}")
        execute_process(COMMAND "${GIT_EXECUTABLE}" hash-object --no-filters "${dest}"
            OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
        if(rc EQUAL 0 AND actual STREQUAL blob)
            return()
        endif()
    endif()
    file(DOWNLOAD "https://raw.githubusercontent.com/notofonts/noto-cjk/${_noto_commit}/${relative}"
        "${dest}.tmp" TLS_VERIFY ON TIMEOUT 120 STATUS status)
    list(GET status 0 result)
    if(NOT result EQUAL 0)
        file(REMOVE "${dest}.tmp")
        message(FATAL_ERROR "Cannot download pinned Noto font asset: ${status}")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" hash-object --no-filters "${dest}.tmp"
        OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE rc)
    if(NOT rc EQUAL 0 OR NOT actual STREQUAL blob)
        file(REMOVE "${dest}.tmp")
        message(FATAL_ERROR "Noto font asset hash mismatch: ${relative}")
    endif()
    file(RENAME "${dest}.tmp" "${dest}")
endfunction()
locus_noto_file("Sans/SubsetOTF/JP/NotoSansJP-Regular.otf" "NotoSansJP-Regular.otf" 4af556abb9cc42e585aab777b01857246a110746)
locus_noto_file("LICENSE" "OFL-Noto.txt" d952d62c065f3f35fb83a173496e90b21525aef3)
set(LOCUS_JAPANESE_FONT "${_font_dir}/NotoSansJP-Regular.otf")
set(LOCUS_JAPANESE_LICENSE "${_font_dir}/OFL-Noto.txt")
