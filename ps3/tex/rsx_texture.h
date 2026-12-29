/*
 * RSX texture formats and payload byte order, for the PS3 port.
 *
 * Two things stand between a .dds file in a game archive and a drawable
 * texture on the RSX:
 *
 * 1. Which GCM texture format it maps to. The RSX decodes DXT1/DXT3/DXT5 in
 *    hardware, so for 95.8 % of this game's textures (measured: see
 *    docs/ps3/log/2026-10.md, milestone 6) the archive bytes are the texture and no
 *    PPU decode happens at all.
 *
 * 2. The byte order of the payload. The PPU and the RSX fetch 32-bit words
 *    big-endian; .dds files store their payload little-endian. This module
 *    knows how many bytes form one unit that has to be byte-reversed.
 *
 * The rule is per format, and the two families differ:
 *
 * - **DXT1/DXT3/DXT5 need no conversion at all.** The RSX decodes them exactly
 *   as a PC GPU decodes BC1/BC2/BC3, i.e. the bytes are the DDS bytes. Evidence:
 *   RPCS3, the reference emulator, uploads RSX DXT data to the host GPU
 *   verbatim - `get_format_type()` in `Emu/RSX/GL/GLTexture.cpp` returns
 *   `.swap_bytes = false` for `compressed_rgba_s3tc_dxt1/3/5` and
 *   `.swap_bytes = true` for `rgba8`/`bgra8` - and it renders this game
 *   correctly on a little-endian host. Measured on hardware too: the first
 *   textured run (docs/ps3/log/2026-10.md, milestone 6 step 6) swapped every 32-bit
 *   word of every block and the level came out as coloured static, with both
 *   candidate byte orders failing a 1:1 readback of a known block.
 * - **32-bit colour (A8R8G8B8/X8R8G8B8) needs its 4 bytes reversed**, so that
 *   the big-endian word the RSX reads is 0xAARRGGBB. PSL1GHT's own graphics
 *   sample does exactly that: `loadTexture()` in
 *   samples/graphics/rsxtest/source/main.cpp reads an RGBA byte dump and writes
 *   it back as A,R,G,B for GCM_TEXTURE_FORMAT_A8R8G8B8.
 * - **16-bit colour (R5G6B5/A1R5G5B5) needs its 2 bytes reversed**, same reason.
 *
 * This was wrong in the first version of this module: it assumed the RSX reads
 * texel *words* big-endian for every format, which is true for the uncompressed
 * ones (their channels live inside a 32-bit word) but not for the block formats,
 * where the hardware's decompressor takes the block as bytes.
 *
 * Deliberately free of PSL1GHT so tools/dds-selftest.cpp can build it on the
 * host: RsxFormat is this module's own enum, and the demo (which includes
 * <rsx/gcm_sys.h>) maps it onto the GCM constants. The numeric values are
 * therefore not duplicated here.
 */

#ifndef PS3TEX_RSX_TEXTURE_H
#define PS3TEX_RSX_TEXTURE_H

#include "dds.h"

#include <cstddef>
#include <cstdint>

namespace ps3tex
{
// A texture format the RSX can sample straight out of RSX memory, once the
// payload byte order has been fixed up. `none` means this port has no direct
// mapping for the source format.
enum class RsxFormat : std::uint8_t
{
    none = 0,
    dxt1,      // GCM_TEXTURE_FORMAT_DXT1
    dxt23,     // GCM_TEXTURE_FORMAT_DXT23
    dxt45,     // GCM_TEXTURE_FORMAT_DXT45
    a8r8g8b8,  // GCM_TEXTURE_FORMAT_A8R8G8B8
    d8r8g8b8,  // GCM_TEXTURE_FORMAT_D8R8G8B8 (X8R8G8B8: alpha is a don't-care)
    r5g6b5,    // GCM_TEXTURE_FORMAT_R5G6B5
    a1r5g5b5,  // GCM_TEXTURE_FORMAT_A1R5G5B5
};

// The RSX format for a parsed .dds pixel format, or none when the bytes cannot
// be used as they are (A8B8G8R8 and X8B8G8R8 would need a channel swizzle
// first: the RSX has no B/R-swapped 32-bit colour format).
RsxFormat rsx_format(Format format);

const char* rsx_format_name(RsxFormat format);

// Bytes of the payload that form one byte-reversal unit: 0 for the DXT formats
// (their bytes are the DDS bytes), 4 for 32-bit colour, 2 for 16-bit colour, and
// 0 as well for the formats with no RSX equivalent. A 0 unit means "copy as is",
// which is not an error - see rsx_format() to tell the two cases apart.
std::uint32_t rsx_swap_unit(Format format);

// Reverses the bytes of every `unit`-byte group of the payload, in place.
// Returns the number of bytes converted: whole groups from the start, so a
// trailing partial group is left untouched and the caller can compare the
// result against the payload size to catch a truncated file.
std::size_t swap_payload(void* data, std::size_t size, std::uint32_t unit);

} // namespace ps3tex

#endif // PS3TEX_RSX_TEXTURE_H
