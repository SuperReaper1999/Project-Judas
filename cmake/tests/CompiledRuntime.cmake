# Host-only observations from the same C++ value implementation as the player.
if(JUDAS_ENABLE_VALIDATION AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    file(GLOB compiled_examples CONFIGURE_DEPENDS tests/compiled_language/*.js)
    # Give removal and renaming a timestamped input as well as additions.
    set(compiled_inputs "${CMAKE_CURRENT_BINARY_DIR}/JudasCompiledCases.inputs")
    file(GENERATE OUTPUT "${compiled_inputs}" CONTENT "$<JOIN:${compiled_examples},\n>\n")
    set(compiled_cases "${CMAKE_CURRENT_BINARY_DIR}/JudasCompiledCases.cpp")
    add_custom_command(OUTPUT "${compiled_cases}"
        COMMAND "${JUDAS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/CompileRuntimeCases.mjs" "${compiled_cases}" "${compiled_inputs}"
        DEPENDS "${compiled_inputs}" tests/CompileRuntimeCases.mjs tests/CompiledSurface.js
            tests/compiled_language/standard_library.json tests/compiled_language/observations.json
            tests/compiled_language/calendar.json
            tests/compiled_language/migration_expectations.json ${compiled_examples} ${JUDAS_OBJECT_COMPILER_SOURCES}
            docs/judasjs/api-inventory.json src/scripting/Modules.json
        VERBATIM)
    set_source_files_properties("${compiled_cases}" PROPERTIES COMPILE_OPTIONS "-O0;-fno-fast-math;-ffp-contract=off")
    add_executable(judas_compiled_check EXCLUDE_FROM_ALL tests/CompiledRuntimeCheck.cpp "${compiled_cases}")
    if(TARGET judas_compiled_scripts)
        target_link_libraries(judas_compiled_check PRIVATE judas_native_engine)
    else()
        target_sources(judas_compiled_check PRIVATE ${JUDAS_COMPILED_VALUE_SOURCES})
    endif()
    target_link_libraries(judas_compiled_check PRIVATE judas_unicode judas_profiler ${CMAKE_DL_LIBS})
    # Test-only generated modules resolve the exact value ABI used by this
    # comparison binary. They are passed on a private inherited descriptor.
    target_link_options(judas_compiled_check PRIVATE "LINKER:--export-dynamic-symbol=*13JudasCompiled*")
    judas_warnings(judas_compiled_check)
endif()

# Compile the raw AI ownership probes exclusively into their two tests.
if(TARGET judas_utility_ai_script_tests AND TARGET judas_ai_reservation_script_tests)
    set(probes
        tests/fixtures/bindings/owner.js tests/fixtures/bindings/foreign.js
        tests/fixtures/bindings/raw-owner.js tests/fixtures/bindings/raw-foreign.js)
    file(GLOB probe_headers CONFIGURE_DEPENDS src/scripting/library/*.h)
    set(probe_unit "${CMAKE_CURRENT_BINARY_DIR}/JudasBindingProbes.cpp")
    add_custom_command(OUTPUT "${probe_unit}"
        COMMAND "${JUDAS_NODE}" tests/CompileBindingProbes.mjs "${probe_unit}" ${probes}
        DEPENDS ${probes} tests/CompileBindingProbes.mjs ${JUDAS_OBJECT_COMPILER_SOURCES}
            docs/judasjs/api-inventory.json src/scripting/Modules.json ${probe_headers}
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        VERBATIM)
    add_library(judas_binding_probes OBJECT EXCLUDE_FROM_ALL "${probe_unit}")
    target_link_libraries(judas_binding_probes PRIVATE judas_native_engine)
    foreach(target IN ITEMS judas_utility_ai_script_tests judas_ai_reservation_script_tests)
        target_sources(${target} PRIVATE $<TARGET_OBJECTS:judas_binding_probes>)
    endforeach()
endif()

if(TARGET judas_script_benchmark)
    set(benchmark_unit "${CMAKE_CURRENT_BINARY_DIR}/JudasScriptBenchmark.cpp")
    add_custom_command(OUTPUT "${benchmark_unit}"
        COMMAND "${JUDAS_NODE}" tests/CompileScriptBenchmark.mjs "${benchmark_unit}"
        DEPENDS tests/ScriptBenchmark.js tests/CompileScriptBenchmark.mjs ${JUDAS_OBJECT_COMPILER_SOURCES}
            docs/judasjs/api-inventory.json src/scripting/Modules.json
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        VERBATIM)
    target_sources(judas_script_benchmark PRIVATE "${benchmark_unit}")
endif()
