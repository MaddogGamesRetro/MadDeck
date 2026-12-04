# MadDeck firmware - Waveshare RP2040-PiZero.
#
#   cmake -S firmware -B build-fw -G Ninja && cmake --build build-fw
#   -> build-fw/maddeck.uf2 (hold BOOT, plug USB, copy to the RPI-RP2 drive)
#
# Needs: arm-none-eabi-gcc, and the git submodules in third_party/.
cmake_minimum_required(VERSION 3.13)

get_filename_component(MADDECK_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

if(NOT DEFINED PICO_SDK_PATH AND NOT DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH "${MADDECK_ROOT}/third_party/pico-sdk")
endif()
set(PICO_BOARD waveshare_rp2040_pizero CACHE STRING "Board type")

include(${MADDECK_ROOT}/third_party/pico-sdk/external/pico_sdk_import.cmake)

project(maddeck_firmware C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

include(${MADDECK_ROOT}/cmake/maddeck.cmake)
include(${MADDECK_ROOT}/sdk/cart.cmake)

# ---- third-party libraries -------------------------------------------------
set(PICODVI_DIR ${MADDECK_ROOT}/third_party/PicoDVI/software)
add_subdirectory(${PICODVI_DIR}/libdvi libdvi)
add_subdirectory(${MADDECK_ROOT}/third_party/fatfs_sd/src fatfs_sd)

maddeck_add_wasm3(wasm3_fw)
target_link_libraries(wasm3_fw PRIVATE pico_stdlib)
# Cortex-M0+: small code pages, no float speed tricks needed.
target_compile_definitions(wasm3_fw PUBLIC d_m3CodePageAlignSize=1024 d_m3MaxFunctionStackHeight=2000)

# ---- built-in demo cart (compiled to wasm with the host clang) -------------
add_cart(hello_retro_builtin
    SOURCES ${MADDECK_ROOT}/examples/hello_retro/main.c
    TITLE   "Hello Retro"
    AUTHOR  "MadDeck")
get_target_property(BUILTIN_CART hello_retro_builtin CART_FILE)

# ---- firmware --------------------------------------------------------------
add_executable(maddeck
    main.c
    video.c
    audio_i2s.c
    pads.c
    storage.c
    hw_config.c
    builtin_cart.S
    ${MADDECK_HOST_SOURCES})

pico_generate_pio_header(maddeck ${CMAKE_CURRENT_LIST_DIR}/audio_i2s.pio)

target_include_directories(maddeck PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${MADDECK_INCLUDE_DIRS}
    ${PICODVI_DIR}/include)

target_compile_definitions(maddeck PRIVATE
    CONSOLE_FB_BPP=8
    NES_IN_RAM=1          # NES renderer + bus in SRAM (~7 KB), CPU stays in XIP flash
    VM_WASM_STACK_BYTES=8192
    MADDECK_BUILTIN_CART="${BUILTIN_CART}"
    PICO_STDIO_USB=0
    PICO_MALLOC_PANIC=0   # let wasm3 report out-of-memory instead of halting
    # PicoDVI: scanline buffers in striped RAM, TMDS encode on core 1
    DVI_VERTICAL_REPEAT=2
    DVI_N_TMDS_BUFFERS=3)

set_source_files_properties(builtin_cart.S PROPERTIES OBJECT_DEPENDS "${BUILTIN_CART}")
add_dependencies(maddeck hello_retro_builtin)

target_link_libraries(maddeck
    pico_stdlib
    pico_multicore
    pico_rand
    pico_flash
    hardware_flash
    hardware_dma
    hardware_pio
    hardware_irq
    hardware_vreg
    libdvi
    no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
    wasm3_fw)

pico_enable_stdio_uart(maddeck 1)
pico_enable_stdio_usb(maddeck 0)
pico_set_program_name(maddeck "MadDeck")
pico_add_extra_outputs(maddeck)
