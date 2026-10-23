/*
 * Host self-test for ps3/tex/dds.cpp.
 *
 * Build and run on the PC (no PSL1GHT needed):
 *
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/tex \
 *       tools/dds-selftest.cpp ps3/tex/dds.cpp -o /tmp/dds-selftest && /tmp/dds-selftest
 *
 * It builds synthetic DDS headers - the layout is 4 magic bytes plus 124 header
 * bytes, little-endian - and checks the parsed fields, the computed surface
 * sizes and every rejection path. Nothing here touches the game's files.
 */

#include "dds.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
int g_failures = 0;

void check(bool condition, const char* what)
{
    std::printf("%s %s\n", condition ? "ok  " : "FAIL", what);
    if (!condition)
        ++g_failures;
}

void put_le32(std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value)
{
    data[offset + 0] = (std::uint8_t)(value & 0xff);
    data[offset + 1] = (std::uint8_t)((value >> 8) & 0xff);
    data[offset + 2] = (std::uint8_t)((value >> 16) & 0xff);
    data[offset + 3] = (std::uint8_t)((value >> 24) & 0xff);
}

constexpr std::uint32_t flag_mip_count = 0x00020000;
constexpr std::uint32_t pf_fourcc = 0x00000004;
constexpr std::uint32_t pf_rgb = 0x00000040;
constexpr std::uint32_t pf_alpha = 0x00000001;

std::uint32_t fourcc(char a, char b, char c, char d)
{
    return (std::uint32_t)(std::uint8_t)a | ((std::uint32_t)(std::uint8_t)b << 8) |
        ((std::uint32_t)(std::uint8_t)c << 16) | ((std::uint32_t)(std::uint8_t)d << 24);
}

struct Spec
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t mip_count = 0;
    bool mip_flag = false;
    std::uint32_t pf_flags = 0;
    std::uint32_t fourcc_value = 0;
    std::uint32_t bit_count = 0;
    std::uint32_t mask_r = 0;
    std::uint32_t mask_g = 0;
    std::uint32_t mask_b = 0;
    std::uint32_t mask_a = 0;
    bool tga_magic = false;
    std::uint32_t header_size = 124;
    std::uint32_t pf_size = 32;
};

std::vector<std::uint8_t> build(const Spec& spec)
{
    std::vector<std::uint8_t> data(128, 0);
    data[0] = spec.tga_magic ? 'T' : 'D';
    data[1] = spec.tga_magic ? 'G' : 'D';
    data[2] = spec.tga_magic ? 'A' : 'S';
    data[3] = ' ';
    put_le32(data, 4, spec.header_size);
    put_le32(data, 8, (spec.mip_flag ? flag_mip_count : 0) | 0x1007);
    put_le32(data, 12, spec.height);
    put_le32(data, 16, spec.width);
    put_le32(data, 20, 0);
    put_le32(data, 24, 0);
    put_le32(data, 28, spec.mip_count);
    put_le32(data, 76, spec.pf_size);
    put_le32(data, 80, spec.pf_flags);
    put_le32(data, 84, spec.fourcc_value);
    put_le32(data, 88, spec.bit_count);
    put_le32(data, 92, spec.mask_r);
    put_le32(data, 96, spec.mask_g);
    put_le32(data, 100, spec.mask_b);
    put_le32(data, 104, spec.mask_a);
    return data;
}

ps3tex::Header parse_ok(const std::vector<std::uint8_t>& data, const char* what)
{
    ps3tex::Header header;
    const char* error = nullptr;
    const bool ok = ps3tex::parse_header(data.data(), data.size(), header, &error);
    std::printf("%s parse: %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok)
    {
        std::printf("     reason: %s\n", error != nullptr ? error : "(none)");
        ++g_failures;
    }
    return header;
}

void parse_fails(const std::vector<std::uint8_t>& data, const char* what)
{
    ps3tex::Header header;
    const char* error = nullptr;
    const bool ok = ps3tex::parse_header(data.data(), data.size(), header, &error);
    const bool rejected = !ok && error != nullptr;
    std::printf("%s reject: %s (%s)\n", rejected ? "ok  " : "FAIL", what, ok ? "accepted" : error);
    if (!rejected)
        ++g_failures;
}
} // namespace

