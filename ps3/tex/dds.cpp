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
constexpr std::uint32_t kCaps2Cubemap = 0x00000200;  // DDSCAPS2_CUBEMAP
constexpr std::uint32_t kCaps2Volume = 0x00200000;   // DDSCAPS2_VOLUME
constexpr std::uint32_t kCaps2AllFaces = 0x0000fc00; // +X -X +Y -Y +Z -Z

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
    if (level >= 32 || header.width > kMaxDimension || header.height > kMaxDimension)
        return 0; // shift UB / arithmetic outside the supported texture range
    const std::uint32_t width = header.width >> level;
    const std::uint32_t height = header.height >> level;
    const std::uint32_t w = width != 0 ? width : 1;
    const std::uint32_t h = height != 0 ? height : 1;

    const std::uint64_t block = bytes_per_block(header.format);
    if (block != 0)
    {
        const std::uint64_t blocks_x = (std::uint64_t(w) + 3) / 4;
        const std::uint64_t blocks_y = (std::uint64_t(h) + 3) / 4;
        return blocks_x * blocks_y * block;
    }
    const std::uint32_t bpp = bytes_per_pixel(header.format);
    if (bpp == 0)
        return 0;
    return std::uint64_t(w) * h * bpp;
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
    if (header.width == 0 || header.height == 0 || header.width > kMaxDimension ||
        header.height > kMaxDimension || header.mip_count == 0 || header.mip_count > kMaxMipCount ||
        (header.face_count != 1 && header.face_count != 6))
        return 0;

    std::uint64_t total = 0;
    for (std::uint32_t level = 0; level < header.mip_count; ++level)
    {
        const std::uint64_t level_size = level_bytes(header, level);
        if (level_size > UINT64_MAX - total)
            return 0;
        total += level_size;
    }
    if (total > UINT64_MAX / header.face_count)
        return 0;
    return total * header.face_count;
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
        parsed.caps = read_le32(data + 108);
        parsed.caps2 = read_le32(data + 112);

        const bool has_cube_flag = (parsed.caps2 & kCaps2Cubemap) != 0;
        const bool has_face_bits = (parsed.caps2 & kCaps2AllFaces) != 0;
        if (parsed.width == 0 || parsed.height == 0 || parsed.width > kMaxDimension ||
            parsed.height > kMaxDimension)
            reason = "dimensions out of range";
        else if (parsed.mip_count > kMaxMipCount)
            reason = "mip count out of range";
        else if (parsed.format == format_unknown)
            reason = "pixel format not supported by this reader";
        else if ((parsed.caps2 & kCaps2Volume) != 0)
            reason = "volume textures are not supported";
        else if (has_cube_flag && (parsed.caps2 & kCaps2AllFaces) != kCaps2AllFaces)
            reason = "cubemap is missing one or more faces";
        else if (has_cube_flag && parsed.width != parsed.height)
            reason = "cubemap faces are not square";
        else if (has_face_bits && !has_cube_flag)
            reason = "cube face bits without DDSCAPS2_CUBEMAP";
        else if (has_cube_flag)
        {
            parsed.cubemap = true;
            parsed.face_count = 6;
        }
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


namespace
{
std::uint32_t read_le16(const std::uint8_t* at)
{
    return (std::uint32_t)at[0] | ((std::uint32_t)at[1] << 8);
}

// DXT5 alpha: a0/a1 select an 8-value palette (interpolated when a0 > a1, with
// hard 0/255 when a0 <= a1), and the 16 texels are 3-bit indices into it.
int dxt5_alpha(const std::uint8_t* block, int texel)
{
    const std::uint32_t a0 = block[0];
    const std::uint32_t a1 = block[1];
    const std::uint64_t bits = (std::uint64_t)block[2] | ((std::uint64_t)block[3] << 8) |
        ((std::uint64_t)block[4] << 16) | ((std::uint64_t)block[5] << 24) |
        ((std::uint64_t)block[6] << 32) | ((std::uint64_t)block[7] << 40);
    const int index = (int)((bits >> (texel * 3)) & 7u);
    if (a0 > a1)
    {
        static const int weights[8] = {0, 7, 6, 5, 4, 3, 2, 1};
        if (index == 0)
            return (int)a0;
        if (index == 1)
            return (int)a1;
        // ((8 - i) * a0 + (i - 1) * a1) / 7 for the six interpolated values.
        return (int)(((std::uint32_t)weights[index] * a0 + (std::uint32_t)(7 - weights[index]) * a1) / 7u);
    }
    if (index == 0)
        return (int)a0;
    if (index == 1)
        return (int)a1;
    if (index == 6)
        return 0;
    if (index == 7)
        return 255;
    static const int weights2[8] = {0, 0, 4, 3, 2, 1, 0, 0};
    return (int)(((std::uint32_t)weights2[index] * a0 + (std::uint32_t)(5 - weights2[index]) * a1) / 5u);
}
} // namespace

