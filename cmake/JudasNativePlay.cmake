# A single loader object serves the source editor, player, exporter and tools.
# Only the host exports the native value ABI. The fixed player supplies its
# registry at link time and never pulls in the source loader or compiler.
add_library(judas_desktop_host OBJECT src/scripting/compiled/DesktopHost.cpp src/scripting/compiled/DesktopDebugger.cpp)
target_include_directories(judas_desktop_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(judas_desktop_host PRIVATE judas_native_engine)
judas_warnings(judas_desktop_host)
set(judas_host_abi "LINKER:--export-dynamic-symbol=*13JudasCompiled*")
target_link_options(judas_editor PRIVATE "LINKER:-Map,${CMAKE_CURRENT_BINARY_DIR}/judas-editor.map")
target_sources(judas_engine INTERFACE "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:$<TARGET_OBJECTS:judas_desktop_host>>")
target_link_options(judas_engine INTERFACE "${judas_host_abi}")
target_link_libraries(judas_engine INTERFACE ${CMAKE_DL_LIBS})

# A process built against old headers must never load freshly generated code
# with a different C++ layout. Pin the emitter and the engine's library as well.
file(GLOB play_library_headers RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" CONFIGURE_DEPENDS src/scripting/library/*.h)
set(play_inputs ${JUDAS_OBJECT_COMPILER_SOURCES} scripts/native_play.mjs scripts/authoring_node.sh
    src/scripting/compiled/StandardLibrary.h src/scripting/compiled/Integers.h
    src/scripting/compiled/Numeric.h src/scripting/compiled/ArrayGuards.h
    src/scripting/compiled/Values.h src/scripting/compiled/ObjectRef.h
    src/scripting/compiled/Debug.h src/scripting/compiled/StandardLibrary.js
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
# The fixed player needs only the ABI fingerprint, never compiler paths.
string(SHA256 mod_abi "${play_stamp}|${play_args}|${CMAKE_CXX_COMPILER_ID}|${CMAKE_CXX_COMPILER_VERSION}|${CMAKE_SYSTEM_PROCESSOR}")
set_property(SOURCE src/scripting/compiled/ModImage.cpp APPEND PROPERTY
    COMPILE_DEFINITIONS "JUDAS_MOD_ABI=\"${mod_abi}\"")
configure_file(cmake/JudasNativePlayConfig.h.in generated/JudasNativePlayConfig.h @ONLY)

add_library(judas_sdk_host OBJECT EXCLUDE_FROM_ALL
    src/scripting/compiled/DesktopHost.cpp src/scripting/compiled/DesktopDebugger.cpp)
target_include_directories(judas_sdk_host PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(judas_sdk_host PRIVATE JUDAS_BIN_DIRECTORY=1)
target_link_libraries(judas_sdk_host PUBLIC judas_native_engine ${CMAKE_DL_LIBS})
judas_warnings(judas_sdk_host)
add_executable(judas_sdk_script_check EXCLUDE_FROM_ALL tools/ScriptCheck.cpp)
target_link_libraries(judas_sdk_script_check PRIVATE judas_sdk_host)
target_link_options(judas_sdk_script_check PRIVATE "${judas_host_abi}")
judas_warnings(judas_sdk_script_check)
install(TARGETS judas_sdk_script_check RUNTIME DESTINATION bin
    COMPONENT JudasScriptCompiler EXCLUDE_FROM_ALL)
# Build-tree tools and relocated tools load the identical, pinned compiler
# beside their executables. No path search or checkout rescue on missing files.
set(parser "tools/verification/node_modules/typescript")
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/${parser}/lib/typescript.js")
    message(FATAL_ERROR "JudasJS needs the pinned parser. Run npm ci --ignore-scripts --prefix tools/verification")
endif()
set(compiler_dir "share/judas/compiler")
foreach(input IN LISTS play_inputs)
    configure_file("${input}" "${compiler_dir}/${input}" COPYONLY)
endforeach()
foreach(input IN ITEMS lib/typescript.js LICENSE.txt ThirdPartyNoticeText.txt)
    get_filename_component(filename "${input}" NAME)
    configure_file("${parser}/${input}" "${compiler_dir}/parser/${filename}" COPYONLY)
endforeach()
function(judas_install_compiler_inputs component)
    foreach(input IN LISTS play_inputs)
        get_filename_component(folder "${input}" DIRECTORY)
        install(FILES "${CMAKE_BINARY_DIR}/${compiler_dir}/${input}" DESTINATION "${compiler_dir}/${folder}"
            COMPONENT ${component} EXCLUDE_FROM_ALL)
    endforeach()
    foreach(filename IN ITEMS typescript.js LICENSE.txt ThirdPartyNoticeText.txt)
        install(FILES "${CMAKE_BINARY_DIR}/${compiler_dir}/parser/${filename}" DESTINATION "${compiler_dir}/parser"
            COMPONENT ${component} EXCLUDE_FROM_ALL)
    endforeach()
endfunction()
judas_install_compiler_inputs(JudasScriptCompiler)
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.21)
    include(cmake/JudasNativeAuthoring.cmake)
endif()
