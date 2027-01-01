/*
 * Host-side check for ps3/geom/level_format.cpp.
 *
 * The parsers in ps3/geom/ read the little-endian level files of Shadow of
 * Chernobyl on a big-endian console, so they cannot be exercised by running the
 * engine on the PC. This test builds synthetic level / level.geom images with
 * the layouts documented in level_format.h, parses them back and checks every
 * field, then feeds truncated and malformed images to confirm that errors are
 * detected instead of being read out of bounds.
 *
 * Build and run (nothing in the repo is touched):
 *   g++ -std=c++17 -O2 -Wall -Wextra -o /tmp/geom-selftest \
 *       tools/geom-selftest.cpp ps3/geom/level_format.cpp ps3/geom/endian_swap.cpp \
 *       ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp
 *   /tmp/geom-selftest
 */

#include "../ps3/geom/endian_swap.h"
#include "../ps3/geom/level_format.h"
#include "../ps3/geom/level_sounds.h"
#include "../ps3/geom/level_textures.h"
#include "../ps3/geom/vertex_repack.h"

#include <cmath>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace ps3geom;

namespace
{
int g_failures = 0;

void check(bool condition, const char* what)
{
    if (!condition)
    {
        std::printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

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
    void zeros(std::size_t count)
    {
        bytes.insert(bytes.end(), count, 0);
    }
    void raw(const std::vector<std::uint8_t>& other) { bytes.insert(bytes.end(), other.begin(), other.end()); }

    // Appends a chunk whose payload is `body`.
    void chunk(std::uint32_t id, const Writer& body) { chunk(id, body.bytes); }
    void chunk(std::uint32_t id, const std::vector<std::uint8_t>& body)
    {
        u32(id);
        u32(static_cast<std::uint32_t>(body.size()));
        raw(body);
    }

    // Patch for writers that must know the size before the payload.
    std::size_t begin_chunk(std::uint32_t id)
    {
        u32(id);
        u32(0);
        return bytes.size() - 4;
    }
    void end_chunk(std::size_t size_pos)
    {
        const std::uint32_t size = static_cast<std::uint32_t>(bytes.size() - size_pos - 4);
        bytes[size_pos + 0] = static_cast<std::uint8_t>(size & 0xFF);
        bytes[size_pos + 1] = static_cast<std::uint8_t>((size >> 8) & 0xFF);
        bytes[size_pos + 2] = static_cast<std::uint8_t>((size >> 16) & 0xFF);
        bytes[size_pos + 3] = static_cast<std::uint8_t>((size >> 24) & 0xFF);
    }
};

// One D3DVERTEXELEMENT9.
void decl_element(Writer& w, std::uint16_t stream, std::uint16_t offset, VertexType type, VertexUsage usage, std::uint8_t index = 0)
{
    w.u16(stream);
    w.u16(offset);
    w.u8(static_cast<std::uint8_t>(type));
    w.u8(0); // method
    w.u8(static_cast<std::uint8_t>(usage));
    w.u8(index);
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

// level.geom: two vertex buffers, two index buffers, one SWI item.
std::vector<std::uint8_t> make_geometry()
{
    Writer file;

    Writer vb;
    vb.u32(2);
    {
        decl_element(vb, 0, 0, VertexType::Float3, VertexUsage::Position);
        decl_terminator(vb);
        vb.u32(3); // vertices
        vb.zeros(3 * 12);
    }
    {
        decl_element(vb, 0, 0, VertexType::Float3, VertexUsage::Position);
        decl_element(vb, 0, 12, VertexType::Short2, VertexUsage::TexCoord, 1);
        decl_element(vb, 0, 16, VertexType::D3DColor, VertexUsage::Color);
        decl_terminator(vb);
        vb.u32(4);
        vb.zeros(4 * 20);
    }
    file.chunk(9, vb);

    Writer ib;
    ib.u32(2);
    ib.u32(3);
    ib.zeros(3 * 2);
    ib.u32(6);
    ib.zeros(6 * 2);
    file.chunk(10, ib);

    Writer swis;
    swis.u32(1);
    swis.u32(0xDEADBEEF); // reserved[0]
    swis.u32(1);
    swis.u32(2);
    swis.u32(3);
    swis.u32(2); // window count
    swis.u32(100); // offset
    swis.u16(7);   // num_tris
    swis.u16(11);  // num_verts
    swis.u32(200);
    swis.u16(8);
    swis.u16(12);
    file.chunk(11, swis);

    return file.bytes;
}

void test_geometry()
{
    const std::vector<std::uint8_t> file = make_geometry();
    Geometry g;
    check(parse_level_geometry(file.data(), file.size(), g), "parse_geometry succeeds");
    check(g.error.empty(), "parse_geometry has no error");
    if (!g.error.empty())
    {
        std::printf("  error: %s\n", g.error.c_str());
        return;
    }

    check(g.chunks.size() == 3, "geometry has 3 top-level chunks");
    check(g.vertex_buffers.size() == 2, "2 vertex buffers");
    check(g.index_buffers.size() == 2, "2 index buffers");
    check(g.swis.size() == 1, "1 SWI item");
    check(g.swi_windows.size() == 2, "2 SWI windows");

    if (g.vertex_buffers.size() == 2)
    {
        const VertexBuffer& a = g.vertex_buffers[0];
        check(a.decl.size() == 1, "vb0 has 1 declaration element");
        check(a.stride == 12, "vb0 stride is 12");
        check(a.vertex_count == 3, "vb0 has 3 vertices");
        check(a.data_size == 36, "vb0 data is 36 bytes");

        const VertexBuffer& b = g.vertex_buffers[1];
        check(b.decl.size() == 3, "vb1 has 3 declaration elements");
        check(b.stride == 20, "vb1 stride is 20 (max offset + size)");
        check(b.vertex_count == 4, "vb1 has 4 vertices");
        check(b.decl[1].usage == VertexUsage::TexCoord, "vb1 element 1 is texcoord");
        check(b.decl[1].usage_index == 1, "vb1 element 1 is texcoord#1");
        check(b.decl[2].type == VertexType::D3DColor, "vb1 element 2 is d3dcolor");

        // Consecutive buffers must not overlap and must stay inside the file.
        // Between vb0's data and vb1's data sit vb1's declaration (3 elements
        // plus the terminator = 32 bytes) and its vertex count (4 bytes).
        check(b.data_offset == a.data_offset + a.data_size + 4 * 8 + 4, "vb1 starts after vb0's decl and count");
        check(b.data_offset + b.data_size <= file.size(), "vb1 ends inside the file");
    }

    check(g.total_vertices == 7, "7 vertices in total");
    check(g.total_indices == 9, "9 indices in total");
    check(g.index_bytes == 18, "18 bytes of indices");
    check(g.vertex_bytes == 36 + 80, "116 bytes of vertices");
    check(g.swi_windows[0].offset == 100 && g.swi_windows[0].num_tris == 7 && g.swi_windows[0].num_verts == 11,
        "SWI window 0");
    check(g.swi_windows[1].offset == 200 && g.swi_windows[1].num_tris == 8, "SWI window 1");
    check(g.swis[0].first_window == 0 && g.swis[0].window_count == 2, "SWI item points at both windows");
    check(g.swis[0].reserved[0] == 0xDEADBEEF, "SWI reserved word survives");
    check(g.warnings.empty(), "geometry has no warnings");
}

std::uint32_t read_le32(const std::vector<std::uint8_t>& bytes, std::size_t pos)
{
    return static_cast<std::uint32_t>(bytes[pos]) | (static_cast<std::uint32_t>(bytes[pos + 1]) << 8)
        | (static_cast<std::uint32_t>(bytes[pos + 2]) << 16) | (static_cast<std::uint32_t>(bytes[pos + 3]) << 24);
}

// Cut positions strictly inside the payload of every top-level chunk: the
// chunk header then promises more bytes than the buffer holds, which must
// always be an error. (Cutting on a chunk boundary can legitimately produce a
// smaller but valid file.)
std::vector<std::size_t> mid_payload_cuts(const std::vector<std::uint8_t>& file)
{
    std::vector<std::size_t> cuts;
    std::size_t pos = 0;
    while (pos + 8 <= file.size())
    {
        const std::uint32_t size = read_le32(file, pos + 4);
        const std::size_t payload = pos + 8;
        if (size == 0 || payload + size > file.size())
            break;
        cuts.push_back(payload);
        cuts.push_back(payload + size / 2);
        cuts.push_back(payload + size - 1);
        pos = payload + size;
    }
    return cuts;
}

void test_geometry_errors()
{
    const std::vector<std::uint8_t> file = make_geometry();

    // Every truncation inside a chunk must be reported, never read past the end.
    for (const std::size_t cut : mid_payload_cuts(file))
    {
        Geometry g;
        const bool parsed = parse_level_geometry(file.data(), cut, g);
        if (parsed)
        {
            std::printf("FAIL: truncated geometry (%lu bytes) was accepted\n", static_cast<unsigned long>(cut));
            ++g_failures;
            break;
        }
    }

    // A vertex buffer that claims more data than the chunk holds.
    Writer bad;
    Writer vb;
    vb.u32(1);
    decl_element(vb, 0, 0, VertexType::Float3, VertexUsage::Position);
    decl_terminator(vb);
    vb.u32(3);
    vb.zeros(3 * 12 - 4);
    bad.chunk(9, vb);
    Writer ib;
    ib.u32(1);
    ib.u32(3);
    ib.zeros(6);
    bad.chunk(10, ib);

    Geometry g;
    check(!parse_level_geometry(bad.bytes.data(), bad.bytes.size(), g), "short vertex data is rejected");
    check(!g.error.empty(), "short vertex data sets an error");

    // A declaration without a terminator must not run off the chunk.
    Writer bad_decl;
    Writer vb2;
    vb2.u32(1);
    for (int i = 0; i < 80; ++i)
        decl_element(vb2, 0, static_cast<std::uint16_t>(i * 4), VertexType::Float1, VertexUsage::Position);
    bad_decl.chunk(9, vb2);
    check(!parse_level_geometry(bad_decl.bytes.data(), bad_decl.bytes.size(), g), "unterminated declaration is rejected");

    // Huge counts must be rejected before any vector reserve/alloc attempt.
    auto rejects_huge_count = [](std::uint32_t chunk_id, const Writer& body, const char* what)
    {
        Writer file_with_huge;
        file_with_huge.chunk(chunk_id, body);
        Geometry huge;
        const bool parsed = parse_level_geometry(file_with_huge.bytes.data(), file_with_huge.bytes.size(), huge);
        check(!parsed, what);
        check(!huge.error.empty(), "huge-count rejection sets an error");
    };

    Writer huge_vb;
    huge_vb.u32(0xFFFFFFFFu);
    rejects_huge_count(9, huge_vb, "huge fsL_VB buffer count is rejected");

    Writer huge_ib;
    huge_ib.u32(0xFFFFFFFFu);
    rejects_huge_count(10, huge_ib, "huge fsL_IB buffer count is rejected");

    Writer huge_swis_items;
    huge_swis_items.u32(0xFFFFFFFFu);
    rejects_huge_count(11, huge_swis_items, "huge fsL_SWIS item count is rejected");

    Writer huge_swis_windows;
    huge_swis_windows.u32(1); // one item
    for (int i = 0; i < 4; ++i)
        huge_swis_windows.u32(0); // reserved
    huge_swis_windows.u32(0xFFFFFFFFu); // window count
    rejects_huge_count(11, huge_swis_windows, "huge fsL_SWIS window count is rejected");
}

// level: shaders, two visuals, two portals, two sectors.
std::vector<std::uint8_t> make_level()
{
    Writer file;

    Writer shaders;
    shaders.u32(2);
    shaders.bytes.push_back('a');
    shaders.bytes.push_back(0);
    shaders.bytes.push_back('b');
    shaders.bytes.push_back(0);
    file.chunk(2, shaders);

    Writer visuals;
    for (int i = 0; i < 2; ++i)
    {
        Writer ogf;
        Writer header;
        header.u8(4);                          // format version
        header.u8(i == 0 ? 0 : 10);            // MT_NORMAL, MT_SKELETON_RIGID
        header.u16(static_cast<std::uint16_t>(i + 1)); // shader id
        header.f32(i == 0 ? -10.0f : -1.0f);   // bb min
        header.f32(-20.0f);
        header.f32(-30.0f);
        header.f32(i == 0 ? 10.0f : 1.0f);     // bb max
        header.f32(20.0f);
        header.f32(30.0f);
        header.f32(0.0f);                      // bs center
        header.f32(0.0f);
        header.f32(0.0f);
        header.f32(40.0f);                     // bs radius
        ogf.chunk(1, header);

        if (i == 0)
        {
            // OGF_GCONTAINER: vb_index, v_base, v_count, ib_index, i_base, i_count
            Writer container;
            container.u32(3);
            container.u32(100);
            container.u32(50);
            container.u32(7);
            container.u32(200);
            container.u32(150);
            ogf.chunk(21, container);

            // OGF_SWIDATA: 4 reserved u32, count, then (offset, num_tris, num_verts).
            Writer swi;
            swi.u32(0xDEADBEEF);
            swi.u32(0);
            swi.u32(0);
            swi.u32(0);
            swi.u32(2); // window count
            swi.u32(0);
            swi.u16(10);
            swi.u16(20);
            swi.u32(30);
            swi.u16(12);
            swi.u16(25);
            ogf.chunk(6, swi);
        }
        else
        {
            ogf.chunk(22, Writer{}); // OGF_FASTPATH, contents are not parsed

            // OGF_CHILDREN_L: u32 count, then count u32 visual ids.
            Writer children;
            children.u32(1);
            children.u32(0);
            ogf.chunk(10, children);

            // OGF_SWICONTAINER: one u32 id into fsL_SWIS.
            Writer swi_id;
            swi_id.u32(5);
            ogf.chunk(20, swi_id);

            // OGF_TREEDEF2: identity rotation with the position in row 3, then
            // the two 5-float colour scales.
            Writer treedef;
            const float matrix[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                7.0f, 8.0f, 9.0f, 1.0f};
            for (float value : matrix)
                treedef.f32(value);
            // Two _5color blocks: rgb, hemi, sun - recognisable values.
            const float scale[5] = {0.5f, 0.25f, 0.125f, 0.75f, 0.625f};
            const float bias[5] = {0.1f, 0.2f, 0.3f, 0.4f, 0.5f};
            for (float value : scale)
                treedef.f32(value);
            for (float value : bias)
                treedef.f32(value);
            ogf.chunk(12, treedef);
        }
        visuals.chunk(static_cast<std::uint32_t>(i), ogf);
    }
    file.chunk(3, visuals);

    Writer portals;
    for (int i = 0; i < 2; ++i)
    {
        portals.u16(static_cast<std::uint16_t>(i));     // sector_front
        portals.u16(static_cast<std::uint16_t>(i + 1)); // sector_back
        for (int v = 0; v < 6; ++v)
        {
            portals.f32(static_cast<float>(v));
            portals.f32(static_cast<float>(v) + 0.5f);
            portals.f32(static_cast<float>(v) + 0.25f);
        }
        portals.u32(i == 0 ? 3 : 4); // vertex count
    }
    file.chunk(4, portals);

    Writer sectors;
    for (int i = 0; i < 2; ++i)
    {
        Writer sector;
        Writer portal_ids;
        portal_ids.u16(0);
        if (i == 0)
            portal_ids.u16(1);
        sector.chunk(1, portal_ids);

        Writer root;
        root.u32(static_cast<std::uint32_t>(i * 2));
        sector.chunk(2, root);

        sectors.chunk(static_cast<std::uint32_t>(i), sector);
    }
    file.chunk(8, sectors);

    return file.bytes;
}

void test_level()
{
    const std::vector<std::uint8_t> file = make_level();
    Level level;
    check(parse_level(file.data(), file.size(), level), "parse_level succeeds");
    if (!level.error.empty())
    {
        std::printf("  error: %s\n", level.error.c_str());
        return;
    }

    check(level.shader_count == 2, "level has 2 shaders");
    check(level.shaders.size() == 2, "the shader chunk yields 2 names");
    check(level.shaders.size() == 2 && level.shaders[0] == "a" && level.shaders[1] == "b",
        "shader names are read as null-terminated strings");
    check(level.visuals.size() == 2, "level has 2 visuals");
    check(level.portals.size() == 2, "level has 2 portals");
    check(level.sectors.size() == 2, "level has 2 sectors");

    if (level.visuals.size() == 2)
    {
        check(level.visuals[0].format_version == 4, "visual 0 format version");
        check(level.visuals[0].type == 0, "visual 0 is MT_NORMAL");
        check(level.visuals[1].type == 10, "visual 1 is MT_SKELETON_RIGID");
        check(level.visuals[0].shader_id == 1, "visual 0 shader id");
        check(level.visuals[1].shader_id == 2, "visual 1 shader id");
        check(level.visuals[0].bb_min[0] == -10.0f && level.visuals[0].bb_max[2] == 30.0f, "visual 0 bbox");
        check(level.visuals[1].bs_radius == 40.0f, "visual 1 bounding sphere radius");
        check(level.visuals[0].has_container, "visual 0 has an OGF_GCONTAINER");
        check(!level.visuals[0].has_fastpath, "visual 0 has no OGF_FASTPATH");
        check(level.visuals[0].vb_index == 3 && level.visuals[0].v_base == 100 && level.visuals[0].v_count == 50,
            "visual 0 vertex container range");
        check(level.visuals[0].ib_index == 7 && level.visuals[0].i_base == 200 && level.visuals[0].i_count == 150,
            "visual 0 index container range");
        check(!level.visuals[1].has_container, "visual 1 has no OGF_GCONTAINER");
        check(level.visuals[1].has_fastpath, "visual 1 has an OGF_FASTPATH");
        check(level.visuals[0].has_swi && level.visuals[0].swi_first_window == 0 &&
                  level.visuals[0].swi_window_count == 2,
            "visual 0 keeps its two OGF_SWIDATA windows");
        check(level.swi_windows.size() == 2, "the level has 2 SWI windows");
        if (level.swi_windows.size() == 2)
        {
            check(level.swi_windows[0].offset == 0 && level.swi_windows[0].num_tris == 10 &&
                      level.swi_windows[0].num_verts == 20,
                "SWI window 0 offset/tris/verts");
            check(level.swi_windows[1].offset == 30 && level.swi_windows[1].num_tris == 12 &&
                      level.swi_windows[1].num_verts == 25,
                "SWI window 1 offset/tris/verts");
        }
        check(level.visuals[1].has_children && level.visuals[1].children.size() == 1 &&
                  level.visuals[1].children[0] == 0 && !level.visuals[0].has_children,
            "visual 1's OGF_CHILDREN_L is read");
        check(level.visuals[1].has_swi_id && level.visuals[1].swi_id == 5 && !level.visuals[1].has_swi,
            "visual 1's OGF_SWICONTAINER id is read");
        check(level.visuals[1].has_treedef && level.visuals[1].tree_xform[0] == 1.0f &&
                  level.visuals[1].tree_xform[12] == 7.0f && level.visuals[1].tree_xform[14] == 9.0f,
            "visual 1's OGF_TREEDEF2 matrix is read (position in row 3)");
        check(level.visuals[1].tree_scale[0] == 0.5f && level.visuals[1].tree_scale[3] == 0.75f &&
                  level.visuals[1].tree_scale[4] == 0.625f && level.visuals[1].tree_bias[2] == 0.3f,
            "visual 1's two _5color lighting blocks are read (rgb, hemi, sun)");
        check(!level.visuals[0].has_treedef, "visual 0 has no OGF_TREEDEF2");
        check(level.has_bbox, "level bbox is present");
        check(level.bb_min[0] == -10.0f, "level bbox min x");
        check(level.bb_max[0] == 10.0f, "level bbox max x");
    }

    if (level.portals.size() == 2)
    {
        check(level.portals[0].sector_front == 0 && level.portals[0].sector_back == 1, "portal 0 sectors");
        check(level.portals[0].vertex_count == 3, "portal 0 has 3 vertices");
        check(level.portals[0].vertices[2][0] == 2.0f, "portal 0 vertex 2 x");
        check(level.portals[1].vertex_count == 4, "portal 1 has 4 vertices");
    }

    if (level.sectors.size() == 2)
    {
        check(level.sectors[0].root_visual == 0, "sector 0 root visual");
        check(level.sectors[1].root_visual == 2, "sector 1 root visual");
        check(level.sectors[0].portals.size() == 2, "sector 0 has 2 portals");
        check(level.sectors[1].portals.size() == 1, "sector 1 has 1 portal");
        check(level.sectors[0].portals[1] == 1, "sector 0 portal 1 id");
    }
}

void test_level_errors()
{
    const std::vector<std::uint8_t> file = make_level();
    for (const std::size_t cut : mid_payload_cuts(file))
    {
        Level level;
        if (parse_level(file.data(), cut, level))
        {
            std::printf("FAIL: truncated level (%lu bytes) was accepted\n", static_cast<unsigned long>(cut));
            ++g_failures;
            break;
        }
    }

    // Shader chunk whose last name has no terminator inside the chunk.
    Writer bad_shaders;
    bad_shaders.u32(1);
    bad_shaders.bytes.push_back('x');
    bad_shaders.bytes.push_back('y');
    Writer truncated_shaders;
    truncated_shaders.chunk(2, bad_shaders);
    Level unterminated;
    check(!parse_level(truncated_shaders.bytes.data(), truncated_shaders.bytes.size(), unterminated),
        "a shader name without a terminator is rejected");
    check(!unterminated.error.empty(), "the unterminated shader name sets an error");

    // Portal chunk whose size is not a multiple of 80.
    Writer bad;
    Writer shaders;
    shaders.u32(0);
    bad.chunk(2, shaders);
    Writer portals;
    portals.zeros(80 + 4);
    bad.chunk(4, portals);
    Level level;
    check(!parse_level(bad.bytes.data(), bad.bytes.size(), level), "odd portal chunk is rejected");
    check(!level.error.empty(), "odd portal chunk sets an error");

    // Huge shader count is capped before reserving a vector (existing parser
    // guard; keep it covered alongside the geometry huge-count cases).
    Writer huge_shaders;
    huge_shaders.u32(0xFFFFFFFFu);
    Writer huge_shaders_file;
    huge_shaders_file.chunk(2, huge_shaders);
    Level huge_level;
    check(!parse_level(huge_shaders_file.bytes.data(), huge_shaders_file.bytes.size(), huge_level),
        "huge fsL_SHADERS count is rejected");
    check(!huge_level.error.empty(), "huge fsL_SHADERS count sets an error");

    // OGF_GCONTAINER whose payload is not the six u32 it must be.
    Writer bad_container;
    Writer bad_visuals;
    Writer bad_ogf;
    Writer short_container;
    short_container.u32(0);
    short_container.u32(0);
    short_container.u32(0);
    short_container.u32(0);
    short_container.u32(0); // five fields instead of six
    bad_ogf.chunk(21, short_container);
    bad_visuals.chunk(0, bad_ogf);
    bad_container.chunk(3, bad_visuals);
    check(!parse_level(bad_container.bytes.data(), bad_container.bytes.size(), level), "short OGF_GCONTAINER is rejected");
    check(!level.error.empty(), "short OGF_GCONTAINER sets an error");

    // OGF_CHILDREN_L whose payload does not hold the claimed child count.
    Writer bad_children;
    bad_children.u32(2);
    bad_children.u32(0);
    Writer bad_children_ogf;
    bad_children_ogf.chunk(10, bad_children);
    Writer bad_children_visuals;
    bad_children_visuals.chunk(0, bad_children_ogf);
    Writer bad_children_file;
    bad_children_file.chunk(3, bad_children_visuals);
    check(!parse_level(bad_children_file.bytes.data(), bad_children_file.bytes.size(), level),
        "short OGF_CHILDREN_L is rejected");
    check(!level.error.empty(), "short OGF_CHILDREN_L sets an error");
}
void test_endian_swap()
{
    // The conversion works on units of 2 or 4 bytes; the table must agree with
    // the D3D9 element size table for every type the enum can hold.
    for (int type = 0; type < int(VertexType::Count); ++type)
    {
        std::uint32_t unit = 0;
        std::uint32_t count = 0;
        check(vertex_element_units(VertexType(type), unit, count), "every declaration type is convertible");
        check(unit * count == vertex_type_size(VertexType(type)), "element units cover the whole element");
    }

    // The real SoC layout: position float3, three packed d3dcolors, short4.
    std::vector<DeclElement> decl(5);
    decl[0].offset = 0;
    decl[0].type = VertexType::Float3;
    decl[0].usage = VertexUsage::Position;
    decl[1].offset = 12;
    decl[1].type = VertexType::D3DColor;
    decl[1].usage = VertexUsage::Normal;
    decl[2].offset = 16;
    decl[2].type = VertexType::D3DColor;
    decl[2].usage = VertexUsage::Tangent;
    decl[3].offset = 20;
    decl[3].type = VertexType::D3DColor;
    decl[3].usage = VertexUsage::Binormal;
    decl[4].offset = 24;
    decl[4].type = VertexType::Short4;
    decl[4].usage = VertexUsage::TexCoord;

    std::uint8_t vertex[2 * 32];
    for (std::size_t i = 0; i < sizeof(vertex); ++i)
        vertex[i] = static_cast<std::uint8_t>(i * 7 + 1);
    std::uint8_t original[2 * 32];
    std::memcpy(original, vertex, sizeof(vertex));

    check(swap_vertex_payload(vertex, 2, 32, decl), "swap_vertex_payload accepts the SoC layout");
    for (int v = 0; v < 2; ++v)
    {
        const std::uint8_t* before = original + v * 32;
        const std::uint8_t* after = vertex + v * 32;
        // position: three 32-bit words
        for (int word = 0; word < 3; ++word)
        {
            check(after[word * 4 + 0] == before[word * 4 + 3] && after[word * 4 + 1] == before[word * 4 + 2]
                    && after[word * 4 + 2] == before[word * 4 + 1] && after[word * 4 + 3] == before[word * 4 + 0],
                "position word is byte reversed");
        }
        // normal/tangent/binormal: one 32-bit word each
        for (int word = 3; word < 6; ++word)
        {
            check(after[word * 4 + 0] == before[word * 4 + 3] && after[word * 4 + 3] == before[word * 4 + 0],
                "packed colour word is byte reversed");
        }
        // texcoord: four 16-bit units
        for (int unit = 0; unit < 4; ++unit)
        {
            const int at = 24 + unit * 2;
            check(after[at] == before[at + 1] && after[at + 1] == before[at], "texcoord unit is byte reversed");
        }
    }

    check(swap_vertex_payload(vertex, 2, 32, decl), "the conversion is repeatable");
    check(std::memcmp(vertex, original, sizeof(vertex)) == 0, "swapping twice restores the original bytes");

    // Elements of another stream must be left alone.
    std::vector<DeclElement> mixed(2);
    mixed[0].offset = 0;
    mixed[0].type = VertexType::Float3;
    mixed[0].stream = 0;
    mixed[1].offset = 16;
    mixed[1].type = VertexType::Float2; // 8 bytes at 16 .. 23, stream 1
    mixed[1].stream = 1;
    for (std::size_t i = 0; i < sizeof(vertex); ++i)
        vertex[i] = static_cast<std::uint8_t>(i);
    std::memcpy(original, vertex, sizeof(vertex));
    check(swap_vertex_payload(vertex, 2, 32, mixed), "a stream-1 element is ignored");
    for (int v = 0; v < 2; ++v)
    {
        for (int i = 16; i < 24; ++i)
            check(vertex[v * 32 + i] == original[v * 32 + i], "stream 1 bytes are untouched");
    }

    // Declaration mistakes are reported, not read out of bounds.
    std::vector<DeclElement> too_far(1);
    too_far[0].offset = 30;
    too_far[0].type = VertexType::Float3;
    check(!swap_vertex_payload(vertex, 1, 32, too_far), "an element beyond the stride is rejected");

    std::vector<DeclElement> unknown(1);
    unknown[0].offset = 0;
    unknown[0].type = VertexType::Count;
    check(!swap_vertex_payload(vertex, 1, 32, unknown), "an unknown element type is rejected");
    check(!swap_vertex_payload(vertex, 1, 0, decl), "a zero stride is rejected");

    // Index payloads are plain u16.
    std::uint8_t indices[8] = {0x01, 0x02, 0x03, 0x04, 0xFF, 0x00, 0x10, 0x20};
    const std::uint8_t index_original[8] = {0x01, 0x02, 0x03, 0x04, 0xFF, 0x00, 0x10, 0x20};
    swap_index_payload(indices, 4);
    for (int i = 0; i < 4; ++i)
        check(indices[i * 2] == index_original[i * 2 + 1] && indices[i * 2 + 1] == index_original[i * 2],
            "index is byte reversed");
    swap_index_payload(indices, 4);
    check(std::memcmp(indices, index_original, sizeof(indices)) == 0, "swapping indices twice restores them");
}
// The shader table rules the demo and the texture probe both use: how a
// "shader/a,b,c" entry splits, which names are lightmaps, and where each name
// resolves to. Pure string work, so it is checked here rather than on hardware.
void test_level_textures()
{
    std::string shader;
    std::vector<std::string> textures;

    check(ps3geom::split_shader_entry("def_shaders\\def_vertex/grnd\\grnd_zemlya_iov", shader, textures),
          "a shader entry with one texture splits");
    check(shader == "def_shaders\\def_vertex", "  the shader name is the part before the slash");
    check(textures.size() == 1 && textures[0] == "grnd\\grnd_zemlya_iov", "  and the single texture is the part after it");

    check(ps3geom::split_shader_entry("default/wood\\wood_doski2,lmap#2_1,lmap#2_2", shader, textures),
          "a shader entry with a list splits");
    check(textures.size() == 3, "  three textures");
    check(textures[1] == "lmap#2_1" && textures[2] == "lmap#2_2", "  the lightmaps keep their order");

    check(!ps3geom::split_shader_entry("no_texture_list", shader, textures), "an entry without a slash has no texture list");
    check(shader == "no_texture_list", "  the whole entry is the shader name");
    check(textures.empty(), "  and the texture list is empty");

    check(ps3geom::base_texture_name("default/wood\\wood_doski2,lmap#2_1") == "wood\\wood_doski2",
          "the base texture is the first non-lightmap name");
    check(ps3geom::base_texture_name("default/lmap#2_1").empty(), "a list of only lightmaps has no base texture");
    check(ps3geom::base_texture_name("no_texture_list").empty(), "an entry without a list has no base texture");

    check(ps3geom::is_lightmap_name("lmap#2_1"), "lmap#2_1 is a lightmap");
    check(ps3geom::is_lightmap_name("LMAP#1_1"), "the lightmap test folds case");
    check(!ps3geom::is_lightmap_name("wood\\lmap#1"), "a folder that merely contains lmap# is not a lightmap");
    check(!ps3geom::is_lightmap_name("terrain\\terrain_escape_lm"), "the terrain _lm name is not an lmap# lightmap");

    std::string alias;
    std::string path;
    ps3geom::texture_path_for("grnd\\grnd_zemlya_iov", "l01_escape", alias, path);
    check(alias == "$game_textures$", "a base texture resolves under $game_textures$");
    check(path == "grnd\\grnd_zemlya_iov.dds", "  with the .dds extension");

    ps3geom::texture_path_for("lmap#2_1", "l01_escape", alias, path);
    check(alias == "$game_levels$", "a lightmap resolves under $game_levels$");
    check(path == "l01_escape\\lmap#2_1.dds", "  inside the level's own folder");

    check(ps3geom::starts_with_ci("TEXTURES\\sunmask.dds", "textures\\"), "the prefix test folds case");
    check(!ps3geom::starts_with_ci("texture", "textures\\"), "a shorter name does not match a longer prefix");

    check(ps3geom::normalize_texture_name("Concrete/Wall.DDS") == "concrete\\wall",
        "texture names normalize case, separators and .dds");
    check(ps3geom::normalize_texture_name("  Detail\\Brick_DET1  ") == "detail\\brick_det1",
        "texture normalization trims spaces");

    // textures.ltx [association]: both diffuse usages are kept, bump-only is
    // not, malformed lines and other sections are ignored.
    const std::string ltx =
        "\xEF\xBB\xBF; comment\r\n"
        "[association]\r\n"
        "  Concrete/Wall.DDS = Detail/Brick_DET1, 4.5, usage[diffuse_or_bump]\r\n"
        "  wood\\plank = detail\\wood_det2, 6, usage[diffuse]\r\n"
        "  bump\\only = detail\\bump_det, 2, usage[bump]\r\n"
        "  bad line without equals\r\n"
        "  bad\\scale = detail\\x, nope, usage[diffuse]\r\n"
        "[specification]\r\n"
        "  ignored\\key = detail\\ignored, 1, usage[diffuse]\r\n";
    std::map<std::string, ps3geom::DetailAssociation> associations;
    std::string parse_error;
    check(ps3geom::parse_detail_associations(ltx.data(), ltx.size(), associations, &parse_error),
        "a synthetic [association] table parses");
    check(associations.size() == 2, "two diffuse associations are kept");
    const auto concrete = associations.find("concrete\\wall");
    check(concrete != associations.end() && concrete->second.detail == "detail\\brick_det1" &&
            std::fabs(concrete->second.scale - 4.5f) < 1.0e-5f,
        "a diffuse_or_bump association is normalized and keeps its scale");
    const auto wood = associations.find("wood\\plank");
    check(wood != associations.end() && wood->second.detail == "detail\\wood_det2" &&
            std::fabs(wood->second.scale - 6.0f) < 1.0e-5f,
        "a diffuse association is kept");
    check(associations.find("bump\\only") == associations.end(), "a bump-only association is skipped");
    const std::string no_assoc = "[specification]\nx = y, 1\n";
    check(ps3geom::parse_detail_associations(no_assoc.data(), no_assoc.size(), associations, &parse_error) == false,
        "a file without an [association] section is rejected");

    // Malformed/binary lines must be skipped, not over-read.
    const char binary_prefix[] = "[association]\n\0key = detail\\d, 1, usage[diffuse]\n";
    const std::string binary = std::string(binary_prefix, sizeof(binary_prefix) - 1) +
        "no_equals_line\n"
        " = detail\\empty_key, 1, usage[diffuse]\n"
        "key2 = detail\\d2, 1\n"
        "key3 = detail\\d3, 2, usage[diffuse]\n"
        "trailing without newline = detail\\d4, 3, usage[diffuse]";
    check(ps3geom::parse_detail_associations(binary.data(), binary.size(), associations, &parse_error) &&
              associations.count("key2") == 0 && associations.count("key3") == 1 &&
              associations.count("trailing without newline") == 1,
        "malformed textures.ltx lines are skipped and the rest still parses");
    check(!ps3geom::parse_detail_associations(nullptr, 0, associations, &parse_error),
        "a null/empty textures.ltx is rejected");
}
// The demo's float vertex layout: position + the engine's 24-bit diffuse UV,
// read from a big-endian (RSX order) payload.
void test_vertex_repack()
{
    auto put_be32 = [](std::vector<std::uint8_t>& data, std::size_t offset, std::uint32_t value) {
        data[offset + 0] = (std::uint8_t)(value >> 24);
        data[offset + 1] = (std::uint8_t)(value >> 16);
        data[offset + 2] = (std::uint8_t)(value >> 8);
        data[offset + 3] = (std::uint8_t)value;
    };
    auto put_be_float = [&](std::vector<std::uint8_t>& data, std::size_t offset, float value) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        put_be32(data, offset, bits);
    };
    auto put_be_s16 = [&](std::vector<std::uint8_t>& data, std::size_t offset, int value) {
        data[offset + 0] = (std::uint8_t)((value >> 8) & 0xff);
        data[offset + 1] = (std::uint8_t)(value & 0xff);
    };

    auto element = [](std::uint16_t offset, ps3geom::VertexType type, ps3geom::VertexUsage usage,
                       std::uint8_t index = 0) {
        ps3geom::DeclElement entry;
        entry.offset = offset;
        entry.type = type;
        entry.usage = usage;
        entry.usage_index = index;
        return entry;
    };

    // r1v_lmap with the texcoord declared as two s16: 12 + 4 + 4 + 4 + 4 = 28.
    ps3geom::VertexBuffer buffer;
    buffer.stride = 28;
    buffer.vertex_count = 2;
    buffer.decl = {
        element(0, ps3geom::VertexType::Float3, ps3geom::VertexUsage::Position),
        element(12, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Tangent),
        element(16, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Binormal),
        element(20, ps3geom::VertexType::Short2, ps3geom::VertexUsage::TexCoord),
    };

    std::vector<std::uint8_t> payload(std::size_t(buffer.stride) * buffer.vertex_count, 0);
    // v0: position (1.5 -2 3.25), tc (1024 -2048), T.a 255, B.a 128
    put_be_float(payload, 0, 1.5f);
    put_be_float(payload, 4, -2.0f);
    put_be_float(payload, 8, 3.25f);
    put_be32(payload, 12, 0xff112233u); // A=0xff
    put_be32(payload, 16, 0x80445566u); // A=0x80
    put_be_s16(payload, 20, 1024);
    put_be_s16(payload, 22, -2048);
    // v1: origin, tc (-4096 4096), no fraction
    put_be_s16(payload, 28 + 20, -4096);
    put_be_s16(payload, 28 + 22, 4096);

    std::vector<ps3geom::FloatVertex> vertices;
    std::string error;
    check(ps3geom::repack_vertices(payload.data(), payload.size(), buffer, vertices, error),
          "a level vertex buffer converts to the float layout");
    check(vertices.size() == 2, "  one float vertex per input vertex");
    check(vertices.size() == 2 && vertices[0].position[0] == 1.5f && vertices[0].position[1] == -2.0f
              && vertices[0].position[2] == 3.25f,
          "  the position is copied as floats");
    // uv = (primary + alpha_byte / 255) * 32/32768 (D3DCOLOR alpha is normalized)
    check(vertices.size() == 2 && std::fabs(vertices[0].uv[0] - (1024.0f + 255.0f / 255.0f) / 1024.0f) < 1e-6f,
          "  the diffuse u adds the normalized tangent alpha fraction and scales by 1/1024");
    check(vertices.size() == 2 && std::fabs(vertices[0].uv[1] - (-2048.0f + 128.0f / 255.0f) / 1024.0f) < 1e-6f,
          "  the diffuse v adds the normalized binormal alpha fraction and scales by 1/1024");
    check(vertices.size() == 2 && vertices[1].uv[0] == -4.0f && vertices[1].uv[1] == 4.0f,
          "  a vertex without a fraction keeps the plain 1/1024 scale");
    check(vertices.size() == 2 && vertices[0].uv_lmap[0] == 0.0f && vertices[0].uv_lmap[1] == 0.0f,
          "  a declaration without texcoord1 gives a zero lightmap UV");

    // texcoord1 as its own s16 pair: the lightmap UV is tc1 / 32768.
    ps3geom::VertexBuffer lmap = buffer;
    lmap.stride = 32;
    lmap.decl.push_back(element(28, ps3geom::VertexType::Short2, ps3geom::VertexUsage::TexCoord, 1));
    std::vector<std::uint8_t> lmap_payload(std::size_t(lmap.stride) * 2, 0);
    for (std::uint32_t v = 0; v < 2; ++v)
        std::memcpy(lmap_payload.data() + std::size_t(v) * 32, payload.data() + std::size_t(v) * 28, 24);
    put_be_s16(lmap_payload, 20, 1024);
    put_be_s16(lmap_payload, 22, -2048);
    put_be_s16(lmap_payload, 28, 16384); // 0.5 of the page
    put_be_s16(lmap_payload, 30, 32767); // just under 1.0
    std::vector<ps3geom::FloatVertex> lmap_vertices;
    check(ps3geom::repack_vertices(lmap_payload.data(), lmap_payload.size(), lmap, lmap_vertices, error),
          "a texcoord1 element converts");
    check(lmap_vertices.size() == 2 && lmap_vertices[0].uv_lmap[0] == 0.5f
              && std::fabs(lmap_vertices[0].uv_lmap[1] - 32767.0f / 32768.0f) < 1e-7f,
          "  the lightmap UV is tc1 / 32768");

    // The same bytes declared as one SHORT4 (the form level.geom uses for
    // VB 0-4) must convert identically.
    ps3geom::VertexBuffer short4 = buffer;
    short4.decl[3].type = ps3geom::VertexType::Short4;
    short4.stride = 32;
    std::vector<std::uint8_t> short4_payload(std::size_t(short4.stride) * 2, 0);
    for (std::uint32_t v = 0; v < 2; ++v)
        std::memcpy(short4_payload.data() + std::size_t(v) * 32, payload.data() + std::size_t(v) * 28, 24);
    put_be_s16(short4_payload, 20, 1024);
    put_be_s16(short4_payload, 22, -2048);
    put_be_s16(short4_payload, 24, 999);   // tc1, ignored
    put_be_s16(short4_payload, 26, 0);
    put_be_s16(short4_payload, 32 + 20, -4096);
    put_be_s16(short4_payload, 32 + 22, 4096);
    std::vector<ps3geom::FloatVertex> short4_vertices;
    check(ps3geom::repack_vertices(short4_payload.data(), short4_payload.size(), short4, short4_vertices, error),
          "a SHORT4 texcoord declaration converts too");
    check(short4_vertices.size() == 2 && short4_vertices[0].uv[0] == vertices[0].uv[0]
              && short4_vertices[0].uv[1] == vertices[0].uv[1],
          "  and gives the same UV as the SHORT2 form for the same bytes");
    check(short4_vertices.size() == 2 && std::fabs(short4_vertices[0].uv_lmap[0] - 999.0f / 32768.0f) < 1e-7f,
          "  a SHORT4 texcoord0 gives its upper half as the lightmap UV");

    // No tangent/binormal: the fraction is zero.
    ps3geom::VertexBuffer plain = buffer;
    plain.decl.erase(plain.decl.begin() + 1, plain.decl.begin() + 3);
    plain.decl[1].offset = 12;
    plain.stride = 16;
    std::vector<std::uint8_t> plain_payload(32, 0);
    put_be_float(plain_payload, 0, 1.0f);
    put_be_s16(plain_payload, 12, 512);
    put_be_s16(plain_payload, 14, 512);
    std::vector<ps3geom::FloatVertex> plain_vertices;
    check(ps3geom::repack_vertices(plain_payload.data(), plain_payload.size(), plain, plain_vertices, error),
          "a declaration without tangent/binormal converts");
    check(plain_vertices.size() == 2 && plain_vertices[0].uv[0] == 0.5f && plain_vertices[0].uv[1] == 0.5f,
          "  with a zero UV fraction");

    // Rejections.
    ps3geom::VertexBuffer no_texcoord = buffer;
    no_texcoord.decl.pop_back();
    std::vector<ps3geom::FloatVertex> rejected;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), no_texcoord, rejected, error),
          "a buffer without texcoord0 is rejected");

    ps3geom::VertexBuffer float_uv = buffer;
    float_uv.decl[3].type = ps3geom::VertexType::Float2;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), float_uv, rejected, error),
          "a float texcoord is rejected (this conversion is for the s16 form)");

    ps3geom::VertexBuffer short_payload = buffer;
    check(!ps3geom::repack_vertices(payload.data(), payload.size() - 1, short_payload, rejected, error),
          "a payload shorter than vertex_count * stride is rejected");

    ps3geom::VertexBuffer no_position = buffer;
    no_position.decl[0].type = ps3geom::VertexType::Float2;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), no_position, rejected, error),
          "a position that is not float3 is rejected");

    ps3geom::VertexBuffer float_tangent = buffer;
    float_tangent.decl[1].type = ps3geom::VertexType::Float4;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), float_tangent, rejected, error),
          "a tangent that is not a D3DCOLOR is rejected");

    ps3geom::VertexBuffer out_of_stride = buffer;
    out_of_stride.decl[3].offset = 26;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), out_of_stride, rejected, error),
          "a texcoord element outside the stride is rejected");

    // Arbitrary VertexBuffer fields must not overflow the payload-size check
    // or cause a huge resize before that check fails.
    ps3geom::VertexBuffer huge = buffer;
    huge.vertex_count = 0xFFFFFFFFu;
    huge.stride = 0xFFFFFFFFu;
    check(!ps3geom::repack_vertices(payload.data(), payload.size(), huge, rejected, error),
          "a huge vertex_count * stride payload size is rejected");

    // The tree-model layout: position float3, NORMAL D3DCOLOR (packed normal and
    // the hemisphere base in the alpha), SHORT4 texcoord (u, v, wind fraction,
    // unused). Model UVs are misc.xy / 2048 (FTreeVisual_quant); tangent/binormal
    // alpha bytes are not part of the UV. 32 bytes, two vertices.
    {
        ps3geom::VertexBuffer tree;
        tree.stride = 32;
        tree.vertex_count = 2;
        tree.decl = {
            element(0, ps3geom::VertexType::Float3, ps3geom::VertexUsage::Position),
            element(12, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Normal),
            element(16, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Tangent),
            element(20, ps3geom::VertexType::D3DColor, ps3geom::VertexUsage::Binormal),
            element(24, ps3geom::VertexType::Short4, ps3geom::VertexUsage::TexCoord),
        };
        std::vector<std::uint8_t> tree_payload(std::size_t(tree.stride) * 2, 0);
        put_be_float(tree_payload, 0, 4.0f);
        put_be_float(tree_payload, 4, 5.0f);
        put_be_float(tree_payload, 8, 6.0f);
        // big-endian D3DCOLOR: A R G B = hemi 1.0, nx -1, ny ~0, nz 1
        tree_payload[12] = 0xff;
        tree_payload[13] = 0x00;
        tree_payload[14] = 0x80;
        tree_payload[15] = 0xff;
        put_be32(tree_payload, 16, 0x00000000u); // A=0 -> u fraction 0
        put_be32(tree_payload, 20, 0x80000000u); // A=0x80 -> v fraction 128
        put_be_s16(tree_payload, 24, 1024);      // tc0 u
        put_be_s16(tree_payload, 26, 2048);      // tc0 v
        put_be_s16(tree_payload, 28, 1536);      // wind fraction (raw, /2048 in the shader)
        put_be_s16(tree_payload, 30, 0);         // unused fourth short

        std::vector<ps3geom::TreeVertex> tree_vertices;
        check(ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), tree, 0, 2,
                  tree_vertices, error),
            "a tree vertex buffer converts to the flora layout");
        check(tree_vertices.size() == 2 && tree_vertices[0].position[2] == 6.0f,
            "  the tree position is copied as floats");
        check(tree_vertices.size() == 2 && std::fabs(tree_vertices[0].uv[0] - 1024.0f / 2048.0f) < 1e-6f &&
                  std::fabs(tree_vertices[0].uv[1] - 2048.0f / 2048.0f) < 1e-6f,
            "  the model diffuse UV is misc.xy / 2048 (no tangent/binormal alpha fraction)");
        check(tree_vertices.size() == 2 && tree_vertices[0].hemi == 1.0f,
            "  the normal's alpha is L_base");
        check(tree_vertices.size() == 2 && tree_vertices[0].frac == 1536.0f,
            "  TEXCOORD0.z is copied as the raw wind fraction");
        check(tree_vertices.size() == 2 && std::fabs(tree_vertices[0].normal[0] + 1.0f) < 1e-6f &&
                  std::fabs(tree_vertices[0].normal[1] - (2.0f * 128.0f / 255.0f - 1.0f)) < 1e-6f &&
                  std::fabs(tree_vertices[0].normal[2] - 1.0f) < 1e-6f,
            "  the packed normal decodes as 2*v-1");

        // The range form is what the demo uses: vertices [1,1) of the same buffer.
        std::vector<ps3geom::TreeVertex> second;
        check(ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), tree, 1, 1,
                  second, error) && second.size() == 1,
            "a tree model range converts on its own");

        // A SHORT2 tree has no .z; D3D's default is 0, so the vertex is rigid.
        ps3geom::VertexBuffer rigid_tree = tree;
        rigid_tree.decl.back().type = ps3geom::VertexType::Short2;
        check(ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), rigid_tree, 0, 2,
                  second, error) && second[0].frac == 0.0f,
            "a SHORT2 tree texcoord yields a rigid (frac 0) vertex");

        // SHORT4 asks for eight bytes; a stride that ends after u,v is refused.
        ps3geom::VertexBuffer truncated_tree = tree;
        truncated_tree.stride = 28;
        check(!ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), truncated_tree, 0, 2,
                  second, error),
            "a SHORT4 texcoord whose stride ends before the wind fraction is rejected");

        ps3geom::VertexBuffer no_normal = tree;
        no_normal.decl.erase(no_normal.decl.begin() + 1);
        check(!ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), no_normal, 0, 2,
                  second, error),
            "a buffer without a normal is rejected by the flora repack");

        // first + count must be computed in 64 bits, and a huge vertex_count *
        // stride must be rejected before any allocation.
        check(!ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), tree, 0xFFFFFFFFu, 1,
                  second, error),
            "a tree range that wraps 32 bits is rejected");
        ps3geom::VertexBuffer huge_tree = tree;
        huge_tree.vertex_count = 0xFFFFFFFFu;
        huge_tree.stride = 0xFFFFFFFFu;
        check(!ps3geom::repack_tree_vertices(tree_payload.data(), tree_payload.size(), huge_tree, 0, 1,
                  second, error),
            "a huge tree vertex_count * stride payload size is rejected");
    }
}

