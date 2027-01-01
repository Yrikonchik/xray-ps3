#include "rsx_level.h"

#include "endian_swap.h"
#include "vertex_repack.h"

#include <rsx/mm.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <utility>

namespace ps3render
{
namespace
{
bool fail(std::string* error, const std::string& reason)
{
    if (error != nullptr)
        *error = reason;
    return false;
}

struct Group
{
    u32 vb_index = 0;
    u16 shader_id = 0;
    u32 sector = ps3geom::kNoSectorVisual;
    u8 type = 0;
    u32 index_count = 0;
    u32 cursor = 0;
    float bb_min[3] = {};
    float bb_max[3] = {};
    bool has_bounds = false;
    bool has_lod_windows = false;
    u32 swi_first_window = 0;
    u32 swi_window_count = 0;
    std::vector<LevelRange> ranges;
    std::vector<u16> indices;
};

struct PendingDraw
{
    u32 ib_index = 0;
    u32 i_base = 0;
    u32 i_count = 0;
    u32 v_base = 0;
    u32 v_count = 0;
    std::size_t group = 0;
    bool make_range = false;
    float sphere_center[3] = {};
    float sphere_radius = 0.0f;
};
} // namespace

bool upload_level_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, LevelMesh& out, std::string* error,
    const ps3geom::SectorScene* scene)
{
    out = {};
    if (error != nullptr)
        error->clear();

    if (geometry.vertex_buffers.empty() || geometry.index_buffers.empty())
        return fail(error, "geometry has no vertex/index buffers");

    std::size_t staging_size = 0;
    for (const ps3geom::VertexBuffer& buffer : geometry.vertex_buffers)
        staging_size = std::max(staging_size, buffer.data_size);
    for (const ps3geom::IndexBuffer& buffer : geometry.index_buffers)
        staging_size = std::max(staging_size, buffer.data_size);
    if (staging_size == 0)
        return fail(error, "geometry buffers are empty");

    std::vector<std::uint8_t> staging(staging_size);
    LevelMesh result;
    result.vertex_buffers.resize(geometry.vertex_buffers.size());
    result.source_index_buffers = static_cast<u32>(geometry.index_buffers.size());
    result.source_draws = 0;

    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::VertexBuffer& buffer = geometry.vertex_buffers[i];
        if (buffer.stride == 0 || buffer.vertex_count == 0 ||
            buffer.data_size != std::size_t(buffer.stride) * buffer.vertex_count)
            return fail(error, "invalid vertex buffer shape");

        if (!source.read(buffer.data_offset, staging.data(), buffer.data_size))
            return fail(error, "vertex buffer is unreadable");
        if (!ps3geom::swap_vertex_payload(staging.data(), buffer.vertex_count, buffer.stride,
                buffer.decl, 0))
            return fail(error, "vertex buffer declaration does not convert");

        std::vector<ps3geom::FloatVertex> float_vertices;
        std::string repack_error;
        if (!ps3geom::repack_vertices(staging.data(), buffer.data_size, buffer, float_vertices,
                repack_error))
            return fail(error, "vertex buffer does not repack: " + repack_error);

        const std::size_t bytes = float_vertices.size() * ps3geom::kFloatVertexStride;
        if (bytes == 0 || bytes > 0xffffffffu)
            return fail(error, "vertex buffer size out of range");
        void* memory = rsxMemalign(128, static_cast<u32>(bytes));
        if (memory == nullptr)
            return fail(error, "out of RSX memory for a vertex buffer");
        std::memcpy(memory, float_vertices.data(), bytes);

        LevelBuffer& target = result.vertex_buffers[i];
        target.size = static_cast<u32>(bytes);
        if (rsxAddressToOffset(memory, &target.offset) != 0)
            return fail(error, "rsxAddressToOffset failed for a vertex buffer");
        result.total_vertices += buffer.vertex_count;
    }

    // Collect the MT0/MT2 visuals into (vertex buffer, shader) groups. The
    // merged index buffers store v_base-rebased indices, so one draw can cover
    // every visual in a group and the vertex attribute base stays at the start
    // of the vertex buffer instead of changing per visual.
    std::map<std::tuple<u32, u16, u32>, std::size_t> group_lookup;
    std::vector<Group> groups;
    std::vector<PendingDraw> pending;
    for (std::size_t visual_index = 0; visual_index < level.visuals.size(); ++visual_index)
    {
        const ps3geom::Visual& visual = level.visuals[visual_index];
        if (!visual.has_container || (visual.type != 0 && visual.type != 2))
            continue;
        if (visual.vb_index >= geometry.vertex_buffers.size() ||
            visual.ib_index >= geometry.index_buffers.size() ||
            visual.v_count == 0 || visual.i_count == 0 || (visual.i_count % 3) != 0)
        {
            ++result.skipped_draws;
            continue;
        }
        const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[visual.vb_index];
        const ps3geom::IndexBuffer& ib = geometry.index_buffers[visual.ib_index];
        if (std::uint64_t(visual.v_base) + visual.v_count > vb.vertex_count ||
            std::uint64_t(visual.i_base) + visual.i_count > ib.index_count)
        {
            ++result.skipped_draws;
            continue;
        }

        u32 sector = ps3geom::kNoSectorVisual;
        if (scene != nullptr && visual_index < scene->visual_sector.size())
            sector = scene->visual_sector[visual_index];
        if (scene != nullptr && sector == ps3geom::kNoSectorVisual)
            ++result.unmapped_source_visuals;

        std::size_t group_index = 0;
        const bool progressive = visual.type == 2;
        if (progressive)
        {
            // A progressive visual's LOD window is a sub-range of its own
            // index list, so each MT2 visual needs its own draw.
            group_index = groups.size();
            Group group;
            group.vb_index = visual.vb_index;
            group.shader_id = visual.shader_id;
            group.sector = sector;
            group.type = visual.type;
            if (visual.has_swi && visual.swi_window_count > 0)
            {
                group.has_lod_windows = true;
                group.swi_first_window = visual.swi_first_window;
                group.swi_window_count = visual.swi_window_count;
            }
            groups.push_back(group);
        }
        else
        {
            const std::tuple<u32, u16, u32> key(visual.vb_index, visual.shader_id, sector);
            auto found = group_lookup.find(key);
            if (found == group_lookup.end())
            {
                group_index = groups.size();
                group_lookup.emplace(key, group_index);
                Group group;
                group.vb_index = visual.vb_index;
                group.shader_id = visual.shader_id;
                group.sector = sector;
                group.type = visual.type;
                groups.push_back(group);
            }
            else
            {
                group_index = found->second;
            }
        }

        Group& group = groups[group_index];
        group.index_count += visual.i_count;
        if (!group.has_bounds)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                group.bb_min[axis] = visual.bb_min[axis];
                group.bb_max[axis] = visual.bb_max[axis];
            }
            group.has_bounds = true;
        }
        else
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                group.bb_min[axis] = std::min(group.bb_min[axis], visual.bb_min[axis]);
                group.bb_max[axis] = std::max(group.bb_max[axis], visual.bb_max[axis]);
            }
        }

        PendingDraw draw;
        draw.ib_index = visual.ib_index;
        draw.i_base = visual.i_base;
        draw.i_count = visual.i_count;
        draw.v_base = visual.v_base;
        draw.v_count = visual.v_count;
        draw.group = group_index;
        draw.make_range = !progressive;
        if (!progressive)
        {
            if (visual.bs_radius > 0.0f)
            {
                for (int axis = 0; axis < 3; ++axis)
                    draw.sphere_center[axis] = visual.bs_center[axis];
                draw.sphere_radius = visual.bs_radius;
            }
            else
            {
                float radius_sq = 0.0f;
                for (int axis = 0; axis < 3; ++axis)
                {
                    draw.sphere_center[axis] = (visual.bb_min[axis] + visual.bb_max[axis]) * 0.5f;
                    const float half = (visual.bb_max[axis] - visual.bb_min[axis]) * 0.5f;
                    radius_sq += half * half;
                }
                draw.sphere_radius = std::sqrt(radius_sq);
            }
        }
        pending.push_back(draw);
        ++result.source_draws;
        result.total_triangles += visual.i_count / 3;
    }

    if (groups.empty())
        return fail(error, "geometry has no drawable MT0/MT2 visuals");

    for (Group& group : groups)
    {
        if (group.index_count > 0xffffffffu / 2)
            return fail(error, "merged index buffer size out of range");
        group.indices.resize(group.index_count);
        group.cursor = 0;
    }

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& buffer = geometry.index_buffers[i];
        if (buffer.index_count == 0 || buffer.data_size != std::size_t(buffer.index_count) * 2)
            return fail(error, "invalid index buffer shape");

        if (!source.read(buffer.data_offset, staging.data(), buffer.data_size))
            return fail(error, "index buffer is unreadable");
        ps3geom::swap_index_payload(staging.data(), buffer.index_count);
        const u16* const indices = reinterpret_cast<const u16*>(staging.data());

        for (const PendingDraw& draw : pending)
        {
            if (draw.ib_index != i)
                continue;
            Group& group = groups[draw.group];
            if (group.cursor + draw.i_count > group.index_count)
                return fail(error, "merged index buffer overflow");
            if (draw.make_range)
            {
                LevelRange range;
                range.dst_index = group.cursor;
                range.index_count = draw.i_count;
                for (int axis = 0; axis < 3; ++axis)
                    range.sphere_center[axis] = draw.sphere_center[axis];
                range.sphere_radius = draw.sphere_radius;
                group.ranges.push_back(range);
            }
            const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[group.vb_index];
            for (u32 j = 0; j < draw.i_count; ++j)
            {
                const u32 value = indices[draw.i_base + j];
                if (value >= draw.v_count)
                    return fail(error, "visual index is outside its vertex container");
                const u32 rebased = value + draw.v_base;
                if (rebased >= vb.vertex_count || rebased > 0xffffu)
                    return fail(error, "rebased index is outside the vertex buffer");
                group.indices[group.cursor++] = static_cast<u16>(rebased);
            }
        }
    }

    result.index_buffers.resize(groups.size());
    result.draws.reserve(groups.size());
    for (std::size_t i = 0; i < groups.size(); ++i)
    {
        Group& group = groups[i];
        if (group.cursor != group.index_count)
            return fail(error, "merged index buffer is incomplete");
        const std::size_t bytes = std::size_t(group.index_count) * sizeof(u16);
        if (bytes == 0 || bytes > 0xffffffffu)
            return fail(error, "merged index buffer size out of range");
        void* memory = rsxMemalign(128, static_cast<u32>(bytes));
        if (memory == nullptr)
            return fail(error, "out of RSX memory for a merged index buffer");
        std::memcpy(memory, group.indices.data(), bytes);
        // Release the CPU-side merged copy as soon as the group is uploaded.
        std::vector<u16>().swap(group.indices);

        LevelBuffer& target = result.index_buffers[i];
        target.size = static_cast<u32>(bytes);
        if (rsxAddressToOffset(memory, &target.offset) != 0)
            return fail(error, "rsxAddressToOffset failed for a merged index buffer");
        result.total_indices += group.index_count;

        LevelDraw draw;
        draw.vertex_offset = result.vertex_buffers[group.vb_index].offset;
        draw.vertex_count = geometry.vertex_buffers[group.vb_index].vertex_count;
        draw.vertex_stride = ps3geom::kFloatVertexStride;
        draw.index_offset = target.offset;
        draw.index_count = group.index_count;
        draw.shader_id = group.shader_id;
        draw.type = group.type;
        draw.sector = group.sector;
        draw.has_lod_windows = group.has_lod_windows;
        draw.swi_first_window = group.swi_first_window;
        draw.swi_window_count = group.swi_window_count;
        draw.first_range = static_cast<u32>(result.ranges.size());
        draw.range_count = static_cast<u32>(group.ranges.size());
        result.ranges.insert(result.ranges.end(), group.ranges.begin(), group.ranges.end());
        if (group.has_bounds)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                draw.bb_min[axis] = group.bb_min[axis];
                draw.bb_max[axis] = group.bb_max[axis];
                draw.sphere_center[axis] = (group.bb_min[axis] + group.bb_max[axis]) * 0.5f;
            }
            float radius_sq = 0.0f;
            for (int axis = 0; axis < 3; ++axis)
            {
                const float half = (group.bb_max[axis] - group.bb_min[axis]) * 0.5f;
                radius_sq += half * half;
            }
            draw.sphere_radius = std::sqrt(radius_sq);
        }
        result.draws.push_back(draw);
    }
    std::sort(result.draws.begin(), result.draws.end(),
        [](const LevelDraw& a, const LevelDraw& b) {
            if (a.sector != b.sector)
                return a.sector < b.sector;
            if (a.shader_id != b.shader_id)
                return a.shader_id < b.shader_id;
            return a.vertex_offset < b.vertex_offset;
        });

    result.swi_windows = level.swi_windows;
    out = std::move(result);
    return true;
}
} // namespace ps3render
