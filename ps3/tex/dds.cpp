/*
 * DDS header reader. See dds.h for why this exists and for the byte-order rule.
 */

#include "dds.h"

namespace ps3tex
{
namespace
{
constexpr std::uint32_t kHeaderBytes = 128; // 4 magic + 124 header
constexpr std::uint32_t kHeaderSize = 124;

constexpr std::uint32_t kFlagMipCount = 0x00020000; // DDSD_MIPMAPCOUNT
constexpr std::uint32_t kPfFourCC = 0x00000004;     // DDPF_FOURCC
constexpr std::uint32_t kPfRgb = 0x00000040;        // DDPF_RGB
constexpr std::uint32_t kPfAlphaPixels = 0x00000001;

std::uint32_t read_le32(const std::uint8_t* data)
{
    return (std::uint32_t)data[0] | ((std::uint32_t)data[1] << 8) | ((std::uint32_t)data[2] << 16) |
        ((std::uint32_t)data[3] << 24);
}

// File order 'D','X','T','1' matches the little-endian read of those four
// bytes, so this compares directly against read_le32().
constexpr std::uint32_t fourcc(char a, char b, char c, char d)
{
    return (std::uint32_t)(std::uint8_t)a | ((std::uint32_t)(std::uint8_t)b << 8) |
        ((std::uint32_t)(std::uint8_t)c << 16) | ((std::uint32_t)(std::uint8_t)d << 24);
}

std::uint32_t bytes_per_pixel(Format format)
{
    switch (format)
    {
    case format_a8r8g8b8:
    case format_x8r8g8b8:
    case format_a8b8g8r8:
    case format_x8b8g8r8:
        return 4;
    case format_r5g6b5:
    case format_a1r5g5b5:
        return 2;
    default:
        return 0;
    }
}

Format detect_format(std::uint32_t pf_flags, std::uint32_t pf_fourcc, std::uint32_t bit_count,
    std::uint32_t mask_r, std::uint32_t mask_g, std::uint32_t mask_b, std::uint32_t mask_a)
{
    if ((pf_flags & kPfFourCC) != 0)
    {
        switch (pf_fourcc)
        {
        case fourcc('D', 'X', 'T', '1'):
            return format_dxt1;
        case fourcc('D', 'X', 'T', '3'):
            return format_dxt3;
        case fourcc('D', 'X', 'T', '5'):
            return format_dxt5;
        default:
            return format_unknown; // includes 'DX10', which needs a second header
        }
    }

    if ((pf_flags & kPfRgb) == 0)
        return format_unknown;

    const bool has_alpha = (pf_flags & kPfAlphaPixels) != 0 || mask_a != 0;
    if (bit_count == 32)
    {
        if (mask_r == 0x00ff0000 && mask_g == 0x0000ff00 && mask_b == 0x000000ff)
            return has_alpha ? format_a8r8g8b8 : format_x8r8g8b8;
        if (mask_r == 0x000000ff && mask_g == 0x0000ff00 && mask_b == 0x00ff0000)
            return has_alpha ? format_a8b8g8r8 : format_x8b8g8r8;
    }
    if (bit_count == 16)
    {
        if (mask_r == 0xf800 && mask_g == 0x07e0 && mask_b == 0x001f)
            return format_r5g6b5;
        if (mask_r == 0x7c00 && mask_g == 0x03e0 && mask_b == 0x001f)
            return has_alpha ? format_a1r5g5b5 : format_unknown;
    }
    return format_unknown;
}

std::uint64_t level_bytes(const Header& header, std::uint32_t level)
{
    const std::uint32_t width = header.width >> level;
    const std::uint32_t height = header.height >> level;
    const std::uint32_t w = width != 0 ? width : 1;
    const std::uint32_t h = height != 0 ? height : 1;

    const std::uint32_t block = bytes_per_block(header.format);
    if (block != 0)
    {
        const std::uint64_t blocks_x = (w + 3) / 4;
        const std::uint64_t blocks_y = (h + 3) / 4;
        return blocks_x * blocks_y * block;
    }
    const std::uint32_t bpp = bytes_per_pixel(header.format);
    if (bpp == 0)
        return 0;
    return (std::uint64_t)w * h * bpp;
}
} // namespace

std::uint32_t bytes_per_block(Format format)
{
    switch (format)
    {
    case format_dxt1:
        return 8;
    case format_dxt3:
    case format_dxt5:
        return 16;
    default:
        return 0;
    }
}

bool is_compressed(Format format)
{
    return bytes_per_block(format) != 0;
}

const char* format_name(Format format)
{
    switch (format)
    {
    case format_dxt1:
        return "DXT1";
    case format_dxt3:
        return "DXT3";
    case format_dxt5:
        return "DXT5";
    case format_a8r8g8b8:
        return "A8R8G8B8";
    case format_x8r8g8b8:
        return "X8R8G8B8";
    case format_a8b8g8r8:
        return "A8B8G8R8";
    case format_x8b8g8r8:
        return "X8B8G8R8";
    case format_r5g6b5:
        return "R5G6B5";
    case format_a1r5g5b5:
        return "A1R5G5B5";
    default:
        return "unknown";
    }
}

std::uint64_t level0_bytes(const Header& header)
{
    return level_bytes(header, 0);
}

std::uint64_t mip_chain_bytes(const Header& header)
{
    std::uint64_t total = 0;
    for (std::uint32_t level = 0; level < header.mip_count; ++level)
        total += level_bytes(header, level);
    return total;
}

bool parse_header(const std::uint8_t* data, std::size_t size, Header& header, const char** error)
{
    const char* reason = nullptr;
    Header parsed;

    if (data == nullptr || size < kHeaderBytes)
    {
        reason = "shorter than a DDS header";
    }
    else if (data[0] != 'D' || data[1] != 'D' || data[2] != 'S' || data[3] != ' ')
    {
        reason = "no 'DDS ' magic";
    }
    else if (read_le32(data + 4) != kHeaderSize)
    {
        reason = "header size is not 124";
    }
    else if (read_le32(data + 76) != 32)
    {
        reason = "pixel format size is not 32";
    }

    if (reason == nullptr)
    {
        parsed.flags = read_le32(data + 8);
        parsed.height = read_le32(data + 12);
        parsed.width = read_le32(data + 16);
        parsed.pitch = read_le32(data + 20);
        const std::uint32_t mip_count = read_le32(data + 28);
        parsed.mip_count = (parsed.flags & kFlagMipCount) != 0 && mip_count != 0 ? mip_count : 1;
        parsed.fourcc = read_le32(data + 84);
        parsed.format = detect_format(read_le32(data + 80), parsed.fourcc, read_le32(data + 88),
            read_le32(data + 92), read_le32(data + 96), read_le32(data + 100), read_le32(data + 104));
        parsed.data_offset = kHeaderBytes;

        if (parsed.width == 0 || parsed.height == 0 || parsed.width > 8192 || parsed.height > 8192)
            reason = "dimensions out of range";
        else if (parsed.mip_count > 16)
            reason = "mip count out of range";
        else if (parsed.format == format_unknown)
            reason = "pixel format not supported by this reader";
    }

    if (reason != nullptr)
    {
        if (error != nullptr)
            *error = reason;
        return false;
    }

    header = parsed;
    return true;
}

} // namespace ps3tex
