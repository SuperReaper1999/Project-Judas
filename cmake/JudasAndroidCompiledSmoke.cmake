# Developer validation only: no renderer, SDL, game packaging, or QuickJS.
if(NOT ANDROID OR NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "JUDAS_ANDROID_COMPILED_SMOKE_ONLY requires the Android NDK arm64-v8a toolchain")
endif()
find_program(JUDAS_NODE node REQUIRED NO_CMAKE_FIND_ROOT_PATH)
find_package(Threads REQUIRED)

set(JUDAS_ANDROID_SMOKE_ICU_PREFIX "" CACHE PATH
    "Existing pinned Android arm64 ICU installation; otherwise build it here")
if(NOT JUDAS_ANDROID_SMOKE_ICU_PREFIX)
    include(ExternalProject)
    include(cmake/JudasAndroidICU.cmake)
    set(android_smoke_icu "${JUDAS_ICU_PREFIX}")
else()
    set(android_smoke_icu "${JUDAS_ANDROID_SMOKE_ICU_PREFIX}")
    set(header "${android_smoke_icu}/include/unicode/uvernum.h")
    if(NOT EXISTS "${header}")
        message(FATAL_ERROR "Android smoke ICU installation is missing its version header")
    endif()
    file(STRINGS "${header}" icu_version REGEX "^#define[ \t]+U_ICU_VERSION[ \t]+\"76[.]1\"$")
    if(NOT icu_version)
        message(FATAL_ERROR "Android smoke requires the pinned ICU 76.1")
    endif()
    foreach(name icui18n icuuc icudata)
        if(NOT EXISTS "${android_smoke_icu}/lib/lib${name}.a")
            message(FATAL_ERROR "Android smoke ICU installation is missing lib${name}.a")
        endif()
    endforeach()
endif()

include(cmake/JudasCompiledValues.cmake)
set(fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/android_native_smoke")
set(unit "${CMAKE_CURRENT_BINARY_DIR}/JudasAndroidSmokeUnit.cpp")
add_custom_command(OUTPUT "${unit}"
    COMMAND "${JUDAS_NODE}" "${fixture}/Emit.mjs" "${fixture}/Smoke.js" "${unit}"
    DEPENDS "${fixture}/Emit.mjs" "${fixture}/Smoke.js" ${JUDAS_OBJECT_COMPILER_SOURCES}
        docs/judasjs/api-inventory.json src/scripting/Modules.json
    VERBATIM)
add_executable(judas_android_compiled_smoke "${fixture}/Main.cpp" "${unit}"
    ${JUDAS_COMPILED_VALUE_SOURCES} src/PerformanceProfiler.cpp)
if(TARGET judas_icu_build)
    add_dependencies(judas_android_compiled_smoke judas_icu_build)
endif()
target_compile_definitions(judas_android_compiled_smoke PRIVATE JUDAS_COMPILED_OBJECTS=1)
target_include_directories(judas_android_compiled_smoke PRIVATE src)
target_include_directories(judas_android_compiled_smoke SYSTEM PRIVATE "${android_smoke_icu}/include")
target_compile_options(judas_android_compiled_smoke PRIVATE -fno-fast-math -ffp-contract=off)
target_link_libraries(judas_android_compiled_smoke PRIVATE
    "${android_smoke_icu}/lib/libicui18n.a" "${android_smoke_icu}/lib/libicuuc.a"
    "${android_smoke_icu}/lib/libicudata.a" Threads::Threads dl)
judas_warnings(judas_android_compiled_smoke)
