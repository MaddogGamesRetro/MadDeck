cmake_minimum_required(VERSION 3.16)
project(maddeck C)

# Desktop build: simulator + example carts. The RP2040 firmware is a separate
# cross-compiled project in firmware/ (it needs the Pico SDK toolchain).

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

include(cmake/maddeck.cmake)
include(sdk/cart.cmake)

option(MADDECK_BUILD_SIM "Build the SDL2 desktop simulator" ON)
if(MADDECK_BUILD_SIM)
    add_subdirectory(sim)
endif()

add_subdirectory(examples)

enable_testing()
add_test(NAME pack_cart_selftest
         COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_pack_cart.py)
if(MADDECK_BUILD_SIM)
    add_test(NAME sim_hello_retro_smoke
             COMMAND console_sim ${MADDECK_CART_DIR}/hello_retro.cart --headless --frames 600
                     --input "120:0008,130:0000,200:0101,400:0080" --saves ${CMAKE_BINARY_DIR}/test_saves)

    # Optional: point these at your own ROMs (ROMs are never committed), e.g.
    #   cmake -B build -DMADDECK_TEST_NES_ROM=~/roms/neonshore.nes
    set(MADDECK_TEST_NES_ROM "" CACHE FILEPATH "NES ROM for the headless NES smoke test")
    set(MADDECK_TEST_SNES_ROM "" CACHE FILEPATH "SNES ROM for the libretro smoke test (needs a core)")
    if(MADDECK_TEST_NES_ROM)
        add_test(NAME sim_nes_rom_smoke
                 COMMAND console_sim ${MADDECK_TEST_NES_ROM} --headless --frames 600
                         --input "150:0008,154:0000,260:0008,264:0000" --saves ${CMAKE_BINARY_DIR}/test_saves)
    endif()
    if(MADDECK_TEST_SNES_ROM)
        add_test(NAME sim_snes_rom_smoke
                 COMMAND console_sim ${MADDECK_TEST_SNES_ROM} --headless --frames 600
                         --saves ${CMAKE_BINARY_DIR}/test_saves)
    endif()
endif()
