# PS3 platform library definitions, included by OpenXRay's
# cmake/XRay.Compiler.GNULike.cmake when XRAY_PS3 is set.
#
# Replaces the host-only `find_package(SDL2/OpenAL/Ogg/Vorbis/Theora/LZO
# REQUIRED)` block: on the PS3 nothing is installed for the ppu, and
# $PS3DEV/portlibs is empty, so every one of those must be either ported or
# stubbed here.
#
# Targets required so far (by src/xrCore/CMakeLists.txt):
#   SDL2::SDL2   - used by 12 files in xrCore (~40 distinct SDL_* symbols)
#   LZO::LZO     - Compression/lzo_compressor.cpp
#   pthread, dl - linked by name from xrCore
#
# Probes, not stubs, until xrCore compiles: each target added here must be
# marked with `# PS3-STUB:` when it starts returning fake results.

# Nothing defines the libraries yet; configure will stop at the first missing
# target so the next patch is driven by a real error instead of a guess.
message(STATUS "PS3 platform libraries: none defined yet (see ps3/ps3-platform.cmake)")
