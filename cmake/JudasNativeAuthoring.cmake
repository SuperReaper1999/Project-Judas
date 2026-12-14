# Keep installed hosts separate from the normal checkout-based tools.
function(judas_installed_tool target name)
    add_executable(${target} EXCLUDE_FROM_ALL ${ARGN})
    set_target_properties(${target} PROPERTIES JUDAS_COMPILED_EDITOR TRUE
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/authoring" OUTPUT_NAME "${name}")
    target_link_libraries(${target} PRIVATE judas_sdk_host)
    target_link_options(${target} PRIVATE "${judas_host_abi}")
    judas_warnings(${target})
    install(TARGETS ${target} RUNTIME DESTINATION bin COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
endfunction()

judas_installed_tool(judas_sdk_editor judas_editor src/editor/EditorMain.cpp)
target_link_libraries(judas_sdk_editor PRIVATE judas_editor_core)
judas_installed_tool(judas_sdk_export judas_export src/ExportMain.cpp)
judas_installed_tool(judas_sdk_mod judas_mod tools/ModTool.cpp)
target_link_libraries(judas_sdk_mod PRIVATE judas_world_authoring)
target_compile_definitions(judas_sdk_mod PRIVATE JUDAS_COMPILED_OBJECTS=1)
judas_installed_tool(judas_sdk_runtime judas ${JUDAS_PLAYER_SOURCES})
target_compile_definitions(judas_sdk_runtime PRIVATE JUDAS_RUNTIME_BUILD_CONFIG="$<CONFIG>")
# Record the actual host link inputs. The staged game replaces the two
# interactive host objects with its own generated registry.
set(recorder "${CMAKE_SOURCE_DIR}/tools/stage_native_authoring.py")
set_property(TARGET judas_sdk_runtime PROPERTY CXX_LINKER_LAUNCHER
    "${Python3_EXECUTABLE};-B;${recorder};--record;${CMAKE_BINARY_DIR}/authoring/link.json")
set_property(TARGET judas_sdk_runtime APPEND PROPERTY LINK_DEPENDS "${recorder}")
add_custom_target(judas_native_authoring DEPENDS judas_sdk_script_check
    judas_sdk_editor judas_sdk_export judas_sdk_runtime judas_sdk_mod)
install(PROGRAMS scripts/compile_installed_game.py DESTINATION bin RENAME judas_compile_game
    COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
install(FILES src/scripting/compiled/Numeric.h src/scripting/compiled/ArrayGuards.h
    DESTINATION share/judas/compiler/src/scripting/compiled COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
install(DIRECTORY assets/fonts assets/branding assets/editor DESTINATION assets
    COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
install(FILES LICENSE DESTINATION . COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
install(FILES third_party/RUNTIME_NOTICES.txt DESTINATION third_party COMPONENT JudasAuthoring EXCLUDE_FROM_ALL)