int main()
{
    std::printf("-- dds header self-test --\n");

    // DXT1, 256x256, 9 mips: level 0 is 64x64 blocks of 8 bytes.
    {
        Spec spec;
        spec.width = 256;
        spec.height = 256;
        spec.mip_count = 9;
        spec.mip_flag = true;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '1');
        const ps3tex::Header header = parse_ok(build(spec), "DXT1 256x256, 9 mips");
        check(header.format == ps3tex::format_dxt1, "  format is DXT1");
        check(header.width == 256 && header.height == 256, "  dimensions are 256x256");
        check(header.mip_count == 9, "  mip count is 9");
        check(header.data_offset == 128, "  pixel data starts at byte 128");
        check(ps3tex::is_compressed(header.format), "  DXT1 counts as compressed");
        check(ps3tex::level0_bytes(header) == 32768, "  level 0 is 32 KB (64*64 blocks * 8)");
        check(ps3tex::mip_chain_bytes(header) == 43704, "  the 9-level chain is 43,704 bytes");
    }

    // DXT5, 128x64, single level.
    {
        Spec spec;
        spec.width = 128;
        spec.height = 64;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '5');
        const ps3tex::Header header = parse_ok(build(spec), "DXT5 128x64, no mip flag");
        check(header.format == ps3tex::format_dxt5, "  format is DXT5");
        check(header.mip_count == 1, "  a file without DDSD_MIPMAPCOUNT is one level");
        check(ps3tex::level0_bytes(header) == 8192, "  level 0 is 8,192 bytes (32*16 blocks * 16)");
    }

    // A8R8G8B8, 64x32, three mips.
    {
        Spec spec;
        spec.width = 64;
        spec.height = 32;
        spec.mip_count = 3;
        spec.mip_flag = true;
        spec.pf_flags = pf_rgb | pf_alpha;
        spec.bit_count = 32;
        spec.mask_r = 0x00ff0000;
        spec.mask_g = 0x0000ff00;
        spec.mask_b = 0x000000ff;
        spec.mask_a = 0xff000000;
        const ps3tex::Header header = parse_ok(build(spec), "A8R8G8B8 64x32, 3 mips");
        check(header.format == ps3tex::format_a8r8g8b8, "  format is A8R8G8B8");
        check(!ps3tex::is_compressed(header.format), "  A8R8G8B8 counts as uncompressed");
        check(ps3tex::level0_bytes(header) == 8192, "  level 0 is 8,192 bytes");
        check(ps3tex::mip_chain_bytes(header) == 10752, "  the 3-level chain is 10,752 bytes");
    }

    // X8R8G8B8 (no alpha mask), 16x16.
    {
        Spec spec;
        spec.width = 16;
        spec.height = 16;
        spec.pf_flags = pf_rgb;
        spec.bit_count = 32;
        spec.mask_r = 0x00ff0000;
        spec.mask_g = 0x0000ff00;
        spec.mask_b = 0x000000ff;
        const ps3tex::Header header = parse_ok(build(spec), "X8R8G8B8 16x16");
        check(header.format == ps3tex::format_x8r8g8b8, "  no alpha mask means X8R8G8B8");
    }

    // 16-bit formats.
    {
        Spec spec;
        spec.width = 8;
        spec.height = 8;
        spec.pf_flags = pf_rgb;
        spec.bit_count = 16;
        spec.mask_r = 0xf800;
        spec.mask_g = 0x07e0;
        spec.mask_b = 0x001f;
        const ps3tex::Header header = parse_ok(build(spec), "R5G6B5 8x8");
        check(header.format == ps3tex::format_r5g6b5, "  format is R5G6B5");
        check(ps3tex::level0_bytes(header) == 128, "  8x8 at 16 bpp is 128 bytes");
    }

    // Non-square mip chain: 8x8, 2 levels = 4x4 and 2x2 -> DXT1 1+1 block of 8
    // bytes each when the size drops below a block.
    {
        Spec spec;
        spec.width = 8;
        spec.height = 8;
        spec.mip_count = 4;
        spec.mip_flag = true;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '1');
        const ps3tex::Header header = parse_ok(build(spec), "DXT1 8x8, 4 mips");
        // 8x8 -> 2x2 blocks = 4 blocks * 8 = 32; 4x4 -> 1 block = 8; 2x2 and
        // 1x1 -> 1 block each = 8 + 8.
        check(ps3tex::mip_chain_bytes(header) == 56, "  small mips clamp to one block");
    }

    // Rejections.
    {
        Spec spec;
        spec.width = 16;
        spec.height = 16;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '3');
        std::vector<std::uint8_t> data = build(spec);

        std::vector<std::uint8_t> short_data(data.begin(), data.begin() + 64);
        parse_fails(short_data, "truncated header");

        std::vector<std::uint8_t> bad_magic = data;
        bad_magic[0] = 'T';
        parse_fails(bad_magic, "not a DDS file");

        std::vector<std::uint8_t> bad_size = data;
        put_le32(bad_size, 4, 120);
        parse_fails(bad_size, "header size 120");

        std::vector<std::uint8_t> bad_pf = data;
        put_le32(bad_pf, 76, 24);
        parse_fails(bad_pf, "pixel format size 24");

        std::vector<std::uint8_t> zero_width = data;
        put_le32(zero_width, 16, 0);
        parse_fails(zero_width, "zero width");

        std::vector<std::uint8_t> huge = data;
        put_le32(huge, 16, 16384);
        parse_fails(huge, "width above 8192");

        std::vector<std::uint8_t> many_mips = data;
        put_le32(many_mips, 8, flag_mip_count);
        put_le32(many_mips, 28, 20);
        parse_fails(many_mips, "20 mip levels");

        std::vector<std::uint8_t> dx10 = data;
        put_le32(dx10, 84, fourcc('D', 'X', '1', '0'));
        parse_fails(dx10, "DX10 extended header");

        Spec tga;
        tga.tga_magic = true;
        tga.width = 16;
        tga.height = 16;
        parse_fails(build(tga), "a TGA named .dds");
    }

    std::printf(g_failures == 0 ? "-- all checks passed --\n" : "-- %d FAILURES --\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