void test_level_sounds()
{
    std::printf("level_sounds\n");

    auto put_stringz = [](Writer& w, const char* text) {
        for (const char* p = text; *p != '\0'; ++p)
            w.u8(static_cast<std::uint8_t>(*p));
        w.u8(0);
    };

    // One outer chunk whose body contains chunk 0 with one sound record.
    Writer record;
    put_stringz(record, "ambient\\test_loop");
    record.f32(12.5f);
    record.f32(-3.0f);
    record.f32(44.0f);
    record.f32(0.75f);
    record.f32(1.0f);
    record.u32(1000);
    record.u32(2000);
    record.u32(0);
    record.u32(0);
    record.u32(0);
    record.u32(0);
    Writer object;
    object.chunk(0, record);
    Writer file;
    file.chunk(0, object);

    std::vector<ps3geom::StaticSound> sounds;
    std::string error;
    check(ps3geom::parse_level_sounds(file.bytes.data(), file.bytes.size(), sounds, error),
        "a synthetic level.snd_static file parses");
    check(sounds.size() == 1 && sounds[0].name == "ambient\\test_loop",
        "  the sound name is read up to its NUL");
    check(sounds.size() == 1 && sounds[0].position[0] == 12.5f && sounds[0].position[1] == -3.0f &&
              sounds[0].position[2] == 44.0f,
        "  the position is assembled little-endian");
    check(sounds.size() == 1 && sounds[0].volume == 0.75f && sounds[0].frequency == 1.0f,
        "  volume and frequency are read");
    check(sounds.size() == 1 && sounds[0].active_time[0] == 1000 && sounds[0].active_time[1] == 2000 &&
              sounds[0].play_time[0] == 0 && sounds[0].pause_time[1] == 0,
        "  active/play/pause windows are read");

    // A bare record in the outer chunk body is accepted as a fallback.
    Writer bare_file;
    bare_file.chunk(0, record);
    check(ps3geom::parse_level_sounds(bare_file.bytes.data(), bare_file.bytes.size(), sounds, error) &&
              sounds.size() == 1 && sounds[0].name == "ambient\\test_loop",
        "a bare sound record without an inner chunk parses");

    // Rejections: truncated header, oversized chunk, missing NUL/record fields.
    check(!ps3geom::parse_level_sounds(file.bytes.data(), file.bytes.size() - 1, sounds, error),
        "a truncated record is rejected");
    check(!ps3geom::parse_level_sounds(file.bytes.data(), 4, sounds, error),
        "a truncated outer chunk header is rejected");

    Writer huge = file;
    const std::size_t size_at = 4; // outer chunk size
    huge.bytes[size_at + 0] = 0xff;
    huge.bytes[size_at + 1] = 0xff;
    huge.bytes[size_at + 2] = 0xff;
    huge.bytes[size_at + 3] = 0x7f;
    check(!ps3geom::parse_level_sounds(huge.bytes.data(), huge.bytes.size(), sounds, error),
        "an outer chunk extending past the file is rejected");

    Writer unterminated;
    unterminated.u32(0);
    unterminated.u32(64);
    unterminated.u32(0);
    unterminated.u32(64);
    for (int i = 0; i < 64; ++i)
        unterminated.u8('a');
    check(!ps3geom::parse_level_sounds(unterminated.bytes.data(), unterminated.bytes.size(), sounds, error),
        "a sound name without a NUL terminator is rejected");
}

