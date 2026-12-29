/*
 * DDS mip chain -> the RSX's linear texture layout.
 *
 * A .dds stores its levels tightly packed: level N is half the width of level
 * N-1, so its rows are half as long. The RSX's *linear* (non-swizzled) texture
 * layout does not work that way - every level uses the **level-0 row pitch**,
 * so the smaller levels carry padding at the end of each row, and level N+1
 * begins immediately after level N's rows. RPCS3 documents exactly this for
 * linear RSX textures (`Emu/RSX/Common/TextureUtils.cpp`,
 * `get_subresources_layout_impl`):
 *
 *   - For linear texture every mipmap level share rowpitch (which is the one of
 *     mipmap 0). This means that for non 0 mipmap there's padding between row.
 *   - There is no padding between 2 mipmap levels. This means that next mipmap
 *     level starts at offset rowpitch X row count
 *
 * Uploading a .dds chain as it is therefore gets level 0 right and every level
 * above it wrong - which on hardware looks like correct near geometry and a
 * garbled distant one (docs/ps3/log/2026-10.md, milestone 6 step 9). This module
 * computes the RSX layout and repacks a chain into it.
 *
 * Cost: the image is pitch0 * (rows0 + rows1 + ...) bytes, i.e. about twice
 * level 0 for a full chain, against 1.33x for the tight DDS packing. That is
 * the price of linear textures; the swizzled format packs tightly but needs a
 * tile layout this port does not have yet.
 *
 * xrCore-free and PSL1GHT-free, so tools/dds-selftest.cpp checks it on the host.
 */

#ifndef PS3TEX_CHAIN_H
#define PS3TEX_CHAIN_H

#include "dds.h"

#include <cstddef>
#include <cstdint>

namespace ps3tex
{
constexpr std::uint32_t kMaxChainLevels = 16;
constexpr std::uint32_t kMaxCubeFaces = 6;

struct ChainLayout
{
    std::uint32_t pitch = 0;        // level-0 row pitch in bytes: every level uses it
    std::uint32_t level_count = 0;
    std::uint32_t level_offset[kMaxChainLevels] = {}; // RSX offset of each level within one face
    std::uint32_t level_size[kMaxChainLevels] = {};   // bytes of each level in the RSX image
    std::uint32_t dds_offset[kMaxChainLevels] = {};   // offset of each level within one .dds face
    std::uint32_t level_row_bytes[kMaxChainLevels] = {}; // one row of that level, unpadded
    std::uint32_t face_count = 1;                         // 1 for 2D, 6 for a cubemap
    std::uint32_t face_size = 0;                          // RSX bytes of one face
    std::uint32_t dds_face_size = 0;                      // .dds bytes of one face
    std::uint32_t face_offset[kMaxCubeFaces] = {};        // RSX offset of each face
    std::uint32_t dds_face_offset[kMaxCubeFaces] = {};    // .dds offset of each face
    std::uint32_t total = 0;     // bytes the RSX image needs (all faces)
    std::uint32_t dds_total = 0; // bytes the .dds chain needs (== mip_chain_bytes())
};

// Computes both layouts for a parsed header. Fails (with a reason) for a format
// with no RSX equivalent, dimensions above kMaxDimension, a mip count above
// kMaxChainLevels, a bad face count, or a layout whose offsets would exceed
// 32 bits. `error` may be null.
bool chain_layout(const Header& header, ChainLayout& layout, const char** error);

// Copies a tightly packed .dds chain (layout.dds_total bytes) into the RSX
// layout (layout.total bytes). `destination` must be zeroed or is fully
// overwritten - every byte of every level's row is written, padding included.
// The explicit source/destination sizes and the layout's face/level/offset
// consistency are checked before any write. `error` may be null.
bool repack_chain(const ChainLayout& layout, const std::uint8_t* source, std::size_t source_size,
    std::uint8_t* destination, std::size_t destination_size, const char** error);

} // namespace ps3tex

#endif // PS3TEX_CHAIN_H
