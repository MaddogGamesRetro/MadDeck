# Cross-build cartcheck for the RP2040's CPU (Cortex-M0+, bare metal, newlib)
# and run it under QEMU, so `ctest` checks that carts execute bit-for-bit the
# same on the console's CPU as on the PC - without a board attached.
#
#   cmake -S . -B build-m0 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-cortex-m0plus-qemu.cmake
#   cmake --build build-m0 && ctest --test-dir build-m0
#
# Needs: gcc-arm-none-eabi libnewlib-arm-none-eabi qemu-system-arm
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR cortex-m0plus)
set(CMAKE_C_COMPILER arm-none-eabi-gcc)
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_C_FLAGS_INIT "-mcpu=cortex-m0plus -mthumb")
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(MADDECK_BAREMETAL ON CACHE BOOL "bare-metal build: cartcheck only")

get_filename_component(_maddeck_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(CMAKE_CROSSCOMPILING_EMULATOR "${_maddeck_root}/tools/cartcheck/qemu-run.sh")
