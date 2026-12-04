/* platform.h - the few POSIX calls the simulator uses, mapped onto Windows
 * (mingw-w64) so console_sim builds and runs the same on both. Include it
 * after the system headers. */
#ifndef SIM_PLATFORM_H
#define SIM_PLATFORM_H

#ifdef _WIN32
#  include <direct.h>
#  include <string.h>
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#  define mkdir(path, mode) _mkdir(path)
#  define LIBRETRO_EXT "dll"
#  define RTLD_NOW 0
#  define RTLD_LOCAL 0
static inline void *dlopen(const char *path, int flags) { (void)flags; return (void *)LoadLibraryA(path); }
static inline void *dlsym(void *h, const char *name) { return (void *)GetProcAddress((HMODULE)h, name); }
static inline int dlclose(void *h) { return FreeLibrary((HMODULE)h) ? 0 : -1; }
static inline const char *dlerror(void) { return "LoadLibrary failed (missing DLL or wrong architecture)"; }
#else
#  include <dlfcn.h>
#  include <strings.h>
#  define LIBRETRO_EXT "so"
#endif

#endif
