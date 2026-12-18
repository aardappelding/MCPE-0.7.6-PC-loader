cmake_minimum_required(VERSION 3.20)
project(mcpe076_pcport C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "Must build 32-bit. Use: cmake --preset debug")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(SHIM_DIR ${CMAKE_BINARY_DIR}/shims)

# ---------------------------------------------------------------------------
# Shim libraries. Each gets the exact soname libminecraftpe.so asks for
# (libc.so, liblog.so, ...) and lands in build/shims/.
# ---------------------------------------------------------------------------
function(add_shim target soname_base)
  add_library(${target} SHARED ${ARGN})
  set_target_properties(${target} PROPERTIES
    OUTPUT_NAME ${soname_base}
    PREFIX "lib"
    LIBRARY_OUTPUT_DIRECTORY ${SHIM_DIR}
    C_VISIBILITY_PRESET default)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-unused-parameter
    -fno-builtin -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0)
  target_link_options(${target} PRIVATE -Wl,-z,defs)
endfunction()

# Bionic libc compatibility (stdio, ctype, pthread, stat, ...)
add_shim(shim_libc c src/shims/libc/libc_shim.c)
target_link_libraries(shim_libc PRIVATE dl)

add_shim(shim_liblog log src/shims/liblog/log.c)
add_shim(shim_libandroid android src/shims/libandroid/android.c)
add_shim(shim_libEGL EGL src/shims/libEGL/egl.c)
add_shim(shim_libOpenSLES OpenSLES src/shims/libOpenSLES/opensles.c)
target_link_libraries(shim_libOpenSLES PRIVATE m)

add_shim(shim_libGLESv1_CM GLESv1_CM src/shims/libGLESv1_CM/gles.c)
target_link_options(shim_libGLESv1_CM PRIVATE -Wl,--no-as-needed -l:libGL.so.1 -Wl,--as-needed)

# Pass-throughs: empty libraries whose only job is to pull in the real lib.
add_shim(shim_libm m src/shims/passthrough/empty.c)
target_link_options(shim_libm PRIVATE -Wl,--no-as-needed -l:libm.so.6 -Wl,--as-needed)
add_shim(shim_libz z src/shims/passthrough/empty.c)
target_link_options(shim_libz PRIVATE -Wl,--no-as-needed -l:libz.so.1 -Wl,--as-needed)
add_shim(shim_libdl dl src/shims/passthrough/empty.c)
add_shim(shim_libstdcxx stdc++ src/shims/passthrough/empty.c)

set(ALL_SHIMS shim_libc shim_liblog shim_libandroid shim_libEGL shim_libOpenSLES
              shim_libGLESv1_CM shim_libm shim_libz shim_libdl shim_libstdcxx)

# ---------------------------------------------------------------------------
# Loader
# ---------------------------------------------------------------------------
find_package(SDL2 REQUIRED)
find_package(ZLIB REQUIRED)

add_executable(mcpe-loader
  src/loader/main.cpp
  src/loader/elf_patch.cpp
  src/loader/hook.cpp
  src/loader/input.cpp
  src/loader/menu_scroll.cpp
  src/loader/options_menu.cpp
  src/loader/overlay.cpp
  src/loader/platform.cpp
  src/loader/png.cpp
  src/loader/settings.cpp
  src/loader/tweaks.cpp)
target_compile_options(mcpe-loader PRIVATE -Wall -Wextra)
target_link_libraries(mcpe-loader PRIVATE SDL2::SDL2 ZLIB::ZLIB -l:libGL.so.1 dl)
add_dependencies(mcpe-loader ${ALL_SHIMS})
