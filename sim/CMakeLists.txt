find_package(SDL2 REQUIRED)

maddeck_add_wasm3(wasm3_sim)

add_executable(console_sim main.c libretro_host.c ${MADDECK_HOST_SOURCES})
target_include_directories(console_sim PRIVATE ${MADDECK_INCLUDE_DIRS} ${MADDECK_ROOT}/third_party/libretro)
target_compile_definitions(console_sim PRIVATE CONSOLE_FB_BPP=16)
target_compile_options(console_sim PRIVATE -Wall -Wextra -Wno-unused-parameter)
if(WIN32)
    # mingw-w64 cross build (cmake/toolchain-mingw-w64.cmake): SDL2main provides
    # WinMain; SDL2.dll is copied next to console_sim.exe.
    target_link_libraries(console_sim PRIVATE SDL2::SDL2main SDL2::SDL2 wasm3_sim)
    add_custom_command(TARGET console_sim POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:console_sim>
        VERBATIM)
elseif(TARGET SDL2::SDL2)
    target_link_libraries(console_sim PRIVATE SDL2::SDL2 wasm3_sim m ${CMAKE_DL_LIBS})
else()
    target_include_directories(console_sim PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(console_sim PRIVATE ${SDL2_LIBRARIES} wasm3_sim m ${CMAKE_DL_LIBS})
endif()
