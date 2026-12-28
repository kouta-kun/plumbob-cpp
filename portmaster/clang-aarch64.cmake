# Clang on the build machine, for aarch64, against the arm64 gcc:12-bullseye tree in $SYSROOT: glibc 2.31 and
# GCC 12's libstdc++ (Dockerfile.sysroot).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_SYSROOT $ENV{SYSROOT})
file(GLOB gcc_install ${CMAKE_SYSROOT}/usr/local/lib/gcc/aarch64-linux-gnu/*)

# Part of the compiler command, so that flags given on the command line do not replace them.
set(flags --gcc-install-dir=${gcc_install} -fuse-ld=lld -Wno-unused-command-line-argument)
set(CMAKE_C_COMPILER clang ${flags})
set(CMAKE_CXX_COMPILER clang++ ${flags})
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)

set(CMAKE_FIND_ROOT_PATH ${CMAKE_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
