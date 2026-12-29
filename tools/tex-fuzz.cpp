/*
 * Mutation fuzz harness for the DDS / mip-chain parsers
 * (ps3/tex/dds.cpp, ps3/tex/chain.cpp, ps3/tex/rsx_texture.cpp).
 *
 * Seeds are valid synthetic DDS headers (2D compressed, cubemap, uncompressed
 * RGBA and 16-bit) built with the same little-endian layout as the files in
 * the game archives. Each iteration either mutates a seed header (bit flips,
 * byte writes, truncation, insertion/removal), feeds a random buffer, or builds
 * an arbitrary Header / ChainLayout and calls every public helper. All size and
 * offset guards are expected to reject malformed input cleanly, so a sanitizer
 * report is a bug. Each run uses a fresh seed by default and prints it; pass
 * `--seed N` to replay a deterministic run (`--dump-corpus DIR` writes the
 * synthetic DDS seeds). Build with ASan/UBSan in CI:
 *
 *   g++ -std=c++17 -O1 -g -fsanitize=address,undefined \
 *       -fno-sanitize-recover=all -fno-omit-frame-pointer -Wall -Wextra -I ps3/tex \
 *       tools/tex-fuzz.cpp ps3/tex/dds.cpp ps3/tex/chain.cpp ps3/tex/rsx_texture.cpp \
 *       -o /tmp/tex-fuzz
 *   /tmp/tex-fuzz --iterations 20000
 */

#include "chain.h"
#include "dds.h"
#include "rsx_texture.h"

#include "fuzz-options.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace ps3tex;

namespace
{
constexpr std::size_t kMaxRepackBuffer = 1u * 1024 * 1024;

class Writer
{
public:
    std::vector<std::uint8_t> bytes;

    void u32(std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
    }
    void zeros(std::size_t count) { bytes.insert(bytes.end(), count, 0); }
};

std::uint32_t fourcc(char a, char b, char c, char d)
{
    return static_cast<std::uint32_t>(static_cast<std::uint8_t>(a)) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(b)) << 8) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(c)) << 16) |
        (static_cast<std::uint32_t>(static_cast<std::uint8_t>(d)) << 24);
}

std::vector<std::uint8_t> make_dds(std::uint32_t width, std::uint32_t height, std::uint32_t mip_count,
    bool cubemap, std::uint32_t cc, std::uint32_t pf_flags, std::uint32_t bit_count,
    std::uint32_t mask_r, std::uint32_t mask_g, std::uint32_t mask_b, std::uint32_t mask_a,
    std::size_t payload_bytes)
{
    Writer w;
    w.bytes.push_back('D');
    w.bytes.push_back('D');
    w.bytes.push_back('S');
    w.bytes.push_back(' ');
    w.u32(124);
    w.u32(0x1007u | (mip_count > 1 ? 0x00020000u : 0u));
    w.u32(height);
    w.u32(width);
    w.u32(0);
    w.u32(0);
    w.u32(mip_count); // offset 28
    for (int i = 0; i < 11; ++i)
        w.u32(0); // offsets 32..72
    w.u32(32);     // pixel format size at offset 76
    w.u32(pf_flags);
    w.u32(cc);
    w.u32(bit_count);
    w.u32(mask_r);
    w.u32(mask_g);
    w.u32(mask_b);
    w.u32(mask_a);
    w.u32(0x1008u); // caps at 108
    w.u32(cubemap ? 0xfe00u : 0u); // caps2 at 112
    for (int i = 0; i < 3; ++i)
        w.u32(0); // reserved
    w.zeros(payload_bytes);
    return w.bytes;
}

std::uint64_t next_random(std::uint64_t& state)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

std::uint32_t pick_u32(std::uint64_t& state)
{
    const std::uint64_t r = next_random(state);
    switch (r % 8u)
    {
    case 0: return 0;
    case 1: return 1;
    case 2: return 16;
    case 3: return 8192;
    case 4: return 8193;
    case 5: return 0xFFFFFFFFu;
    default: return static_cast<std::uint32_t>(r >> 32);
    }
}

