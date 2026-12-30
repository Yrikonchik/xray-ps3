/*
 * Host-side check of a dumped level pair (level + level.geom).
 *
 * Everything here was established on hardware and against the real l01_escape
 * files; the tool exists so the demo's assumptions can be re-checked on the PC
 * without a console round trip:
 *
 *   1. Leaf visuals carry an OGF_GCONTAINER (a reference into level.geom's
 *      shared buffers). MT1 (hierrarhy) and MT6 (LOD) are nodes: they have
 *      OGF_CHILDREN_L / OGF_LODDEF2 instead, so they are not expected to have
 *      one.
 *   2. Every container range lies inside its buffer, and i_count is a multiple
 *      of 3.
 *   3. Every index in a visual's range is below that visual's v_count, i.e.
 *      indices are relative to v_base. This is what proves the vertex/index
 *      pairing: the buffer *counts* differ (19 VBs vs 10 IBs), so buffer i is
 *      not paired with buffer i.
 *   4. The vertices a visual references are in world space: the bounding box
 *      computed from the vertex data equals the visual's OGF_HEADER bbox.
 *      MT7/MT11 (trees) are the exception to "one bbox per container": they
 *      reuse a model across many instances, so their placement must come from
 *      elsewhere (OGF_TREEDEF2) - the demo draws MT0/MT2 only.
 *
 * Build and run (nothing in the repo is touched):
 *   g++ -std=c++17 -O2 -Wall -Wextra -o /tmp/level-verify \
 *       tools/level-verify.cpp ps3/geom/level_format.cpp ps3/geom/endian_swap.cpp \
 *       ps3/geom/vertex_repack.cpp
 *   /tmp/level-verify <logs>/dump/level \
 *                     <logs>/dump/level.geom
 */

#include "../ps3/geom/endian_swap.h"
#include "../ps3/geom/level_format.h"
#include "../ps3/geom/vertex_repack.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace ps3geom;

namespace
{
int g_failures = 0;
int g_checks = 0;

void check(bool condition, const char* what, long long a = 0, long long b = 0)
{
    ++g_checks;
    if (condition)
    {
        std::printf("  ok   %s\n", what);
        return;
    }
    ++g_failures;
    if (a == 0 && b == 0)
        std::printf("  FAIL %s\n", what);
    else
        std::printf("  FAIL %s (%lld vs %lld)\n", what, a, b);
}

bool load_file(const char* path, std::vector<unsigned char>& out)
{
    std::FILE* file = std::fopen(path, "rb");
    if (file == nullptr)
        return false;

    std::fseek(file, 0, SEEK_END);
    const long size = std::ftell(file);
    std::fseek(file, 0, SEEK_SET);
    if (size < 0)
    {
        std::fclose(file);
        return false;
    }

    out.resize(static_cast<std::size_t>(size));
    const bool ok = std::fread(out.data(), 1, out.size(), file) == out.size();
    std::fclose(file);
    return ok;
}

/* MT_* values that are references/nodes rather than geometry. */
bool is_node_visual(unsigned int type)
{
    return type == 1 /* MT_HIERRARHY */ || type == 6 /* MT_LOD */;
}

/* Trees are stored in model space and instanced: MT_TREE_ST and MT_TREE_PM
 * carry the instance position in the OGF_HEADER bbox (world space) while the
 * vertices they reference are the shared model. They need per-instance
 * transforms, so they are outside the world-space check. */
bool is_tree_visual(unsigned int type)
{
    return type == 7 /* MT_TREE_ST */ || type == 11 /* MT_TREE_PM */;
}

/* Bounding box of `count` vertices of a buffer, starting at vertex `base`.
 * Positions are the first three floats of each vertex. */
bool vertex_bbox(Reader& source, const VertexBuffer& buffer, std::uint32_t base, std::uint32_t count, float out_min[3],
    float out_max[3])
{
    for (int axis = 0; axis < 3; ++axis)
    {
        out_min[axis] = 1.0e30f;
        out_max[axis] = -1.0e30f;
    }
    if (count == 0)
        return true;

    const std::size_t scratch_vertices = 4096;
    std::vector<unsigned char> scratch(scratch_vertices * buffer.stride);
    std::uint32_t done = 0;
    while (done < count)
    {
        const std::size_t want = std::min<std::size_t>(scratch_vertices, count - done);
        if (!source.read(buffer.data_offset + std::uint64_t(base + done) * buffer.stride, scratch.data(),
                want * buffer.stride))
            return false;

        for (std::size_t i = 0; i < want; ++i)
        {
            float position[3];
            std::memcpy(position, scratch.data() + i * buffer.stride, sizeof(position));
            /* The file is little-endian; so is every host this tool runs on. */
            for (int axis = 0; axis < 3; ++axis)
            {
                out_min[axis] = std::min(out_min[axis], position[axis]);
                out_max[axis] = std::max(out_max[axis], position[axis]);
            }
        }
        done += static_cast<std::uint32_t>(want);
    }
    return true;
}

/* What the RSX will actually fetch: every vertex payload is converted from the
 * file's little-endian order to the big-endian order the GPU reads
 * (ps3/geom/endian_swap.h), then the positions are decoded back on the host.
 *
 * This is the check for the demo's first hardware failure: the payloads were
 * copied to RSX memory unchanged, so the GPU read file bytes as big-endian
 * floats - 0x42C80000 stored as 00 00 C8 42 comes back as 1.1e-41 or 1.2e+38,
 * never as a level coordinate - and the level rendered as a triangle soup. */
struct PayloadStats
{
    unsigned long long positions = 0;
    unsigned long long insane = 0;
    float min[3] = {1.0e30f, 1.0e30f, 1.0e30f};
    float max[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
};

/* Reads a float that is stored big-endian (the order the RSX fetches), which
 * on a little-endian host means reversing the bytes first. */
float read_big_endian_float(const unsigned char* at)
{
    const unsigned char reversed[4] = {at[3], at[2], at[1], at[0]};
    float value = 0.0f;
    std::memcpy(&value, reversed, sizeof(value));
    return value;
}

bool vertex_payload_stats(Reader& source, const Geometry& geom, PayloadStats& stats)
{
    for (const VertexBuffer& buffer : geom.vertex_buffers)
    {
        unsigned int position_offset = 0;
        bool have_position = false;
        for (const DeclElement& element : buffer.decl)
        {
            if (element.stream == 0 && element.usage == VertexUsage::Position)
            {
                position_offset = element.offset;
                have_position = true;
                break;
            }
        }
        if (!have_position || buffer.vertex_count == 0)
            continue;

        std::vector<unsigned char> payload(buffer.data_size);
        if (!source.read(buffer.data_offset, payload.data(), payload.size()))
            return false;

        if (!swap_vertex_payload(payload.data(), buffer.vertex_count, buffer.stride, buffer.decl, 0))
            return false;

        for (std::uint32_t i = 0; i < buffer.vertex_count; ++i)
        {
            const unsigned char* at = payload.data() + std::size_t(i) * buffer.stride + position_offset;
            float position[3];
            for (int axis = 0; axis < 3; ++axis)
                position[axis] = read_big_endian_float(at + axis * 4);
            ++stats.positions;
            if (&buffer == &geom.vertex_buffers.front() && i < 3)
                std::printf("  note VB 0 vertex %u after the swap: (%.2f %.2f %.2f)\n", i, double(position[0]),
                    double(position[1]), double(position[2]));
            for (int axis = 0; axis < 3; ++axis)
            {
                if (!std::isfinite(position[axis]) || std::fabs(position[axis]) > 1.0e5f)
                {
                    ++stats.insane;
                    break;
                }
                stats.min[axis] = std::min(stats.min[axis], position[axis]);
                stats.max[axis] = std::max(stats.max[axis], position[axis]);
            }
        }
    }
    return true;
}

/* One vertex position as the GPU would read it without the swap. */
/* --- the demo's float vertex layout -------------------------------------- */

struct UVStats
{
    float min_u = 1.0e30f;
    float max_u = -1.0e30f;
    float min_v = 1.0e30f;
    float max_v = -1.0e30f;
    float min_lm_u = 1.0e30f;
    float max_lm_u = -1.0e30f;
    float min_lm_v = 1.0e30f;
    float max_lm_v = -1.0e30f;
    unsigned long long lightmapped = 0;
    unsigned long long lmap_out_of_page = 0;
    unsigned long long vertices = 0;
    unsigned long long not_finite = 0;
    unsigned long long out_of_range = 0;
    unsigned long long mismatch = 0;
};

const DeclElement* find_element(const std::vector<DeclElement>& decl, VertexUsage usage, unsigned int index)
{
    for (const DeclElement& element : decl)
    {
        if (element.stream == 0 && element.usage == usage && element.usage_index == index)
            return &element;
    }
    return nullptr;
}

/* Converts every vertex buffer into the demo's float layout and cross-checks it
 * against an independent decode of the same bytes. The two paths differ in
 * exactly the place a mistake would hide: repack_vertices() reads the payload
 * after swap_vertex_payload() (native order, alpha byte first), while the check
 * below reads the file bytes as they are stored (little-endian, alpha byte
 * last). If the byte-order rule or the 24-bit UV rule is wrong, they disagree. */
bool vertex_repack_stats(Reader& source, const Geometry& geom, UVStats& stats)
{
    for (const VertexBuffer& buffer : geom.vertex_buffers)
    {
        std::vector<unsigned char> payload(buffer.data_size);
        if (!source.read(buffer.data_offset, payload.data(), payload.size()))
            return false;
        const std::vector<unsigned char> stored = payload;
        if (!swap_vertex_payload(payload.data(), buffer.vertex_count, buffer.stride, buffer.decl, 0))
            return false;

        std::vector<FloatVertex> vertices;
        std::string error;
        if (!repack_vertices(payload.data(), payload.size(), buffer, vertices, error))
        {
            std::printf("  repack failed: %s\n", error.c_str());
            return false;
        }

        const DeclElement* const texcoord = find_element(buffer.decl, VertexUsage::TexCoord, 0);
        const DeclElement* const tangent = find_element(buffer.decl, VertexUsage::Tangent, 0);
        const DeclElement* const binormal = find_element(buffer.decl, VertexUsage::Binormal, 0);
        if (texcoord == nullptr)
            return false;

        for (std::uint32_t i = 0; i < buffer.vertex_count; ++i)
        {
            const FloatVertex& vertex = vertices[i];
            ++stats.vertices;

            for (int axis = 0; axis < 2; ++axis)
            {
                const float uv = vertex.uv[axis];
                if (!std::isfinite(uv))
                {
                    ++stats.not_finite;
                    continue;
                }
                /* s24: +-32 tiles from the s16 part, plus a fraction below 1. */
                if (uv < -32.5f || uv > 32.5f)
                    ++stats.out_of_range;
            }
            stats.min_u = std::min(stats.min_u, vertex.uv[0]);
            stats.max_u = std::max(stats.max_u, vertex.uv[0]);
            stats.min_v = std::min(stats.min_v, vertex.uv[1]);
            stats.max_v = std::max(stats.max_v, vertex.uv[1]);

            /* A lightmap UV addresses one page, so it must stay inside 0..1 -
             * unlike the tiled diffuse UV. A zero pair means "no lightmap". */
            const float lm_u = vertex.uv_lmap[0];
            const float lm_v = vertex.uv_lmap[1];
            if (lm_u != 0.0f || lm_v != 0.0f)
                ++stats.lightmapped;
            if (lm_u < -0.001f || lm_u > 1.001f || lm_v < -0.001f || lm_v > 1.001f)
                ++stats.lmap_out_of_page;
            stats.min_lm_u = std::min(stats.min_lm_u, lm_u);
            stats.max_lm_u = std::max(stats.max_lm_u, lm_u);
            stats.min_lm_v = std::min(stats.min_lm_v, lm_v);
            stats.max_lm_v = std::max(stats.max_lm_v, lm_v);

            /* Independent decode: little-endian s16 texcoord and the alpha byte
             * where a little-endian D3DCOLOR keeps it (last). */
            const unsigned char* const at = stored.data() + std::size_t(i) * buffer.stride;
            const std::int16_t u = (std::int16_t)(unsigned(at[texcoord->offset]) | (unsigned(at[texcoord->offset + 1]) << 8));
            const std::int16_t v = (std::int16_t)(unsigned(at[texcoord->offset + 2]) | (unsigned(at[texcoord->offset + 3]) << 8));
            const float fraction_u = tangent != nullptr ? float(at[tangent->offset + 3]) / 255.0f : 0.0f;
            const float fraction_v = binormal != nullptr ? float(at[binormal->offset + 3]) / 255.0f : 0.0f;
            const float expected_u = (float(u) + fraction_u) * kDiffuseUVScale;
            const float expected_v = (float(v) + fraction_v) * kDiffuseUVScale;

            if (std::fabs(expected_u - vertex.uv[0]) > 1.0e-6f || std::fabs(expected_v - vertex.uv[1]) > 1.0e-6f)
                ++stats.mismatch;
        }
    }
    return true;
}

void print_unconverted_position(Reader& source, const VertexBuffer& buffer, unsigned int position_offset)
{
    unsigned char vertex[12];
    if (!source.read(buffer.data_offset + position_offset, vertex, sizeof(vertex)))
        return;
    /* The raw file bytes read in the order the RSX fetches them. */
    std::printf("  note VB 0 vertex 0 read big-endian without the swap: (%.2f %.2f %.2f)\n",
        double(read_big_endian_float(vertex)), double(read_big_endian_float(vertex + 4)),
        double(read_big_endian_float(vertex + 8)));
}

/* Largest index in [first, first + count) of one index buffer. */
bool range_max_index(Reader& source, const IndexBuffer& buffer, std::uint32_t first, std::uint32_t count,
    unsigned int& largest, std::vector<unsigned char>& chunk)
{
    largest = 0;
    std::uint64_t done = 0;
    const std::uint64_t bytes = std::uint64_t(count) * 2;
    while (done < bytes)
    {
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(chunk.size(), bytes - done));
        if (!source.read(buffer.data_offset + std::uint64_t(first) * 2 + done, chunk.data(), want))
            return false;
        for (std::size_t i = 0; i + 1 < want; i += 2)
        {
            const unsigned int value =
                static_cast<unsigned int>(chunk[i]) | (static_cast<unsigned int>(chunk[i + 1]) << 8);
            largest = std::max(largest, value);
        }
        done += want;
    }
    return true;
}

bool range_max_index(Reader& source, const IndexBuffer& buffer, std::uint32_t first, std::uint32_t count,
    unsigned int& largest)
{
    std::vector<unsigned char> chunk(128 * 1024);
    return range_max_index(source, buffer, first, count, largest, chunk);
}
/* Bbox of a tree's model vertices after its OGF_TREEDEF2 transform. The matrix
 * is row-major with row 3 as the position (xrCore Fmatrix), so a vertex is
 * p' = px*row0 + py*row1 + pz*row2 + row3 - the same convention the vertex
 * program uses when it multiplies by (view_projection * model). */
bool tree_placed_bbox(Reader& source, const VertexBuffer& buffer, std::uint32_t base, std::uint32_t count,
    const float xform[16], float out_min[3], float out_max[3])
{
    for (int axis = 0; axis < 3; ++axis)
    {
        out_min[axis] = 1.0e30f;
        out_max[axis] = -1.0e30f;
    }
    if (count == 0)
        return true;

    const std::size_t scratch_vertices = 4096;
    std::vector<unsigned char> scratch(scratch_vertices * buffer.stride);
    std::uint32_t done = 0;
    while (done < count)
    {
        const std::size_t want = std::min<std::size_t>(scratch_vertices, count - done);
        if (!source.read(buffer.data_offset + std::uint64_t(base + done) * buffer.stride, scratch.data(),
                want * buffer.stride))
            return false;

        for (std::size_t i = 0; i < want; ++i)
        {
            float position[3];
            std::memcpy(position, scratch.data() + i * buffer.stride, sizeof(position));
            for (int axis = 0; axis < 3; ++axis)
            {
                const float placed = position[0] * xform[0 + axis] + position[1] * xform[4 + axis] +
                    position[2] * xform[8 + axis] + xform[12 + axis];
                out_min[axis] = std::min(out_min[axis], placed);
                out_max[axis] = std::max(out_max[axis], placed);
            }
        }
        done += static_cast<std::uint32_t>(want);
    }
    return true;
}

/* MT2 LOD report. The windows come from each visual's own OGF_SWIDATA chunk
 * (id 6), parsed by ps3geom; `offset` is an index offset, so one window is
 * indices [i_base + offset, + num_tris * 3). The engine picks the window from a
 * screen-space LOD (FProgressive.cpp:88), so the report also emulates that
 * curve for a few camera distances. Nothing is drawn: this is the measurement
 * the demo change is decided on. */
struct WindowCost
{
    unsigned long long triangles = 0;
    unsigned long long max_index_short = 0; // windows whose max index exceeds v_count
    unsigned long long verts_mismatch = 0;  // max index + 1 != num_verts
};

/* Sums the triangle cost of drawing window `pick(visual)` for every MT2 visual. */
template <typename Pick>
WindowCost window_cost(const std::vector<const Visual*>& visuals, const Level& level, Pick pick,
    std::vector<unsigned char>& scratch, Reader& source, const Geometry& geom, bool scan)
{
    WindowCost cost;
    for (const Visual* visual : visuals)
    {
        if (!visual->has_swi || visual->swi_window_count == 0)
            continue;
        const std::uint32_t index = pick(*visual);
        const SwiWindow& window = level.swi_windows[visual->swi_first_window + index];
        cost.triangles += window.num_tris;
        if (!scan || !visual->has_container || visual->ib_index >= geom.index_buffers.size())
            continue;

        unsigned largest = 0;
        if (!range_max_index(source, geom.index_buffers[visual->ib_index], visual->i_base + window.offset,
                std::uint32_t(window.num_tris) * 3, largest, scratch))
        {
            ++cost.max_index_short;
            continue;
        }
        if (largest >= visual->v_count)
            ++cost.max_index_short;
        if (largest + 1 != window.num_verts)
            ++cost.verts_mismatch;
    }
    return cost;
}

/* calcLOD() from Layers/xrRender/r__dsgraph_render.cpp:19 with the constants
 * r2_R_calculate.cpp builds from: here measured at the demo's 1280x720, 60 degree
 * FOV and the default r__geometry_lod 0.75. The curve itself is ps3geom::visual_lod,
 * which the demo also calls - the measurement and the renderer share it. */
float engine_lod(float radius, float distance)
{
    return visual_lod(radius, distance, 1280.0f, 720.0f, 60.0f, 0.75f);
}

/* --- close-zoom / frustum budget ---------------------------------------
 * The demo camera can now zoom into the level (kOrbitMinFactor 0.08 x extent,
 * docs/ps3/log/2026-12.md step 59), where the old "frustum culling buys
 * nothing" conclusion (docs/ps3/log/2026-10.md steps 23-24) no longer applies:
 * the camera sits inside the level, so most
 * of the submitted geometry is beside or behind it. This model mirrors the
 * demo's draw path (merged MT0 ranges with SSA + coalesced runs, per-visual
 * MT2 with LOD, per-instance trees with the 2,000 m cap, and the transparent
 * item accounting) so the draw/triangle budget can be measured on the host
 * before culling is changed on the console. */

enum class DemoBlend
{
    opaque = 0,
    alpha,
    add,
    multiply
};

bool demo_alpha_test(const std::string& name)
{
    if (name.compare(0, 6, "flora\\") == 0)
        return true;
    return name.find("aref") != std::string::npos;
}

DemoBlend demo_material_blend(const std::string& name)
{
    if (name.compare(0, 21, "def_shaders\\def_trans") == 0)
        return DemoBlend::alpha;
    if (name.compare(0, 26, "def_shaders\\def_refl_trans") == 0)
        return DemoBlend::alpha;
    if (name.compare(0, 21, "effects\\wallmarkblend") == 0)
        return DemoBlend::alpha;
    if (name.compare(0, 19, "effects\\lightplanes") == 0)
        return DemoBlend::add;
    if (name.compare(0, 20, "effects\\wallmarkmult") == 0)
        return DemoBlend::multiply;
    return DemoBlend::opaque;
}

struct DemoMat4
{
    float m[16] = {};
};

DemoMat4 demo_mat4_multiply(const DemoMat4& a, const DemoMat4& b)
{
    DemoMat4 result;
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a.m[row * 4 + k] * b.m[k * 4 + column];
            result.m[row * 4 + column] = sum;
        }
    return result;
}

