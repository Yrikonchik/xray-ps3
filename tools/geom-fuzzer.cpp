/*
 * Optional coverage-guided libFuzzer target for the PS3 geometry parsers.
 *
 * Feeds each fuzzer input to parse_level_geometry(), parse_level(),
 * parse_detail_associations(), parse_level_sounds(), repack_vertices() and
 * repack_tree_vertices(). Build with clang and a seeded corpus (BUILDING.md
 * section 5):
 *
 *   clang++ -std=c++17 -g -O1 -fsanitize=fuzzer,address,undefined \
 *       -fno-sanitize-recover=all -I ps3/geom \
 *       tools/geom-fuzzer.cpp ps3/geom/level_format.cpp \
 *       ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp \
 *       ps3/geom/level_sounds.cpp -o /tmp/geom-fuzzer
 *   /tmp/geom-fuzz --dump-corpus /tmp/geom-corpus
 *   /tmp/geom-fuzzer /tmp/geom-corpus -max_total_time=60
 *
 * The always-on g++/ASan/UBSan mutation harness stays tools/geom-fuzz.cpp; this
 * target is the optional coverage-guided companion. No game data is needed.
 */

#include "../ps3/geom/level_format.h"
#include "../ps3/geom/portal_graph.h"
#include "../ps3/geom/level_sounds.h"
#include "../ps3/geom/level_textures.h"
#include "../ps3/geom/vertex_repack.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace
{
std::uint32_t read_u32(const std::uint8_t* data, std::size_t size, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i)
        value |= static_cast<std::uint32_t>(offset + i < size ? data[offset + i] : 0) << (8 * i);
    return value;
}

void add_decl(ps3geom::VertexBuffer& buffer, std::uint16_t offset, ps3geom::VertexType type,
    ps3geom::VertexUsage usage)
{
    ps3geom::DeclElement element;
    element.stream = 0;
    element.offset = offset;
    element.type = type;
    element.usage = usage;
    element.usage_index = 0;
    buffer.decl.push_back(element);
}

void canonical_decl(ps3geom::VertexBuffer& buffer, bool tree)
{
    if (tree)
    {
        buffer.stride = 32;
        add_decl(buffer, 0, ps3geom::VertexType::Float3, ps3geom::VertexUsage::Position);
        add_decl(buffer, 12, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Normal);
        add_decl(buffer, 16, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Tangent);
        add_decl(buffer, 20, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Binormal);
        add_decl(buffer, 24, ps3geom::VertexType::Short4, ps3geom::VertexUsage::TexCoord);
    }
    else
    {
        buffer.stride = 28;
        add_decl(buffer, 0, ps3geom::VertexType::Float3, ps3geom::VertexUsage::Position);
        add_decl(buffer, 12, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Tangent);
        add_decl(buffer, 16, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Binormal);
        add_decl(buffer, 20, ps3geom::VertexType::Short2, ps3geom::VertexUsage::TexCoord);
    }
}
} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const void* const ptr = size == 0 ? nullptr : data;

    ps3geom::Geometry geometry;
    ps3geom::parse_level_geometry(ptr, size, geometry);
    ps3geom::Level level;
    ps3geom::parse_level(ptr, size, level);

    ps3geom::PortalGraph portal_graph;
    if (ps3geom::build_portal_graph(level, portal_graph) && !portal_graph.sector_portals.empty())
    {
        ps3geom::Frustum open = {};
        for (int plane = 0; plane < 6; ++plane)
            open.planes[plane][3] = 1.0f;
        const float view[3] = {0.0f, 0.0f, 0.0f};
        static const float perspective[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
            0.0f, 0.0f, -1.020202f, -2.020202f, 0.0f, 0.0f, -1.0f, 0.0f};
        ps3geom::PortalTraversalParams params;
        params.max_stack = 64;
        params.view_projection = perspective;
        ps3geom::PortalTraversalResult result;
        ps3geom::traverse_portal_graph(portal_graph, 0, view, open, params, result);
    }

    std::map<std::string, ps3geom::DetailAssociation> associations;
    std::string error;
    ps3geom::parse_detail_associations(size == 0 ? nullptr : reinterpret_cast<const char*>(data), size,
        associations, &error);
    std::vector<ps3geom::StaticSound> sounds;
    ps3geom::parse_level_sounds(ptr, size, sounds, error);

    if (size != 0)
    {
        const std::uint8_t selector = data[0];
        const bool tree = (selector & 1u) != 0;
        ps3geom::VertexBuffer buffer;
        if ((selector & 2u) != 0)
        {
            canonical_decl(buffer, tree);
            if ((selector & 4u) != 0 && size > 2)
            {
                const std::size_t element = data[1] % buffer.decl.size();
                switch (data[1] >> 3)
                {
                case 0: buffer.stride = read_u32(data, size, 1); break;
                case 1: buffer.decl[element].offset = static_cast<std::uint16_t>(read_u32(data, size, 1)); break;
                case 2: buffer.decl[element].type = static_cast<ps3geom::VertexType>(data[2]); break;
                case 3: buffer.decl[element].usage = static_cast<ps3geom::VertexUsage>(data[2]); break;
                case 4: buffer.decl.pop_back(); break;
                default: break;
                }
            }
            buffer.vertex_count = 1u + (size > 2 ? (data[2] % 8u) : 0u);
        }
        else
        {
            buffer.stride = size > 1 ? data[1] : 0;
            buffer.vertex_count = size > 2 ? data[2] : 0;
            const std::size_t elements = size > 3 ? (data[3] % 7u) : 0u;
            for (std::size_t i = 0; i < elements; ++i)
            {
                ps3geom::DeclElement element;
                const std::size_t base = 4 + i * 4;
                element.stream = (read_u32(data, size, base) & 0xff00u) != 0
                    ? static_cast<std::uint16_t>(read_u32(data, size, base))
                    : 0;
                element.offset = static_cast<std::uint16_t>(read_u32(data, size, base + 1) & 0xffffu);
                element.type = static_cast<ps3geom::VertexType>(read_u32(data, size, base) % 32u);
                element.usage = static_cast<ps3geom::VertexUsage>(read_u32(data, size, base + 2) % 16u);
                element.usage_index = static_cast<std::uint8_t>(read_u32(data, size, base + 3));
                buffer.decl.push_back(element);
            }
        }

        const std::uint8_t* const payload = data;
        std::vector<ps3geom::FloatVertex> floats;
        ps3geom::repack_vertices(payload, size, buffer, floats, error);

        std::uint32_t first = static_cast<std::uint32_t>(read_u32(data, size, 1) % 8u);
        std::uint32_t count = static_cast<std::uint32_t>(read_u32(data, size, 5) % 8u);
        if ((selector & 8u) != 0)
        {
            first = read_u32(data, size, 1);
            count = read_u32(data, size, 5);
        }
        std::vector<ps3geom::TreeVertex> trees;
        ps3geom::repack_tree_vertices(payload, size, buffer, first, count, trees, error);
    }
    return 0;
}
