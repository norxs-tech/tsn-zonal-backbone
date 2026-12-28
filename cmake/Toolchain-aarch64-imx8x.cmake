# SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
# (c) 2026 norxs Technology LLC. All rights reserved.
#
# Cross compilation for NXP i.MX 8X (Cortex-A35, AArch64 Linux).
#
#   cmake -B build-imx8x -DCMAKE_TOOLCHAIN_FILE=cmake/Toolchain-aarch64-imx8x.cmake
#
# The default compiler is the one of Debian and Ubuntu (package g++-aarch64-linux-gnu). For the
# SDK of a board support package, set in the environment:
#
#   NORXS_CROSS_PREFIX=aarch64-poky-linux-
#   NORXS_SYSROOT=/opt/<sdk>/sysroots/armv8a-poky-linux

set(CMAKE_SYSTEM_NAME      Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(NORXS_CROSS_PREFIX "aarch64-linux-gnu-")
if(NOT "$ENV{NORXS_CROSS_PREFIX}" STREQUAL "")
    set(NORXS_CROSS_PREFIX "$ENV{NORXS_CROSS_PREFIX}")
endif()
set(CMAKE_CXX_COMPILER "${NORXS_CROSS_PREFIX}g++")
set(CMAKE_AR           "${NORXS_CROSS_PREFIX}ar"     CACHE FILEPATH "")
set(CMAKE_RANLIB       "${NORXS_CROSS_PREFIX}ranlib" CACHE FILEPATH "")

if(NOT "$ENV{NORXS_SYSROOT}" STREQUAL "")
    set(CMAKE_SYSROOT "$ENV{NORXS_SYSROOT}")
endif()

# CMake adds the variable CXXFLAGS of the environment to these flags. The option
# -DCMAKE_CXX_FLAGS replaces them.
set(CMAKE_CXX_FLAGS_INIT "-mcpu=cortex-a35")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
