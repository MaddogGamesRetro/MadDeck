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
endif()