DemoMat4 demo_mat4_perspective(float fov_y, float aspect, float near_plane, float far_plane)
{
    DemoMat4 result;
    const float f = 1.0f / std::tan(fov_y * 0.5f);
    result.m[0] = f / aspect;
    result.m[5] = f;
    result.m[10] = (far_plane + near_plane) / (near_plane - far_plane);
    result.m[11] = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
    result.m[14] = -1.0f;
    return result;
}

DemoMat4 demo_mat4_look_at(const float eye[3], const float target[3])
{
    const float up[3] = {0.0f, 1.0f, 0.0f};
    float forward[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    const float forward_length =
        std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    if (forward_length < 1.0e-6f)
        return DemoMat4{};
    for (float& value : forward)
        value /= forward_length;

    float side[3] = {forward[1] * up[2] - forward[2] * up[1], forward[2] * up[0] - forward[0] * up[2],
        forward[0] * up[1] - forward[1] * up[0]};
    const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    if (side_length < 1.0e-6f)
        return DemoMat4{};
    for (float& value : side)
        value /= side_length;

    const float up_corrected[3] = {side[1] * forward[2] - side[2] * forward[1],
        side[2] * forward[0] - side[0] * forward[2], side[0] * forward[1] - side[1] * forward[0]};
    const float dot_side = side[0] * eye[0] + side[1] * eye[1] + side[2] * eye[2];
    const float dot_up =
        up_corrected[0] * eye[0] + up_corrected[1] * eye[1] + up_corrected[2] * eye[2];
    const float dot_forward = forward[0] * eye[0] + forward[1] * eye[1] + forward[2] * eye[2];

    DemoMat4 result;
    result.m[0] = side[0];
    result.m[1] = side[1];
    result.m[2] = side[2];
    result.m[3] = -dot_side;
    result.m[4] = up_corrected[0];
    result.m[5] = up_corrected[1];
    result.m[6] = up_corrected[2];
    result.m[7] = -dot_up;
    result.m[8] = -forward[0];
    result.m[9] = -forward[1];
    result.m[10] = -forward[2];
    result.m[11] = dot_forward;
    result.m[15] = 1.0f;
    return result;
}

struct DemoRange
{
    std::uint32_t dst_index;
    std::uint32_t i_count;
    float center[3];
    float radius;
    std::uint32_t lod_first;
    std::uint32_t lod_count;
};

struct DemoGroup
{
    std::uint8_t type = 0;
    std::uint32_t vb_index = 0;
    std::uint32_t shader_id = 0;
    DemoBlend blend = DemoBlend::opaque;
    bool alpha_test = false;
    std::vector<DemoRange> ranges;
};

std::vector<DemoGroup> build_demo_groups(const Level& level, const Geometry& geom)
{
    std::map<std::uint64_t, std::size_t> by_key;
    std::vector<DemoGroup> groups;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.i_count == 0)
            continue;
        if (visual.type != 0 && visual.type != 2)
            continue;
        if (visual.vb_index >= geom.vertex_buffers.size() ||
            visual.ib_index >= geom.index_buffers.size())
            continue;
        const VertexBuffer& vb = geom.vertex_buffers[visual.vb_index];
        const IndexBuffer& ib = geom.index_buffers[visual.ib_index];
        if (std::uint64_t(visual.v_base) + visual.v_count > vb.vertex_count ||
            std::uint64_t(visual.i_base) + visual.i_count > ib.index_count ||
            std::uint64_t(visual.v_base) + visual.v_count > 65535)
            continue;

        const std::uint64_t key = (std::uint64_t(visual.type) << 48) |
            (std::uint64_t(visual.vb_index) << 24) | std::uint64_t(visual.shader_id);
        std::size_t group;
        const auto known = by_key.find(key);
        if (known == by_key.end())
        {
            group = groups.size();
            by_key[key] = group;
            DemoGroup fresh;
            fresh.type = visual.type;
            fresh.vb_index = visual.vb_index;
            fresh.shader_id = visual.shader_id;
            if (visual.shader_id < level.shaders.size())
            {
                const std::string& name = level.shaders[visual.shader_id];
                fresh.blend = demo_material_blend(name);
                fresh.alpha_test = fresh.blend == DemoBlend::opaque && demo_alpha_test(name);
            }
            groups.push_back(fresh);
        }
        else
            group = known->second;

        DemoRange range = {};
        std::uint32_t sum = 0;
        for (const DemoRange& existing : groups[group].ranges)
            sum += existing.i_count;
        range.dst_index = sum;
        range.i_count = visual.i_count;
        for (int axis = 0; axis < 3; ++axis)
            range.center[axis] = visual.bs_center[axis];
        range.radius = visual.bs_radius;
        range.lod_first = visual.has_swi ? visual.swi_first_window : 0;
        range.lod_count = visual.has_swi ? visual.swi_window_count : 0;
        groups[group].ranges.push_back(range);
    }
    return groups;
}

