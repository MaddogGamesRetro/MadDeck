# cmake/maddeck.cmake - source lists shared by the simulator and the firmware.
include_guard(GLOBAL)

get_filename_component(MADDECK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

set(MADDECK_HOST_SOURCES
    ${MADDECK_ROOT}/host/cart_format.c
    ${MADDECK_ROOT}/host/gfx.c
    ${MADDECK_ROOT}/host/menu.c
    ${MADDECK_ROOT}/host/vm_wasm.c
    ${MADDECK_ROOT}/host/nes_runner.c
    ${MADDECK_ROOT}/host/nes/nes.c)

set(MADDECK_INCLUDE_DIRS
    ${MADDECK_ROOT}/spec
    ${MADDECK_ROOT}/sdk
    ${MADDECK_ROOT}/host)

set(WASM3_DIR ${MADDECK_ROOT}/third_party/wasm3/source)
if(NOT EXISTS ${WASM3_DIR}/wasm3.h)
    message(FATAL_ERROR "wasm3 missing: run `git submodule update --init third_party/wasm3`")
endif()

# Only the interpreter core; no WASI (carts may import nothing but sys_v1).
set(WASM3_SOURCES
    ${WASM3_DIR}/m3_bind.c
    ${WASM3_DIR}/m3_code.c
    ${WASM3_DIR}/m3_compile.c
    ${WASM3_DIR}/m3_core.c
    ${WASM3_DIR}/m3_emit.c
    ${WASM3_DIR}/m3_env.c
    ${WASM3_DIR}/m3_exec.c
    ${WASM3_DIR}/m3_function.c
    ${WASM3_DIR}/m3_info.c
    ${WASM3_DIR}/m3_module.c
    ${WASM3_DIR}/m3_parse.c)

# Identical limits on every host so a cart behaves the same everywhere.
set(WASM3_DEFINES
    d_m3MaxLinearMemoryPages=1
    d_m3LogOutput=0)

function(maddeck_add_wasm3 target)
    add_library(${target} STATIC ${WASM3_SOURCES})
    target_include_directories(${target} PUBLIC ${WASM3_DIR})
    target_compile_definitions(${target} PUBLIC ${WASM3_DEFINES})
    target_compile_options(${target} PRIVATE -O2 -w)
endfunction()
