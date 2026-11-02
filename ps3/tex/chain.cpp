#include "chain.h"
#include "rsx_texture.h"

#include <cstring>

namespace ps3tex
{
namespace
{
// Blocks across and down for a level, and the bytes of one row of that level.
// A compressed level is measured in 4x4 blocks and a mip smaller than one block
// still costs a whole block, which is what the hardware does.
void level_shape(const Header& header, std::uint32_t level, std::uint32_t& blocks_x, std::uint32_t& rows,
    std::uint32_t& row_bytes)
{
    std::uint32_t width = header.width >> level;
    std::uint32_t height = header.height >> level;
    if (width == 0)
        width = 1;
    if (height == 0)
        height = 1;

    const std::uint32_t block_bytes = bytes_per_block(header.format);
    if (block_bytes != 0)
    {
        blocks_x = (width + 3) / 4;
        rows = (height + 3) / 4;
        row_bytes = blocks_x * block_bytes;
    }
    else
    {
        const std::uint32_t texel_bytes = header.format == format_r5g6b5 || header.format == format_a1r5g5b5 ? 2u : 4u;
        blocks_x = width;
        rows = height;
        row_bytes = width * texel_bytes;
    }
}
} // namespace

bool chain_layout(const Header& header, ChainLayout& layout, const char** error)
{
    layout = ChainLayout();

    if (header.width == 0 || header.height == 0)
    {
        *error = "no dimensions";
        return false;
    }
    if (header.mip_count == 0 || header.mip_count > kMaxChainLevels)
    {
        *error = "mip count outside 1..16";
        return false;
    }
    if (header.face_count != 1 && header.face_count != kMaxCubeFaces)
    {
        *error = "face count must be 1 or 6";
        return false;
    }
    if (bytes_per_block(header.format) == 0 && rsx_swap_unit(header.format) == 0)
    {
        *error = "format has no RSX layout";
        return false;
    }

    std::uint32_t blocks_x = 0;
    std::uint32_t rows = 0;
    std::uint32_t row_bytes = 0;
    level_shape(header, 0, blocks_x, rows, row_bytes);

    layout.pitch = row_bytes;
    layout.level_count = header.mip_count;

    std::uint32_t rsx_offset = 0;
    std::uint32_t dds_offset = 0;
    for (std::uint32_t level = 0; level < header.mip_count; ++level)
    {
        level_shape(header, level, blocks_x, rows, row_bytes);

        /* Every level's rows are pitch0 long, and the levels are adjacent. */
        layout.level_offset[level] = rsx_offset;
        layout.level_size[level] = layout.pitch * rows;
        layout.dds_offset[level] = dds_offset;
        layout.level_row_bytes[level] = row_bytes;

        rsx_offset += layout.level_size[level];
        dds_offset += row_bytes * rows;
    }

    /* A cube map repeats the same per-face chain six times; the level offsets
     * above stay face-relative and the face offsets place them in the image. */
    layout.face_count = header.face_count;
    layout.face_size = rsx_offset;
    layout.dds_face_size = dds_offset;
    for (std::uint32_t face = 0; face < layout.face_count; ++face)
    {
        layout.face_offset[face] = rsx_offset * face;
        layout.dds_face_offset[face] = dds_offset * face;
    }
    layout.total = rsx_offset * layout.face_count;
    layout.dds_total = dds_offset * layout.face_count;
    return true;
}

bool repack_chain(const ChainLayout& layout, const std::uint8_t* source, std::uint8_t* destination,
    const char** error)
{
    if (source == nullptr || destination == nullptr)
    {
        *error = "no buffer";
        return false;
    }
    if (layout.pitch == 0 || layout.total == 0 || layout.dds_total == 0)
    {
        *error = "empty layout";
        return false;
    }

    for (std::uint32_t face = 0; face < layout.face_count; ++face)
    {
        for (std::uint32_t level = 0; level < layout.level_count; ++level)
        {
            const std::uint32_t rows = layout.level_size[level] / layout.pitch;
            const std::uint32_t row_bytes = layout.level_row_bytes[level];
            if (row_bytes > layout.pitch)
            {
                *error = "level row is longer than the pitch";
                return false;
            }

            std::uint8_t* const out = destination + layout.face_offset[face] + layout.level_offset[level];
            const std::uint8_t* const in = source + layout.dds_face_offset[face] + layout.dds_offset[level];
            for (std::uint32_t row = 0; row < rows; ++row)
            {
                std::memcpy(out + std::size_t(row) * layout.pitch, in + std::size_t(row) * row_bytes, row_bytes);
                /* Padding after the row is left as it is; nothing samples it. */
            }
        }
    }
    return true;
}

} // namespace ps3tex
