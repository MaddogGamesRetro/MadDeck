# cartcheck: headless conformance runner (see cartcheck.c). Builds for the
# host, for Windows (cmake/toolchain-mingw-w64.cmake) and for bare-metal
# Cortex-M0+ under QEMU (cmake/toolchain-cortex-m0plus-qemu.cmake).
maddeck_add_wasm3(wasm3_cartcheck)

add_executable(cartcheck
    cartcheck.c
    ${MADDECK_ROOT}/host/cart_format.c
    ${MADDECK_ROOT}/host/gfx.c
    ${MADDECK_ROOT}/host/vm_wasm.c
    ${MADDECK_ROOT}/host/sys_core.c)
target_include_directories(cartcheck PRIVATE ${MADDECK_INCLUDE_DIRS})
target_compile_definitions(cartcheck PRIVATE CONSOLE_FB_BPP=16)
target_link_libraries(cartcheck PRIVATE wasm3_cartcheck)
if(NOT MADDECK_BAREMETAL)
    target_compile_options(cartcheck PRIVATE -Wall -Wextra -Wno-unused-parameter)
    if(NOT WIN32)
        target_link_libraries(cartcheck PRIVATE m)
    endif()
else()
    target_sources(cartcheck PRIVATE baremetal/startup.c)
    target_compile_definitions(cartcheck PRIVATE CARTCHECK_BAREMETAL=1)
    target_link_options(cartcheck PRIVATE
        --specs=rdimon.specs -T${CMAKE_CURRENT_SOURCE_DIR}/baremetal/mps2.ld -Wl,--gc-sections)
    target_link_libraries(cartcheck PRIVATE m)
endif()
