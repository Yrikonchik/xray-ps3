#include "chain.h"
#include "rsx_texture.h"

#include <cstring>

namespace ps3tex
{
namespace
{
bool fail(const char** error, const char* reason)
{
    if (error != nullptr)
        *error = reason;
    return false;
}

// Blocks across and down for a level, and the bytes of one row of that level.
// A compressed level is measured in 4x4 blocks and a mip smaller than one block
// still costs a whole block, which is what the hardware does.
bool level_shape(const Header& header, std::uint32_t level, std::uint32_t& blocks_x, std::uint32_t& rows,
    std::uint32_t& row_bytes)
{
    const std::uint32_t width = header.width >> level;
    const std::uint32_t height = header.height >> level;
    const std::uint32_t w = width != 0 ? width : 1;
    const std::uint32_t h = height != 0 ? height : 1;

    const std::uint32_t block_bytes = bytes_per_block(header.format);
    if (block_bytes != 0)
    {
        blocks_x = (w + 3) / 4;
        rows = (h + 3) / 4;
        row_bytes = blocks_x * block_bytes;
    }
    else
    {
        const std::uint32_t texel_bytes =
            header.format == format_r5g6b5 || header.format == format_a1r5g5b5 ? 2u : 4u;
        blocks_x = w;
        rows = h;
        row_bytes = w * texel_bytes;
    }
    return row_bytes != 0;
}
} // namespace

bool chain_layout(const Header& header, ChainLayout& layout, const char** error)
{
    layout = ChainLayout();

    if (header.width == 0 || header.height == 0 || header.width > kMaxDimension ||
        header.height > kMaxDimension)
        return fail(error, "dimensions out of range");
    if (header.mip_count == 0 || header.mip_count > kMaxChainLevels)
        return fail(error, "mip count outside 1..16");
    if (header.face_count != 1 && header.face_count != kMaxCubeFaces)
        return fail(error, "face count must be 1 or 6");
    if (rsx_format(header.format) == RsxFormat::none)
        return fail(error, "format has no RSX layout");

    std::uint32_t blocks_x = 0;
    std::uint32_t rows = 0;
    std::uint32_t row_bytes = 0;
    if (!level_shape(header, 0, blocks_x, rows, row_bytes))
        return fail(error, "empty level shape");

    ChainLayout result;
    result.pitch = row_bytes;
    result.level_count = header.mip_count;

    std::uint64_t rsx_offset = 0;
    std::uint64_t dds_offset = 0;
    for (std::uint32_t level = 0; level < header.mip_count; ++level)
    {
        if (!level_shape(header, level, blocks_x, rows, row_bytes) || row_bytes > result.pitch)
            return fail(error, "invalid level shape");

        /* Every level's rows are pitch0 long, and the levels are adjacent. */
        const std::uint64_t level_size = std::uint64_t(result.pitch) * rows;
        const std::uint64_t dds_level_size = std::uint64_t(row_bytes) * rows;
        if (level_size > UINT32_MAX || dds_level_size > UINT32_MAX ||
            rsx_offset + level_size > UINT32_MAX || dds_offset + dds_level_size > UINT32_MAX)
            return fail(error, "layout exceeds 32-bit offsets");

        result.level_offset[level] = static_cast<std::uint32_t>(rsx_offset);
        result.level_size[level] = static_cast<std::uint32_t>(level_size);
        result.dds_offset[level] = static_cast<std::uint32_t>(dds_offset);
        result.level_row_bytes[level] = row_bytes;

        rsx_offset += level_size;
        dds_offset += dds_level_size;
    }

    /* A cube map repeats the same per-face chain six times; the level offsets
     * above stay face-relative and the face offsets place them in the image. */
    const std::uint64_t total_rsx = rsx_offset * header.face_count;
    const std::uint64_t total_dds = dds_offset * header.face_count;
    if (rsx_offset == 0 || dds_offset == 0 || rsx_offset > UINT32_MAX || dds_offset > UINT32_MAX ||
        total_rsx > UINT32_MAX || total_dds > UINT32_MAX)
        return fail(error, "layout exceeds 32-bit offsets");

    result.face_count = header.face_count;
    result.face_size = static_cast<std::uint32_t>(rsx_offset);
    result.dds_face_size = static_cast<std::uint32_t>(dds_offset);
    for (std::uint32_t face = 0; face < result.face_count; ++face)
    {
        result.face_offset[face] = static_cast<std::uint32_t>(rsx_offset * face);
        result.dds_face_offset[face] = static_cast<std::uint32_t>(dds_offset * face);
    }
    result.total = static_cast<std::uint32_t>(total_rsx);
    result.dds_total = static_cast<std::uint32_t>(total_dds);
    layout = result;
    return true;
}

bool repack_chain(const ChainLayout& layout, const std::uint8_t* source, std::size_t source_size,
    std::uint8_t* destination, std::size_t destination_size, const char** error)
{
    if (source == nullptr || destination == nullptr)
        return fail(error, "no buffer");
    if (layout.pitch == 0 || layout.total == 0 || layout.dds_total == 0)
        return fail(error, "empty layout");
    if (layout.face_count == 0 || layout.face_count > kMaxCubeFaces)
        return fail(error, "face count must be 1..6");
    if (layout.level_count == 0 || layout.level_count > kMaxChainLevels)
        return fail(error, "level count must be 1..16");
    if (layout.face_size == 0 || layout.dds_face_size == 0)
        return fail(error, "empty face");
    if (source_size < layout.dds_total)
        return fail(error, "source shorter than the .dds chain");
    if (destination_size < layout.total)
        return fail(error, "destination shorter than the RSX image");

    for (std::uint32_t face = 0; face < layout.face_count; ++face)
    {
        if (std::uint64_t(layout.face_offset[face]) + layout.face_size > layout.total)
            return fail(error, "face offset outside the RSX image");
        if (std::uint64_t(layout.dds_face_offset[face]) + layout.dds_face_size > layout.dds_total)
            return fail(error, "face offset outside the .dds chain");
    }

    for (std::uint32_t level = 0; level < layout.level_count; ++level)
    {
        const std::uint32_t row_bytes = layout.level_row_bytes[level];
        if (row_bytes == 0 || row_bytes > layout.pitch)
            return fail(error, "level row is longer than the pitch");
        if (layout.level_size[level] == 0 || layout.level_size[level] % layout.pitch != 0)
            return fail(error, "level size is not a whole number of rows");
        const std::uint32_t rows = layout.level_size[level] / layout.pitch;
        if (std::uint64_t(layout.level_offset[level]) + layout.level_size[level] > layout.face_size)
            return fail(error, "level offset outside the face");
        if (std::uint64_t(layout.dds_offset[level]) + std::uint64_t(row_bytes) * rows >
            layout.dds_face_size)
            return fail(error, "level offset outside the .dds face");
    }

    for (std::uint32_t face = 0; face < layout.face_count; ++face)
    {
        for (std::uint32_t level = 0; level < layout.level_count; ++level)
        {
            const std::uint32_t rows = layout.level_size[level] / layout.pitch;
            const std::uint32_t row_bytes = layout.level_row_bytes[level];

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
