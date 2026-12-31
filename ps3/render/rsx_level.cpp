#include "rsx_level.h"

#include "endian_swap.h"
#include "vertex_repack.h"

#include <rsx/mm.h>

#include <algorithm>
#include <cstring>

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
} // namespace

bool upload_level_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, LevelMesh& out, std::string* error)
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
    result.index_buffers.resize(geometry.index_buffers.size());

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

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& buffer = geometry.index_buffers[i];
        if (buffer.index_count == 0 || buffer.data_size != std::size_t(buffer.index_count) * 2)
            return fail(error, "invalid index buffer shape");

        if (!source.read(buffer.data_offset, staging.data(), buffer.data_size))
            return fail(error, "index buffer is unreadable");
        ps3geom::swap_index_payload(staging.data(), buffer.index_count);

        void* memory = rsxMemalign(128, static_cast<u32>(buffer.data_size));
        if (memory == nullptr)
            return fail(error, "out of RSX memory for an index buffer");
        std::memcpy(memory, staging.data(), buffer.data_size);

        LevelBuffer& target = result.index_buffers[i];
        target.size = static_cast<u32>(buffer.data_size);
        if (rsxAddressToOffset(memory, &target.offset) != 0)
            return fail(error, "rsxAddressToOffset failed for an index buffer");
        result.total_indices += buffer.index_count;
    }

    for (const ps3geom::Visual& visual : level.visuals)
    {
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

        LevelDraw draw;
        draw.vertex_offset = result.vertex_buffers[visual.vb_index].offset +
            visual.v_base * ps3geom::kFloatVertexStride;
        draw.vertex_count = visual.v_count;
        draw.vertex_stride = ps3geom::kFloatVertexStride;
        draw.index_offset = result.index_buffers[visual.ib_index].offset + visual.i_base * 2;
        draw.index_count = visual.i_count;
        draw.shader_id = visual.shader_id;
        draw.type = visual.type;
        std::memcpy(draw.sphere_center, visual.bs_center, sizeof(draw.sphere_center));
        draw.sphere_radius = visual.bs_radius;
        result.total_triangles += visual.i_count / 3;
        result.draws.push_back(draw);
    }

    if (result.draws.empty())
        return fail(error, "geometry has no drawable MT0/MT2 visuals");

    out = std::move(result);
    return true;
}
} // namespace ps3render