struct DemoBudget
{
    unsigned long long draws = 0;
    unsigned long long triangles = 0;
    unsigned long long mt0_opaque_draws = 0;
    unsigned long long mt0_opaque_triangles = 0;
    unsigned long long mt0_transparent_draws = 0;
    unsigned long long mt0_transparent_triangles = 0;
    unsigned long long mt2_draws = 0;
    unsigned long long mt2_triangles = 0;
    unsigned long long mt2_coarsest = 0;
    unsigned long long tree_draws = 0;
    unsigned long long tree_triangles = 0;
    unsigned long long tree_cut = 0;
    unsigned long long transparent_draws = 0;
    unsigned long long transparent_triangles = 0;
    unsigned long long ssa_discarded = 0;
    unsigned long long frustum_culled = 0;
};

DemoBudget demo_budget(const Level& level, const Geometry& geom, const std::vector<DemoGroup>& groups,
    const float centre[3], float extent, float angle_degrees, float factor, float height, bool use_frustum)
{
    const float angle = angle_degrees * 3.14159265358979f / 180.0f;
    const float orbit_radius = extent * factor;
    const float eye[3] = {centre[0] + std::cos(angle) * orbit_radius,
        centre[1] + orbit_radius * height, centre[2] + std::sin(angle) * orbit_radius};
    const DemoMat4 projection = demo_mat4_perspective(60.0f * 3.14159265358979f / 180.0f,
        1280.0f / 720.0f, 5.0f, extent * 3.0f);
    const DemoMat4 view_projection = demo_mat4_multiply(projection, demo_mat4_look_at(eye, centre));
    const Frustum frustum = frustum_from_view_projection(view_projection.m);
    const float screen = ssa_screen_size(1280.0f, 720.0f, 60.0f, 0.75f);

    DemoBudget budget;
    for (int pass = 0; pass < 2; ++pass)
    {
        const std::uint8_t type = pass == 0 ? 0 : 2;
        for (const DemoGroup& group : groups)
        {
            if (group.type != type)
                continue;
            if (type == 2)
            {
                for (const DemoRange& range : group.ranges)
                {
                    const float dx = eye[0] - range.center[0];
                    const float dy = eye[1] - range.center[1];
                    const float dz = eye[2] - range.center[2];
                    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (visual_too_small(range.radius, distance, screen, 3.5f))
                    {
                        ++budget.ssa_discarded;
                        continue;
                    }
                    if (use_frustum &&
                        frustum_sphere_outside(frustum, range.center, range.radius))
                    {
                        ++budget.frustum_culled;
                        continue;
                    }
                    unsigned long long triangles = range.i_count / 3;
                    if (range.lod_count != 0)
                    {
                        const float lod = engine_lod(range.radius, distance);
                        const std::uint32_t pick = swi_window_for_lod(range.lod_count, lod);
                        const std::uint32_t at = range.lod_first + pick;
                        if (at < level.swi_windows.size())
                        {
                            triangles = level.swi_windows[at].num_tris;
                            if (pick + 1 == range.lod_count)
                                ++budget.mt2_coarsest;
                        }
                    }
                    ++budget.mt2_draws;
                    budget.mt2_triangles += triangles;
                    if (group.blend != DemoBlend::opaque)
                    {
                        ++budget.transparent_draws;
                        budget.transparent_triangles += triangles;
                    }
                }
            }
            else if (group.blend == DemoBlend::opaque)
            {
                bool in_run = false;
                std::uint32_t run_start = 0;
                std::uint32_t run_end = 0;
                const auto flush = [&]() {
                    if (!in_run)
                        return;
                    ++budget.mt0_opaque_draws;
                    budget.mt0_opaque_triangles += (run_end - run_start) / 3;
                    in_run = false;
                };
                for (const DemoRange& range : group.ranges)
                {
                    const float dx = eye[0] - range.center[0];
                    const float dy = eye[1] - range.center[1];
                    const float dz = eye[2] - range.center[2];
                    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                    bool discard = visual_too_small(range.radius, distance, screen, 3.5f);
                    if (discard)
                        ++budget.ssa_discarded;
                    else if (use_frustum &&
                        frustum_sphere_outside(frustum, range.center, range.radius))
                    {
                        ++budget.frustum_culled;
                        discard = true;
                    }
                    if (discard)
                    {
                        flush();
                        continue;
                    }
                    if (in_run && range.dst_index != run_end)
                        flush();
                    if (!in_run)
                    {
                        in_run = true;
                        run_start = range.dst_index;
                    }
                    run_end = range.dst_index + range.i_count;
                }
                flush();
            }
            else
            {
                for (const DemoRange& range : group.ranges)
                {
                    const float dx = eye[0] - range.center[0];
                    const float dy = eye[1] - range.center[1];
                    const float dz = eye[2] - range.center[2];
                    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (visual_too_small(range.radius, distance, screen, 3.5f))
                    {
                        ++budget.ssa_discarded;
                        continue;
                    }
                    if (use_frustum &&
                        frustum_sphere_outside(frustum, range.center, range.radius))
                    {
                        ++budget.frustum_culled;
                        continue;
                    }
                    ++budget.mt0_transparent_draws;
                    budget.mt0_transparent_triangles += range.i_count / 3;
                    ++budget.transparent_draws;
                    budget.transparent_triangles += range.i_count / 3;
                }
            }
        }
    }

    for (const Visual& visual : level.visuals)
    {
        if (visual.type != 7 && visual.type != 11)
            continue;
        if (!visual.has_container || !visual.has_treedef || visual.i_count == 0)
            continue;
        if (visual.vb_index >= geom.vertex_buffers.size() ||
            visual.ib_index >= geom.index_buffers.size())
            continue;
        if (std::uint64_t(visual.v_base) + visual.v_count > 65535)
            continue;
        unsigned long long triangles = visual.i_count / 3;
        if (visual.type == 11)
        {
            if (!visual.has_swi_id || visual.swi_id >= geom.swis.size())
                continue;
            const SwiItem& item = geom.swis[visual.swi_id];
            if (item.window_count == 0 ||
                item.first_window + item.window_count > geom.swi_windows.size())
                continue;
            const SwiWindow& window = geom.swi_windows[item.first_window + item.window_count - 1];
            if (std::uint64_t(window.offset) + std::uint32_t(window.num_tris) * 3 > visual.i_count)
                continue;
            triangles = window.num_tris;
        }
        const float dx = eye[0] - visual.bs_center[0];
        const float dy = eye[1] - visual.bs_center[1];
        const float dz = eye[2] - visual.bs_center[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (visual_too_small(visual.bs_radius, distance, screen, 3.5f))
        {
            ++budget.ssa_discarded;
            continue;
        }
        if (distance > 2000.0f)
        {
            ++budget.tree_cut;
            continue;
        }
        if (use_frustum && frustum_sphere_outside(frustum, visual.bs_center, visual.bs_radius))
        {
            ++budget.frustum_culled;
            continue;
        }
        ++budget.tree_draws;
        budget.tree_triangles += triangles;
    }

    budget.draws = 1 + budget.mt0_opaque_draws + budget.mt0_transparent_draws + budget.mt2_draws +
        budget.tree_draws;
    budget.triangles = 1 + budget.mt0_opaque_triangles + budget.mt0_transparent_triangles +
        budget.mt2_triangles + budget.tree_triangles;
    return budget;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::printf("usage: %s <level> [level.geom]\n", argv[0]);
        return 2;
    }

    std::vector<unsigned char> level_bytes;
    if (!load_file(argv[1], level_bytes))
    {
        std::printf("cannot read %s\n", argv[1]);
        return 2;
    }

    MemoryReader level_source(level_bytes.data(), level_bytes.size());
    Level level;
    if (!parse_level(level_source, level))
    {
        std::printf("parse %s: FAILED: %s\n", argv[1], level.error.c_str());
        return 1;
    }

    std::printf("level: %zu bytes, %zu chunks, %u shaders, %zu visuals, %zu portals, %zu sectors\n",
        level_bytes.size(), level.chunks.size(), level.shader_count, level.visuals.size(), level.portals.size(),
        level.sectors.size());
    for (const std::string& warning : level.warnings)
        std::printf("  warning: %s\n", warning.c_str());

    std::size_t with_container = 0;
    std::size_t with_fastpath = 0;
    std::size_t nodes_without_container = 0;
    std::size_t leaves_without_container = 0;
    std::map<unsigned int, unsigned int> type_counts;
    for (const Visual& visual : level.visuals)
    {
        if (visual.has_container)
            ++with_container;
        if (visual.has_fastpath)
            ++with_fastpath;
        ++type_counts[visual.type];
        if (!visual.has_container)
        {
            if (is_node_visual(visual.type))
                ++nodes_without_container;
            else
                ++leaves_without_container;
        }
    }

    std::printf("visuals: %zu with OGF_GCONTAINER, %zu with OGF_FASTPATH\n", with_container, with_fastpath);
    std::printf("visual types:");
    for (const auto& entry : type_counts)
        std::printf(" MT%u=%u", entry.first, entry.second);
    std::printf("\n");

    check(leaves_without_container == 0, "every leaf visual has an OGF_GCONTAINER", leaves_without_container, 0);
    std::printf("  note %zu node visuals without a container (MT1 hierrarhy, MT6 LOD)\n", nodes_without_container);

    // Shader table. Every entry is "shader/texture_list" (r2_loader.cpp:33-52
    // splits each name at '/'), and a visual's shader_id indexes the table.
    std::size_t unnamed_shaders = 0;
    std::size_t shader_ids_out_of_range = 0;
    for (std::size_t i = 1; i < level.shaders.size(); ++i)
        if (level.shaders[i].empty())
            ++unnamed_shaders;
    for (const Visual& visual : level.visuals)
        if (visual.shader_id >= level.shaders.size())
            ++shader_ids_out_of_range;

    check(level.shaders.size() == level.shader_count, "the shader chunk holds as many names as it declares",
        (long long)level.shaders.size(), level.shader_count);
    check(unnamed_shaders == 0, "every shader but the reserved entry 0 has a name", (long long)unnamed_shaders, 0);
    check(shader_ids_out_of_range == 0, "every visual's shader_id is inside the shader table",
        (long long)shader_ids_out_of_range, 0);

    // Which textures the level references, through the shaders its drawable
    // visuals use. Lightmaps are named "lmap#N_M" and live with the level; the
    // rest resolve under textures\.
    std::set<std::string> base_textures;
    std::set<std::string> lightmaps;
    std::set<std::string> drawable_shaders;
    for (const Visual& visual : level.visuals)
    {
        if (visual.type != 0 && visual.type != 2)
            continue;
        if (visual.shader_id >= level.shaders.size())
            continue;
        const std::string& name = level.shaders[visual.shader_id];
        drawable_shaders.insert(name);
        const std::size_t slash = name.find('/');
        if (slash == std::string::npos)
            continue;
        const std::string list = name.substr(slash + 1);
        std::size_t start = 0;
        for (;;)
        {
            const std::size_t comma = list.find(',', start);
            const std::string texture =
                list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            if (!texture.empty())
            {
                if (texture.compare(0, 5, "lmap#") == 0)
                    lightmaps.insert(texture);
                else
                    base_textures.insert(texture);
            }
            if (comma == std::string::npos)
                break;
            start = comma + 1;
        }
    }
    std::printf("textures: %zu distinct base, %zu lightmaps, through %zu drawable shader entries\n",
        base_textures.size(), lightmaps.size(), drawable_shaders.size());
    check(!base_textures.empty() && !lightmaps.empty(), "drawable visuals reference base textures and lightmaps",
        (long long)base_textures.size(), (long long)lightmaps.size());

    if (argc < 3)
        return g_failures != 0 ? 1 : 0;

    std::vector<unsigned char> geom_bytes;
    if (!load_file(argv[2], geom_bytes))
    {
        std::printf("cannot read %s\n", argv[2]);
        return 2;
    }

    MemoryReader geom_source(geom_bytes.data(), geom_bytes.size());
    Geometry geom;
    if (!parse_level_geometry(geom_source, geom))
    {
        std::printf("parse %s: FAILED: %s\n", argv[2], geom.error.c_str());
        return 1;
    }
    for (const std::string& warning : geom.warnings)
        std::printf("  warning: %s\n", warning.c_str());

    std::printf("geom: %zu VBs (%llu verts), %zu IBs (%llu indices), %zu SWI items, %zu windows\n",
        geom.vertex_buffers.size(), (unsigned long long)geom.total_vertices, geom.index_buffers.size(),
        (unsigned long long)geom.total_indices, geom.swis.size(), geom.swi_windows.size());

    /* The payload the GPU fetches, not just the header table. */
    PayloadStats payload;
    const bool payload_ok = vertex_payload_stats(geom_source, geom, payload);
    std::printf("vertex payloads: %llu positions, range (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n",
        payload.positions, double(payload.min[0]), double(payload.min[1]), double(payload.min[2]),
        double(payload.max[0]), double(payload.max[1]), double(payload.max[2]));
    if (!geom.vertex_buffers.empty())
    {
        unsigned int position_offset = 0;
        for (const DeclElement& element : geom.vertex_buffers.front().decl)
        {
            if (element.stream == 0 && element.usage == VertexUsage::Position)
            {
                position_offset = element.offset;
                break;
            }
        }
        print_unconverted_position(geom_source, geom.vertex_buffers.front(), position_offset);
    }
    check(payload_ok, "every vertex payload converts with its own declaration", 1, payload_ok ? 1 : 0);
    check(payload.insane == 0, "every converted vertex position is a sane coordinate", (long long)payload.insane, 0);

    /* The demo binds position + diffuse UV only; check the conversion and the
     * 24-bit UV rule against an independent little-endian decode. */
    UVStats uv;
    const bool uv_ok = vertex_repack_stats(geom_source, geom, uv);
    check(uv_ok, "every vertex buffer converts to the float layout", 1, uv_ok ? 1 : 0);
    check(uv.mismatch == 0, "the float UVs match a direct little-endian decode", (long long)uv.mismatch, 0);
    check(uv.not_finite == 0, "every float UV is finite", (long long)uv.not_finite, 0);
    check(uv.out_of_range == 0, "every float UV is inside the s24 range (+-32 tiles)", (long long)uv.out_of_range, 0);
    check(uv.lmap_out_of_page == 0, "every lightmap UV stays inside its page (0..1)",
        (long long)uv.lmap_out_of_page, 0);
    std::printf("  note %llu vertices, diffuse UV u %.3f..%.3f, v %.3f..%.3f (tiles)\n", uv.vertices,
        double(uv.min_u), double(uv.max_u), double(uv.min_v), double(uv.max_v));
    std::printf("  note %llu vertices have a lightmap UV, u %.3f..%.3f, v %.3f..%.3f (pages)\n",
        uv.lightmapped, double(uv.min_lm_u), double(uv.max_lm_u), double(uv.min_lm_v), double(uv.max_lm_v));

    std::size_t out_of_buffer = 0;
    std::size_t bad_index_ranges = 0;
    std::size_t bad_index_values = 0;
    std::size_t bbox_mismatch = 0;
    std::size_t bbox_checked = 0;
    std::size_t instanced_skipped = 0;
    float worst_bbox_error = 0.0f;

    /* How often each container tuple is referenced. A tuple used by one visual
     * is baked world-space geometry; a tuple used by many is a model that is
     * instanced (trees), so its vertex data cannot match every instance's
     * header bbox and is excluded from the world-space check. */
    std::map<std::uint64_t, unsigned int> tuple_uses;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container)
            continue;
        ++tuple_uses[(std::uint64_t(visual.vb_index) << 48) | (std::uint64_t(visual.v_base) << 32) |
            (std::uint64_t(visual.ib_index) << 16) | std::uint64_t(visual.i_base)];
    }

    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container)
            continue;
        if (visual.vb_index >= geom.vertex_buffers.size() || visual.ib_index >= geom.index_buffers.size())
        {
            ++out_of_buffer;
            continue;
        }

        const VertexBuffer& vb = geom.vertex_buffers[visual.vb_index];
        const IndexBuffer& ib = geom.index_buffers[visual.ib_index];

        if (std::uint64_t(visual.v_base) + visual.v_count > vb.vertex_count)
            ++out_of_buffer;
        if (std::uint64_t(visual.i_base) + visual.i_count > ib.index_count)
            ++out_of_buffer;
        if (visual.i_count % 3 != 0)
            ++bad_index_ranges;

        unsigned int largest = 0;
        if (!range_max_index(geom_source, ib, visual.i_base, visual.i_count, largest))
            ++bad_index_values;
        else if (largest >= visual.v_count)
            ++bad_index_values;

        if (visual.has_header)
        {
            const std::uint64_t key = (std::uint64_t(visual.vb_index) << 48) | (std::uint64_t(visual.v_base) << 32) |
                (std::uint64_t(visual.ib_index) << 16) | std::uint64_t(visual.i_base);
            if (is_tree_visual(visual.type) || tuple_uses[key] > 1)
            {
                ++instanced_skipped;
                continue;
            }

            float data_min[3];
            float data_max[3];
            if (!vertex_bbox(geom_source, vb, visual.v_base, visual.v_count, data_min, data_max))
            {
                ++bbox_mismatch;
                continue;
            }
            float error = 0.0f;
            for (int axis = 0; axis < 3; ++axis)
            {
                error = std::max(error, std::fabs(data_min[axis] - visual.bb_min[axis]));
                error = std::max(error, std::fabs(data_max[axis] - visual.bb_max[axis]));
            }
            worst_bbox_error = std::max(worst_bbox_error, error);
            ++bbox_checked;
            /* 0.01 m: the header bbox is stored as floats too, so only
             * rounding differs. */
            if (error > 0.01f)
            {
                ++bbox_mismatch;
                if (bbox_mismatch <= 5)
                {
                    std::printf("  mismatch MT%u data=(%.2f %.2f %.2f)..(%.2f %.2f %.2f) "
                                "header=(%.2f %.2f %.2f)..(%.2f %.2f %.2f)\n",
                        unsigned(visual.type), double(data_min[0]), double(data_min[1]), double(data_min[2]),
                        double(data_max[0]), double(data_max[1]), double(data_max[2]), double(visual.bb_min[0]),
                        double(visual.bb_min[1]), double(visual.bb_min[2]), double(visual.bb_max[0]),
                        double(visual.bb_max[1]), double(visual.bb_max[2]));
                }
            }
        }
    }

    check(out_of_buffer == 0, "container ranges lie inside their buffers", out_of_buffer, 0);
    check(bad_index_ranges == 0, "every i_count is a multiple of 3", bad_index_ranges, 0);
    check(bad_index_values == 0, "every index is below its visual's v_count (v_base-relative)", bad_index_values, 0);
    check(bbox_mismatch == 0, "MT0/MT2 vertex data matches the OGF_HEADER bbox (world space)", bbox_mismatch, 0);
    std::printf("  note %zu visuals bbox-checked, worst error %.4f; %zu tree/instanced visuals skipped\n",
        bbox_checked, double(worst_bbox_error), instanced_skipped);

    /* How the buffers are shared. Unique tuples mean real geometry; repeated
     * tuples mean instancing (trees), which needs per-instance transforms. */
    struct TypeStats
    {
        unsigned int visuals = 0;
        unsigned long long indices = 0;
        std::set<std::uint64_t> tuples;
    };
    std::map<unsigned int, TypeStats> stats;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container)
            continue;
        TypeStats& entry = stats[visual.type];
        ++entry.visuals;
        entry.indices += visual.i_count;
        /* Pack the tuple: buffer ids are small enough for 16 bits each. */
        entry.tuples.insert((std::uint64_t(visual.vb_index) << 48) | (std::uint64_t(visual.v_base) << 32) |
            (std::uint64_t(visual.ib_index) << 16) | std::uint64_t(visual.i_base));
    }

    std::printf("per type:\n");
    for (const auto& entry : stats)
    {
        std::printf("  MT%-2u %5u visuals, %9llu indices, %zu distinct container tuples%s\n", entry.first,
            entry.second.visuals, entry.second.indices, entry.second.tuples.size(),
            entry.second.tuples.size() < entry.second.visuals ? " (instanced)" : "");
    }

    /* --- MT2 LOD ---------------------------------------------------------
     * The frames the demo draws are MT0 (587 k triangles, fixed) plus MT2 (753 k
     * at full i_count). MT2's OGF_SWIDATA windows are the LOD: drawing window k
     * instead of the whole range is indices [i_base + offset, + num_tris * 3).
     * This section answers what each choice costs before the demo is changed. */
    std::vector<const Visual*> mt2;
    unsigned long long mt0_triangles = 0;
    unsigned long long mt2_full_triangles = 0;
    std::size_t mt2_with_swi = 0;
    std::uint32_t min_windows = 0;
    std::uint32_t max_windows = 0;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.i_count == 0)
            continue;
        if (visual.type == 0)
            mt0_triangles += visual.i_count / 3;
        if (visual.type != 2)
            continue;
        mt2.push_back(&visual);
        mt2_full_triangles += visual.i_count / 3;
        if (!visual.has_swi)
            continue;
        ++mt2_with_swi;
        if (min_windows == 0 || visual.swi_window_count < min_windows)
            min_windows = visual.swi_window_count;
        if (visual.swi_window_count > max_windows)
            max_windows = visual.swi_window_count;
    }

    std::printf("\nMT2 LOD: %zu visuals, %zu with OGF_SWIDATA, %zu windows (%u..%u per visual), "
                "full draw %llu tris\n",
        mt2.size(), mt2_with_swi, level.swi_windows.size(), min_windows, max_windows, mt2_full_triangles);
    std::printf("  MT0 is %llu tris, so the frame is %llu at full MT2\n", mt0_triangles,
        mt0_triangles + mt2_full_triangles);

    check(mt2_with_swi == mt2.size(), "every MT2 visual carries OGF_SWIDATA (its LOD windows)",
        (long long)mt2_with_swi, (long long)mt2.size());

    /* Every window has to be drawable from its own container: the index range
     * inside i_count, and every index below v_count. ps3geom reports the first
     * of those as a parse warning; here the indices themselves are scanned. */
    std::vector<unsigned char> scratch(128 * 1024);
    unsigned long long bad_window_ranges = 0;
    unsigned long long bad_window_indices = 0;
    unsigned long long verts_not_max_plus_one = 0;
    unsigned long long windows_scanned = 0;
    for (const Visual* visual : mt2)
    {
        if (!visual->has_swi || visual->ib_index >= geom.index_buffers.size())
            continue;
        for (std::uint32_t w = 0; w < visual->swi_window_count; ++w)
        {
            const SwiWindow& window = level.swi_windows[visual->swi_first_window + w];
            ++windows_scanned;
            if (std::uint64_t(window.offset) + std::uint64_t(window.num_tris) * 3 > visual->i_count ||
                window.num_verts > visual->v_count)
            {
                ++bad_window_ranges;
                continue;
            }
            unsigned largest = 0;
            if (!range_max_index(geom_source, geom.index_buffers[visual->ib_index], visual->i_base + window.offset,
                    std::uint32_t(window.num_tris) * 3, largest, scratch))
            {
                ++bad_window_indices;
                continue;
            }
            if (largest >= visual->v_count)
                ++bad_window_indices;
            if (largest + 1 != window.num_verts)
                ++verts_not_max_plus_one;
        }
    }
    check(bad_window_ranges == 0, "every MT2 SWI window lies inside its container range",
        (long long)bad_window_ranges, 0);
    check(bad_window_indices == 0, "every MT2 SWI window's indices are below its v_count",
        (long long)bad_window_indices, 0);
    check(verts_not_max_plus_one == 0, "every MT2 SWI window's num_verts is its highest index + 1",
        (long long)verts_not_max_plus_one, 0);

    /* Triangle cost if every MT2 visual drew the same window index. Visuals with
     * fewer windows clamp to their own last one, which is what a fixed index
     * means in practice. */
    std::printf("  window index   MT2 tris   frame tris\n");
    for (std::uint32_t k = 0; k < 12; ++k)
    {
        const WindowCost cost = window_cost(mt2, level, [k](const Visual& visual) {
            return k < visual.swi_window_count ? k : visual.swi_window_count - 1;
        }, scratch, geom_source, geom, false);
        std::printf("  %12u %10llu %12llu\n", k, cost.triangles, mt0_triangles + cost.triangles);
    }
    const WindowCost detail = window_cost(mt2, level, [](const Visual&) { return 0u; }, scratch, geom_source, geom,
        false);
    const WindowCost coarse = window_cost(mt2, level, [](const Visual& visual) {
        return visual.swi_window_count - 1;
    }, scratch, geom_source, geom, false);
    std::printf("  %12s %10llu %12llu   (window 0, most detailed)\n", "first", detail.triangles,
        mt0_triangles + detail.triangles);
    std::printf("  %12s %10llu %12llu   (last window, coarsest)\n", "last", coarse.triangles,
        mt0_triangles + coarse.triangles);
    std::printf("  %12s %10llu %12llu   (full i_count, what the demo draws now)\n", "all",
        mt2_full_triangles, mt0_triangles + mt2_full_triangles);

    /* The same, indexed by fraction of each visual's own window list. */
    std::printf("  window fraction  MT2 tris   frame tris\n");
    const float fractions[] = {0.0f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f};
    for (float fraction : fractions)
    {
        const WindowCost cost = window_cost(mt2, level, [fraction](const Visual& visual) {
            return swi_window_for_lod(visual.swi_window_count, 1.0f - fraction);
        }, scratch, geom_source, geom, false);
        std::printf("  %14.2f %10llu %12llu\n", double(fraction), cost.triangles,
            mt0_triangles + cost.triangles);
    }

    /* Distance-based pick with the engine's own GLOD curve. The demo orbits at
     * ~2.9 km, where the curve picks the coarsest window for everything; the
     * closer rows say what it would pick if the camera came in. */
    std::printf("  engine GLOD pick (1280x720, FOV 60, r__geometry_lod 0.75), camera D from each visual:\n");
    const float distances[] = {2900.0f, 1500.0f, 800.0f, 400.0f, 200.0f, 100.0f};
    for (float distance : distances)
    {
        unsigned long long at_coarsest = 0;
        const WindowCost cost = window_cost(mt2, level, [distance, &at_coarsest](const Visual& visual) {
            const std::uint32_t index =
                swi_window_for_lod(visual.swi_window_count, engine_lod(visual.bs_radius, distance));
            if (index + 1 == visual.swi_window_count)
                ++at_coarsest;
            return index;
        }, scratch, geom_source, geom, false);
        std::printf("  %8.0f m     %10llu %12llu   (%llu of %zu at the coarsest window)\n", double(distance),
            cost.triangles, mt0_triangles + cost.triangles, at_coarsest, mt2.size());
    }
    std::printf("  note %llu MT2 windows scanned for the index/num_verts checks\n", windows_scanned);

    /* --- trees (MT7/MT11): the next visual gap ---------------------------
     * The demo draws MT0/MT2 only. Trees are 4,510 more visuals in two types:
     * MT7 (static, no LOD data - OGF_TREEDEF2 places it) and MT11 (progressive,
     * OGF_SWICONTAINER -> fsL_SWIS, one shared model per item). The handoff says
     * to measure them before drawing them, which is what this does. */
    unsigned long long mt7_triangles = 0;
    unsigned long long mt11_full = 0;
    unsigned long long mt11_detail = 0;
    unsigned long long mt11_coarse = 0;
    std::size_t mt7_count = 0;
    std::size_t mt11_count = 0;
    std::size_t mt11_bad_ids = 0;
    std::size_t mt11_bad_windows = 0;
    std::size_t tree_with_swi_data = 0;
    std::set<std::uint32_t> mt11_items;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.i_count == 0)
            continue;
        if (visual.type == 7)
        {
            ++mt7_count;
            mt7_triangles += visual.i_count / 3;
            if (visual.has_swi || visual.has_swi_id)
                ++tree_with_swi_data;
            continue;
        }
        if (visual.type != 11)
            continue;
        ++mt11_count;
        mt11_full += visual.i_count / 3;
        if (!visual.has_swi_id || visual.swi_id >= geom.swis.size())
        {
            ++mt11_bad_ids;
            continue;
        }
        const SwiItem& item = geom.swis[visual.swi_id];
        mt11_items.insert(visual.swi_id);
        if (item.window_count == 0 || item.first_window + item.window_count > geom.swi_windows.size())
        {
            ++mt11_bad_ids;
            continue;
        }
        mt11_detail += geom.swi_windows[item.first_window].num_tris;
        mt11_coarse += geom.swi_windows[item.first_window + item.window_count - 1].num_tris;
        for (std::uint32_t w = 0; w < item.window_count; ++w)
        {
            const SwiWindow& window = geom.swi_windows[item.first_window + w];
            if (std::uint64_t(window.offset) + std::uint64_t(window.num_tris) * 3 > visual.i_count ||
                window.num_verts > visual.v_count)
            {
                ++mt11_bad_windows;
                break;
            }
        }
    }

    std::printf("\ntrees (not drawn by the demo):\n");
    std::printf("  MT7  %5zu instances, %10llu tris, no LOD data (placed by OGF_TREEDEF2)\n", mt7_count,
        mt7_triangles);
    std::printf("  MT11 %5zu instances, %10llu tris at full i_count, %llu at window 0, %llu at the last, "
                "%zu shared models\n",
        mt11_count, mt11_full, mt11_detail, mt11_coarse, mt11_items.size());
    check(mt11_bad_ids == 0, "every MT11 visual's OGF_SWICONTAINER id is a fsL_SWIS item", (long long)mt11_bad_ids,
        0);
    check(mt11_bad_windows == 0, "every MT11 window lies inside its container and vertex range",
        (long long)mt11_bad_windows, 0);
    check(tree_with_swi_data == 0, "MT7 carries no SWI data (it has no LOD)", (long long)tree_with_swi_data, 0);

    /* Tree lighting data (docs/ps3/log/2026-10.md step 36): the two _5color blocks and, per model
     * vertex, the packed normal and the hemisphere base in its alpha. The base
     * has to *vary* to be a real per-vertex channel - if every vertex carries
     * 1.0 the assumption is wrong and the flora program would be fed garbage. */
    {
        float scale_lo[5] = {1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f};
        float scale_hi[5] = {-1.0e30f, -1.0e30f, -1.0e30f, -1.0e30f, -1.0e30f};
        float bias_lo[5] = {1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f};
        float bias_hi[5] = {-1.0e30f, -1.0e30f, -1.0e30f, -1.0e30f, -1.0e30f};
        std::size_t tree_colours = 0;
        for (const Visual& visual : level.visuals)
        {
            if ((visual.type != 7 && visual.type != 11) || !visual.has_treedef)
                continue;
            ++tree_colours;
            for (int i = 0; i < 5; ++i)
            {
                scale_lo[i] = std::min(scale_lo[i], visual.tree_scale[i]);
                scale_hi[i] = std::max(scale_hi[i], visual.tree_scale[i]);
                bias_lo[i] = std::min(bias_lo[i], visual.tree_bias[i]);
                bias_hi[i] = std::max(bias_hi[i], visual.tree_bias[i]);
            }
        }
        check(tree_colours == mt7_count + mt11_count, "every tree visual carries its lighting colours",
            (long long)tree_colours, (long long)(mt7_count + mt11_count));
        std::printf("  tree c_scale rgb %.3f..%.3f %.3f..%.3f %.3f..%.3f, hemi %.3f..%.3f, sun %.3f..%.3f\n",
            double(scale_lo[0]), double(scale_hi[0]), double(scale_lo[1]), double(scale_hi[1]),
            double(scale_lo[2]), double(scale_hi[2]), double(scale_lo[3]), double(scale_hi[3]),
            double(scale_lo[4]), double(scale_hi[4]));
        std::printf("  tree c_bias  rgb %.3f..%.3f %.3f..%.3f %.3f..%.3f, hemi %.3f..%.3f, sun %.3f..%.3f\n",
            double(bias_lo[0]), double(bias_hi[0]), double(bias_lo[1]), double(bias_hi[1]),
            double(bias_lo[2]), double(bias_hi[2]), double(bias_lo[3]), double(bias_hi[3]),
            double(bias_lo[4]), double(bias_hi[4]));

        /* Per model (they are shared), decode the flora vertices and look at the
         * normal and L_base distributions. Every VB payload is read once. */
        std::vector<std::vector<std::uint8_t>> payloads(geom.vertex_buffers.size());
        std::vector<bool> loaded(geom.vertex_buffers.size(), false);
        std::set<std::uint64_t> models_done;
        std::set<unsigned> hemi_values;

        /* The flora vertex program's `frac` (v.misc.z, tree_wave.vs). The tree
         * TEXCOORD is a SHORT4 in the OGF declaration and the demo has always
         * read only its first two shorts (u,v). Before the wind step is built,
         * decode the third and fourth shorts over every model and measure
         * whether the third is the 0..FTreeVisual_quant (2048) per-vertex
         * rigidity/fraction channel: range, distinct values, per-model
         * constancy, and whether it tracks local height. Host only. */
        std::map<std::string, unsigned> texcoord_forms;
        std::set<unsigned> misc_values;
        int misc_lo = 1 << 30;
        int misc_hi = -(1 << 30);
        int misc_fourth_lo = 1 << 30;
        int misc_fourth_hi = -(1 << 30);
        unsigned long long misc_out_of_quant = 0;
        unsigned long long misc_equals_fourth = 0;
        unsigned models_misc_above_quant = 0;
        unsigned models_misc_constant = 0;
        unsigned models_misc_varying = 0;
        unsigned models_misc_height_corr = 0;
        float misc_corr_lo = 1.0e30f;
        float misc_corr_hi = -1.0e30f;
        double misc_corr_sum = 0.0;
        unsigned long long misc_vertices = 0;
        const auto read_be_s16 = [](const std::uint8_t* at) {
            return int(std::int16_t(std::uint16_t((std::uint16_t(at[0]) << 8) | std::uint16_t(at[1]))));
        };

        unsigned long long tree_vertices_checked = 0;
        unsigned long long normal_bad = 0;
        float normal_lo = 1.0e30f;
        float normal_hi = 0.0f;
        float hemi_lo = 1.0e30f;
        float hemi_hi = -1.0e30f;
        double hemi_sum = 0.0;
        for (const Visual& visual : level.visuals)
        {
            if ((visual.type != 7 && visual.type != 11) || !visual.has_container)
                continue;
            if (visual.vb_index >= geom.vertex_buffers.size())
                continue;
            const std::uint64_t key = (std::uint64_t(visual.vb_index) << 48) | (std::uint64_t(visual.v_base) << 16) |
                std::uint64_t(visual.v_count);
            if (!models_done.insert(key).second)
                continue;

            const VertexBuffer& buffer = geom.vertex_buffers[visual.vb_index];
            if (!loaded[visual.vb_index])
            {
                payloads[visual.vb_index].resize(buffer.data_size);
                if (!geom_source.read(buffer.data_offset, payloads[visual.vb_index].data(), buffer.data_size) ||
                    !swap_vertex_payload(payloads[visual.vb_index].data(), buffer.vertex_count, buffer.stride,
                        buffer.decl, 0))
                {
                    ++normal_bad;
                    loaded[visual.vb_index] = true;
                    continue;
                }
                loaded[visual.vb_index] = true;
            }

            std::vector<TreeVertex> vertices;
            std::string error;
            if (!repack_tree_vertices(payloads[visual.vb_index].data(), payloads[visual.vb_index].size(), buffer,
                    visual.v_base, visual.v_count, vertices, error))
            {
                ++normal_bad;
                continue;
            }
            const DeclElement* const tree_tc0 = find_element(buffer.decl, VertexUsage::TexCoord, 0);
            const DeclElement* const tree_tc1 = find_element(buffer.decl, VertexUsage::TexCoord, 1);
            if (tree_tc0 != nullptr)
            {
                char form[96];
                std::snprintf(form, sizeof(form), "tc0 type %u at %u offset, tc1 %s, stride %u",
                    unsigned(tree_tc0->type), unsigned(tree_tc0->offset), tree_tc1 != nullptr ? "own element" : "none",
                    unsigned(buffer.stride));
                ++texcoord_forms[form];
            }
            std::vector<int> model_misc;
            std::vector<float> model_height;
            if (tree_tc0 != nullptr && tree_tc0->type == VertexType::Short4 &&
                std::size_t(tree_tc0->offset) + 8 <= buffer.stride)
            {
                model_misc.reserve(vertices.size());
                model_height.reserve(vertices.size());
                for (std::size_t i = 0; i < vertices.size(); ++i)
                {
                    const std::uint8_t* const raw =
                        payloads[visual.vb_index].data() + std::size_t(visual.v_base + i) * buffer.stride;
                    const int third = read_be_s16(raw + tree_tc0->offset + 4);
                    const int fourth = read_be_s16(raw + tree_tc0->offset + 6);
                    misc_lo = std::min(misc_lo, third);
                    misc_hi = std::max(misc_hi, third);
                    misc_fourth_lo = std::min(misc_fourth_lo, fourth);
                    misc_fourth_hi = std::max(misc_fourth_hi, fourth);
                    misc_values.insert(unsigned(third));
                    if (third < 0 || third > 2048)
                        ++misc_out_of_quant;
                    if (third == fourth)
                        ++misc_equals_fourth;
                    model_misc.push_back(third);
                    model_height.push_back(vertices[i].position[1]);
                    ++misc_vertices;
                }
            }
            if (model_misc.size() > 1)
            {
                std::set<int> distinct(model_misc.begin(), model_misc.end());
                if (distinct.size() == 1)
                    ++models_misc_constant;
                else
                    ++models_misc_varying;
                if (*distinct.rbegin() > 2048)
                    ++models_misc_above_quant;

                /* Pearson r between frac and local height: a rigidity channel
                 * should grow from the trunk (0) to the canopy (1). */
                double mean_x = 0.0;
                double mean_y = 0.0;
                for (std::size_t i = 0; i < model_misc.size(); ++i)
                {
                    mean_x += model_height[i];
                    mean_y += model_misc[i];
                }
                mean_x /= double(model_misc.size());
                mean_y /= double(model_misc.size());
                double cov = 0.0;
                double var_x = 0.0;
                double var_y = 0.0;
                for (std::size_t i = 0; i < model_misc.size(); ++i)
                {
                    const double dx = model_height[i] - mean_x;
                    const double dy = double(model_misc[i]) - mean_y;
                    cov += dx * dy;
                    var_x += dx * dx;
                    var_y += dy * dy;
                }
                if (var_x > 1.0e-12 && var_y > 1.0e-12)
                {
                    const float r = float(cov / std::sqrt(var_x * var_y));
                    misc_corr_lo = std::min(misc_corr_lo, r);
                    misc_corr_hi = std::max(misc_corr_hi, r);
                    misc_corr_sum += r;
                    if (r > 0.5f)
                        ++models_misc_height_corr;
                }
            }

            for (const TreeVertex& vertex : vertices)
            {
                const float length = std::sqrt(vertex.normal[0] * vertex.normal[0] +
                    vertex.normal[1] * vertex.normal[1] + vertex.normal[2] * vertex.normal[2]);
                if (!(length > 0.5f && length < 1.5f))
                    ++normal_bad;
                normal_lo = std::min(normal_lo, length);
                normal_hi = std::max(normal_hi, length);
                hemi_lo = std::min(hemi_lo, vertex.hemi);
                hemi_hi = std::max(hemi_hi, vertex.hemi);
                hemi_sum += vertex.hemi;
                hemi_values.insert((unsigned)(vertex.hemi * 255.0f + 0.5f));
                ++tree_vertices_checked;
            }
        }
        check(normal_bad == 0, "every tree model vertex decodes a unit-ish packed normal and a sane L_base",
            (long long)normal_bad, 0);
        check(hemi_values.size() > 2, "the normal's alpha is a live per-vertex channel, not a constant",
            (long long)hemi_values.size(), 3);
        std::printf("  tree vertices: %llu in %zu models, |normal| %.3f..%.3f, L_base %.3f..%.3f "
                    "(mean %.3f, %zu distinct values)\n",
            tree_vertices_checked, models_done.size(), double(normal_lo), double(normal_hi),
            double(hemi_lo), double(hemi_hi),
            tree_vertices_checked != 0 ? hemi_sum / double(tree_vertices_checked) : 0.0, hemi_values.size());

        /* Step 46 measurement: is TEXCOORD.z the wind rigidity? */
        std::printf("  tree TEXCOORD declarations (%zu models):\n", models_done.size());
        for (const auto& form : texcoord_forms)
            std::printf("    %4u x %s\n", form.second, form.first.c_str());
        if (misc_vertices != 0)
        {
            std::printf("  tree TEXCOORD.z: %llu vertices, %d..%d, %zu distinct values, %llu outside 0..2048 "
                        "(%u models peak above)\n",
                misc_vertices, misc_lo, misc_hi, misc_values.size(), misc_out_of_quant, models_misc_above_quant);
            std::printf("  tree TEXCOORD.w: %d..%d, equal to .z on %llu vertices\n", misc_fourth_lo,
                misc_fourth_hi, misc_equals_fourth);
            std::printf("  per model: %u constant, %u varying, %u with frac/height r > 0.5 "
                        "(r %.2f..%.2f, mean %.2f)\n",
                models_misc_constant, models_misc_varying, models_misc_height_corr, double(misc_corr_lo),
                double(misc_corr_hi),
                (models_misc_constant + models_misc_varying) != 0
                    ? misc_corr_sum / double(models_misc_constant + models_misc_varying)
                    : 0.0);
        }
        else
        {
            std::printf("  tree TEXCOORD.z: no SHORT4 texcoord found - the wind fraction is not there\n");
        }
        check(misc_vertices != 0, "every tree model carries a TEXCOORD0.z wind fraction",
            (long long)misc_vertices, 0);
        check(models_misc_varying + models_misc_constant == (unsigned)models_done.size(),
            "TEXCOORD0.z is present on every tree model", (long long)models_misc_varying,
            (long long)models_done.size());
        check(models_misc_height_corr > (models_misc_varying + models_misc_constant) / 2,
            "the wind fraction grows with height in most tree models", (long long)models_misc_height_corr,
            (long long)((models_misc_varying + models_misc_constant) / 2));
    }

    /* The instance transform (OGF_TREEDEF2) is what places a tree: the container
     * vertices are model space, so applying the matrix to them must reproduce the
     * OGF_HEADER bbox. Many tree models are authored away from their local origin,
     * so "the position is inside the bbox" is not a valid test - this is. */
    std::size_t tree_xforms = 0;
    std::size_t tree_xform_mismatch = 0;
    float worst_tree_error = 0.0f;
    for (const Visual& visual : level.visuals)
    {
        if (visual.type != 7 && visual.type != 11)
            continue;
        if (!visual.has_treedef || !visual.has_header || !visual.has_container)
            continue;
        if (visual.vb_index >= geom.vertex_buffers.size())
            continue;
        ++tree_xforms;
        float placed_min[3];
        float placed_max[3];
        if (!tree_placed_bbox(geom_source, geom.vertex_buffers[visual.vb_index], visual.v_base, visual.v_count,
                visual.tree_xform, placed_min, placed_max))
        {
            ++tree_xform_mismatch;
            continue;
        }
        float error = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            error = std::max(error, std::fabs(placed_min[axis] - visual.bb_min[axis]));
            error = std::max(error, std::fabs(placed_max[axis] - visual.bb_max[axis]));
        }
        worst_tree_error = std::max(worst_tree_error, error);
        if (error > 0.05f)
            ++tree_xform_mismatch;
    }
    check(tree_xforms == mt7_count + mt11_count, "every tree visual carries OGF_TREEDEF2",
        (long long)tree_xforms, (long long)(mt7_count + mt11_count));
    check(tree_xform_mismatch == 0, "the tree transform places its model vertices on the OGF_HEADER bbox",
        (long long)tree_xform_mismatch, 0);
    std::printf("  note %zu tree transforms, worst placed-bbox error %.4f m\n", tree_xforms,
        double(worst_tree_error));

    /* Step 46: the wind displacement bound. The formula is the SDK's
     * tree_wave.vs with weather_default_09's defaults (amplitude .005, speed 1,
     * rotation 10, wave (.1,.01,.11), FTreeVisual_quant 2048):
     *   dp    in [-1,1]
     *   H     = placed_y - xform[13]        (matrix translation y)
     *   frac  = TEXCOORD.z / 2048
     *   shift = wind.xz * H * dp * frac      => |shift| <= .005 * |H| * |frac|
     * This checks H is a real height above the instance base, not a model-space
     * offset that would make the trees swim. Host only. */
    {
        const float kAmplitude = 0.005f;
        struct Sample
        {
            float position[3];
            float frac;
        };
        std::map<std::uint64_t, std::vector<Sample>> model_samples;
        std::vector<bool> payload_loaded(geom.vertex_buffers.size(), false);
        std::vector<std::vector<std::uint8_t>> payloads(geom.vertex_buffers.size());
        float h_lo = 1.0e30f;
        float h_hi = -1.0e30f;
        float shift_hi = 0.0f;
        unsigned long long shift_over_quarter = 0;
        unsigned long long samples_measured = 0;
        unsigned long long instances_measured = 0;
        float frac_lo = 1.0e30f;
        float frac_hi = -1.0e30f;
        for (const Visual& visual : level.visuals)
        {
            if ((visual.type != 7 && visual.type != 11) || !visual.has_treedef || !visual.has_container)
                continue;
            if (visual.vb_index >= geom.vertex_buffers.size())
                continue;
            const std::uint64_t key = (std::uint64_t(visual.vb_index) << 48) | (std::uint64_t(visual.v_base) << 16) |
                std::uint64_t(visual.v_count);
            auto known = model_samples.find(key);
            if (known == model_samples.end())
            {
                const VertexBuffer& buffer = geom.vertex_buffers[visual.vb_index];
                if (!payload_loaded[visual.vb_index])
                {
                    payloads[visual.vb_index].resize(buffer.data_size);
                    if (!geom_source.read(buffer.data_offset, payloads[visual.vb_index].data(), buffer.data_size) ||
                        !swap_vertex_payload(payloads[visual.vb_index].data(), buffer.vertex_count, buffer.stride,
                            buffer.decl, 0))
                    {
                        payload_loaded[visual.vb_index] = true;
                        continue;
                    }
                    payload_loaded[visual.vb_index] = true;
                }
                const DeclElement* const position = find_element(buffer.decl, VertexUsage::Position, 0);
                const DeclElement* const texcoord = find_element(buffer.decl, VertexUsage::TexCoord, 0);
                if (position == nullptr || texcoord == nullptr || texcoord->type != VertexType::Short4 ||
                    std::size_t(texcoord->offset) + 8 > buffer.stride)
                    continue;
                std::vector<Sample> samples;
                samples.reserve(visual.v_count);
                for (std::uint32_t i = 0; i < visual.v_count; ++i)
                {
                    const std::uint8_t* const raw =
                        payloads[visual.vb_index].data() + std::size_t(visual.v_base + i) * buffer.stride;
                    Sample sample = {};
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        const std::uint8_t* const p = raw + position->offset + axis * 4;
                        const std::uint32_t bits = (std::uint32_t(p[0]) << 24) | (std::uint32_t(p[1]) << 16) |
                            (std::uint32_t(p[2]) << 8) | std::uint32_t(p[3]);
                        std::memcpy(&sample.position[axis], &bits, sizeof(float));
                    }
                    const std::uint8_t* const t = raw + texcoord->offset + 4;
                    const int frac_raw = int(std::int16_t(std::uint16_t((std::uint16_t(t[0]) << 8) | t[1])));
                    sample.frac = float(frac_raw) / 2048.0f;
                    samples.push_back(sample);
                }
                known = model_samples.emplace(key, std::move(samples)).first;
            }
            if (known->second.empty())
                continue;

            ++instances_measured;
            const float* const m = visual.tree_xform; // row-major, row 3 is the translation
            const float base = m[13];
            for (const Sample& sample : known->second)
            {
                const float placed_y = sample.position[0] * m[1] + sample.position[1] * m[5] +
                    sample.position[2] * m[9] + m[13];
                const float h = placed_y - base;
                h_lo = std::min(h_lo, h);
                h_hi = std::max(h_hi, h);
                frac_lo = std::min(frac_lo, sample.frac);
                frac_hi = std::max(frac_hi, sample.frac);
                const float shift = kAmplitude * std::fabs(h) * std::fabs(sample.frac);
                shift_hi = std::max(shift_hi, shift);
                if (shift > 0.25f)
                    ++shift_over_quarter;
                ++samples_measured;
            }
        }

        /* How big is that on screen at the demo orbit? Same camera as the
         * camera-options table (0.45 x extent, azimuth 0), same SSA discard and
         * 2,000 m tree cap. A 60-degree vertical FOV at 720p has a focal length
         * of 360/tan(30) = 623.5 px, so a world shift s at distance d is
         * s * 623.5 / d pixels. If the peak is well below one pixel, the wind
         * cannot change the picture at this orbit. */
        float bmin[3] = {1.0e30f, 1.0e30f, 1.0e30f};
        float bmax[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
        bool have_box = false;
        for (const Visual& visual : level.visuals)
        {
            if ((visual.type != 0 && visual.type != 2) || !visual.has_container || !visual.has_header)
                continue;
            for (int axis = 0; axis < 3; ++axis)
            {
                bmin[axis] = std::min(bmin[axis], visual.bb_min[axis]);
                bmax[axis] = std::max(bmax[axis], visual.bb_max[axis]);
            }
            have_box = true;
        }
        if (have_box)
        {
            float centre[3];
            float extent = 0.0f;
            for (int axis = 0; axis < 3; ++axis)
            {
                centre[axis] = (bmin[axis] + bmax[axis]) * 0.5f;
                extent = std::max(extent, bmax[axis] - bmin[axis]);
            }
            const float radius = extent * 0.45f;
            const float screen = ssa_screen_size(1280.0f, 720.0f, 60.0f, 0.75f);
            const float focal = 360.0f / std::tan(30.0f * 3.14159265358979f / 180.0f);
            std::printf("  wind on screen at 0.45 x orbit (720p, focal %.1f px):\n", double(focal));
            std::printf("  %8s %6s %10s %12s %10s %14s\n", "azimuth", "kept", "min D m", "max |shift|",
                "max px", "instances >=1px");
            const float degrees[] = {0.0f, 45.0f, 90.0f, 135.0f, 180.0f, 225.0f, 270.0f, 315.0f};
            for (float degree : degrees)
            {
                const float angle = degree * 3.14159265358979f / 180.0f;
                const float eye[3] = {centre[0] + std::cos(angle) * radius, centre[1] + radius * 0.45f,
                    centre[2] + std::sin(angle) * radius};
                unsigned kept = 0;
                unsigned over_one = 0;
                float min_distance = 1.0e30f;
                float kept_shift = 0.0f;
                float max_pixels = 0.0f;
                for (const Visual& visual : level.visuals)
                {
                    if ((visual.type != 7 && visual.type != 11) || !visual.has_treedef || !visual.has_container)
                        continue;
                    if (visual.vb_index >= geom.vertex_buffers.size())
                        continue;
                    const std::uint64_t key = (std::uint64_t(visual.vb_index) << 48) |
                        (std::uint64_t(visual.v_base) << 16) | std::uint64_t(visual.v_count);
                    const auto known = model_samples.find(key);
                    if (known == model_samples.end() || known->second.empty())
                        continue;
                    const float dx = eye[0] - visual.bs_center[0];
                    const float dy = eye[1] - visual.bs_center[1];
                    const float dz = eye[2] - visual.bs_center[2];
                    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (visual_too_small(visual.bs_radius, distance, screen, 3.5f) || distance > 2000.0f)
                        continue;
                    ++kept;
                    min_distance = std::min(min_distance, distance);
                    const float* const m = visual.tree_xform;
                    float instance_shift = 0.0f;
                    for (const Sample& sample : known->second)
                    {
                        const float placed_y = sample.position[0] * m[1] + sample.position[1] * m[5] +
                            sample.position[2] * m[9] + m[13];
                        const float shift = kAmplitude * std::fabs(placed_y - m[13]) * std::fabs(sample.frac);
                        instance_shift = std::max(instance_shift, shift);
                    }
                    kept_shift = std::max(kept_shift, instance_shift);
                    const float pixels = instance_shift * focal / distance;
                    max_pixels = std::max(max_pixels, pixels);
                    if (pixels >= 1.0f)
                        ++over_one;
                }
                std::printf("  %8.1f %6u %10.0f %12.3f %10.3f %14u\n", double(degree), kept,
                    double(min_distance), double(kept_shift), double(max_pixels), over_one);
            }
        }
        std::printf("  wind bound: %llu tree instances / %llu vertices, H %.3f..%.3f m, frac %.2f..%.2f, "
                    "|shift| max %.3f m, %llu vertices over 0.25 m\n",
            instances_measured, samples_measured, double(h_lo), double(h_hi), double(frac_lo), double(frac_hi),
            double(shift_hi), shift_over_quarter);
    }

    /* What the engine would submit at a camera distance: LOD windows for MT2 and
     * MT11, plus the engine's own "too small to draw" rule (r_ssaDISCARD, from
     * r__ssa_discard = 3.5: ssa = R / d^2 <= (3.5^2) / screen). MT7 has no LOD.
     * This is the budget the tree step and any later SSA pass are decided on. */
    struct DistanceCost
    {
        unsigned long long triangles[4] = {}; // MT0, MT2, MT7, MT11
        unsigned long long discarded_triangles = 0;
        unsigned visuals = 0;
        unsigned discarded_visuals = 0;
    };
    const auto cost_at = [&](float distance, bool use_discard) {
        DistanceCost cost;
        const float screen = 1280.0f * 720.0f * ((90.0f / 60.0f) * (90.0f / 60.0f)) * (0.0000001f + 0.75f);
        const float discard_threshold = (3.5f * 3.5f) / screen;
        for (const Visual& visual : level.visuals)
        {
            if (!visual.has_container || visual.i_count == 0)
                continue;
            int slot = -1;
            unsigned long long drawn = visual.i_count / 3;
            if (visual.type == 0)
                slot = 0;
            else if (visual.type == 2)
            {
                slot = 1;
                if (visual.has_swi && visual.swi_window_count != 0)
                {
                    const std::uint32_t index = swi_window_for_lod(visual.swi_window_count,
                        engine_lod(visual.bs_radius, distance));
                    drawn = level.swi_windows[visual.swi_first_window + index].num_tris;
                }
            }
            else if (visual.type == 7)
                slot = 2;
            else if (visual.type == 11)
            {
                slot = 3;
                if (visual.has_swi_id && visual.swi_id < geom.swis.size())
                {
                    const SwiItem& item = geom.swis[visual.swi_id];
                    if (item.window_count != 0)
                    {
                        const std::uint32_t index =
                            swi_window_for_lod(item.window_count, engine_lod(visual.bs_radius, distance));
                        drawn = geom.swi_windows[item.first_window + index].num_tris;
                    }
                }
            }
            if (slot < 0)
                continue;
            ++cost.visuals;
            const bool discard = use_discard &&
                visual.bs_radius / (distance * distance + 0.0000001f) <= discard_threshold;
            if (discard)
            {
                ++cost.discarded_visuals;
                cost.discarded_triangles += drawn;
                continue;
            }
            cost.triangles[slot] += drawn;
        }
        return cost;
    };

    std::printf("  engine pick at camera D (LOD + r__ssa_discard 3.5, 1280x720 FOV 60):\n");
    std::printf("  %7s %8s %8s %8s %8s %16s %10s %10s\n", "D m", "MT0", "MT2", "MT7", "MT11",
        "discarded v/tris", "frame", "vs 642224");
    for (float distance : distances)
    {
        const DistanceCost cost = cost_at(distance, true);
        unsigned long long frame = 0;
        for (unsigned long long triangles : cost.triangles)
            frame += triangles;
        std::printf("  %8.0f %8llu %8llu %8llu %8llu %8u/%-8llu %10llu %+10lld\n", double(distance),
            cost.triangles[0], cost.triangles[1], cost.triangles[2], cost.triangles[3],
            cost.discarded_visuals, cost.discarded_triangles, frame, (long long)frame - 642224);
    }
    std::printf("  note discarded is visuals/triangles the engine's SSA rule removes at that distance\n");

    /* Camera options. The demo's eye is
     *   R = factor * extent, eye = centre + (cos(a) * R, 0.45 * R, sin(a) * R)
     * (main(), the fixed orbit), and the distance that matters is per visual, not
     * nominal. This walks the real distance for a few factors at azimuth 0 and
     * reports what survives the engine's discard, what it costs in triangles, and
     * how many merged draws (type, vertex buffer, shader) it becomes - the draw
     * budget the tree step has to fit in. MT0/MT2 groups are already merged; tree
     * groups need their instances baked or transformed, which is the open question. */
    float draw_min[3] = {1.0e30f, 1.0e30f, 1.0e30f};
    float draw_max[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
    bool have_draw_bbox = false;
    for (const Visual& visual : level.visuals)
    {
        if (!visual.has_container || !visual.has_header)
            continue;
        if (visual.type != 0 && visual.type != 2)
            continue;
        for (int axis = 0; axis < 3; ++axis)
        {
            draw_min[axis] = std::min(draw_min[axis], visual.bb_min[axis]);
            draw_max[axis] = std::max(draw_max[axis], visual.bb_max[axis]);
        }
        have_draw_bbox = true;
    }

    if (have_draw_bbox)
    {
        float centre[3];
        float extent = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            centre[axis] = (draw_min[axis] + draw_max[axis]) * 0.5f;
            extent = std::max(extent, draw_max[axis] - draw_min[axis]);
        }
        std::printf("\ncamera options (real per-visual distances, engine LOD + r__ssa_discard 3.5):\n");
        std::printf("  %6s %8s %8s %8s %8s %8s %14s %6s %9s\n", "factor", "eye m", "MT0", "MT2", "MT7",
            "MT11", "kept 0/2/7/11", "draws", "frame");
        const float factors[] = {1.10f, 0.80f, 0.70f, 0.60f, 0.50f, 0.40f};
        for (float factor : factors)
        {
            const float radius = extent * factor;
            const float eye[3] = {centre[0] + radius, centre[1] + radius * 0.45f, centre[2]};
            const float eye_distance =
                std::sqrt(radius * radius + (radius * 0.45f) * (radius * 0.45f));
            const float screen = ssa_screen_size(1280.0f, 720.0f, 60.0f, 0.75f);

            unsigned long long triangles[4] = {}; // MT0, MT2, MT7, MT11
            unsigned kept_by_type[4] = {};
            std::set<std::uint64_t> groups;
            for (const Visual& visual : level.visuals)
            {
                if (!visual.has_container || visual.i_count == 0)
                    continue;
                int slot = -1;
                unsigned long long drawn = visual.i_count / 3;
                if (visual.type == 0)
                    slot = 0;
                else if (visual.type == 2)
                {
                    slot = 1;
                    if (visual.has_swi && visual.swi_window_count != 0)
                    {
                        const float dx = eye[0] - visual.bs_center[0];
                        const float dy = eye[1] - visual.bs_center[1];
                        const float dz = eye[2] - visual.bs_center[2];
                        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                        const std::uint32_t index = swi_window_for_lod(visual.swi_window_count,
                            visual_lod(visual.bs_radius, distance, 1280.0f, 720.0f, 60.0f, 0.75f));
                        drawn = level.swi_windows[visual.swi_first_window + index].num_tris;
                    }
                }
                else if (visual.type == 7)
                    slot = 2;
                else if (visual.type == 11)
                {
                    slot = 3;
                    if (visual.has_swi_id && visual.swi_id < geom.swis.size())
                    {
                        const SwiItem& item = geom.swis[visual.swi_id];
                        if (item.window_count != 0)
                        {
                            const float dx = eye[0] - visual.bs_center[0];
                            const float dy = eye[1] - visual.bs_center[1];
                            const float dz = eye[2] - visual.bs_center[2];
                            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                            const std::uint32_t index = swi_window_for_lod(item.window_count,
                                visual_lod(visual.bs_radius, distance, 1280.0f, 720.0f, 60.0f, 0.75f));
                            drawn = geom.swi_windows[item.first_window + index].num_tris;
                        }
                    }
                }
                if (slot < 0)
                    continue;

                const float dx = eye[0] - visual.bs_center[0];
                const float dy = eye[1] - visual.bs_center[1];
                const float dz = eye[2] - visual.bs_center[2];
                if (visual_too_small(visual.bs_radius, std::sqrt(dx * dx + dy * dy + dz * dz), screen, 3.5f))
                    continue;
                ++kept_by_type[slot];
                triangles[slot] += drawn;
                groups.insert((std::uint64_t(visual.type) << 48) | (std::uint64_t(visual.vb_index) << 24) |
                    std::uint64_t(visual.shader_id));
            }
            unsigned long long frame = 0;
            for (unsigned long long count : triangles)
                frame += count;
            std::printf("  %6.2f %8.0f %8llu %8llu %8llu %8llu %3u/%3u/%4u/%4u %6zu %9llu\n", double(factor),
                double(eye_distance), triangles[0], triangles[1], triangles[2], triangles[3],
                kept_by_type[0], kept_by_type[1], kept_by_type[2], kept_by_type[3], groups.size(), frame);
        }
        std::printf("  note eye m is the camera's distance from the level centre (factor 1.10 = today's shot)\n");
    }

    /* MT11 LOD at the actual demo orbit. The demo uploads only the coarsest
     * window and draws it for every MT11 instance; this walks 8 azimuths at the
     * real 0.45 x factor and asks the same curve the demo calls (engine_lod ->
     * swi_window_for_lod) what it would pick per instance, after the same SSA
     * discard and the 2,000 m tree cap. If every pick is the last window, a
     * multi-window upload cannot change the picture or the triangle cost. */
    if (have_draw_bbox)
    {
        float centre[3];
        float extent = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            centre[axis] = (draw_min[axis] + draw_max[axis]) * 0.5f;
            extent = std::max(extent, draw_max[axis] - draw_min[axis]);
        }
        const float radius = extent * 0.45f; // demo kOrbitFactor
        const float screen = ssa_screen_size(1280.0f, 720.0f, 60.0f, 0.75f);

        unsigned min_windows = 0;
        unsigned max_windows = 0;
        for (const Visual& visual : level.visuals)
        {
            if (visual.type != 11 || !visual.has_swi_id || visual.swi_id >= geom.swis.size())
                continue;
            const SwiItem& item = geom.swis[visual.swi_id];
            if (min_windows == 0 || item.window_count < min_windows)
                min_windows = item.window_count;
            max_windows = std::max(max_windows, item.window_count);
        }

        std::printf("\nMT11 LOD at the demo orbit (factor 0.45, engine GLOD + r__ssa_discard 3.5"
                    " + 2000 m tree cap, %u..%u windows per model):\n",
            min_windows, max_windows);
        std::printf("  %8s %6s %11s %11s %8s %14s  %s\n", "azimuth", "kept", "tri(pick)", "tri(coarse)",
            "delta", "at coarsest", "picked window index histogram");
        const float degrees[] = {0.0f, 45.0f, 90.0f, 135.0f, 180.0f, 225.0f, 270.0f, 315.0f};
        for (float degree : degrees)
        {
            const float angle = degree * 3.14159265358979f / 180.0f;
            const float eye[3] = {centre[0] + std::cos(angle) * radius, centre[1] + radius * 0.45f,
                centre[2] + std::sin(angle) * radius};
            unsigned kept = 0;
            unsigned at_coarsest = 0;
            unsigned long long tri_pick = 0;
            unsigned long long tri_coarse = 0;
            std::map<std::uint32_t, unsigned> histogram;
            for (const Visual& visual : level.visuals)
            {
                if (visual.type != 11 || !visual.has_container || visual.i_count == 0)
                    continue;
                if (!visual.has_swi_id || visual.swi_id >= geom.swis.size())
                    continue;
                const SwiItem& item = geom.swis[visual.swi_id];
                if (item.window_count == 0 ||
                    item.first_window + item.window_count > geom.swi_windows.size())
                    continue;

                const float dx = eye[0] - visual.bs_center[0];
                const float dy = eye[1] - visual.bs_center[1];
                const float dz = eye[2] - visual.bs_center[2];
                const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (visual_too_small(visual.bs_radius, distance, screen, 3.5f) || distance > 2000.0f)
                    continue;

                ++kept;
                const std::uint32_t index =
                    swi_window_for_lod(item.window_count, engine_lod(visual.bs_radius, distance));
                tri_pick += geom.swi_windows[item.first_window + index].num_tris;
                tri_coarse +=
                    geom.swi_windows[item.first_window + item.window_count - 1].num_tris;
                if (index + 1 == item.window_count)
                    ++at_coarsest;
                ++histogram[index];
            }
            std::string used;
            for (const auto& entry : histogram)
            {
                char piece[32];
                std::snprintf(piece, sizeof(piece), "%s%u:%u", used.empty() ? "" : ", ",
                    entry.first, entry.second);
                used += piece;
            }
            std::printf("  %8.1f %6u %11llu %11llu %+8lld %8u/%-5u  %s\n", double(degree), kept,
                tri_pick, tri_coarse, (long long)tri_pick - (long long)tri_coarse, at_coarsest, kept,
                used.c_str());
        }
        std::printf("  note tri(pick) is what a per-instance window pick would submit; tri(coarse) is"
                    " today's fixed last window\n");
    }

    /* Close-zoom draw budget (docs/ps3/log/2026-10.md steps 23-24 measured
     * frustum culling at the 1.10 x orbit, where the whole level fits in the
     * view; the docs/ps3/log/2026-12.md step-59 pad camera can zoom to 0.08 x
     * extent, inside the level). The model below
     * mirrors the demo's draw path closely enough to match its hardware log:
     * at 0.08 x extent, height 0.38, azimuth -18.5 the step-59 log reported
     * 4,695 draws / 2,191,480 triangles, within ~1 % of this model's
     * 4,670 / 2,185,312 (the log's camera state is rounded and sampled at
     * report time). The frustum test is the shared sphere test
     * (ps3geom::frustum_sphere_outside); a bbox test was measured to save at
     * most a few visuals over the sphere test at close zoom. */
    if (have_draw_bbox)
    {
        float centre[3];
        float extent = 0.0f;
        for (int axis = 0; axis < 3; ++axis)
        {
            centre[axis] = (draw_min[axis] + draw_max[axis]) * 0.5f;
            extent = std::max(extent, draw_max[axis] - draw_min[axis]);
        }
        const std::vector<DemoGroup> groups = build_demo_groups(level, geom);
        struct BudgetCamera
        {
            const char* label;
            float angle_degrees;
            float factor;
            float height;
        };
        const BudgetCamera cameras[] = {
            {"orbit 0.45 az 0 h 0.45", 0.0f, 0.45f, 0.45f},
            {"orbit 1.10 az 0 h 0.45", 0.0f, 1.10f, 0.45f},
            {"zoom 0.08 az -18.5 h 0.38", -18.5f, 0.08f, 0.38f},
            {"zoom 0.08 az 0 h 0.08", 0.0f, 0.08f, 0.08f},
            {"zoom 0.08 az 90 h 0.08", 90.0f, 0.08f, 0.08f},
            {"zoom 0.08 az 180 h 0.08", 180.0f, 0.08f, 0.08f},
            {"zoom 0.08 az 270 h 0.08", 270.0f, 0.08f, 0.08f},
        };
        std::printf("\nclose-zoom draw budget (demo path model, 1280x720 FOV 60, sphere frustum):\n");
        std::printf("  %-27s %7s %7s %10s %7s %7s %6s %6s %6s %7s %7s\n", "camera", "frustum", "draws",
            "tris", "MT0run", "MT0tr", "MT2", "trees", "ssa", "cut", "tr-draws");
        for (const BudgetCamera& camera : cameras)
        {
            for (int use_frustum = 0; use_frustum < 2; ++use_frustum)
            {
                const DemoBudget budget = demo_budget(level, geom, groups, centre, extent,
                    camera.angle_degrees, camera.factor, camera.height, use_frustum != 0);
                std::printf("  %-27s %7s %7llu %10llu %7llu %7llu %6llu %6llu %6llu %7llu %7llu\n",
                    camera.label, use_frustum != 0 ? "sphere" : "off", budget.draws, budget.triangles,
                    budget.mt0_opaque_draws, budget.mt0_transparent_draws, budget.mt2_draws,
                    budget.tree_draws, budget.ssa_discarded, budget.frustum_culled,
                    budget.transparent_draws);
            }
        }
        std::printf("  note draws include the sky; MT0run = opaque coalesced runs, MT0tr = transparent MT0\n");
        std::printf("  note ssa = visuals/ranges discarded by r__ssa_discard 3.5, cut = frustum culls (not SSA)\n");
    }

    std::printf("level-verify: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures != 0 ? 1 : 0;
}
