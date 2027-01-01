/*
 * Mutation fuzz harness for the level / level.geom parsers, plus the
 * level_textures.ltx detail parser and the vertex/tree repackers.
 *
 * Seeds are minimal valid chunk streams built with the layouts documented in
 * ps3/geom/level_format.h (plus a textures.ltx snippet and structured vertex
 * payloads); each iteration applies a few random mutations (bit flips, byte
 * writes, truncation, insertion/removal) or feeds a random buffer and requires
 * the parsers to return cleanly. Each run uses a fresh seed by default and
 * prints it; pass `--seed N` to replay a deterministic run. `--dump-corpus DIR`
 * writes the valid synthetic seeds for the optional libFuzzer target
 * (tools/geom-fuzzer.cpp). Build with ASan/UBSan in CI:
 *
 *   g++ -std=c++17 -O1 -g -fsanitize=address,undefined \
 *       -fno-sanitize-recover=all -fno-omit-frame-pointer -Wall -Wextra \
 *       tools/geom-fuzz.cpp ps3/geom/level_format.cpp ps3/geom/level_textures.cpp \
 *       ps3/geom/vertex_repack.cpp -o /tmp/geom-fuzz
 *   /tmp/geom-fuzz --iterations 20000
 */

#include "../ps3/geom/level_format.h"
#include "../ps3/geom/portal_graph.h"
#include "../ps3/geom/level_sounds.h"
#include "../ps3/geom/level_textures.h"
#include "../ps3/geom/vertex_repack.h"

#include "fuzz-options.h"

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

    SectorScene scene;
    build_sector_scene(level, scene);

    PortalGraph graph;
    if (build_portal_graph(level, graph) && !graph.sector_portals.empty())
    {
        Frustum open = {};
        for (int plane = 0; plane < 6; ++plane)
            open.planes[plane][3] = 1.0f;
        const float view[3] = {0.0f, 0.0f, 0.0f};
        static const float perspective[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, -1.020202f, -2.020202f, 0.0f, 0.0f, -1.0f, 0.0f};
        PortalTraversalParams params;
        params.max_stack = 64;
        params.view_projection = perspective;
        PortalTraversalResult result;
        traverse_portal_graph(graph, 0, view, open, params, result);
    }
}

std::vector<std::uint8_t> make_ltx_seed()
{
    const char text[] =
        "[association]\n"
        "concrete\\wall = detail\\brick, 4.5, usage[diffuse_or_bump]\n"
        "wood\\plank = detail\\wood, 6, usage[diffuse]\n"
        "bump\\only = detail\\bump, 2, usage[bump]\n";
    return std::vector<std::uint8_t>(text, text + sizeof(text) - 1);
}

void run_detail(const std::vector<std::uint8_t>& data)
{
    const char* const ptr = data.empty() ? nullptr : reinterpret_cast<const char*>(data.data());
    std::map<std::string, DetailAssociation> associations;
    std::string error;
    parse_detail_associations(ptr, data.size(), associations, &error);
}

std::vector<std::uint8_t> make_level_sounds_seed()
{
    Writer record;
    const char name[] = "ambient\\fuzz_loop";
    for (const char* p = name; *p != '\0'; ++p)
        record.u8(static_cast<std::uint8_t>(*p));
    record.u8(0);
    record.f32(1.0f);
    record.f32(2.0f);
    record.f32(3.0f);
    record.f32(0.5f);
    record.f32(1.0f);
    for (int i = 0; i < 6; ++i)
        record.u32(0);
    Writer object;
    object.chunk(0, record);
    Writer file;
    file.chunk(0, object);
    return file.bytes;
}

void run_level_sounds(const std::vector<std::uint8_t>& data)
{
    std::vector<StaticSound> sounds;
    std::string error;
    parse_level_sounds(data.empty() ? nullptr : data.data(), data.size(), sounds, error);
}

void add_decl(VertexBuffer& buffer, std::uint16_t offset, VertexType type, VertexUsage usage,
    std::uint8_t usage_index = 0)
{
    DeclElement element;
    element.stream = 0;
    element.offset = offset;
    element.type = type;
    element.usage = usage;
    element.usage_index = usage_index;
    buffer.decl.push_back(element);
}

