# Exact SoundTouch library target, shared by LOCUS and the portable source kit.
set(LOCUS_SOUNDTOUCH_SOURCES
    AAFilter.cpp BPMDetect.cpp cpu_detect_x86.cpp FIFOSampleBuffer.cpp
    FIRFilter.cpp InterpolateCubic.cpp InterpolateLinear.cpp
    InterpolateShannon.cpp mmx_optimized.cpp PeakFinder.cpp
    RateTransposer.cpp SoundTouch.cpp sse_optimized.cpp TDStretch.cpp
)
list(TRANSFORM LOCUS_SOUNDTOUCH_SOURCES PREPEND
    "${LOCUS_SOUNDTOUCH_ROOT}/source/SoundTouch/")
if(WIN32)
    # Separately replaceable library; MSVC builds the import library from
    # actual DSP exports. Keep the existing C++ interface and DSP settings.
    add_library(locus_soundtouch SHARED ${LOCUS_SOUNDTOUCH_SOURCES})
    set_target_properties(locus_soundtouch PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
else()
    add_library(locus_soundtouch STATIC ${LOCUS_SOUNDTOUCH_SOURCES})
endif()
target_include_directories(locus_soundtouch PUBLIC "${LOCUS_SOUNDTOUCH_ROOT}/include")
target_include_directories(locus_soundtouch PRIVATE
    "${LOCUS_SOUNDTOUCH_ROOT}/include/soundtouch")
target_compile_definitions(locus_soundtouch PRIVATE SOUNDTOUCH_FLOAT_SAMPLES=1)
