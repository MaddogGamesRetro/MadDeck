# Cross-build the simulator and cartcheck for 64-bit Windows from Debian/Ubuntu.
#
#   sudo apt install mingw-w64            # (and wine, to run the tests)
#   tools/fetch_sdl2_mingw.sh             # SDL2 for Windows -> third_party/SDL2-mingw
#   cmake -S . -B build-win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-mingw-w64.cmake
#   cmake --build build-win               # -> build-win/sim/console_sim.exe + SDL2.dll
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(_mingw x86_64-w64-mingw32)
find_program(CMAKE_C_COMPILER NAMES ${_mingw}-gcc-posix ${_mingw}-gcc REQUIRED)
find_program(CMAKE_RC_COMPILER NAMES ${_mingw}-windres)

get_filename_component(_maddeck_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(MADDECK_SDL2_MINGW "${_maddeck_root}/third_party/SDL2-mingw/${_mingw}" CACHE PATH "SDL2 mingw dev package")
set(CMAKE_FIND_ROOT_PATH /usr/${_mingw} "${MADDECK_SDL2_MINGW}")
set(CMAKE_PREFIX_PATH "${MADDECK_SDL2_MINGW}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# No MinGW runtime DLLs to ship: link libgcc/winpthread statically.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")

find_program(MADDECK_WINE NAMES wine wine64)
if(MADDECK_WINE)
    set(CMAKE_CROSSCOMPILING_EMULATOR "${MADDECK_WINE}")
endif()