std::vector<std::uint8_t> mutate(const std::vector<std::uint8_t>& seed, std::uint64_t& state, std::size_t max_size)
{
    std::vector<std::uint8_t> data = seed;
    const std::size_t count = 1 + static_cast<std::size_t>(next_random(state) % 8);
    for (std::size_t m = 0; m < count; ++m)
    {
        const std::uint64_t op = next_random(state) % 5;
        if (data.empty())
        {
            const std::size_t n = 1 + static_cast<std::size_t>(next_random(state) % 32);
            data.resize(std::min(n, max_size), static_cast<std::uint8_t>(next_random(state)));
            continue;
        }
        if (op == 0)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % data.size());
            data[at] ^= static_cast<std::uint8_t>(1u << (next_random(state) % 8));
        }
        else if (op == 1)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % data.size());
            data[at] = static_cast<std::uint8_t>(next_random(state));
        }
        else if (op == 2)
        {
            data.resize(static_cast<std::size_t>(next_random(state) % (data.size() + 1)));
        }
        else if (op == 3 && data.size() < max_size)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % (data.size() + 1));
            const std::size_t n = 1 + static_cast<std::size_t>(next_random(state) % 8);
            const std::size_t room = max_size - data.size();
            std::vector<std::uint8_t> extra(std::min(n, room));
            for (std::uint8_t& byte : extra)
                byte = static_cast<std::uint8_t>(next_random(state));
            data.insert(data.begin() + static_cast<std::ptrdiff_t>(at), extra.begin(), extra.end());
        }
        else if (data.size() > 1)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % data.size());
            const std::size_t n = 1 + static_cast<std::size_t>(next_random(state) % 4);
            const std::size_t end = std::min(data.size(), at + n);
            data.erase(data.begin() + static_cast<std::ptrdiff_t>(at),
                data.begin() + static_cast<std::ptrdiff_t>(end));
        }
    }
    return data;
}

void exercise_header(const Header& header, const std::vector<std::uint8_t>& payload, std::uint64_t& state)
{
    const void* const ptr = payload.empty() ? nullptr : payload.data();
    AlphaCoverage coverage;
    alpha_coverage(header, static_cast<const std::uint8_t*>(ptr), payload.size(), coverage);
    mip_chain_bytes(header);
    level0_bytes(header);

    ChainLayout layout;
    const char* error = nullptr;
    if (!chain_layout(header, layout, &error))
        return;

    std::vector<std::uint8_t> source;
    std::vector<std::uint8_t> destination;
    if (layout.dds_total <= kMaxRepackBuffer && layout.total <= kMaxRepackBuffer)
    {
        source.resize(layout.dds_total);
        for (std::uint8_t& byte : source)
            byte = static_cast<std::uint8_t>(next_random(state));
        destination.resize(layout.total, 0xEE);
        repack_chain(layout, source.data(), source.size(), destination.data(), destination.size(), &error);

        if (!source.empty())
            repack_chain(layout, source.data(), source.size() - 1, destination.data(),
                destination.size(), &error);
        if (!destination.empty())
            repack_chain(layout, source.data(), source.size(), destination.data(),
                destination.size() - 1, &error);

        // Mutated layouts must fail the internal consistency checks before
        // touching the destination.
        ChainLayout bad = layout;
        switch (next_random(state) % 5u)
        {
        case 0: bad.face_count = pick_u32(state); break;
        case 1: bad.level_count = pick_u32(state); break;
        case 2: bad.face_offset[0] = pick_u32(state); break;
        case 3: bad.level_offset[next_random(state) % kMaxChainLevels] = pick_u32(state); break;
        default: bad.level_size[next_random(state) % kMaxChainLevels] = pick_u32(state); break;
        }
        repack_chain(bad, source.data(), source.size(), destination.data(), destination.size(), &error);
    }
    else
    {
        // Do not allocate a multi-hundred-MB layout from a wild header; pass
        // tiny buffers so the size checks reject the call.
        const std::uint8_t byte = 0;
        source.assign(1, byte);
        destination.assign(1, byte);
        repack_chain(layout, source.data(), source.size(), destination.data(), destination.size(), &error);
    }
}

std::uint32_t pick_format(std::uint64_t& state)
{
    switch (next_random(state) % 12u)
    {
    case 0: return static_cast<std::uint32_t>(format_unknown);
    case 1: return static_cast<std::uint32_t>(format_dxt1);
    case 2: return static_cast<std::uint32_t>(format_dxt3);
    case 3: return static_cast<std::uint32_t>(format_dxt5);
    case 4: return static_cast<std::uint32_t>(format_a8r8g8b8);
    case 5: return static_cast<std::uint32_t>(format_x8r8g8b8);
    case 6: return static_cast<std::uint32_t>(format_a8b8g8r8);
    case 7: return static_cast<std::uint32_t>(format_x8b8g8r8);
    case 8: return static_cast<std::uint32_t>(format_r5g6b5);
    case 9: return static_cast<std::uint32_t>(format_a1r5g5b5);
    case 10: return static_cast<std::uint32_t>(format_count);
    default: return static_cast<std::uint32_t>(next_random(state));
    }
}