void test_frustum()
{
    std::printf("frustum\n");

    // Row-major, column-vector perspective matching the demo's mat4_perspective:
    // 90-degree vertical FOV, square aspect, near 1, far 100. Points in front of
    // the camera have z < 0; NDC depth maps near to -1 and far to +1.
    const float fov = 90.0f * 3.14159265f / 180.0f;
    const float f = 1.0f / std::tan(fov * 0.5f);
    const float near_plane = 1.0f;
    const float far_plane = 100.0f;
    float perspective[16] = {};
    perspective[0] = f;
    perspective[5] = f;
    perspective[10] = (far_plane + near_plane) / (near_plane - far_plane);
    perspective[11] = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
    perspective[14] = -1.0f;
    perspective[15] = 0.0f;

    const Frustum frustum = frustum_from_view_projection(perspective);
    const float inside[] = {0.0f, 0.0f, -10.0f};
    const float behind[] = {0.0f, 0.0f, 10.0f};
    const float too_far[] = {0.0f, 0.0f, -150.0f};
    const float side[] = {50.0f, 0.0f, -10.0f};
    check(!frustum_sphere_outside(frustum, inside, 0.5f), "a point in front of the camera is inside the frustum");
    check(frustum_sphere_outside(frustum, behind, 0.5f), "a point behind the camera is outside");
    check(frustum_sphere_outside(frustum, too_far, 0.5f), "a point past the far plane is outside");
    check(frustum_sphere_outside(frustum, side, 0.5f), "a point outside the side plane is outside");
    check(!frustum_sphere_outside(frustum, side, 45.0f), "a sphere that reaches the side plane is kept");
    check(!frustum_sphere_outside(frustum, too_far, 51.0f), "a sphere that reaches the far plane is kept");

    // Near plane specifically: with OpenGL-style clip depth the near plane is
    // row3 + row2 (z >= -w), not row2 alone, so z = -0.5 (inside the near plane
    // at 1) must be rejected.
    const float before_near[] = {0.0f, 0.0f, -0.5f};
    check(frustum_sphere_outside(frustum, before_near, 0.1f), "a point in front of the near plane is outside");
    check(!frustum_sphere_outside(frustum, before_near, 0.6f), "a sphere crossing the near plane is kept");
}