void run_repack(const std::vector<std::uint8_t>& data, std::uint64_t& state)
{
    VertexBuffer buffer;
    const bool tree = (next_random(state) % 2u) != 0;
    if ((next_random(state) % 2u) == 0)
    {
        // Structured declaration (valid shape, then one or two fields mutated)
        // so mutations reach the conversion loops, not only the early rejects.
        if (tree)
        {
            buffer.stride = 32;
            add_decl(buffer, 0, VertexType::Float3, VertexUsage::Position);
            add_decl(buffer, 12, VertexType::D3DColor, VertexUsage::Normal);
            add_decl(buffer, 16, VertexType::D3DColor, VertexUsage::Tangent);
            add_decl(buffer, 20, VertexType::D3DColor, VertexUsage::Binormal);
            add_decl(buffer, 24, VertexType::Short4, VertexUsage::TexCoord);
        }
        else
        {
            buffer.stride = 28;
            add_decl(buffer, 0, VertexType::Float3, VertexUsage::Position);
            add_decl(buffer, 12, VertexType::D3DColor, VertexUsage::Tangent);
            add_decl(buffer, 16, VertexType::D3DColor, VertexUsage::Binormal);
            add_decl(buffer, 20, VertexType::Short2, VertexUsage::TexCoord);
        }
        buffer.vertex_count = 2;
        if ((next_random(state) % 2u) == 0)
        {
            const std::uint64_t mutation = next_random(state) % 5u;
            if (mutation == 0)
                buffer.stride = static_cast<std::uint32_t>(next_random(state));
            else if (mutation == 1)
                buffer.vertex_count = static_cast<std::uint32_t>(next_random(state));
            else if (mutation == 2 && !buffer.decl.empty())
                buffer.decl[next_random(state) % buffer.decl.size()].offset =
                    static_cast<std::uint16_t>(next_random(state));
            else if (mutation == 3 && !buffer.decl.empty())
                buffer.decl[next_random(state) % buffer.decl.size()].type =
                    static_cast<VertexType>(next_random(state));
            else if (!buffer.decl.empty())
                buffer.decl[next_random(state) % buffer.decl.size()].usage =
                    static_cast<VertexUsage>(next_random(state));
        }
    }
    else
    {
        // Arbitrary descriptor fields.
        buffer.stride = static_cast<std::uint32_t>(next_random(state) % 64u);
        if ((next_random(state) % 16u) == 0)
            buffer.stride = static_cast<std::uint32_t>(next_random(state));
        buffer.vertex_count = static_cast<std::uint32_t>(next_random(state) % 8u);
        if ((next_random(state) % 16u) == 0)
            buffer.vertex_count = static_cast<std::uint32_t>(next_random(state));
        const std::size_t elements = static_cast<std::size_t>(next_random(state) % 7u);
        for (std::size_t i = 0; i < elements; ++i)
        {
            DeclElement element;
            element.stream = (next_random(state) % 8u) == 0 ? static_cast<std::uint16_t>(next_random(state)) : 0;
            element.offset = static_cast<std::uint16_t>(next_random(state) % 64u);
            element.type = static_cast<VertexType>(next_random(state) % static_cast<std::uint64_t>(VertexType::Count));
            if ((next_random(state) % 8u) == 0)
                element.type = static_cast<VertexType>(next_random(state));
            element.usage =
                static_cast<VertexUsage>(next_random(state) % static_cast<std::uint64_t>(VertexUsage::Count));
            if ((next_random(state) % 8u) == 0)
                element.usage = static_cast<VertexUsage>(next_random(state));
            element.usage_index = static_cast<std::uint8_t>(next_random(state));
            buffer.decl.push_back(element);
        }
    }

    const std::uint8_t* const payload = data.empty() ? nullptr : data.data();
    std::vector<FloatVertex> floats;
    std::string error;
    repack_vertices(payload, data.size(), buffer, floats, error);

    std::uint32_t first = static_cast<std::uint32_t>(next_random(state) % 8u);
    std::uint32_t count = static_cast<std::uint32_t>(next_random(state) % 8u);
    if ((next_random(state) % 8u) == 0)
    {
        first = static_cast<std::uint32_t>(next_random(state));
        count = static_cast<std::uint32_t>(next_random(state));
    }
    if ((next_random(state) % 8u) == 0)
    {
        first = 0;
        count = buffer.vertex_count;
    }
    std::vector<TreeVertex> trees;
    repack_tree_vertices(payload, data.size(), buffer, first, count, trees, error);
}
} // namespace

