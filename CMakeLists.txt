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

option(MADDECK_BAREMETAL "Bare-metal cross build (cartcheck only, see cmake/toolchain-cortex-m0plus-qemu.cmake)" OFF)
if(MADDECK_BAREMETAL)
    set(MADDECK_BUILD_SIM OFF CACHE BOOL "" FORCE)
endif()
option(MADDECK_BUILD_SIM "Build the SDL2 desktop simulator" ON)
if(MADDECK_BUILD_SIM)
    add_subdirectory(sim)
endif()

add_subdirectory(examples)
add_subdirectory(tests/vmtest)
add_subdirectory(tools/cartcheck)

enable_testing()
add_test(NAME pack_cart_selftest
         COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/test_pack_cart.py)

# Conformance: every platform must produce the digests in tests/conformance/.
# (Cross builds run these through CMAKE_CROSSCOMPILING_EMULATOR: QEMU or Wine.)
foreach(cc vmtest hello_retro)
    # (Python by path, not as a target: CTest would run a target through the emulator)
    add_test(NAME conformance_${cc}
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/cartcheck/compare.py
                     ${CMAKE_SOURCE_DIR}/tests/conformance/${cc}.expected
                     --stack-budget ${MADDECK_NATIVE_STACK_BYTES} --heap-budget ${MADDECK_CART_HEAP_BYTES} --
                     ${CMAKE_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:cartcheck> ${MADDECK_CART_DIR}/${cc}.cart
                     @${CMAKE_SOURCE_DIR}/tests/conformance/${cc}.args)
endforeach()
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
