# sdk/cart.cmake - build MadDeck .cart files from C sources.
#
#   include(sdk/cart.cmake)
#   add_cart(my_game SOURCES main.c TITLE "My Game" AUTHOR "me")
#
# Produces ${MADDECK_CART_DIR}/my_game.cart (default: <build>/carts). Carts are
# WebAssembly MVP modules built with the host's clang + wasm-ld, so the same
# file runs on the simulator and on every hardware revision.

include_guard(GLOBAL)

set(MADDECK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." CACHE INTERNAL "")
get_filename_component(MADDECK_ROOT "${MADDECK_ROOT}" ABSOLUTE)

find_program(MADDECK_CART_CLANG NAMES clang clang-20 clang-19 clang-18 clang-17
             DOC "clang with the wasm32 target (for building carts)")
find_package(Python3 REQUIRED COMPONENTS Interpreter)

if(NOT MADDECK_CART_CLANG)
    message(FATAL_ERROR "clang not found: install clang and lld (Debian: apt install clang lld)")
endif()

set(MADDECK_CART_DIR "${CMAKE_BINARY_DIR}/carts" CACHE PATH "Where built .cart files go")

set(MADDECK_CART_CFLAGS
    --target=wasm32 -mcpu=mvp -Os -std=c11 -Wall -Wextra -Wno-unused-parameter
    -nostdlib -ffreestanding -fvisibility=hidden
    -I${MADDECK_ROOT}/spec -I${MADDECK_ROOT}/sdk)
set(MADDECK_CART_LDFLAGS
    -Wl,--no-entry -Wl,--strip-all -Wl,--gc-sections
    -Wl,--initial-memory=65536 -Wl,--max-memory=65536
    -Wl,-z,stack-size=8192)

function(add_cart target)
    cmake_parse_arguments(CART "" "TITLE;AUTHOR;ASSETS" "SOURCES" ${ARGN})
    if(NOT CART_TITLE)
        set(CART_TITLE "${target}")
    endif()
    set(srcs)
    foreach(s ${CART_SOURCES})
        get_filename_component(abs "${s}" ABSOLUTE)
        list(APPEND srcs "${abs}")
    endforeach()
    list(APPEND srcs "${MADDECK_ROOT}/sdk/cart_rt.c")

    set(wasm "${CMAKE_CURRENT_BINARY_DIR}/${target}.wasm")
    set(cart "${MADDECK_CART_DIR}/${target}.cart")

    add_custom_command(
        OUTPUT "${wasm}"
        COMMAND "${MADDECK_CART_CLANG}" ${MADDECK_CART_CFLAGS} ${MADDECK_CART_LDFLAGS} -o "${wasm}" ${srcs}
        DEPENDS ${srcs} "${MADDECK_ROOT}/spec/cart_v1.h" "${MADDECK_ROOT}/sdk/font5x7.h"
        COMMENT "Compiling cart ${target} -> wasm32"
        VERBATIM)

    set(pack_args "${MADDECK_ROOT}/tools/pack_cart.py" "${wasm}" -o "${cart}"
                  --title "${CART_TITLE}" --author "${CART_AUTHOR}")
    set(pack_deps "${wasm}" "${MADDECK_ROOT}/tools/pack_cart.py")
    if(CART_ASSETS)
        get_filename_component(assets "${CART_ASSETS}" ABSOLUTE)
        list(APPEND pack_args --assets "${assets}")
        list(APPEND pack_deps "${assets}")
    endif()

    add_custom_command(
        OUTPUT "${cart}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${MADDECK_CART_DIR}"
        COMMAND Python3::Interpreter ${pack_args}
        DEPENDS ${pack_deps}
        COMMENT "Packing ${target}.cart"
        VERBATIM)

    add_custom_target(${target} ALL DEPENDS "${cart}")
    set_target_properties(${target} PROPERTIES CART_FILE "${cart}")
endfunction()