bool alpha_coverage(const Header& header, const std::uint8_t* level0, std::size_t size, AlphaCoverage& out)
{
    out = AlphaCoverage{};
    if (level0 == nullptr || header.width == 0 || header.height == 0 ||
        header.width > kMaxDimension || header.height > kMaxDimension)
        return false;

    const std::uint32_t block_bytes = bytes_per_block(header.format);
    const std::uint32_t bpp = bytes_per_pixel(header.format);
    if (block_bytes == 0 && bpp == 0)
        return false;

    const std::uint32_t broad = (header.width + 3) / 4;
    const std::uint32_t tall = (header.height + 3) / 4;
    const std::uint64_t need = block_bytes != 0 ? std::uint64_t(broad) * tall * block_bytes
                                                : std::uint64_t(header.width) * header.height * bpp;
    if (need == 0 || need > size)
        return false;

    out.texels = header.width * header.height;
    if (block_bytes == 0)
    {
        for (std::uint32_t y = 0; y < header.height; ++y)
        {
            for (std::uint32_t x = 0; x < header.width; ++x)
            {
                const std::uint8_t* const texel = level0 + (std::uint64_t(y) * header.width + x) * bpp;
                float alpha = 1.0f;
                if (header.format == format_a8r8g8b8 || header.format == format_a8b8g8r8)
                {
                    // The alpha byte is last in both of these memory layouts.
                    alpha = float(texel[3]) / 255.0f;
                }
                else if (header.format == format_a1r5g5b5)
                {
                    const std::uint32_t value = read_le16(texel);
                    alpha = (value & 0x8000u) != 0 ? 1.0f : 0.0f;
                }

                if (alpha < 0.5f)
                    ++out.transparent;
                else if (alpha < 0.999f)
                    ++out.partial;
            }
        }
        return true;
    }

    for (std::uint32_t by = 0; by < tall; ++by)
    {
        for (std::uint32_t bx = 0; bx < broad; ++bx)
        {
            const std::uint8_t* const block = level0 + (std::uint64_t(by) * broad + bx) * block_bytes;
            for (int texel = 0; texel < 16; ++texel)
            {
                const std::uint32_t x = bx * 4 + (std::uint32_t)(texel & 3);
                const std::uint32_t y = by * 4 + (std::uint32_t)(texel >> 2);
                if (x >= header.width || y >= header.height)
                    continue;

                float alpha = 1.0f;
                if (header.format == format_dxt1)
                {
                    const std::uint32_t c0 = read_le16(block);
                    const std::uint32_t c1 = read_le16(block + 2);
                    if (c0 <= c1)
                    {
                        const std::uint32_t indices = read_le32(block + 4);
                        if (((indices >> (texel * 2)) & 3u) == 3u)
                            alpha = 0.0f;
                    }
                }
                else if (header.format == format_dxt3)
                {
                    const std::uint32_t nibble = (block[texel / 2] >> ((texel & 1) * 4)) & 0x0f;
                    alpha = float(nibble) / 15.0f;
                }
                else if (header.format == format_dxt5)
                {
                    alpha = float(dxt5_alpha(block, texel)) / 255.0f;
                }

                if (alpha < 0.5f)
                    ++out.transparent;
                else if (alpha < 0.999f)
                    ++out.partial;
            }
        }
    }
    return true;
}

} // namespace ps3tex
