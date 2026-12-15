set(compiled_library "${CMAKE_CURRENT_BINARY_DIR}/JudasCompiledLibrary.cpp")
file(GLOB library_headers CONFIGURE_DEPENDS src/scripting/library/*.h)
add_custom_command(OUTPUT "${compiled_library}"
    COMMAND "${JUDAS_NODE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/native_objects.mjs"
        --library "${compiled_library}"
    DEPENDS ${JUDAS_OBJECT_COMPILER_SOURCES}
        src/scripting/Modules.json ${library_headers}
    VERBATIM)
target_sources(judas_compiled_scripts PRIVATE
    ${JUDAS_COMPILED_VALUE_SOURCES}
    src/scripting/compiled/BindingAdapter.cpp "${compiled_library}")
if(NOT ANDROID AND NOT EMSCRIPTEN)
    target_sources(judas_compiled_scripts PRIVATE src/scripting/compiled/ModImage.cpp)
endif()
target_include_directories(judas_compiled_scripts PRIVATE src ${SDL2_INCLUDE_DIRS}
    "${JUDAS_SCRIPTING_GENERATED_DIR}")
target_link_libraries(judas_compiled_scripts PRIVATE judas_graphics_caps
    ${JUDAS_ENGINE_DEPS} judas_profiler judas_unicode)
judas_warnings(judas_compiled_scripts)
set_source_files_properties("${compiled_library}" PROPERTIES COMPILE_OPTIONS "-O1;-fno-fast-math;-ffp-contract=off")
target_include_directories(judas_native_engine PUBLIC src ${SDL2_INCLUDE_DIRS})
target_include_directories(judas_native_engine SYSTEM PRIVATE third_party/cgltf)
target_link_libraries(judas_native_engine PUBLIC judas_graphics_caps
    ${JUDAS_ENGINE_DEPS} judas_profiler judas_unicode)
judas_warnings(judas_native_engine)
