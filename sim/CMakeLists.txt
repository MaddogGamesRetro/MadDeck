find_package(SDL2 REQUIRED)

maddeck_add_wasm3(wasm3_sim)

add_executable(console_sim main.c libretro_host.c ${MADDECK_HOST_SOURCES})
target_include_directories(console_sim PRIVATE ${MADDECK_INCLUDE_DIRS} ${MADDECK_ROOT}/third_party/libretro)
target_compile_definitions(console_sim PRIVATE CONSOLE_FB_BPP=16)
target_compile_options(console_sim PRIVATE -Wall -Wextra -Wno-unused-parameter)
if(TARGET SDL2::SDL2)
    target_link_libraries(console_sim PRIVATE SDL2::SDL2 wasm3_sim m ${CMAKE_DL_LIBS})
else()
    target_include_directories(console_sim PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(console_sim PRIVATE ${SDL2_LIBRARIES} wasm3_sim m ${CMAKE_DL_LIBS})
endif()