void test_lod()
{
    std::printf("lod\n");
    // FProgressive::Render: LOD 1 is window 0 (most detail), LOD 0 the last.
    check(swi_window_for_lod(10, 1.0f) == 0, "LOD 1 picks window 0");
    check(swi_window_for_lod(10, 0.0f) == 9, "LOD 0 picks the last window");
    check(swi_window_for_lod(10, 0.5f) == 5, "LOD 0.5 picks the middle window");
    check(swi_window_for_lod(1, 0.0f) == 0, "a single window is its own last");
    check(swi_window_for_lod(10, -3.0f) == 9, "a LOD below 0 clamps to the last window");
    check(swi_window_for_lod(10, 3.0f) == 0, "a LOD above 1 clamps to window 0");

    // calcLOD(): a small sphere far away is LOD 0, the same sphere close is 1.
    const float radius = 26.0f;
    const float near_lod = visual_lod(radius, 5.0f, 1280.0f, 720.0f, 60.0f, 0.75f);
    const float far_lod = visual_lod(radius, 2900.0f, 1280.0f, 720.0f, 60.0f, 0.75f);
    check(near_lod > 0.9f, "a 26 m sphere at 5 m is near LOD");
    check(far_lod == 0.0f, "a 26 m sphere at 2.9 km is LOD 0");

    // The engine's r__ssa_discard test, same screen.
    const float screen = ssa_screen_size(1280.0f, 720.0f, 60.0f, 0.75f);
    check(!visual_too_small(26.0f, 800.0f, screen, 3.5f), "a 26 m sphere at 800 m is worth a draw");
    check(visual_too_small(3.45f, 800.0f, screen, 3.5f), "a 3.45 m tree at 800 m is not");
    check(visual_too_small(3.45f, 2900.0f, screen, 3.5f), "a 3.45 m tree at 2.9 km is not");
    check(!visual_too_small(3.45f, 100.0f, screen, 3.5f), "a 3.45 m tree at 100 m is");

    // The tree matrix convention: M is row-major with the position in row 3 and
    // applies as a row vector. tree_model_matrix returns M^T so a column-vector
    // multiply (the vertex program's mul(mvp, p)) gives the same point. Checked
    // against the row-vector formula that reproduces the OGF_HEADER bbox.
    const float tree[16] = {0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 3.0f,
        4.0f, 5.0f, 1.0f};
    float model[16];
    tree_model_matrix(tree, model);
    const float point[3] = {1.0f, 2.0f, 3.0f};
    float world_row[3];
    for (int axis = 0; axis < 3; ++axis)
        world_row[axis] = point[0] * tree[0 + axis] + point[1] * tree[4 + axis] + point[2] * tree[8 + axis] +
            tree[12 + axis];
    for (int axis = 0; axis < 3; ++axis)
    {
        // Column form: (model * p)[axis] = sum_j model[axis][j] * p[j].
        const float world_column = model[axis * 4 + 0] * point[0] + model[axis * 4 + 1] * point[1] +
            model[axis * 4 + 2] * point[2] + model[axis * 4 + 3];
        check(std::fabs(world_column - world_row[axis]) < 1.0e-6f,
            "tree_model_matrix gives the column-vector form of the OGF_TREEDEF2 transform");
    }
}

} // namespace

int main()
{
    test_geometry();
    test_geometry_errors();
    test_level();
    test_level_errors();
    test_lod();
    test_frustum();
    test_endian_swap();
    test_level_textures();
    test_vertex_repack();
    test_level_sounds();

    if (g_failures == 0)
    {
        std::printf("geom selftest: all checks passed\n");
        return 0;
    }
    std::printf("geom selftest: %d failure(s)\n", g_failures);
    return 1;
}
