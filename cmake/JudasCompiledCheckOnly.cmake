# A separate developer check, not an engine/SDK build or a desktop profile.
# Only the test program links QuickJS, independently of the native desktop.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_CROSSCOMPILING
    OR JUDAS_NATIVE_DESKTOP OR JUDAS_NATIVE_JS OR JUDAS_NATIVE_OBJECTS)
    message(FATAL_ERROR "Use a separate Linux host build directory for JUDAS_COMPILED_CHECK_ONLY")
endif()

set(JUDAS_COMPILED_CHECK_ICU_PREFIX "" CACHE PATH
    "Pinned ICU installed by a local Judas build (its unicode/icu directory)")
set(icu_version_header "${JUDAS_COMPILED_CHECK_ICU_PREFIX}/include/unicode/uvernum.h")
if(NOT JUDAS_COMPILED_CHECK_ICU_PREFIX OR NOT EXISTS "${icu_version_header}")
    message(FATAL_ERROR "Point JUDAS_COMPILED_CHECK_ICU_PREFIX at your Judas build's installed unicode/icu")
endif()
file(STRINGS "${icu_version_header}" icu_version
    REGEX "^#define[ \t]+U_ICU_VERSION[ \t]+\"76[.]1\"$")
if(NOT icu_version)
    message(FATAL_ERROR "The standalone comparison needs Judas's pinned ICU 76.1")
endif()
set(icu_archives "")
foreach(lib icui18n icuuc icudata)
    set(archive "${JUDAS_COMPILED_CHECK_ICU_PREFIX}/lib/lib${lib}.a")
    if(NOT EXISTS "${archive}")
        message(FATAL_ERROR "The pinned ICU installation is incomplete: ${archive}")
    endif()
    list(APPEND icu_archives "${archive}")
endforeach()

find_package(Threads REQUIRED)
find_program(JUDAS_NODE node REQUIRED)
add_library(judas_unicode INTERFACE)
target_include_directories(judas_unicode SYSTEM INTERFACE "${JUDAS_COMPILED_CHECK_ICU_PREFIX}/include")
target_link_libraries(judas_unicode INTERFACE ${icu_archives} Threads::Threads ${CMAKE_DL_LIBS})
add_library(judas_profiler STATIC src/PerformanceProfiler.cpp)
target_include_directories(judas_profiler PUBLIC src)
judas_warnings(judas_profiler)

include(cmake/JudasReferenceVM.cmake)
include(cmake/JudasCompiledValues.cmake)
set(JUDAS_ENABLE_VALIDATION ON)
include(cmake/tests/CompiledRuntime.cmake)

# Exercise the NDK decimal path against the same reference suite on a host.
# Keep the switch confined to the comparison build and these two sources.
option(JUDAS_CHECK_ANDROID_DECIMAL "Check the Android decimal fallback on Linux" OFF)
if(JUDAS_CHECK_ANDROID_DECIMAL)
    set_property(SOURCE src/scripting/compiled/Numbers.cpp src/scripting/compiled/Values.cpp
        APPEND PROPERTY COMPILE_DEFINITIONS JUDAS_TEST_ANDROID_DECIMAL=1)
endif()