int main(int argc, char** argv)
{
    fuzzopts::Options options;
    if (!fuzzopts::parse_options(argc, argv, "geom", options))
        return 2;

    const std::vector<std::uint8_t> geometry_seed = make_geometry_seed();
    const std::vector<std::uint8_t> level_seed = make_level_seed();
    const std::vector<std::uint8_t> ltx_seed = make_ltx_seed();
    const std::vector<std::uint8_t> sound_seed = make_level_sounds_seed();
    {
        Geometry geometry;
        Level level;
        if (!parse_level_geometry(geometry_seed.data(), geometry_seed.size(), geometry) ||
            !parse_level(level_seed.data(), level_seed.size(), level))
        {
            std::fprintf(stderr, "geom-fuzz: seed parse failed\n");
            return 1;
        }
        std::map<std::string, DetailAssociation> associations;
        std::string error;
        if (!parse_detail_associations(reinterpret_cast<const char*>(ltx_seed.data()), ltx_seed.size(),
                associations, &error))
        {
            std::fprintf(stderr, "geom-fuzz: ltx seed parse failed\n");
            return 1;
        }
        std::vector<StaticSound> sounds;
        if (!parse_level_sounds(sound_seed.data(), sound_seed.size(), sounds, error))
        {
            std::fprintf(stderr, "geom-fuzz: level sounds seed parse failed\n");
            return 1;
        }
    }

    if (!options.dump_corpus.empty())
    {
        std::string directory = options.dump_corpus;
        if (directory.empty() || directory.back() != '/')
            directory += '/';
        if (!fuzzopts::ensure_directory(options.dump_corpus.c_str()) ||
            !fuzzopts::write_file(directory + "geometry.bin", geometry_seed.data(), geometry_seed.size()) ||
            !fuzzopts::write_file(directory + "level.bin", level_seed.data(), level_seed.size()) ||
            !fuzzopts::write_file(directory + "detail.ltx", ltx_seed.data(), ltx_seed.size()) ||
            !fuzzopts::write_file(directory + "sounds.bin", sound_seed.data(), sound_seed.size()))
        {
            std::fprintf(stderr, "geom-fuzz: failed to write corpus to %s\n", options.dump_corpus.c_str());
            return 1;
        }
        std::printf("geom fuzz: wrote corpus to %s (geometry.bin, level.bin, detail.ltx, sounds.bin)\n",
            options.dump_corpus.c_str());
        return 0;
    }

    fuzzopts::print_seed("geom", options, "");
    std::uint64_t state = fuzzopts::prng_state_from_seed(options.seed);
    for (std::uint32_t i = 0; i < options.iterations; ++i)
    {
        const std::uint64_t pick = next_random(state) % 7;
        if (pick == 0 || pick == 5)
        {
            std::vector<std::uint8_t> data(static_cast<std::size_t>(next_random(state) % 512));
            for (std::uint8_t& byte : data)
                byte = static_cast<std::uint8_t>(next_random(state));
            if (pick == 0)
                run_parser(data);
            else
                run_repack(data, state);
        }
        else if (pick == 3)
        {
            run_detail(mutate(ltx_seed, state));
        }
        else if (pick == 4)
        {
            std::vector<std::uint8_t> data = mutate(std::vector<std::uint8_t>(64, 0), state);
            run_repack(data, state);
        }
        else if (pick == 6)
        {
            run_level_sounds(mutate(sound_seed, state));
        }
        else
        {
            const std::vector<std::uint8_t>& seed = pick == 1 ? geometry_seed : level_seed;
            run_parser(mutate(seed, state));
        }
    }

    fuzzopts::print_seed("geom", options, " completed");
    return 0;
}
