/*
 * Host self-test for ps3/tex/dds.cpp.
 *
 * Build and run on the PC (no PSL1GHT needed):
 *
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/tex \
 *       tools/dds-selftest.cpp ps3/tex/dds.cpp ps3/tex/rsx_texture.cpp \
 *       -o /tmp/dds-selftest && /tmp/dds-selftest
 *
 * It builds synthetic DDS headers - the layout is 4 magic bytes plus 124 header
 * bytes, little-endian - and checks the parsed fields, the computed surface
 * sizes and every rejection path. Nothing here touches the game's files.
 */

#include "dds.h"
#include "rsx_texture.h"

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

    // --- rsx_texture.cpp: GCM format mapping and payload byte order ---------
    {
        using namespace ps3tex;

        check(rsx_format(format_dxt1) == RsxFormat::dxt1, "DXT1 has an RSX format");
        check(rsx_format(format_dxt3) == RsxFormat::dxt23, "DXT3 maps to the RSX DXT23 format");
        check(rsx_format(format_dxt5) == RsxFormat::dxt45, "DXT5 maps to the RSX DXT45 format");
        check(rsx_format(format_a8r8g8b8) == RsxFormat::a8r8g8b8, "A8R8G8B8 has an RSX format");
        check(rsx_format(format_x8r8g8b8) == RsxFormat::d8r8g8b8, "X8R8G8B8 maps to D8R8G8B8");
        check(rsx_format(format_r5g6b5) == RsxFormat::r5g6b5, "R5G6B5 has an RSX format");
        check(rsx_format(format_a1r5g5b5) == RsxFormat::a1r5g5b5, "A1R5G5B5 has an RSX format");
        check(rsx_format(format_a8b8g8r8) == RsxFormat::none, "A8B8G8R8 is refused (needs a channel swizzle)");
        check(rsx_format(format_x8b8g8r8) == RsxFormat::none, "X8B8G8R8 is refused (needs a channel swizzle)");
        check(rsx_format(format_unknown) == RsxFormat::none, "an unknown format has no RSX format");

        check(rsx_swap_unit(format_dxt1) == 4, "DXT1 payload swaps in 32-bit units");
        check(rsx_swap_unit(format_dxt3) == 4, "DXT3 payload swaps in 32-bit units");
        check(rsx_swap_unit(format_dxt5) == 4, "DXT5 payload swaps in 32-bit units");
        check(rsx_swap_unit(format_a8r8g8b8) == 4, "A8R8G8B8 swaps in 32-bit units");
        check(rsx_swap_unit(format_r5g6b5) == 2, "R5G6B5 swaps in 16-bit units");
        check(rsx_swap_unit(format_a1r5g5b5) == 2, "A1R5G5B5 swaps in 16-bit units");
        check(rsx_swap_unit(format_a8b8g8r8) == 0, "A8B8G8R8 has no swap unit");
        check(rsx_swap_unit(format_unknown) == 0, "an unknown format has no swap unit");

        // Swapping twice restores the payload exactly, for both unit sizes.
        std::vector<std::uint8_t> payload(64);
        for (std::size_t i = 0; i < payload.size(); ++i)
            payload[i] = (std::uint8_t)(i * 7 + 3);
        const std::vector<std::uint8_t> original = payload;

        check(swap_payload(payload.data(), payload.size(), 4) == 64, "swap converts the whole 64-byte payload");
        check(payload != original, "swap actually changes the payload");
        swap_payload(payload.data(), payload.size(), 4);
        check(payload == original, "swapping twice with a 32-bit unit restores the bytes");
        swap_payload(payload.data(), payload.size(), 2);
        swap_payload(payload.data(), payload.size(), 2);
        check(payload == original, "swapping twice with a 16-bit unit restores the bytes");

        // A trailing partial group is left alone and reported.
        std::vector<std::uint8_t> odd = original;
        check(swap_payload(odd.data(), 10, 4) == 8, "a 10-byte payload converts 8 bytes in 32-bit units");
        check(odd[8] == original[8] && odd[9] == original[9], "the trailing partial group is untouched");

        // The property the transform exists for: after the swap, reading the
        // payload as big-endian 32-bit words gives the same values as reading
        // the original as little-endian words - which is what the .dds file
        // means and what the PC DXT decoders read.
        {
            // DXT1 block: color0 = 0xF800 (red), color1 = 0x001F (blue),
            // 16 2-bit indices 0,1,2,3 repeating (0xE4E4E4E4).
            std::uint8_t block[8] = {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0xE4, 0xE4, 0xE4};
            const auto le_word = [](const std::uint8_t* p) {
                return (std::uint32_t)p[0] | ((std::uint32_t)p[1] << 8) | ((std::uint32_t)p[2] << 16) |
                       ((std::uint32_t)p[3] << 24);
            };
            const std::uint32_t le0 = le_word(block + 0);
            const std::uint32_t le1 = le_word(block + 4);

            check(swap_payload(block, sizeof block, 4) == 8, "a DXT1 block swaps as two 32-bit units");

            const auto be_word = [](const std::uint8_t* p) {
                return ((std::uint32_t)p[0] << 24) | ((std::uint32_t)p[1] << 16) | ((std::uint32_t)p[2] << 8) |
                       (std::uint32_t)p[3];
            };
            const std::uint32_t be0 = be_word(block + 0);
            const std::uint32_t be1 = be_word(block + 4);

            check(be0 == le0, "the swapped endpoint word reads back as color0 | color1 << 16");
            check((be0 & 0xffff) == 0xF800, "color0 lands in bits 0..15 after the swap");
            check((be0 >> 16) == 0x001F, "color1 lands in bits 16..31 after the swap");
            check(be1 == le1, "the swapped index word reads back as the same 32-bit index field");
            check((be1 & 3) == 0 && ((be1 >> 2) & 3) == 1, "pixel 0 and 1 keep their index order");

            swap_payload(block, sizeof block, 4);
            check(block[0] == 0x00 && block[1] == 0xF8 && block[2] == 0x1F && block[3] == 0x00,
                   "the block is byte-identical to the file after a round trip");
        }

        // Uncompressed 32-bit colour: a .dds A8R8G8B8 pixel is stored B,G,R,A
        // (value 0xAARRGGBB little-endian); the RSX wants A,R,G,B in memory,
        // which is exactly what PSL1GHT's rsxtest sample writes.
        {
            std::uint8_t pixel[4] = {0x30, 0x20, 0x10, 0xFF}; // B=0x30 G=0x20 R=0x10 A=0xFF
            swap_payload(pixel, 4, rsx_swap_unit(format_a8r8g8b8));
            check(pixel[0] == 0xFF && pixel[1] == 0x10 && pixel[2] == 0x20 && pixel[3] == 0x30,
                  "A8R8G8B8 becomes A,R,G,B in memory");
        }

        // 16-bit colour: two texels share a word; each keeps its position and
        // its value when read big-endian.
        {
            std::uint8_t texels[4] = {0x1F, 0x00, 0xE0, 0x07}; // 0x001F (blue), 0x07E0 (green)
            swap_payload(texels, sizeof texels, rsx_swap_unit(format_r5g6b5));
            check(((std::uint32_t)texels[0] << 8 | texels[1]) == 0x001F, "R5G6B5 texel 0 keeps its value");
            check(((std::uint32_t)texels[2] << 8 | texels[3]) == 0x07E0, "R5G6B5 texel 1 keeps its value");
        }
    }

    std::printf(g_failures == 0 ? "-- all checks passed --\n" : "-- %d FAILURES --\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
