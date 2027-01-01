# PS3 platform library definitions, included by OpenXRay's
# cmake/XRay.Compiler.GNULike.cmake when XRAY_PS3 is set.
#
# Replaces the host-only `find_package(SDL2/OpenAL/Ogg/Vorbis/Theora/LZO
# REQUIRED)` block: on the PS3 nothing is installed for the ppu and
# $PS3DEV/portlibs is empty, so each library is either ported or stubbed here.
#
# Targets provided so far:
#   SDL2::SDL2  - ps3/sdl  (PS3-STUB, the subset xrCore/xrEngine compiles
#                 against; no real window/input backend yet)
#   LZO::LZO    - ps3/lzo  (LZO1X-1/999 + dictionary-safe decompression)
#   ps3audio    - ps3/audio (raw PCM sink over PSL1GHT libaudio)
#   OpenAL::OpenAL - empty interface (xrSound uses the PS3 backend)
#   Ogg::Ogg, Vorbis::Vorbis, Vorbis::VorbisFile, Theora::Theora -
#     ps3libraries portlibs under $PS3DEV/portlibs/ppu
#   xrLuaJIT    - ps3/lua (PS3-STUB Lua C API; see Externals/CMakeLists.txt)
#   xrImGui, xrLuabind, xrLuaFix - bundled externals compiled for the PPU
#
# Every stub is marked "PS3-STUB:" in its source.

