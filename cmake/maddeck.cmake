# cmake/maddeck.cmake - source lists shared by the simulator and the firmware.
include_guard(GLOBAL)

get_filename_component(MADDECK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

set(MADDECK_HOST_SOURCES
    ${MADDECK_ROOT}/host/cart_format.c
    ${MADDECK_ROOT}/host/gfx.c
    ${MADDECK_ROOT}/host/menu.c
    ${MADDECK_ROOT}/host/vm_wasm.c
    ${MADDECK_ROOT}/host/sys_core.c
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

# ---- MadDeck patch: Wasm call-depth limit ----------------------------------
# wasm3 bounds the Wasm *value* stack but not native C recursion: every Wasm
# call nests ~300 bytes of C stack on a Cortex-M0+. Without a limit, a cart
# that recurses deeply works on a PC and crashes the RP2040. So every host
# gets the same limit, and exceeding it traps with "[trap] stack overflow"
# everywhere. The pinned submodule stays pristine: a patched copy of the
# sources is generated in the build tree at configure time.
set(MADDECK_WASM_MAX_CALL_DEPTH 64)
set(WASM3_PATCHED_DIR ${CMAKE_BINARY_DIR}/wasm3-patched)
file(GLOB _w3_files ${WASM3_DIR}/*.c ${WASM3_DIR}/*.h)
file(MAKE_DIRECTORY ${WASM3_PATCHED_DIR})
foreach(_f ${_w3_files})
    get_filename_component(_n ${_f} NAME)
    file(READ ${_f} _src)
    if(_n STREQUAL "m3_exec.h")
        set(_a "    if (LIKELY ((void *) (_sp + function->maxStackSlots) < _mem->maxStack))")
        string(FIND "${_src}" "${_a}" _ia)
        string(FIND "${_src}" "#endif\n\n        m3ret_t r = nextOpImpl ();" _ib)
        if(_ia EQUAL -1 OR _ib EQUAL -1)
            message(FATAL_ERROR "wasm3 call-depth patch: anchors not found (wasm3 not v0.5.0?)")
        endif()
        string(REPLACE "${_a}"
            "    if (LIKELY ((void *) (_sp + function->maxStackSlots) < _mem->maxStack) && LIKELY (m3_maddeck_call_depth < d_m3MaxCallDepth))"
            _src "${_src}")
        string(REPLACE "#endif\n\n        m3ret_t r = nextOpImpl ();"
            "#endif\n\n        if (++m3_maddeck_call_depth > m3_maddeck_call_depth_max) m3_maddeck_call_depth_max = m3_maddeck_call_depth;\n        m3ret_t r = nextOpImpl ();\n        --m3_maddeck_call_depth;"
            _src "${_src}")
        string(REPLACE "d_m3BeginExternC\n"
            "d_m3BeginExternC\n\n/* MadDeck: Wasm call-depth limit (cmake/maddeck.cmake) */\nextern u32 m3_maddeck_call_depth, m3_maddeck_call_depth_max;\n"
            _src "${_src}")
    endif()
    file(WRITE ${WASM3_PATCHED_DIR}/${_n}.tmp "${_src}")
    file(COPY_FILE ${WASM3_PATCHED_DIR}/${_n}.tmp ${WASM3_PATCHED_DIR}/${_n} ONLY_IF_DIFFERENT)
    file(REMOVE ${WASM3_PATCHED_DIR}/${_n}.tmp)
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${WASM3_DIR}/m3_exec.h)

# Only the interpreter core; no WASI (carts may import nothing but sys_v1).
set(WASM3_SOURCES
    ${WASM3_PATCHED_DIR}/m3_bind.c
    ${WASM3_PATCHED_DIR}/m3_code.c
    ${WASM3_PATCHED_DIR}/m3_compile.c
    ${WASM3_PATCHED_DIR}/m3_core.c
    ${WASM3_PATCHED_DIR}/m3_emit.c
    ${WASM3_PATCHED_DIR}/m3_env.c
    ${WASM3_PATCHED_DIR}/m3_exec.c
    ${WASM3_PATCHED_DIR}/m3_function.c
    ${WASM3_PATCHED_DIR}/m3_info.c
    ${WASM3_PATCHED_DIR}/m3_module.c
    ${WASM3_PATCHED_DIR}/m3_parse.c
    ${MADDECK_ROOT}/host/wasm3_limits.c)

# One Wasm3 configuration for EVERY host (Linux, Windows, RP2040, ...).
# wasm3 otherwise picks per-platform defaults (e.g. smaller stack-height and
# constant-table limits on embedded targets), and then a cart could load on
# the PC but be rejected by the console. Pin every knob that changes which
# carts load or how they run; the code page size is pinned too, so heap
# measurements on any host match the console.
set(WASM3_DEFINES
    d_m3MaxLinearMemoryPages=1          # carts get exactly one 64 KiB page
    d_m3CodePageAlignSize=1024          # small code pages (the RP2040's RAM layout)
    d_m3MaxFunctionStackHeight=512      # per-function operand limit (sizes an ~3 KB compiler workspace)
    d_m3MaxConstantTableSize=120
    d_m3Use32BitSlots=1                 # same slot size on 32- and 64-bit hosts
    d_m3HasFloat=1                      # f32/f64 everywhere (soft-float on the M0+)
    d_m3SkipStackCheck=0                # stack overflow traps, never corrupts
    d_m3SkipMemoryBoundsCheck=0         # out-of-bounds traps everywhere
    d_m3VerboseErrorMessages=1          # same trap messages everywhere
    d_m3EnableStrace=0
    d_m3LogOutput=0
    d_m3MaxCallDepth=${MADDECK_WASM_MAX_CALL_DEPTH})

# Host-side runtime limits, also identical everywhere (see docs/cart_format.md):
# the Wasm value stack per cart. The RP2040's RAM sets the size.
set(MADDECK_VM_DEFINES VM_WASM_STACK_BYTES=8192)

# The RP2040 is the reference for resources (tools/cartcheck checks every cart
# against these on the Cortex-M0+ build): native C stack for the main loop and
# the cart, and the heap a cart may use once the firmware has started.
set(MADDECK_NATIVE_STACK_BYTES 20480)
set(MADDECK_CART_HEAP_BYTES 122880)      # 120 KB for wasm3 + the cart's 64 KiB memory
set(MADDECK_FIRMWARE_HEAP_RESERVE 8192)  # the firmware's own allocations while a cart runs
list(APPEND MADDECK_VM_DEFINES MADDECK_NATIVE_STACK_BYTES=${MADDECK_NATIVE_STACK_BYTES})

function(maddeck_add_wasm3 target)
    add_library(${target} STATIC ${WASM3_SOURCES})
    target_include_directories(${target} PUBLIC ${WASM3_PATCHED_DIR})
    target_compile_definitions(${target} PUBLIC ${WASM3_DEFINES} ${MADDECK_VM_DEFINES})
    # -ffp-contract=off: never fuse a*b+c (aarch64/x86 FMA) - Wasm rounds each op.
    target_compile_options(${target} PRIVATE -O2 -w -ffp-contract=off)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(i[3-6]86|x86)$")
        # 32-bit x86: SSE2 doubles, not x87 80-bit intermediates
        target_compile_options(${target} PRIVATE -msse2 -mfpmath=sse)
    endif()
endfunction()
