# ---------------------------------------------------------------------------
# CMake toolchain file: PlayStation 3 (Cell PPU) cross-compilation.
#
# Uses the ps3dev toolchain installed under $PS3DEV (ppu-gcc / ppu-g++ 7.2.0,
# PSL1GHT).  Flags follow $PS3DEV/ppu_rules and $PS3DEV/ppu_rules' MACHDEP:
#
#   MACHDEP        = -mhard-float -fmodulo-sched -ffunction-sections -fdata-sections
#   LIBPSL1GHT_INC = -I$(PSL1GHT)/ppu/include -I$(PSL1GHT)/ppu/include/simdmath
#   LIBPSL1GHT_LIB = -L$(PSL1GHT)/ppu/lib
#   CXXFLAGS_INIT  = -D_GLIBCXX11_USE_C99_STDIO
#
# Samples additionally pass -mcpu=cell (see
# $PS3DEV/build/PSL1GHT/samples/graphics/rsxtest/Makefile).
#
# Usage:
#   cmake -B build/ps3 -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/ps3-toolchain.cmake ...
# ---------------------------------------------------------------------------

set(CMAKE_SYSTEM_NAME Generic)
# The Cell PPU is a 64-bit big-endian PowerPC; upstream cmake recognises
# "ppc", "ppc64" and "ppc64le" as PowerPC.
set(CMAKE_SYSTEM_PROCESSOR ppc64)

# Marks this as a PS3 build for OpenXRay's CMake modules (they gate the
# host-only find_package() requirements and the GCC >= 8 check on this).
set(XRAY_PS3 ON CACHE BOOL "Building OpenXRay for PlayStation 3")

# File that provides the platform libraries xrCore and friends link against
# (SDL2, LZO, OpenAL, ...) as stub or ported targets. Lives in this repo.
set(XRAY_PS3_PLATFORM_FILE "${CMAKE_CURRENT_LIST_DIR}/../ps3/ps3-platform.cmake"
    CACHE FILEPATH "PS3 platform library definitions for OpenXRay")
get_filename_component(XRAY_PS3_PLATFORM_FILE "${XRAY_PS3_PLATFORM_FILE}" ABSOLUTE)

# --- toolchain location ----------------------------------------------------
# Only read from the environment; nothing under $PS3DEV is created or modified.
if(NOT DEFINED ENV{PS3DEV})
    message(FATAL_ERROR
        "PS3DEV is not set. Run: export PS3DEV=/usr/local/ps3dev")
endif()
get_filename_component(PS3DEV "$ENV{PS3DEV}" ABSOLUTE)

if(NOT DEFINED ENV{PSL1GHT})
    message(FATAL_ERROR
        "PSL1GHT is not set. Run: export PSL1GHT=$PS3DEV")
endif()
get_filename_component(PSL1GHT "$ENV{PSL1GHT}" ABSOLUTE)

set(PS3DEV  "${PS3DEV}"  CACHE PATH "ps3dev toolchain root")
set(PSL1GHT "${PSL1GHT}" CACHE PATH "PSL1GHT root (headers and libs)")

set(PS3_PPU_INCLUDE "${PSL1GHT}/ppu/include")
set(PS3_PPU_LIB     "${PSL1GHT}/ppu/lib")

# Stub headers for headers the ppu newlib lacks (memory.h, sys/mman.h).
set(PS3_COMPAT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/../ps3/platform/include")
get_filename_component(PS3_COMPAT_INCLUDE "${PS3_COMPAT_INCLUDE}" ABSOLUTE)

# --- compilers -------------------------------------------------------------
set(CMAKE_C_COMPILER   "${PS3DEV}/ppu/bin/ppu-gcc")
set(CMAKE_CXX_COMPILER "${PS3DEV}/ppu/bin/ppu-g++")
set(CMAKE_ASM_COMPILER "${PS3DEV}/ppu/bin/ppu-gcc")

set(CMAKE_AR      "${PS3DEV}/ppu/bin/ppu-ar")
set(CMAKE_RANLIB  "${PS3DEV}/ppu/bin/ppu-ranlib")
set(CMAKE_STRIP   "${PS3DEV}/ppu/bin/ppu-strip")
set(CMAKE_OBJCOPY "${PS3DEV}/ppu/bin/ppu-objcopy")
set(CMAKE_NM      "${PS3DEV}/ppu/bin/ppu-nm")

# --- compile flags ---------------------------------------------------------
# Without this every configure-time check would try to link an executable.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(PS3_COMMON_FLAGS
    "-mcpu=cell -mhard-float -ffunction-sections -fdata-sections")

set(CMAKE_C_FLAGS_INIT
    "${PS3_COMMON_FLAGS} -I${PS3_COMPAT_INCLUDE} -I${PS3_PPU_INCLUDE} -I${PS3_PPU_INCLUDE}/simdmath")
set(CMAKE_CXX_FLAGS_INIT
    "${PS3_COMMON_FLAGS} -D_GLIBCXX11_USE_C99_STDIO -I${PS3_COMPAT_INCLUDE} -I${PS3_PPU_INCLUDE} -I${PS3_PPU_INCLUDE}/simdmath")

# --- linker flags ----------------------------------------------------------
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-mcpu=cell -mhard-float -L${PS3_PPU_LIB}")

set(CMAKE_EXE_LINKER_FLAGS_RELEASE_INIT "-s")

# --- find rules ------------------------------------------------------------
# Never pick up host headers/libraries for the target.
set(CMAKE_FIND_ROOT_PATH "${PSL1GHT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# The PS3 has no usable fork/exec at configure time.
set(CMAKE_CROSSCOMPILING_EMULATOR "" CACHE STRING "")