set(PS3_PLATFORM_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(PS3_COMPAT_INCLUDE "${PS3_PLATFORM_DIR}/platform/include")
# LuaJIT has no PPC64 backend, so the engine links against the PS3-STUB Lua C
# API in ps3/lua; expose the bundled LuaJIT/luabind headers for compile and
# link (scripting still needs a real PPC64 big-endian Lua interpreter).
include_directories(SYSTEM
    "${PS3_PLATFORM_DIR}/../openxray/Externals"
    "${PS3_PLATFORM_DIR}/../openxray/Externals/luabind"
    "${PS3_PLATFORM_DIR}/../openxray/Externals/xrLuaFix"
    "${PS3_PLATFORM_DIR}/../openxray/Externals/LuaJIT/src")

# Optional debug screenshots for ps3_demo (default OFF). See README.md.
# Triggers are a comma-separated list of frame:N, time:seconds, degree:degrees.
option(XRAY_PS3_SCREENSHOTS "Enable optional in-demo PNG screenshots on the PS3" OFF)
set(XRAY_PS3_SCREENSHOT_TRIGGER "frame:30" CACHE STRING
    "Comma-separated ps3_demo screenshot triggers: frame:N, time:seconds, degree:degrees")

# Optional debug package upload for ps3_demo (default OFF). When ON, the
# finalized ps3_demo.gnpdrm.pkg is uploaded over FTP after a successful build
# and overwrites the package in the PS3's packages folder. See README.md.
option(XRAY_PS3_PKG_UPLOAD "Upload ps3_demo.gnpdrm.pkg to the PS3 over FTP after building" OFF)
set(XRAY_PS3_PKG_UPLOAD_HOST "" CACHE STRING
    "PS3 FTP host for ps3_demo package upload (required when XRAY_PS3_PKG_UPLOAD=ON)")
set(XRAY_PS3_PKG_UPLOAD_PORT "21" CACHE STRING
    "PS3 FTP port for ps3_demo package upload")
set(XRAY_PS3_PKG_UPLOAD_DIR "/dev_hdd0/packages" CACHE STRING
    "PS3 FTP directory for ps3_demo package upload")

# The ppu newlib only declares the POSIX timer API (clock_gettime,
# CLOCK_MONOTONIC, ...) when the application asks for it - unlike Cygwin/RTEMS
# nothing is defined by default - so xrCore's Threading/Event.cpp has no
# clock_gettime() without this. Verified: ppu-g++ compiles and links with both.
add_compile_definitions(_POSIX_TIMERS _POSIX_MONOTONIC_CLOCK)


function(ps3_enable_debug_screenshots target)
    if (NOT XRAY_PS3_SCREENSHOTS)
        return()
    endif()
    target_sources(${target} PRIVATE "${PS3_PLATFORM_DIR}/debug/screenshot.cpp")
    target_include_directories(${target} PRIVATE "${PS3_PLATFORM_DIR}/debug")
    target_compile_definitions(${target} PRIVATE
        XRAY_PS3_SCREENSHOTS=1
        "XRAY_PS3_SCREENSHOT_TRIGGER=\"${XRAY_PS3_SCREENSHOT_TRIGGER}\"")
endfunction()

# --- PS3-STUB: libc gaps ---------------------------------------------------
# memory.h  - ppu newlib has none; xrCore/fastdelegate.h includes it
# sys/mman.h + mmap/munmap - no file mapping on the PS3; emulated in RAM
# sys/stat.h - adds lstat() (backed by stat() on the symlink-less PS3 FS)
add_library(ps3compat STATIC
    "${PS3_PLATFORM_DIR}/platform/src/memory_info_ps3.c"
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
# Stub API surface + a real pad-backed event queue/gamecontroller backend.
add_library(ps3sdl STATIC
    "${PS3_PLATFORM_DIR}/sdl/src/sdl_ps3_stub.c"
    "${PS3_PLATFORM_DIR}/sdl/src/sdl_ps3_events.c"
    "${PS3_PLATFORM_DIR}/sdl/src/sdl_ps3_input.c"
    "${PS3_PLATFORM_DIR}/sdl/src/sdl_ps3_video.c"
)
target_include_directories(ps3sdl PUBLIC
    "${PS3_PLATFORM_DIR}/sdl/include/SDL2"
)
target_include_directories(ps3sdl PRIVATE
    "${PS3_PLATFORM_DIR}/sdl/src"
)
# The pad backend uses PSL1GHT libio (ioPad*), display modes query libsysutil
# video*, and the event queue uses a pthread mutex.
target_link_libraries(ps3sdl PUBLIC io pthread sysutil)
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
    "${PS3_PLATFORM_DIR}/lzo/src/lzo1x_decompress.c"
    "${PS3_PLATFORM_DIR}/lzo/src/lzo1x_compress.c"
)
target_include_directories(ps3lzo PUBLIC
    "${PS3_PLATFORM_DIR}/lzo/include"
)
target_compile_options(ps3lzo PRIVATE -Wall)
add_library(LZO::LZO ALIAS ps3lzo)

# --- level format parsers (milestone 5) -----------------------------------
# Parses the little-endian `level` / `level.geom` files written by xrLC.
# Deliberately free of xrCore so that tools/geom-selftest.cpp can build and
# check it with the host compiler.
add_library(ps3geom STATIC
    "${PS3_PLATFORM_DIR}/geom/level_format.cpp"
    "${PS3_PLATFORM_DIR}/geom/endian_swap.cpp"
    "${PS3_PLATFORM_DIR}/geom/level_textures.cpp"
    "${PS3_PLATFORM_DIR}/geom/vertex_repack.cpp"
    "${PS3_PLATFORM_DIR}/geom/level_sounds.cpp"
    "${PS3_PLATFORM_DIR}/geom/portal_graph.cpp"
)
target_include_directories(ps3geom PUBLIC "${PS3_PLATFORM_DIR}/geom")
target_compile_options(ps3geom PRIVATE -Wall -Wextra)

# Reads DDS headers (format, dimensions, mip count) so the texture budget can be
# measured from the archives instead of assumed. xrCore-free for the same
# reason as ps3geom: tools/dds-selftest.cpp builds it with the host compiler.
add_library(ps3tex STATIC
    "${PS3_PLATFORM_DIR}/tex/dds.cpp"
    "${PS3_PLATFORM_DIR}/tex/rsx_texture.cpp"
    "${PS3_PLATFORM_DIR}/tex/chain.cpp"
)
target_include_directories(ps3tex PUBLIC "${PS3_PLATFORM_DIR}/tex")
target_compile_options(ps3tex PRIVATE -Wall -Wextra)

# --- raw PCM audio sink over PSL1GHT libaudio (milestone 6) ----------------
# Small wrapper around the libaudio block/event API; no xrCore dependency, and
# no fake OpenAL symbols yet (OpenAL::OpenAL below stays an empty stub until
# the xrSound integration path is chosen).
add_library(ps3audio STATIC
    "${PS3_PLATFORM_DIR}/audio/ps3_audio.cpp"
    "${PS3_PLATFORM_DIR}/audio/ps3_pcm.cpp"
    "${PS3_PLATFORM_DIR}/audio/ps3_mix.cpp"
)
target_include_directories(ps3audio PUBLIC "${PS3_PLATFORM_DIR}/audio")
target_compile_options(ps3audio PRIVATE -Wall -Wextra)
target_link_libraries(ps3audio PUBLIC audio lv2 m)

# --- OpenAL / Ogg / Vorbis / Theora ---------------------------------------
# OpenAL::OpenAL is still a PS3-STUB; Option B will use a PS3 xrSound backend
# over ps3audio instead of implementing these symbols. Ogg/Vorbis are the real
# ps3libraries portlibs already installed under $PS3DEV/portlibs/ppu.
add_library(ps3openal INTERFACE)
add_library(OpenAL::OpenAL ALIAS ps3openal)

set(PS3_PORTLIBS_DIR "${PS3DEV}/portlibs/ppu" CACHE PATH "PS3 portlibs prefix (Ogg/Vorbis)")
foreach(_ps3_library ogg vorbis vorbisfile)
    if (NOT EXISTS "${PS3_PORTLIBS_DIR}/lib/lib${_ps3_library}.a")
        message(FATAL_ERROR "PS3 portlibs library missing: ${PS3_PORTLIBS_DIR}/lib/lib${_ps3_library}.a")
    endif()
endforeach()
foreach(_ps3_header ogg/ogg.h vorbis/vorbisfile.h)
    if (NOT EXISTS "${PS3_PORTLIBS_DIR}/include/${_ps3_header}")
        message(FATAL_ERROR "PS3 portlibs header missing: ${PS3_PORTLIBS_DIR}/include/${_ps3_header}")
    endif()
endforeach()

add_library(ps3ogg INTERFACE)
target_include_directories(ps3ogg INTERFACE "${PS3_PORTLIBS_DIR}/include")
target_link_libraries(ps3ogg INTERFACE "${PS3_PORTLIBS_DIR}/lib/libogg.a")
add_library(Ogg::Ogg ALIAS ps3ogg)

add_library(ps3vorbis INTERFACE)
target_link_libraries(ps3vorbis INTERFACE "${PS3_PORTLIBS_DIR}/lib/libvorbis.a" ps3ogg)
add_library(Vorbis::Vorbis ALIAS ps3vorbis)

add_library(ps3vorbisfile INTERFACE)
target_link_libraries(ps3vorbisfile INTERFACE "${PS3_PORTLIBS_DIR}/lib/libvorbisfile.a" ps3vorbis)
add_library(Vorbis::VorbisFile ALIAS ps3vorbisfile)

# Theora is installed in the same ps3libraries portlibs tree as Ogg/Vorbis.
if (NOT EXISTS "${PS3_PORTLIBS_DIR}/lib/libtheora.a")
    message(FATAL_ERROR "PS3 portlibs library missing: ${PS3_PORTLIBS_DIR}/lib/libtheora.a")
endif()
if (NOT EXISTS "${PS3_PORTLIBS_DIR}/include/theora/theora.h")
    message(FATAL_ERROR "PS3 portlibs header missing: ${PS3_PORTLIBS_DIR}/include/theora/theora.h")
endif()

add_library(ps3theora INTERFACE)
target_include_directories(ps3theora INTERFACE "${PS3_PORTLIBS_DIR}/include")
target_link_libraries(ps3theora INTERFACE "${PS3_PORTLIBS_DIR}/lib/libtheora.a" ps3ogg)
add_library(Theora::Theora ALIAS ps3theora)

message(STATUS "PS3 platform libraries: SDL2::SDL2, LZO::LZO, OpenAL::OpenAL (PS3-STUB); "
               "Ogg/Vorbis/Theora from ${PS3_PORTLIBS_DIR}")

# --- PS3 packaging ---------------------------------------------------------
# Packages a PS3 executable the way PSL1GHT's ppu_rules does:
#   sprxlinker -> make_self (CEX .self) + fself (HEN/CFW .fake.self)
#   make_self_npdrm -> sfo -> pkg -> package_finalize (installable .pkg)
# The .pkg is the delivery route: a bare .self cannot be started from webMAN's
# file manager on this HEN console (verified - a PSL1GHT sample fails the same
# way), while the package installs and runs from the XMB. The .self files are
# still produced for loaders that want them.
# `app_id` must be 9 characters; nothing is signed against title/app id.
function(ps3_package_executable target title app_id)
    set(_pkg_stage "${CMAKE_BINARY_DIR}/ps3_pkg_${target}")
    set(_content_id "UP0001-${app_id}_00-0000000000000000")

    find_program(PS3_SPRXLINKER NAMES sprxlinker HINTS "${PSL1GHT}/bin")
    find_program(PS3_MAKE_SELF NAMES make_self HINTS "${PSL1GHT}/bin")
    find_program(PS3_FSELF NAMES fself HINTS "${PSL1GHT}/bin")

    if (NOT PS3_SPRXLINKER OR NOT PS3_MAKE_SELF OR NOT PS3_FSELF)
        message(STATUS "PS3 packaging tools not found - skipping .self for ${target}")
    else()
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${PS3_SPRXLINKER}" "$<TARGET_FILE:${target}>"
            COMMAND "${PS3_MAKE_SELF}" "$<TARGET_FILE:${target}>"
                    "$<TARGET_FILE_DIR:${target}>/${target}.self"
            COMMAND "${PS3_FSELF}" "$<TARGET_FILE:${target}>"
                    "$<TARGET_FILE_DIR:${target}>/${target}.fake.self"
            COMMENT "Packaging ${target} as .self (sprxlinker, make_self, fself)"
            VERBATIM
        )
    endif()

    find_program(PS3_MAKE_SELF_NPDRM NAMES make_self_npdrm HINTS "${PSL1GHT}/bin")
    find_program(PS3_SFO NAMES sfo HINTS "${PSL1GHT}/bin")
    find_program(PS3_PKG NAMES pkg HINTS "${PSL1GHT}/bin")
    find_program(PS3_PACKAGE_FINALIZE NAMES package_finalize HINTS "${PSL1GHT}/bin")

    if (NOT PS3_MAKE_SELF_NPDRM OR NOT PS3_SFO OR NOT PS3_PKG
            OR NOT PS3_PACKAGE_FINALIZE)
        message(STATUS "PS3 .pkg tools not found - skipping .pkg for ${target}")
        return()
    endif()

    if (NOT EXISTS "${PSL1GHT}/bin/sfo.xml" OR NOT EXISTS "${PSL1GHT}/bin/ICON0.PNG")
        message(STATUS "PSL1GHT sfo.xml/ICON0.PNG not found - skipping .pkg for ${target}")
        return()
    endif()

    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E remove_directory "${_pkg_stage}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_pkg_stage}/USRDIR"
        COMMAND "${CMAKE_COMMAND}" -E copy
                "${PSL1GHT}/bin/ICON0.PNG" "${_pkg_stage}/ICON0.PNG"
        COMMAND "${PS3_MAKE_SELF_NPDRM}" "$<TARGET_FILE:${target}>"
                "${_pkg_stage}/USRDIR/EBOOT.BIN" "${_content_id}"
        COMMAND "${PS3_SFO}" --title "${title}" --appid "${app_id}"
                -f "${PSL1GHT}/bin/sfo.xml" "${_pkg_stage}/PARAM.SFO"
        COMMAND "${PS3_PKG}" --contentid "${_content_id}" "${_pkg_stage}/"
                "$<TARGET_FILE_DIR:${target}>/${target}.pkg"
        # package_finalize rewrites the package in place; PSL1GHT keeps the
        # unfinalized file and finalizes a copy, so do the same.
        COMMAND "${CMAKE_COMMAND}" -E copy
                "$<TARGET_FILE_DIR:${target}>/${target}.pkg"
                "$<TARGET_FILE_DIR:${target}>/${target}.gnpdrm.pkg"
        COMMAND "${PS3_PACKAGE_FINALIZE}"
                "$<TARGET_FILE_DIR:${target}>/${target}.gnpdrm.pkg"
        COMMENT "Packaging ${target} as .pkg (make_self_npdrm, sfo, pkg, package_finalize)"
        VERBATIM
    )
