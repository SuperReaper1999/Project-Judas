# Pinned QuickJS-NG core; intentionally excludes libc (filesystem/process modules).
add_library(judas_quickjs STATIC third_party/quickjs/quickjs.c third_party/quickjs/dtoa.c
    third_party/quickjs/libregexp.c third_party/quickjs/libunicode.c)
set_target_properties(judas_quickjs PROPERTIES C_STANDARD 11 C_EXTENSIONS ON)
target_compile_definitions(judas_quickjs PRIVATE _GNU_SOURCE QUICKJS_NG_BUILD)
target_include_directories(judas_quickjs SYSTEM PUBLIC third_party/quickjs)
target_link_libraries(judas_quickjs PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
if(NOT WIN32)
    target_link_libraries(judas_quickjs PUBLIC m)
endif()
