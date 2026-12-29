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
#include "chain.h"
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
    std::uint32_t caps = 0;
    std::uint32_t caps2 = 0;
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
    put_le32(data, 108, spec.caps);
    put_le32(data, 112, spec.caps2);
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

    // Alpha coverage: the demo's decision "is this material alpha-tested". Each
    // case is one level-0 payload, 8x8 pixels = 2x2 blocks.
    {
        ps3tex::Header header;
        header.width = 8;
        header.height = 8;

        // DXT1, every block in the 3-colour + transparent mode with all texels
        // at index 3: fully cut out.
        {
            header.format = ps3tex::format_dxt1;
            std::vector<std::uint8_t> blocks(4 * 8, 0);
            for (int b = 0; b < 4; ++b)
            {
                blocks[b * 8 + 0] = 0x00; // c0 = 0
                blocks[b * 8 + 1] = 0x00;
                blocks[b * 8 + 2] = 0xff; // c1 = 0xffff, so c0 <= c1
                blocks[b * 8 + 3] = 0xff;
                blocks[b * 8 + 4] = 0xff; // indices: 11 11 11 11 ...
                blocks[b * 8 + 5] = 0xff;
                blocks[b * 8 + 6] = 0xff;
                blocks[b * 8 + 7] = 0xff;
            }
            ps3tex::AlphaCoverage coverage;
            check(ps3tex::alpha_coverage(header, blocks.data(), blocks.size(), coverage),
                "  DXT1 cut-out: coverage is computed");
            check(coverage.texels == 64 && coverage.transparent == 64,
                "  DXT1 3-colour mode index 3 counts as transparent");
        }
        // DXT1, 4-colour mode (c0 > c1): index 3 is a solid colour, not alpha.
        {
            header.format = ps3tex::format_dxt1;
            std::vector<std::uint8_t> blocks(4 * 8, 0);
            for (int b = 0; b < 4; ++b)
            {
                blocks[b * 8 + 0] = 0xff; // c0 = 0xffff
                blocks[b * 8 + 1] = 0xff;
                blocks[b * 8 + 2] = 0x00; // c1 = 0, so c0 > c1
                blocks[b * 8 + 3] = 0x00;
                blocks[b * 8 + 4] = 0xff;
            }
            ps3tex::AlphaCoverage coverage;
            check(ps3tex::alpha_coverage(header, blocks.data(), blocks.size(), coverage) &&
                      coverage.transparent == 0,
                "  DXT1 4-colour mode is opaque even with index 3");
        }
        // DXT3, every texel at 8/15: a gradient, not a cut-out.
        {
            header.format = ps3tex::format_dxt3;
            std::vector<std::uint8_t> blocks(4 * 16, 0);
            for (int b = 0; b < 4; ++b)
                for (int i = 0; i < 8; ++i)
                    blocks[b * 16 + i] = 0x88;
            ps3tex::AlphaCoverage coverage;
            check(ps3tex::alpha_coverage(header, blocks.data(), blocks.size(), coverage) &&
                      coverage.transparent == 0 && coverage.partial == 64,
                "  DXT3 8/15 alpha counts as partial");
        }
        // DXT5 with a0 < a1 and every index 6: the hard zero.
        {
            header.format = ps3tex::format_dxt5;
            std::vector<std::uint8_t> blocks(4 * 16, 0);
            std::uint64_t indices = 0;
            for (int texel = 0; texel < 16; ++texel)
                indices |= (std::uint64_t)6 << (texel * 3); // every texel: index 6
            for (int b = 0; b < 4; ++b)
            {
                blocks[b * 16 + 0] = 0x20; // a0 = 32
                blocks[b * 16 + 1] = 0xff; // a1 = 255, so a0 <= a1
                for (int i = 0; i < 6; ++i)
                    blocks[b * 16 + 2 + i] = (std::uint8_t)((indices >> (i * 8)) & 0xff);
            }
            ps3tex::AlphaCoverage coverage;
            check(ps3tex::alpha_coverage(header, blocks.data(), blocks.size(), coverage) &&
                      coverage.transparent == 64,
                "  DXT5 a0<=a1 index 6 is alpha 0");
        }
        // Short payload is rejected rather than read past its end.
        {
            header.format = ps3tex::format_dxt1;
            std::vector<std::uint8_t> blocks(7, 0);
            ps3tex::AlphaCoverage coverage;
            check(!ps3tex::alpha_coverage(header, blocks.data(), blocks.size(), coverage),
                "  a short payload is rejected");
        }
    }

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

    // The real sky shape: 512x512 DXT1, six faces, no mips (sky_19_cube.dds).
    {
        Spec spec;
        spec.width = 512;
        spec.height = 512;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '1');
        spec.caps = 0x00001008; // DDSCAPS_TEXTURE | DDSCAPS_COMPLEX
        spec.caps2 = 0x0000fe00; // DDSCAPS2_CUBEMAP | all six faces
        const ps3tex::Header sky = parse_ok(build(spec), "cubemap: DXT1 512x512, 6 faces");
        check(sky.cubemap && sky.face_count == 6, "  the six cube faces are recognised");
        check(ps3tex::level0_bytes(sky) == 131072, "  one face's level 0 is 128 KiB");
        check(ps3tex::mip_chain_bytes(sky) == 786432, "  all six faces are 768 KiB");

        Spec flat = spec;
        flat.caps2 = 0;
        const ps3tex::Header two_d = parse_ok(build(flat), "2D: DXT1 512x512");
        check(!two_d.cubemap && two_d.face_count == 1, "  a 2D texture has one face");

        Spec missing = spec;
        missing.caps2 = 0x00007e00; // all faces except -Z
        parse_fails(build(missing), "cubemap missing a face");

        Spec no_flag = spec;
        no_flag.caps2 = 0x0000fc00; // face bits without DDSCAPS2_CUBEMAP
        parse_fails(build(no_flag), "cube face bits without DDSCAPS2_CUBEMAP");

        Spec volume = spec;
        volume.caps2 = 0x00200000; // DDSCAPS2_VOLUME
        parse_fails(build(volume), "volume texture");

        Spec oblong = spec;
        oblong.width = 512;
        oblong.height = 256;
        parse_fails(build(oblong), "non-square cubemap face");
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

        check(rsx_swap_unit(format_dxt1) == 0, "DXT1 payload is uploaded as it is");
        check(rsx_swap_unit(format_dxt3) == 0, "DXT3 payload is uploaded as it is");
        check(rsx_swap_unit(format_dxt5) == 0, "DXT5 payload is uploaded as it is");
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

        // DXT: the payload must reach RSX memory byte for byte, because the RSX
        // decodes a block exactly as a PC decodes BC1/BC2/BC3 (RPCS3 uploads
        // them with swap_bytes = false). A known block is checked against the
        // palette a PC decoder produces, so the assertion is about the *data*
        // and not only about the unit being 0.
        {
            // color0 = 0xF800 (red), color1 = 0x001F (blue), indices 0,1,2,3
            // repeating (0xE4E4E4E4). c0 > c1, so 4-colour mode.
            const std::uint8_t block[8] = {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0xE4, 0xE4, 0xE4};
            std::uint8_t uploaded[8];
            std::memcpy(uploaded, block, sizeof(block));
            const std::uint32_t unit = rsx_swap_unit(format_dxt1);
            check(unit == 0, "a DXT1 payload has no swap unit");
            check(swap_payload(uploaded, sizeof(uploaded), unit) == 0, "and swap_payload converts nothing");
            check(std::memcmp(uploaded, block, sizeof(block)) == 0, "so the block reaches RSX memory unchanged");

            // Decode the same bytes the way the hardware will: color0 is the
            // first 16-bit little-endian value of the block.
            const std::uint32_t c0 = (std::uint32_t)block[0] | ((std::uint32_t)block[1] << 8);
            const std::uint32_t c1 = (std::uint32_t)block[2] | ((std::uint32_t)block[3] << 8);
            check(c0 == 0xF800 && c1 == 0x001F, "the block still decodes as red and blue endpoints");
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

    // --- chain.cpp: the RSX linear layout for a .dds mip chain --------------
    {
        using namespace ps3tex;

        // A 512x512 DXT1 with 10 levels: every level is pitch0 wide, so the
        // image is 1024 * (128 + 64 + 32 + 16 + 8 + 4 + 2 + 1 + 1 + 1) bytes,
        // against 174,776 for the tight .dds chain.
        Spec spec;
        spec.width = 512;
        spec.height = 512;
        spec.mip_count = 10;
        spec.mip_flag = true;
        spec.pf_flags = pf_fourcc;
        spec.fourcc_value = fourcc('D', 'X', 'T', '1');
        const Header dxt = parse_ok(build(spec), "chain: DXT1 512x512, 10 mips");

        ChainLayout layout;
        const char* error = nullptr;
        check(chain_layout(dxt, layout, &error), "a DXT1 512x512 chain has an RSX layout");
        check(layout.pitch == 1024, "  level 0 pitch is 128 blocks of 8 bytes");
        check(layout.level_count == 10, "  all 10 levels are laid out");
        check(layout.total == 1024u * 257u, "  the RSX image is pitch0 * 257 rows (263,168 bytes)");
        check(layout.dds_total == mip_chain_bytes(dxt), "  and the .dds side matches mip_chain_bytes()");
        check(layout.level_offset[1] == 1024u * 128u, "  level 1 starts after level 0's rows");
        check(layout.level_size[1] == 1024u * 64u, "  level 1 is still pitch0 wide (64 rows)");
        check(layout.level_row_bytes[1] == 512, "  but only 512 of its 1024 bytes are data");
        check(layout.level_offset[2] == 1024u * 192u, "  level 2 follows level 1 with no extra padding");

        // 8x8 DXT1 with 4 levels: the smallest levels still cost a whole block,
        // which is a real texture in this game ("DXT1 4 mips, 56 bytes, pitch 16").
        spec.width = 8;
        spec.height = 8;
        spec.mip_count = 4;
        const Header tiny = parse_ok(build(spec), "chain: DXT1 8x8, 4 mips");
        check(chain_layout(tiny, layout, &error), "an 8x8 chain has an RSX layout");
        check(layout.pitch == 16 && layout.dds_total == 56, "  its .dds chain is 56 bytes as on hardware");
        check(layout.total == 16u * 5u, "  and its RSX image is 16 * 5 rows (80 bytes)");

        // Uncompressed 32-bit: rows are pixels, and the same padding rule holds.
        Spec rgba;
        rgba.width = 128;
        rgba.height = 64;
        rgba.mip_count = 3;
        rgba.mip_flag = true;
        rgba.pf_flags = pf_rgb | pf_alpha;
        rgba.bit_count = 32;
        rgba.mask_r = 0x00ff0000;
        rgba.mask_g = 0x0000ff00;
        rgba.mask_b = 0x000000ff;
        rgba.mask_a = 0xff000000;
        const Header colour = parse_ok(build(rgba), "chain: A8R8G8B8 128x64, 3 mips");
        check(chain_layout(colour, layout, &error), "an uncompressed chain has an RSX layout");
        check(layout.pitch == 512, "  level 0 pitch is 128 * 4 bytes");
        check(layout.total == 512u * (64u + 32u + 16u), "  the RSX image is pitch0 * 112 rows");
        check(layout.dds_total == 43008, "  the .dds chain is tight (32,768 + 8,192 + 2,048)");

        // repack_chain: each level's rows must land at pitch0 stride and keep
        // their bytes, and nothing may be read past the .dds chain.
        spec.width = 16;
        spec.height = 16;
        spec.mip_count = 3;
        const Header small = parse_ok(build(spec), "chain: DXT1 16x16, 3 mips");
        check(chain_layout(small, layout, &error), "  a 16x16 chain has an RSX layout");
        std::vector<std::uint8_t> dds_chain(layout.dds_total);
        for (std::size_t i = 0; i < dds_chain.size(); ++i)
            dds_chain[i] = (std::uint8_t)(i + 1);
        std::vector<std::uint8_t> image(layout.total, 0xEE);
        check(repack_chain(layout, dds_chain.data(), dds_chain.size(), image.data(), image.size(), &error),
            "  the chain repacks");
        bool rows_ok = true;
        for (std::uint32_t level = 0; level < layout.level_count; ++level)
        {
            const std::uint32_t rows = layout.level_size[level] / layout.pitch;
            for (std::uint32_t row = 0; row < rows; ++row)
            {
                const std::uint8_t* const got = image.data() + layout.level_offset[level] + std::size_t(row) * layout.pitch;
                const std::uint8_t* const want = dds_chain.data() + layout.dds_offset[level] + std::size_t(row) * layout.level_row_bytes[level];
                if (std::memcmp(got, want, layout.level_row_bytes[level]) != 0)
                    rows_ok = false;
                // Padding beyond the row must be untouched.
                for (std::uint32_t pad = layout.level_row_bytes[level]; pad < layout.pitch; ++pad)
                    if (got[pad] != 0xEE)
                        rows_ok = false;
            }
        }
        check(rows_ok, "  every row lands at the level-0 pitch and the padding is untouched");

        // A cubemap repeats the same face chain six times: 512x512 DXT1, no
        // mips, 128 KiB per face and 768 KiB total.
        Spec cube;
        cube.width = 512;
        cube.height = 512;
        cube.pf_flags = pf_fourcc;
        cube.fourcc_value = fourcc('D', 'X', 'T', '1');
        cube.caps2 = 0x0000fe00;
        const Header sky = parse_ok(build(cube), "chain: DXT1 512x512 cubemap");
        check(chain_layout(sky, layout, &error), "  the cubemap has an RSX layout");
        check(layout.face_count == 6, "  six faces are laid out");
        check(layout.face_size == 131072 && layout.total == 786432, "  128 KiB per face, 768 KiB total");
        check(layout.dds_total == mip_chain_bytes(sky), "  the .dds side matches mip_chain_bytes()");
        check(layout.face_offset[1] == 131072 && layout.face_offset[5] == 5u * 131072,
            "  the face offsets are contiguous");
        std::vector<std::uint8_t> cube_dds(layout.dds_total);
        for (std::size_t i = 0; i < cube_dds.size(); ++i)
            cube_dds[i] = (std::uint8_t)(i * 7u + 3u);
        std::vector<std::uint8_t> cube_image(layout.total, 0xEE);
        check(repack_chain(layout, cube_dds.data(), cube_dds.size(), cube_image.data(), cube_image.size(),
                  &error),
            "  the cubemap repacks");
        bool faces_ok = true;
        for (std::uint32_t face = 0; face < 6; ++face)
            if (cube_image[layout.face_offset[face]] != cube_dds[layout.dds_face_offset[face]])
                faces_ok = false;
        check(faces_ok, "  every face starts with its own .dds bytes");

        // Rejections.
        Spec many;
        many.width = 64;
        many.height = 64;
        many.mip_count = 20;
        many.mip_flag = true;
        many.pf_flags = pf_fourcc;
        many.fourcc_value = fourcc('D', 'X', 'T', '1');
        ps3tex::Header too_many;
        const char* parse_error = nullptr;
        if (ps3tex::parse_header(build(many).data(), build(many).size(), too_many, &parse_error))
            check(!chain_layout(too_many, layout, &error), "20 levels are refused by the layout");

        // The maximum accepted input must still fit 32-bit offsets; larger or
        // malformed Headers must be rejected by the layout helper itself, since
        // callers can construct a Header without parse_header().
        Header maximum;
        maximum.width = 8192;
        maximum.height = 8192;
        maximum.mip_count = 16;
        maximum.face_count = 6;
        maximum.format = format_a8r8g8b8;
        ChainLayout maximum_layout;
        check(chain_layout(maximum, maximum_layout, &error),
            "the maximum 8192x8192 RGBA 16-mip cubemap has a 32-bit layout");
        check(maximum_layout.face_count == 6 && maximum_layout.total > 0 &&
                  maximum_layout.total <= UINT32_MAX &&
                  std::uint64_t(maximum_layout.face_offset[5]) + maximum_layout.face_size <=
                      maximum_layout.total,
            "  its face offsets stay inside the total");
        check(mip_chain_bytes(maximum) == maximum_layout.dds_total,
            "  mip_chain_bytes() agrees with dds_total at the maximum size");

        Header bad_header;
        bad_header.width = 8193;
        bad_header.height = 1;
        bad_header.mip_count = 1;
        bad_header.face_count = 1;
        bad_header.format = format_dxt1;
        check(!chain_layout(bad_header, layout, &error), "width above 8192 is refused by chain_layout");
        bad_header.width = 0xFFFFFFFFu;
        bad_header.height = 0xFFFFFFFFu;
        check(!chain_layout(bad_header, layout, &error), "huge dimensions are refused by chain_layout");
        bad_header.width = 16;
        bad_header.height = 16;
        bad_header.mip_count = 17;
        check(!chain_layout(bad_header, layout, &error), "17 mip levels are refused by chain_layout");
        bad_header.mip_count = 1;
        bad_header.face_count = 2;
        check(!chain_layout(bad_header, layout, &error), "face count 2 is refused by chain_layout");
        bad_header.face_count = 1;
        bad_header.format = format_a8b8g8r8;
        check(!chain_layout(bad_header, layout, &error), "a format with no RSX layout is refused");
        check(!chain_layout(bad_header, layout, nullptr), "chain_layout accepts a null error pointer");

        Header invalid_for_bytes = maximum;
        invalid_for_bytes.mip_count = 17;
        check(mip_chain_bytes(invalid_for_bytes) == 0, "mip_chain_bytes rejects an invalid mip count");
        invalid_for_bytes = maximum;
        invalid_for_bytes.face_count = 2;
        check(mip_chain_bytes(invalid_for_bytes) == 0, "mip_chain_bytes rejects an invalid face count");
        invalid_for_bytes = maximum;
        invalid_for_bytes.width = 0xFFFFFFFFu;
        check(mip_chain_bytes(invalid_for_bytes) == 0, "mip_chain_bytes rejects out-of-range dimensions");

        // alpha_coverage() on uncompressed formats: small texels, not 4x4
        // blocks. It must also reject arbitrary out-of-range Headers before
        // computing width * height or a payload size that could overflow.
        {
            Header header;
            header.width = 2;
            header.height = 2;
            header.format = format_a8r8g8b8;
            std::vector<std::uint8_t> pixels(16, 0xff);
            pixels[3] = 0x00;   // texel 0: alpha 0 -> transparent
            pixels[7] = 0x80;   // texel 1: alpha 128/255 -> partial
            AlphaCoverage coverage;
            check(alpha_coverage(header, pixels.data(), pixels.size(), coverage),
                "A8R8G8B8 alpha coverage is computed");
            check(coverage.texels == 4 && coverage.transparent == 1 && coverage.partial == 1,
                "  A8R8G8B8 counts transparent, partial and opaque texels");

            Header half;
            half.width = 2;
            half.height = 1;
            half.format = format_a1r5g5b5;
            const std::uint8_t bits[4] = {0x1f, 0x00, 0xff, 0xff}; // alpha 0, alpha 1
            check(alpha_coverage(half, bits, sizeof(bits), coverage) && coverage.texels == 2 &&
                      coverage.transparent == 1 && coverage.partial == 0,
                "A1R5G5B5 alpha coverage reads the alpha bit per texel");

            Header opaque;
            opaque.width = 2;
            opaque.height = 1;
            opaque.format = format_x8r8g8b8;
            const std::uint8_t rgba[8] = {};
            check(alpha_coverage(opaque, rgba, sizeof(rgba), coverage) && coverage.texels == 2 &&
                      coverage.transparent == 0 && coverage.partial == 0,
                "X8R8G8B8 counts every texel as opaque");

            Header huge;
            huge.width = 0xFFFFFFFFu;
            huge.height = 0xFFFFFFFFu;
            huge.format = format_dxt1;
            check(!alpha_coverage(huge, pixels.data(), pixels.size(), coverage),
                "alpha_coverage rejects dimensions above the supported maximum");
            huge.format = format_a8r8g8b8;
            check(!alpha_coverage(huge, pixels.data(), pixels.size(), coverage),
                "  including uncompressed formats with overflowing area");
        }

        // repack_chain bounds and layout consistency.
        {
            Header header;
            header.width = 16;
            header.height = 16;
            header.mip_count = 3;
            header.face_count = 1;
            header.format = format_dxt1;
            ChainLayout valid;
            check(chain_layout(header, valid, &error), "repack guard: valid chain layout");
            std::vector<std::uint8_t> source(valid.dds_total, 0x5a);
            std::vector<std::uint8_t> destination(valid.total, 0xaa);
            check(!repack_chain(valid, source.data(), source.size() - 1, destination.data(),
                      destination.size(), &error),
                "repack_chain rejects a short source");
            bool untouched = true;
            for (std::uint8_t byte : destination)
                if (byte != 0xaa)
                    untouched = false;
            check(untouched, "  a rejected repack writes nothing");
            check(!repack_chain(valid, source.data(), source.size(), destination.data(),
                      destination.size() - 1, &error),
                "repack_chain rejects a short destination");
            check(!repack_chain(valid, nullptr, source.size(), destination.data(), destination.size(), &error),
                "repack_chain rejects a null source");
            check(!repack_chain(valid, source.data(), source.size(), nullptr, destination.size(), &error),
                "repack_chain rejects a null destination");
            check(!repack_chain(valid, source.data(), 0, destination.data(), destination.size(), nullptr),
                "repack_chain accepts a null error pointer");

            ChainLayout bad = valid;
            bad.face_count = 7;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects face_count above 6");
            bad = valid;
            bad.level_count = 17;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects level_count above 16");
            bad = valid;
            bad.face_offset[0] = bad.total;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects a face offset outside the image");
            bad = valid;
            bad.level_offset[1] = bad.face_size;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects a level offset outside the face");
            bad = valid;
            bad.level_row_bytes[0] = bad.pitch + 1;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects a row longer than the pitch");
            bad = valid;
            bad.level_size[0] += 1;
            check(!repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(),
                      &error),
                "repack_chain rejects a level size that is not whole rows");
        }
    }

    std::printf(g_failures == 0 ? "-- all checks passed --\n" : "-- %d FAILURES --\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
