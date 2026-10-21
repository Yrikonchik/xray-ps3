# PS3 platform library definitions, included by OpenXRay's
# cmake/XRay.Compiler.GNULike.cmake when XRAY_PS3 is set.
#
# Replaces the host-only `find_package(SDL2/OpenAL/Ogg/Vorbis/Theora/LZO
# REQUIRED)` block: on the PS3 nothing is installed for the ppu and
# $PS3DEV/portlibs is empty, so each library is either ported or stubbed here.
#
# Targets provided so far:
#   SDL2::SDL2  - ps3/sdl  (PS3-STUB, the subset xrCore compiles against)
#   LZO::LZO    - ps3/lzo  (PS3-STUB, always fails)
#
# Still missing (configure fails on them today):
#   OpenAL::OpenAL          - needed by xrEngine and xrSound
#
# Every stub is marked "PS3-STUB:" in its source.

set(PS3_PLATFORM_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(PS3_COMPAT_INCLUDE "${PS3_PLATFORM_DIR}/platform/include")

# The ppu newlib only declares the POSIX timer API (clock_gettime,
# CLOCK_MONOTONIC, ...) when the application asks for it - unlike Cygwin/RTEMS
# nothing is defined by default - so xrCore's Threading/Event.cpp has no
# clock_gettime() without this. Verified: ppu-g++ compiles and links with both.
add_compile_definitions(_POSIX_TIMERS _POSIX_MONOTONIC_CLOCK)

# --- PS3-STUB: libc gaps ---------------------------------------------------
# memory.h  - ppu newlib has none; xrCore/fastdelegate.h includes it
# sys/mman.h + mmap/munmap - no file mapping on the PS3; emulated in RAM
add_library(ps3compat STATIC
    "${PS3_PLATFORM_DIR}/platform/src/mman_ps3_stub.c"
    "${PS3_PLATFORM_DIR}/platform/src/posix_ps3_stub.c"
)
target_include_directories(ps3compat PUBLIC
    "${PS3_COMPAT_INCLUDE}"
)
target_compile_options(ps3compat PRIVATE -Wall)

# --- PS3-STUB: libdl -------------------------------------------------------
# xrCore links `dl` on every non-Windows host. The PS3 has no libdl (and no
# dynamic loading for user code), so an empty interface target stops CMake from
# emitting `-ldl`.
add_library(dl INTERFACE)

# --- SDL2 -----------------------------------------------------------------
add_library(ps3sdl STATIC
    "${PS3_PLATFORM_DIR}/sdl/src/sdl_ps3_stub.c"
)
target_include_directories(ps3sdl PUBLIC
    "${PS3_PLATFORM_DIR}/sdl/include/SDL2"
)
# gcc 7.2 does not know -Wno-attributes for the C++ specific warning set; keep
# the stub warnings visible instead of inheriting OpenXRay's x86-oriented flags.
target_compile_options(ps3sdl PRIVATE -Wall)

# xrCore links SDL2::SDL2 as its platform dependency, so the libc gap
# implementations travel with it rather than needing another upstream patch.
add_library(ps3platform INTERFACE)
target_link_libraries(ps3platform INTERFACE ps3sdl ps3compat)
target_include_directories(ps3platform INTERFACE "${PS3_COMPAT_INCLUDE}")
add_library(SDL2::SDL2 ALIAS ps3platform)

# --- LZO ------------------------------------------------------------------
add_library(ps3lzo STATIC
    "${PS3_PLATFORM_DIR}/lzo/src/lzo_ps3_stub.c"
)
target_include_directories(ps3lzo PUBLIC
    "${PS3_PLATFORM_DIR}/lzo/include"
)
target_compile_options(ps3lzo PRIVATE -Wall)
add_library(LZO::LZO ALIAS ps3lzo)

# --- OpenAL / Ogg / Vorbis / Theora ---------------------------------------
# PS3-STUB: declared only so CMake can generate. xrSound and xrEngine will not
# compile (let alone link) until these have real backends; nothing that depends
# on them is part of the xrCore milestone.
add_library(ps3openal INTERFACE)
add_library(OpenAL::OpenAL ALIAS ps3openal)

add_library(ps3ogg INTERFACE)
add_library(Ogg::Ogg ALIAS ps3ogg)

add_library(ps3vorbis INTERFACE)
add_library(Vorbis::Vorbis ALIAS ps3vorbis)
add_library(Vorbis::VorbisFile ALIAS ps3vorbis)


add_library(ps3theora INTERFACE)
add_library(Theora::Theora ALIAS ps3theora)

message(STATUS "PS3 platform libraries: SDL2::SDL2, LZO::LZO (PS3-STUB); "
               "OpenAL::OpenAL, Ogg::Ogg, Vorbis::Vorbis, Theora::Theora (empty stubs)")

# --- xrCore link test ------------------------------------------------------
# The only executable upstream builds is the game itself (xr_3da), which is far
# past the current milestone. This adds a tiny program that calls into xrCore so
# `ps3_xrcore_link_test` answers one question: does the core static library
# really link for the PS3, with the platform stubs supplying every symbol?
# DEFER is required because this file is processed with the toolchain module,
# long before src/xrCore exists.
function(ps3_add_xrcore_link_test)
    if (NOT TARGET xrCore OR NOT TARGET xrMiscMath)
        return()
    endif()

    add_executable(ps3_xrcore_link_test "${PS3_PLATFORM_DIR}/xrlink/main.cpp")

    target_include_directories(ps3_xrcore_link_test PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    # PSL1GHT runtime: lv2 for the syscalls (including the timer the
    # clock_gettime stub uses), rt/m for libc extras, pthread for libpthread.
    target_link_libraries(ps3_xrcore_link_test PRIVATE
        xrCore
        xrMiscMath
        ps3sdl
        ps3compat
        ps3lzo
        lv2
        rt
        m
        pthread
    )

    # --- PS3 packaging -----------------------------------------------------
    # Same sequence PSL1GHT's ppu_rules uses for %.self: sprxlinker on the ELF,
    # then make_self for the CEX .self and fself for the CFW-friendly
    # .fake.self. The ELF is already stripped by -s in the release link flags.
    find_program(PS3_SPRXLINKER NAMES sprxlinker HINTS "${PSL1GHT}/bin")
    find_program(PS3_MAKE_SELF NAMES make_self HINTS "${PSL1GHT}/bin")
    find_program(PS3_FSELF NAMES fself HINTS "${PSL1GHT}/bin")

    if (NOT PS3_SPRXLINKER OR NOT PS3_MAKE_SELF OR NOT PS3_FSELF)
        message(STATUS "PS3 packaging tools not found - skipping .self output")
        return()
    endif()

    add_custom_command(TARGET ps3_xrcore_link_test POST_BUILD
        COMMAND "${PS3_SPRXLINKER}" "$<TARGET_FILE:ps3_xrcore_link_test>"
        COMMAND "${PS3_MAKE_SELF}" "$<TARGET_FILE:ps3_xrcore_link_test>"
                "$<TARGET_FILE_DIR:ps3_xrcore_link_test>/ps3_xrcore_link_test.self"
        COMMAND "${PS3_FSELF}" "$<TARGET_FILE:ps3_xrcore_link_test>"
                "$<TARGET_FILE_DIR:ps3_xrcore_link_test>/ps3_xrcore_link_test.fake.self"
        COMMENT "Packaging PS3 .self (sprxlinker, make_self, fself)"
        VERBATIM
    )

    # --- PS3 .pkg ----------------------------------------------------------
    # A bare .self is awkward to launch on a HEN console; an installable .pkg
    # goes through the XMB package manager like any homebrew. This is the same
    # sequence ppu_rules uses for %.pkg:
    #   make_self_npdrm -> sfo -> pkg -> package_finalize
    # The NPDRM self is what the package manager expects in USRDIR/EBOOT.BIN.
    find_program(PS3_MAKE_SELF_NPDRM NAMES make_self_npdrm HINTS "${PSL1GHT}/bin")
    find_program(PS3_SFO NAMES sfo HINTS "${PSL1GHT}/bin")
    find_program(PS3_PKG NAMES pkg HINTS "${PSL1GHT}/bin")
    find_program(PS3_PACKAGE_FINALIZE NAMES package_finalize HINTS "${PSL1GHT}/bin")

    # 9-character title id + content id; nothing is signed against them, they
    # only have to be well-formed for the package manager to accept the file.
    set(_app_id "XRCORE001")
    set(_content_id "UP0001-XRCORE001_00-0000000000000000")
    set(_pkg_stage "${CMAKE_BINARY_DIR}/ps3_pkg")
    set(_pkg_out "$<TARGET_FILE_DIR:ps3_xrcore_link_test>/ps3_xrcore_link_test.pkg")

    if (NOT PS3_MAKE_SELF_NPDRM OR NOT PS3_SFO OR NOT PS3_PKG
            OR NOT PS3_PACKAGE_FINALIZE)
        message(STATUS "PS3 .pkg tools not found - skipping .pkg output")
        return()
    endif()

    if (NOT EXISTS "${PSL1GHT}/bin/sfo.xml" OR NOT EXISTS "${PSL1GHT}/bin/ICON0.PNG")
        message(STATUS "PSL1GHT sfo.xml/ICON0.PNG not found - skipping .pkg output")
        return()
    endif()

    add_custom_command(TARGET ps3_xrcore_link_test POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_pkg_stage}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_pkg_stage}/USRDIR"
        COMMAND "${CMAKE_COMMAND}" -E copy
                "${PSL1GHT}/bin/ICON0.PNG" "${_pkg_stage}/ICON0.PNG"
        COMMAND "${PS3_MAKE_SELF_NPDRM}" "$<TARGET_FILE:ps3_xrcore_link_test>"
                "${_pkg_stage}/USRDIR/EBOOT.BIN" "${_content_id}"
        COMMAND "${PS3_SFO}" --title "xrCore link test" --appid "${_app_id}"
                -f "${PSL1GHT}/bin/sfo.xml" "${_pkg_stage}/PARAM.SFO"
        COMMAND "${PS3_PKG}" --contentid "${_content_id}" "${_pkg_stage}/" "${_pkg_out}"
        # package_finalize rewrites the package in place; PSL1GHT keeps the
        # unfinalized file and finalizes a copy, so do the same.
        COMMAND "${CMAKE_COMMAND}" -E copy "${_pkg_out}"
                "$<TARGET_FILE_DIR:ps3_xrcore_link_test>/ps3_xrcore_link_test.gnpdrm.pkg"
        COMMAND "${PS3_PACKAGE_FINALIZE}"
                "$<TARGET_FILE_DIR:ps3_xrcore_link_test>/ps3_xrcore_link_test.gnpdrm.pkg"
        COMMENT "Packaging PS3 .pkg (make_self_npdrm, sfo, pkg, package_finalize)"
        VERBATIM
    )
endfunction()

cmake_language(DEFER CALL ps3_add_xrcore_link_test)