void run_buffer(const std::vector<std::uint8_t>& data, std::uint64_t& state)
{
    const std::uint8_t* const ptr = data.empty() ? nullptr : data.data();
    Header header;
    const char* error = nullptr;
    if (parse_header(ptr, data.size(), header, &error))
    {
        // Also exercise alpha_coverage/mip helpers with the full file buffer
        // and with a small tail buffer.
        exercise_header(header, data, state);
        std::vector<std::uint8_t> tail(std::min<std::size_t>(data.size(), 512));
        for (std::uint8_t& byte : tail)
            byte = static_cast<std::uint8_t>(next_random(state));
        exercise_header(header, tail, state);

        Header wild = header;
        wild.width = pick_u32(state);
        wild.height = pick_u32(state);
        wild.mip_count = pick_u32(state);
        wild.face_count = pick_u32(state);
        wild.format = static_cast<Format>(pick_format(state));
        exercise_header(wild, tail, state);
    }

    // Arbitrary Header values (the API accepts a caller-built Header).
    Header wild;
    wild.width = pick_u32(state);
    wild.height = pick_u32(state);
    wild.mip_count = pick_u32(state);
    wild.face_count = pick_u32(state);
    wild.format = static_cast<Format>(pick_format(state));
    std::vector<std::uint8_t> small(1 + static_cast<std::size_t>(next_random(state) % 128));
    for (std::uint8_t& byte : small)
        byte = static_cast<std::uint8_t>(next_random(state));
    exercise_header(wild, small, state);

    // Payload byte-order helper: arbitrary size/unit must not touch past size.
    std::vector<std::uint8_t> swap_buffer(small);
    swap_payload(swap_buffer.empty() ? nullptr : swap_buffer.data(), swap_buffer.size(),
        static_cast<std::uint32_t>(next_random(state) % 9u));
}
} // namespace

int main(int argc, char** argv)
{
    fuzzopts::Options options;
    if (!fuzzopts::parse_options(argc, argv, "tex", options))
        return 2;

    const std::vector<std::uint8_t> seeds[] = {
        make_dds(16, 16, 3, false, fourcc('D', 'X', 'T', '1'), 0x4, 0, 0, 0, 0, 0, 128),
        make_dds(8, 8, 2, true, fourcc('D', 'X', 'T', '5'), 0x4, 0, 0, 0, 0, 0, 192),
        make_dds(8, 4, 2, false, 0, 0x41, 32, 0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000, 128),
        make_dds(4, 4, 1, false, 0, 0x41, 16, 0xf800, 0x07e0, 0x001f, 0x0000, 64),
    };
    for (const std::vector<std::uint8_t>& seed : seeds)
    {
        Header header;
        const char* error = nullptr;
        if (!parse_header(seed.data(), seed.size(), header, &error))
        {
            std::fprintf(stderr, "tex-fuzz: seed parse failed (%s)\n", error ? error : "unknown");
            return 1;
        }
    }

    if (!options.dump_corpus.empty())
    {
        std::string directory = options.dump_corpus;
        if (directory.empty() || directory.back() != '/')
            directory += '/';
        static const char* const kNames[] = {"dxt1.dds", "cube_dxt5.dds", "rgba.dds", "r5g6b5.dds"};
        bool ok = fuzzopts::ensure_directory(options.dump_corpus.c_str());
        for (std::size_t i = 0; ok && i < sizeof(seeds) / sizeof(seeds[0]); ++i)
            ok = fuzzopts::write_file(directory + kNames[i], seeds[i].data(), seeds[i].size());
        if (!ok)
        {
            std::fprintf(stderr, "tex-fuzz: failed to write corpus to %s\n", options.dump_corpus.c_str());
            return 1;
        }
        std::printf("tex fuzz: wrote corpus to %s (4 DDS seeds)\n", options.dump_corpus.c_str());
        return 0;
    }

    fuzzopts::print_seed("tex", options, "");
    std::uint64_t state = fuzzopts::prng_state_from_seed(options.seed);
    for (std::uint32_t i = 0; i < options.iterations; ++i)
    {
        const std::uint64_t pick = next_random(state) % 5;
        if (pick == 0)
        {
            std::vector<std::uint8_t> data(static_cast<std::size_t>(next_random(state) % 512));
            for (std::uint8_t& byte : data)
                byte = static_cast<std::uint8_t>(next_random(state));
            run_buffer(data, state);
        }
        else
        {
            const std::vector<std::uint8_t>& seed = seeds[next_random(state) % (sizeof(seeds) / sizeof(seeds[0]))];
            run_buffer(mutate(seed, state, 1024), state);
        }
    }

    fuzzopts::print_seed("tex", options, " completed");
    return 0;
}
