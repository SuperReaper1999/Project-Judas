# Shared by the shipping native library and independent language checks.
set(JUDAS_COMPILED_VALUE_SOURCES
    src/scripting/compiled/Values.cpp src/scripting/compiled/Intrinsics.cpp src/scripting/compiled/Collections.cpp
    src/scripting/compiled/Conversions.cpp src/scripting/compiled/Regex.cpp
    src/scripting/compiled/RegexPattern.cpp src/scripting/compiled/RegexMatcher.cpp src/scripting/compiled/RegexSets.cpp
    src/scripting/compiled/Date.cpp
    src/scripting/compiled/Strings.cpp src/scripting/compiled/Json.cpp src/scripting/compiled/Errors.cpp
    src/scripting/compiled/Symbols.cpp src/scripting/compiled/Weak.cpp src/scripting/compiled/Generators.cpp
    src/scripting/compiled/Numbers.cpp src/scripting/compiled/Integers.cpp src/scripting/compiled/Iteration.cpp
    src/scripting/compiled/ArrayMethods.cpp src/scripting/compiled/Properties.cpp src/scripting/compiled/Proxy.cpp
    src/scripting/compiled/TypedArrays.cpp src/scripting/compiled/BinaryText.cpp
    src/scripting/compiled/Text.cpp
)
set(JUDAS_OBJECT_COMPILER_SOURCES
    scripts/native_objects.mjs scripts/native_statements.mjs scripts/native_patterns.mjs scripts/native_debug.mjs
    scripts/native_modules.mjs scripts/native_generators.mjs scripts/native_classes.mjs scripts/native_restore.mjs
    scripts/native_numeric.mjs scripts/native_helpers.mjs scripts/native_regex.mjs scripts/typescript_tooling.mjs
)
set(standard_library "${CMAKE_CURRENT_BINARY_DIR}/JudasStandardLibrary.cpp")
add_custom_command(OUTPUT "${standard_library}"
    COMMAND "${JUDAS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/native_objects.mjs" --standard-library "${standard_library}"
    DEPENDS ${JUDAS_OBJECT_COMPILER_SOURCES} src/scripting/compiled/StandardLibrary.js
        docs/judasjs/api-inventory.json src/scripting/Modules.json
    VERBATIM)
set_source_files_properties("${standard_library}" PROPERTIES COMPILE_OPTIONS "-O1;-fno-fast-math;-ffp-contract=off")
list(APPEND JUDAS_COMPILED_VALUE_SOURCES "${standard_library}")
