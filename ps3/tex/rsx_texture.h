/*
 * RSX texture formats and payload byte order, for the PS3 port.
 *
 * Two things stand between a .dds file in a game archive and a drawable
 * texture on the RSX:
 *
 * 1. Which GCM texture format it maps to. The RSX decodes DXT1/DXT3/DXT5 in
 *    hardware, so for 95.8 % of this game's textures (measured: see
 *    docs/ps3/STATUS.md, milestone 6) the archive bytes are the texture and no
 *    PPU decode happens at all.
 *
 * 2. The byte order of the payload. The PPU and the RSX fetch 32-bit words
 *    big-endian; .dds files store their payload little-endian. This module
 *    knows how many bytes form one unit that has to be byte-reversed.
 *
 * Why a 32-bit unit and not per-field swapping (the derivation, so it can be
 * checked rather than trusted):
 *
 * - The RSX reads texture memory as 32-bit words with the first byte in memory
 *   as the most significant one. PSL1GHT's own graphics sample proves that for
 *   uncompressed textures: `loadTexture()` in
 *   samples/graphics/rsxtest/source/main.cpp reads an RGBA byte dump and writes
 *   it back as A,R,G,B for GCM_TEXTURE_FORMAT_A8R8G8B8 - i.e. the bytes of each
 *   pixel are reversed so that the big-endian word reads 0xAARRGGBB.
 * - A DXT block is a sequence of such 32-bit words (2 for DXT1, 4 for
 *   DXT3/DXT5). The hardware decompressor extracts its fields by bit position
 *   from the word value, exactly as it does for the channels of an
 *   uncompressed texel. Reversing the bytes of each word therefore restores
 *   every field at once: the two RGB565 endpoints, the 2-bit DXT1 indices, the
 *   DXT3 alpha nibbles, and the DXT5 alpha endpoints plus its 3-bit indices.
 *   (DXT3 alpha: the hardware takes nibble 0 from bits 0..3 of the word, which
 *   after the reversal is the low nibble of the first byte in the file - the
 *   pixel order the DDS spec defines. The same argument holds for DXT5's
 *   48-bit index field.)
 *
 * This is a derivation, not a measurement: the first textured demo frame
 * settles it numerically by rendering a known DXT1 texture 1:1 with point
 * sampling and comparing the framebuffer against a CPU decode. If the hardware
 * disagrees, the alternative model is "16-bit fields are big-endian too", which
 * is `swap_payload(block, 4, 2)` for the endpoint word plus
 * `swap_payload(block + 4, 4, 4)` for the index word - expressible with the
 * same primitive, so only the caller changes.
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

// Bytes of the payload that form one byte-reversal unit: 4 for DXT blocks and
// 32-bit colour, 2 for 16-bit colour, 0 when the format is not uploadable as
// is. For a compressed format this is the unit *within* a block, not the block
// size - a DXT1 block is two units, a DXT3/DXT5 block is four.
std::uint32_t rsx_swap_unit(Format format);

// Reverses the bytes of every `unit`-byte group of the payload, in place.
// Returns the number of bytes converted: whole groups from the start, so a
// trailing partial group is left untouched and the caller can compare the
// result against the payload size to catch a truncated file.
std::size_t swap_payload(void* data, std::size_t size, std::uint32_t unit);

} // namespace ps3tex

#endif // PS3TEX_RSX_TEXTURE_H
