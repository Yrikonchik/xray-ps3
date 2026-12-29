/*
 * Deterministic mutation fuzz harness for the level / level.geom parsers.
 *
 * Seeds are minimal valid chunk streams built with the layouts documented in
 * ps3/geom/level_format.h; each iteration applies a few random mutations
 * (bit flips, byte writes, truncation, insertion/removal) or feeds a random
 * buffer and requires parse_level()/parse_level_geometry() to return cleanly.
 * Build with ASan/UBSan in CI:
 *
 *   g++ -std=c++17 -O1 -g -fsanitize=address,undefined \
 *       -fno-omit-frame-pointer -Wall -Wextra \
 *       tools/geom-fuzz.cpp ps3/geom/level_format.cpp -o /tmp/geom-fuzz
 *   /tmp/geom-fuzz --iterations 20000
 */

#include "../ps3/geom/level_format.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace ps3geom;

namespace
{
class Writer
{
public:
    std::vector<std::uint8_t> bytes;

    void u8(std::uint8_t value) { bytes.push_back(value); }
    void u16(std::uint16_t value)
    {
        bytes.push_back(static_cast<std::uint8_t>(value & 0xFF));
        bytes.push_back(static_cast<std::uint8_t>(value >> 8));
    }
    void u32(std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            bytes.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFF));
    }
    void f32(float value)
    {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        u32(bits);
    }
    void zeros(std::size_t count) { bytes.insert(bytes.end(), count, 0); }
    void chunk(std::uint32_t id, const Writer& body)
    {
        u32(id);
        u32(static_cast<std::uint32_t>(body.bytes.size()));
        bytes.insert(bytes.end(), body.bytes.begin(), body.bytes.end());
    }
};

void decl_element(Writer& w, std::uint16_t stream, std::uint16_t offset, VertexType type,
    VertexUsage usage)
{
    w.u16(stream);
    w.u16(offset);
    w.u8(static_cast<std::uint8_t>(type));
    w.u8(0);
    w.u8(static_cast<std::uint8_t>(usage));
    w.u8(0);
}

void decl_terminator(Writer& w)
{
    w.u16(0xFF);
    w.u16(0);
    w.u8(0);
    w.u8(0);
    w.u8(0);
    w.u8(0);
}

std::vector<std::uint8_t> make_geometry_seed()
{
    Writer file;

    Writer vb;
    vb.u32(1);
    decl_element(vb, 0, 0, VertexType::Float3, VertexUsage::Position);
    decl_terminator(vb);
    vb.u32(1);
    vb.zeros(12);
    file.chunk(9, vb);

    Writer ib;
    ib.u32(1);
    ib.u32(1);
    ib.zeros(2);
    file.chunk(10, ib);

    Writer swis;
    swis.u32(1);
    for (int i = 0; i < 4; ++i)
        swis.u32(0);
    swis.u32(1);
    swis.u32(0);
    swis.u16(1);
    swis.u16(3);
    file.chunk(11, swis);

    return file.bytes;
}

std::vector<std::uint8_t> make_level_seed()
{
    Writer file;

    Writer shaders;
    shaders.u32(1);
    shaders.u8('a');
    shaders.u8(0);
    file.chunk(2, shaders);

    Writer visuals;
    {
        Writer header;
        header.u8(4);
        header.u8(0);
        header.u16(1);
        for (int i = 0; i < 3; ++i)
            header.f32(-1.0f);
        for (int i = 0; i < 3; ++i)
            header.f32(1.0f);
        for (int i = 0; i < 3; ++i)
            header.f32(0.0f);
        header.f32(2.0f);
        Writer ogf;
        ogf.chunk(1, header);
        Writer container;
        container.u32(0);
        container.u32(0);
        container.u32(1);
        container.u32(0);
        container.u32(0);
        container.u32(1);
        ogf.chunk(21, container);
        visuals.chunk(0, ogf);
    }
    file.chunk(3, visuals);

    Writer portals;
    portals.u16(0);
    portals.u16(1);
    for (int i = 0; i < 18; ++i)
        portals.f32(0.0f);
    portals.u32(3);
    file.chunk(4, portals);

    Writer sector;
    Writer portal_ids;
    portal_ids.u16(0);
    sector.chunk(1, portal_ids);
    Writer root;
    root.u32(0);
    sector.chunk(2, root);
    Writer sectors;
    sectors.chunk(0, sector);
    file.chunk(8, sectors);

    return file.bytes;
}

std::uint64_t next_random(std::uint64_t& state)
{
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

std::vector<std::uint8_t> mutate(const std::vector<std::uint8_t>& seed, std::uint64_t& state)
{
    std::vector<std::uint8_t> data = seed;
    const std::size_t count = 1 + static_cast<std::size_t>(next_random(state) % 8);
    for (std::size_t m = 0; m < count; ++m)
    {
        const std::uint64_t op = next_random(state) % 5;
        if (data.empty())
        {
            data.resize(1 + static_cast<std::size_t>(next_random(state) % 32),
                static_cast<std::uint8_t>(next_random(state)));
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
        else if (op == 3 && data.size() < 4096)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % (data.size() + 1));
            const std::size_t n = 1 + static_cast<std::size_t>(next_random(state) % 8);
            std::vector<std::uint8_t> extra(n);
            for (std::uint8_t& byte : extra)
                byte = static_cast<std::uint8_t>(next_random(state));
            data.insert(data.begin() + static_cast<std::ptrdiff_t>(at), extra.begin(), extra.end());
        }
        else if (data.size() > 1)
        {
            const std::size_t at = static_cast<std::size_t>(next_random(state) % data.size());
            const std::size_t n = 1 + static_cast<std::size_t>(next_random(state) % 4);
            const std::size_t end = std::min(data.size(), at + n);
            data.erase(data.begin() + static_cast<std::ptrdiff_t>(at), data.begin() + static_cast<std::ptrdiff_t>(end));
        }
    }
    return data;
}

void run_parser(const std::vector<std::uint8_t>& data)
{
    const void* const ptr = data.empty() ? nullptr : data.data();
    Geometry geometry;
    parse_level_geometry(ptr, data.size(), geometry);
    Level level;
    parse_level(ptr, data.size(), level);
}
} // namespace

int main(int argc, char** argv)
{
    std::uint32_t iterations = 20000;
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--iterations") == 0 && i + 1 < argc)
            iterations = static_cast<std::uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        else
        {
            std::fprintf(stderr, "usage: %s [--iterations N]\n", argv[0]);
            return 2;
        }
    }

    const std::vector<std::uint8_t> geometry_seed = make_geometry_seed();
    const std::vector<std::uint8_t> level_seed = make_level_seed();
    {
        Geometry geometry;
        Level level;
        if (!parse_level_geometry(geometry_seed.data(), geometry_seed.size(), geometry) ||
            !parse_level(level_seed.data(), level_seed.size(), level))
        {
            std::fprintf(stderr, "geom-fuzz: seed parse failed\n");
            return 1;
        }
    }

    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    for (std::uint32_t i = 0; i < iterations; ++i)
    {
        const std::uint64_t pick = next_random(state) % 3;
        if (pick == 0)
        {
            std::vector<std::uint8_t> data(static_cast<std::size_t>(next_random(state) % 512));
            for (std::uint8_t& byte : data)
                byte = static_cast<std::uint8_t>(next_random(state));
            run_parser(data);
        }
        else
        {
            const std::vector<std::uint8_t>& seed = pick == 1 ? geometry_seed : level_seed;
            run_parser(mutate(seed, state));
        }
    }

    std::printf("geom fuzz: %u iterations completed\n", iterations);
    return 0;
}
