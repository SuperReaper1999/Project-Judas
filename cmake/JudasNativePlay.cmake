# Keep a native authoring session on the same object implementation as an
# export. Editor tools and ordinary test binaries still have a mixed target.
set_property(TARGET judas_editor PROPERTY JUDAS_COMPILED_EDITOR ON)
target_sources(judas_editor PRIVATE src/editor/NativePlay.cpp)
target_compile_definitions(judas_editor PRIVATE JUDAS_NATIVE_PLAY=1)
target_include_directories(judas_editor PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(judas_editor PRIVATE ${CMAKE_DL_LIBS})
# Generated modules use the host's value runtime. Expose only that namespace.
target_link_options(judas_editor PRIVATE "LINKER:--export-dynamic-symbol=*13JudasCompiled*"
    "LINKER:-Map,${CMAKE_CURRENT_BINARY_DIR}/judas-editor.map")

add_executable(judas_editor_mixed EXCLUDE_FROM_ALL src/editor/EditorMain.cpp)
target_link_libraries(judas_editor_mixed PRIVATE judas_editor_core)
judas_warnings(judas_editor_mixed)

# A process built against old headers must never load freshly generated code
# with a different C++ layout. Pin the emitter and the engine's library as well.
file(GLOB play_library_headers RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS src/scripting/library/*.h)
set(play_inputs ${JUDAS_OBJECT_COMPILER_SOURCES} scripts/native_play.mjs
    src/scripting/compiled/StandardLibrary.h src/scripting/compiled/Integers.h
    src/scripting/compiled/Values.h src/scripting/compiled/StandardLibrary.js
    docs/judasjs/api-inventory.json src/scripting/Modules.json ${play_library_headers})
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${play_inputs})
set(play_hashes "")
foreach(input IN LISTS play_inputs)
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${input}" play_hash)
    string(APPEND play_hashes "${play_hash}")
endforeach()
string(SHA256 play_stamp "${play_hashes}")
list(JOIN play_inputs "\",\"" play_files)
separate_arguments(play_flags UNIX_COMMAND "${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}")
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    list(APPEND play_flags -fno-gnu-unique)
endif()
set(play_args "")
foreach(flag IN LISTS play_flags)
    string(APPEND play_args "R\"arg(${flag})arg\",")
endforeach()
configure_file(cmake/JudasNativePlayConfig.h.in generated/JudasNativePlayConfig.h @ONLY)