endfunction()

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

    ps3_package_executable(ps3_xrcore_link_test "xrCore link test" "XRCORE001")
endfunction()

# --- xrEngine link smoke test ----------------------------------------------
# Links the complete xrEngine + xrScriptEngine static libraries (whole-archive)
# so every object must resolve against the PS3 platform stub set. Runtime only
# exercises perlin noise, the empty event queue and the Lua C API stub; it does
# not bring up the device or gameplay loop.
function(ps3_add_engine_link_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_engine_link_test "${PS3_PLATFORM_DIR}/enginelink/main.cpp")

    target_include_directories(ps3_engine_link_test PRIVATE
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    # Pull every member of both engine archives; the plain target entries that
    # follow bring in their transitive link dependencies (and are harmless
    # duplicates because all their symbols are already resolved).
    target_link_libraries(ps3_engine_link_test PRIVATE
        "-Wl,--whole-archive"
        "$<TARGET_FILE:xrEngine>"
        "$<TARGET_FILE:xrScriptEngine>"
        "-Wl,--no-whole-archive"
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_engine_link_test "xrEngine link test" "XREngine1")
endfunction()

# --- xrEngine CInput runtime smoke test ------------------------------------
# Compiles/links the real xrEngine CInput object path with our SDL event/Pad
# backend and exercises it for 8 s; logs IR_OnController*/keyboard/mouse
# callbacks to /dev_hdd0/tmp/ps3_input_test.log.
function(ps3_add_input_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_input_test "${PS3_PLATFORM_DIR}/inputtest/main.cpp")

    target_include_directories(ps3_input_test PRIVATE
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_input_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_input_test "xrEngine input test" "INPUTTST1")
endfunction()

# --- headless renderer module smoke test -----------------------------------
# Exercises the RendererModule contract plus the no-op IRender/IRenderFactory
# stub (ps3/render/headless_renderer.cpp) through CEngineAPI, window flags and
# device create/destroy calls; no RSX rendering yet.
function(ps3_add_renderer_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_renderer_test
        "${PS3_PLATFORM_DIR}/renderertest/main.cpp"
        "${PS3_PLATFORM_DIR}/render/headless_renderer.cpp"
    )

    target_include_directories(ps3_renderer_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_renderer_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_renderer_test "xrEngine renderer test" "RENDTST01")
endfunction()

# --- real RSX renderer-module frame loop smoke test -------------------------
# Uses the PSL1GHT video/RSX path behind the RendererModule/IRender contract
# (ps3/render/rsx_renderer.cpp): two display buffers + depth buffer, 120
# Begin/Clear/End frames with VSync flips and a Reset, then teardown.
function(ps3_add_rsx_renderer_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_rsx_renderer_test
        "${PS3_PLATFORM_DIR}/rsxrendertest/main.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_renderer.cpp"
    )

    target_include_directories(ps3_rsx_renderer_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_rsx_renderer_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        rsx
        gcm_sys
        sysutil
        io
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_rsx_renderer_test "xrEngine RSX renderer test" "RSXREND01")
endfunction()

# --- RSX geometry/shader slice test ----------------------------------------
# Uses the RSX renderer module plus ps3/render/rsx_pipeline.cpp (original basic
# vertex/fragment programs, RSX-local mesh and an A8R8G8B8 texture) to draw a
# textured quad for 120 frames and verify pixels from the presented buffer.
function(ps3_add_rsx_geom_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_rsx_geom_test
        "${PS3_PLATFORM_DIR}/rsxgeomtest/main.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_renderer.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_pipeline.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_texture2d.cpp"
        "${PS3_PLATFORM_DIR}/render/shaders/basic_shaders.c"
    )

    target_include_directories(ps3_rsx_geom_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${PS3_PLATFORM_DIR}/tex"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_rsx_geom_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        ps3tex
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        rsx
        gcm_sys
        sysutil
        io
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_rsx_geom_test "xrEngine RSX geom test" "RSXGEOM1")
endfunction()

# --- RSX DDS texture upload test -------------------------------------------
# Uploads a synthetic two-level DXT1 .dds through ps3/render/rsx_texture2d.cpp,
# draws it on the basic pipeline quad for 120 frames and checks five readback
# pixels; also checks the truncated-chain level-0 fallback.
function(ps3_add_rsx_dds_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_rsx_dds_test
        "${PS3_PLATFORM_DIR}/rsxdds/main.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_renderer.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_pipeline.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_texture2d.cpp"
        "${PS3_PLATFORM_DIR}/render/shaders/basic_shaders.c"
    )

    target_include_directories(ps3_rsx_dds_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${PS3_PLATFORM_DIR}/tex"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_rsx_dds_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        ps3tex
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        rsx
        gcm_sys
        sysutil
        io
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_rsx_dds_test "xrEngine RSX DDS test" "RSXDDS001")
endfunction()

# --- RSX sky cubemap test ---------------------------------------------------
# Uploads a synthetic 32x32 DXT1 six-face cubemap through rsx_texture2d.cpp,
# draws it through the R1 sky program (rsx_sky.cpp) and checks the centre pixel
# for each of the six world-axis directions, then times 120 frames.
function(ps3_add_rsx_sky_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_rsx_sky_test
        "${PS3_PLATFORM_DIR}/rsxskytest/main.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_renderer.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_texture2d.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_sky.cpp"
        "${PS3_PLATFORM_DIR}/render/shaders/sky_shaders.c"
    )

    target_include_directories(ps3_rsx_sky_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${PS3_PLATFORM_DIR}/tex"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_rsx_sky_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        ps3tex
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        rsx
        gcm_sys
        sysutil
        io
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_rsx_sky_test "xrEngine RSX sky cube test" "RSXSKY001")
endfunction()

# --- RSX level-geometry slice test -----------------------------------------
# Loads l01_escape level/geometry through xrCore, uploads every buffer with
# ps3/render/rsx_level.cpp, uploads diffuse DDS textures and renders the world
# MT0/MT2 visuals with the basic RSX pipeline.
function(ps3_add_rsx_level_test)
    if (NOT TARGET xrEngine OR NOT TARGET xrScriptEngine)
        return()
    endif()

    add_executable(ps3_rsx_level_test
        "${PS3_PLATFORM_DIR}/rsxleveltest/main.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_renderer.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_pipeline.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_texture2d.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_level.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_level_pipeline.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_sky.cpp"
        "${PS3_PLATFORM_DIR}/render/rsx_trees.cpp"
        "${PS3_PLATFORM_DIR}/render/level_material.cpp"
        "${PS3_PLATFORM_DIR}/render/shaders/basic_shaders.c"
        "${PS3_PLATFORM_DIR}/render/shaders/level_shaders.c"
        "${PS3_PLATFORM_DIR}/render/shaders/sky_shaders.c"
        "${PS3_PLATFORM_DIR}/render/shaders/tree_shaders.c"
    )

    target_include_directories(ps3_rsx_level_test PRIVATE
        "${PS3_PLATFORM_DIR}/render"
        "${PS3_PLATFORM_DIR}/tex"
        "${PS3_PLATFORM_DIR}/geom"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/imgui"
        "${XRAY_SOURCE_DIR}/Externals/OpenAutomate/inc"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_rsx_level_test PRIVATE
        xrEngine
        xrScriptEngine
        xrMiscMath
        xrCore
        ps3audio
        ps3tex
        ps3geom
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        Theora::Theora
        ps3sdl
        ps3compat
        ps3lzo
        audio
        rsx
        gcm_sys
        sysutil
        io
        lv2
        rt
        m
        pthread
    )

    ps3_enable_debug_screenshots(ps3_rsx_level_test)

    ps3_package_executable(ps3_rsx_level_test "xrEngine RSX level test" "RSXLEVEL1")
endfunction()

# --- SDL2 event/input backend smoke test -----------------------------------
# Exercises SDL_Init(GAMECONTROLLER), SDL_PumpEvents and controller events from
# the PSL1GHT pad backend. Logs events for 10 s; no RSX/xrCore involved.
function(ps3_add_sdl_test)
    add_executable(ps3_sdl_test "${PS3_PLATFORM_DIR}/sdltest/main.cpp")

    target_link_libraries(ps3_sdl_test PRIVATE
        ps3sdl
        ps3compat
        io
        lv2
        rt
        m
        pthread
    )

    target_compile_options(ps3_sdl_test PRIVATE -Wall)

    ps3_package_executable(ps3_sdl_test "SDL input test" "SDLTEST01")
endfunction()

# --- RSX clear-screen test (milestone 3) -----------------------------------
# Standalone on purpose: no xrCore, no shaders, no engine. It brings up a video
# mode, clears the screen through the RSX four times and exits, so a failure
# can only be in the video/RSX setup itself.
function(ps3_add_rsx_clear_test)
    add_executable(ps3_rsx_clear_test "${PS3_PLATFORM_DIR}/rstest/main.cpp")

    # Same libraries the PSL1GHT graphics samples link (minus io/simdmath,
    # which this program does not use).
    target_link_libraries(ps3_rsx_clear_test PRIVATE
        rsx
        gcm_sys
        sysutil
        lv2
        rt
        m
    )

    target_compile_options(ps3_rsx_clear_test PRIVATE -Wall)

    ps3_package_executable(ps3_rsx_clear_test "xrCore RSX test" "RSXTEST01")
endfunction()

# --- filesystem bring-up test (milestone 4a) --------------------------------
# Links the real xrCore: xrCore::Initialize() brings up the memory manager, the
# task scheduler, the LZO thread-locals and CLocatorAPI, after which the test
# reads, writes and lists files through the locator on a tree it creates itself
# under /dev_hdd0/tmp/xrtest.
function(ps3_add_fs_test)
    if (NOT TARGET xrCore OR NOT TARGET xrMiscMath)
        return()
    endif()

    add_executable(ps3_fs_test "${PS3_PLATFORM_DIR}/fstest/main.cpp")

    target_include_directories(ps3_fs_test PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_fs_test PRIVATE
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

    ps3_package_executable(ps3_fs_test "xrCore FS test" "FSTEST001")
endfunction()

# --- level format probe (milestone 5, step 1) ------------------------------
# Parses l01_escape's level and level.geom through the real locator and prints
# their structure. No rendering yet: the point is to prove the format and to
# measure what the files cost in RAM on the console.
function(ps3_add_geom_test)
    if (NOT TARGET xrCore OR NOT TARGET xrMiscMath)
        return()
    endif()

    add_executable(ps3_geom_test "${PS3_PLATFORM_DIR}/geomtest/main.cpp")

    target_include_directories(ps3_geom_test PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_geom_test PRIVATE
        xrCore
        xrMiscMath
        ps3geom
        ps3sdl
        ps3compat
        ps3lzo
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_geom_test "xrGeom probe" "GEOMTEST1")
endfunction()

# --- texture survey (milestone 6, preparation) ------------------------------
# Walks $game_data$, counts extensions, and reads every .dds header through the
# locator so the texture formats (DXT1/3/5 vs uncompressed) and the memory they
# need come from the real archives. No GPU work.
function(ps3_add_tex_test)
    if (NOT TARGET xrCore OR NOT TARGET xrMiscMath)
        return()
    endif()

    add_executable(ps3_tex_test "${PS3_PLATFORM_DIR}/textest/main.cpp")

    target_include_directories(ps3_tex_test PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_tex_test PRIVATE
        xrCore
        xrMiscMath
        ps3tex
        ps3geom
        ps3sdl
        ps3compat
        ps3lzo
        lv2
        rt
        m
        pthread
    )

    ps3_package_executable(ps3_tex_test "xrTex survey" "TEXTEST01")
endfunction()

# --- milestone 5 demo: untextured level geometry on RSX (branch ps3-demo) ---
# The shader blobs are precompiled: ps3/demo/shaders/demo.{vcg,fcg} are the
# sources, the .s files are raw2h output from cgcomp. Nothing here needs the Cg
# toolkit; tools/ps3-shaders.sh regenerates the blobs where libCg is available.
function(ps3_add_demo)
    if (NOT TARGET xrCore OR NOT TARGET xrMiscMath)
        return()
    endif()

    set(XRAY_PS3_DEMO_LEVEL "l01_escape" CACHE STRING
        "Level folder loaded by ps3_demo (diagnostic override; default l01_escape)")

    set(_ps3_demo_sources
        "${PS3_PLATFORM_DIR}/demo/main.cpp"
        "${PS3_PLATFORM_DIR}/demo/shaders/demo_shaders.c"
    )
    if (XRAY_PS3_SCREENSHOTS)
        list(APPEND _ps3_demo_sources "${PS3_PLATFORM_DIR}/demo/screenshot.cpp")
    endif()
    add_executable(ps3_demo ${_ps3_demo_sources})

    target_include_directories(ps3_demo PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src/xrSound"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_demo PRIVATE
        xrSound
        xrMaterialSystem
        xrCDB
        xrAPI
        xrMiscMath
        xrCore
        ps3geom
        ps3tex
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        ps3sdl
        ps3compat
        ps3lzo
        rsx
        gcm_sys
        sysutil
        io
        audio
        lv2
        rt
        m
        pthread
    )

    target_compile_options(ps3_demo PRIVATE -Wall)
    target_compile_definitions(ps3_demo PRIVATE
        "XRAY_PS3_DEMO_LEVEL=\"${XRAY_PS3_DEMO_LEVEL}\""
    )

    if (XRAY_PS3_SCREENSHOTS)
        target_compile_definitions(ps3_demo PRIVATE
            XRAY_PS3_SCREENSHOTS=1
            "XRAY_PS3_SCREENSHOT_TRIGGER=\"${XRAY_PS3_SCREENSHOT_TRIGGER}\"")
    endif()

    ps3_package_executable(ps3_demo "xrDemo" "DEMO00001")

    if (XRAY_PS3_PKG_UPLOAD)
        if ("${XRAY_PS3_PKG_UPLOAD_HOST}" STREQUAL "")
            message(FATAL_ERROR
                "XRAY_PS3_PKG_UPLOAD=ON requires XRAY_PS3_PKG_UPLOAD_HOST "
                "(pass -DXRAY_PS3_PKG_UPLOAD_HOST=<ps3-ip>)")
        endif()
        find_program(PS3_UPLOAD_PYTHON NAMES python3)
        if (NOT PS3_UPLOAD_PYTHON)
            message(FATAL_ERROR "XRAY_PS3_PKG_UPLOAD=ON requires python3 on the host")
        endif()
        get_filename_component(_ps3_repo_root "${PS3_PLATFORM_DIR}/.." ABSOLUTE)
        set(_ps3_upload_script "${_ps3_repo_root}/tools/ps3-upload-pkg.py")
        if (NOT EXISTS "${_ps3_upload_script}")
            message(FATAL_ERROR "ps3 package upload helper not found: ${_ps3_upload_script}")
        endif()
        add_custom_command(TARGET ps3_demo POST_BUILD
            COMMAND "${PS3_UPLOAD_PYTHON}" "${_ps3_upload_script}"
                    "$<TARGET_FILE_DIR:ps3_demo>/ps3_demo.gnpdrm.pkg"
                    --host "${XRAY_PS3_PKG_UPLOAD_HOST}"
                    --port "${XRAY_PS3_PKG_UPLOAD_PORT}"
                    --remote-dir "${XRAY_PS3_PKG_UPLOAD_DIR}"
            COMMENT "Uploading ps3_demo.gnpdrm.pkg to ${XRAY_PS3_PKG_UPLOAD_HOST}:${XRAY_PS3_PKG_UPLOAD_DIR} over FTP"
            VERBATIM
        )
    endif()
endfunction()

# --- audio output bring-up test (milestone 6) ------------------------------
# Plays a short 440 Hz sine through PSL1GHT libaudio and logs every return code.
# No xrCore, no RSX; the .pkg is the normal delivery route.
function(ps3_add_audio_test)
    add_executable(ps3_audio_test "${PS3_PLATFORM_DIR}/audiotest/main.cpp")

    target_link_libraries(ps3_audio_test PRIVATE
        ps3audio
        ps3compat
        audio
        lv2
        rt
        m
    )

    target_compile_options(ps3_audio_test PRIVATE -Wall -Wextra)

    ps3_package_executable(ps3_audio_test "xrAudio test" "AUDIOTST1")
endfunction()

# --- audio mixer bring-up test (milestone 6, audio phase 3b) ----------------
# Feeds a 24 kHz mono PCM16 LE source through PcmVoice/PcmRing into libaudio
# and logs event/underrun/timing counters.
function(ps3_add_audio_mix_test)
    add_executable(ps3_audio_mix_test "${PS3_PLATFORM_DIR}/audiotest/mix_main.cpp")

    target_link_libraries(ps3_audio_mix_test PRIVATE
        ps3audio
        ps3compat
        audio
        lv2
        rt
        m
    )

    target_compile_options(ps3_audio_mix_test PRIVATE -Wall -Wextra)

    ps3_package_executable(ps3_audio_mix_test "xrAudio mix test" "AUDIOMIX1")
endfunction()

# --- xrSound playback test (milestone 6, audio phase 5) --------------------
# Links the real xrCore + xrSound + PS3 libaudio backend and plays an embedded
# synthetic Ogg Vorbis tone through the locator.
function(ps3_add_sound_test)
    if (NOT TARGET xrCore OR NOT TARGET xrSound)
        return()
    endif()

    add_executable(ps3_sound_test "${PS3_PLATFORM_DIR}/audiotest/sound_main.cpp")

    target_include_directories(ps3_sound_test PRIVATE
        "${XRAY_SOURCE_DIR}/src"
        "${XRAY_SOURCE_DIR}/src/xrCore"
        "${XRAY_SOURCE_DIR}/src/xrEngine"
        "${XRAY_SOURCE_DIR}/src/xrSound"
        "${XRAY_SOURCE_DIR}/Externals/tracy/public"
    )

    target_link_libraries(ps3_sound_test PRIVATE
        xrSound
        xrMaterialSystem
        xrCDB
        xrAPI
        xrMiscMath
        xrCore
        ps3audio
        Ogg::Ogg
        Vorbis::Vorbis
        Vorbis::VorbisFile
        ps3sdl
        ps3compat
        ps3lzo
        audio
        lv2
        rt
        m
        pthread
    )

    target_compile_options(ps3_sound_test PRIVATE -Wall -Wextra)

    ps3_package_executable(ps3_sound_test "xrSound test" "SOUNDTST1")
endfunction()

cmake_language(DEFER CALL ps3_add_xrcore_link_test)
cmake_language(DEFER CALL ps3_add_engine_link_test)
cmake_language(DEFER CALL ps3_add_input_test)
cmake_language(DEFER CALL ps3_add_renderer_test)
cmake_language(DEFER CALL ps3_add_rsx_renderer_test)
cmake_language(DEFER CALL ps3_add_rsx_geom_test)
cmake_language(DEFER CALL ps3_add_rsx_dds_test)
cmake_language(DEFER CALL ps3_add_rsx_sky_test)
cmake_language(DEFER CALL ps3_add_rsx_level_test)
cmake_language(DEFER CALL ps3_add_sdl_test)
cmake_language(DEFER CALL ps3_add_rsx_clear_test)
cmake_language(DEFER CALL ps3_add_fs_test)
cmake_language(DEFER CALL ps3_add_geom_test)
cmake_language(DEFER CALL ps3_add_tex_test)
cmake_language(DEFER CALL ps3_add_audio_test)
cmake_language(DEFER CALL ps3_add_audio_mix_test)
cmake_language(DEFER CALL ps3_add_sound_test)
cmake_language(DEFER CALL ps3_add_demo)
