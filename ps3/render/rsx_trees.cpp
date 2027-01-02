#include "rsx_trees.h"

#include "endian_swap.h"
#include "level_material.h"
#include "vertex_repack.h"

#include <rsx/rsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

extern "C"
{
    extern const std::uint8_t tree_vpo[];
    extern const std::uint8_t tree_fpo[];
    extern const std::uint8_t tree_dt_vpo[];
    extern const std::uint8_t tree_dt_fpo[];
    extern const std::uint8_t tree_wind_vpo[];
    extern const std::uint8_t tree_dt_wind_vpo[];
    extern const std::uint8_t tree_baked_vpo[];
}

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

const u32 kTextureRemap =
    (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
    (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
    (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
    (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
    (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
    (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
    (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
    (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT);

bool same_texture(const Texture2D& a, const Texture2D& b)
{
    return a.offset == b.offset && a.pitch == b.pitch && a.width == b.width &&
        a.height == b.height && a.mip_count == b.mip_count && a.max_lod == b.max_lod &&
        a.gcm_format == b.gcm_format && a.cubemap == b.cubemap;
}

struct TreeModel
{
    u32 vb_index = 0;
    u32 v_base = 0;
    u32 v_count = 0;
    u32 ib_index = 0;
    u32 i_base = 0;
    u32 index_count = 0; // full model range uploaded for dynamic LOD
    u32 bake_offset = 0; // coarsest window offset for the static bake
    u32 bake_count = 0;  // coarsest window index count for the static bake
    bool has_lod_windows = false;
    u32 swi_first_window = 0;
    u32 swi_window_count = 0;
    u32 dst_vertex = 0;
    u32 dst_index = 0;
};

void mat4_multiply(const float a[16], const float b[16], float out[16])
{
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a[row * 4 + k] * b[k * 4 + column];
            out[row * 4 + column] = sum;
        }
    }
}

std::uint32_t tree_morton_key(float x, float z, float min_x, float max_x, float min_z,
    float max_z)
{
    const auto quantize = [](float value, float lo, float hi) {
        if (!(hi > lo))
            return 0u;
        float t = (value - lo) / (hi - lo);
        if (!(t > 0.0f))
            t = 0.0f;
        if (t > 1.0f)
            t = 1.0f;
        return std::uint32_t(t * 1023.0f + 0.5f);
    };
    const std::uint32_t qx = quantize(x, min_x, max_x);
    const std::uint32_t qz = quantize(z, min_z, max_z);
    std::uint32_t key = 0;
    for (int bit = 0; bit < 10; ++bit)
    {
        key |= ((qx >> bit) & 1u) << (2 * bit);
        key |= ((qz >> bit) & 1u) << (2 * bit + 1);
    }
    return key;
}

/* Bakes one tree model vertex to world space and computes the same R1 flora
 * lighting colour the instanced tree vertex program produces. */
void bake_tree_vertex(const ps3geom::TreeVertex& v, const float raw_xform[16],
    const float raw_scale[5], const float raw_bias[5], const TreeBakeSettings& settings,
    BakedTreeVertex& out)
{
    const float* const m = raw_xform;
    for (int axis = 0; axis < 3; ++axis)
    {
        out.position[axis] = v.position[0] * m[0 + axis] + v.position[1] * m[4 + axis] +
            v.position[2] * m[8 + axis] + m[12 + axis];
    }
    out.uv[0] = v.uv[0];
    out.uv[1] = v.uv[1];

    float normal[3];
    for (int axis = 0; axis < 3; ++axis)
    {
        normal[axis] = v.normal[0] * m[0 + axis] + v.normal[1] * m[4 + axis] +
            v.normal[2] * m[8 + axis];
    }
    const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] +
        normal[2] * normal[2]);
    if (length > 1.0e-8f)
    {
        normal[0] /= length;
        normal[1] /= length;
        normal[2] /= length;
    }

    constexpr float kHalfSbc = 1.5f * 0.5f;
    float c_scale[4] = {};
    float c_bias[4] = {};
    float c_sun[2] = {};
    for (int i = 0; i < 3; ++i)
    {
        c_scale[i] = kHalfSbc * raw_scale[i];
        c_bias[i] = kHalfSbc * raw_bias[i] + settings.ambient[i];
    }
    c_scale[3] = kHalfSbc * raw_scale[3];
    c_bias[3] = kHalfSbc * raw_bias[3];
    c_sun[0] = kHalfSbc * raw_scale[4];
    c_sun[1] = kHalfSbc * raw_bias[4];

    const float l_base = v.hemi;
    const float unpack_w = c_scale[3] * l_base + c_bias[3];
    const float sun_dot = normal[0] * -settings.sun_dir[0] + normal[1] * -settings.sun_dir[1] +
        normal[2] * -settings.sun_dir[2];
    const float sun_term = 0.25f + 0.75f * sun_dot;
    const float sun_scale = l_base * c_sun[0] + c_sun[1];
    for (int axis = 0; axis < 3; ++axis)
    {
        const float l_unpack = c_scale[axis] * l_base + c_bias[axis];
        const float l_hemi = settings.hemi[axis] * unpack_w;
        const float l_sun = settings.sun[axis] * sun_term * sun_scale;
        out.color[axis] = l_unpack + l_hemi + l_sun + settings.ambient[axis];
    }
}
} // namespace

bool upload_tree_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, TreeMesh& out, std::string* error,
    const ps3geom::SectorScene* scene, const TreeBakeSettings* bake)
{
    out = {};
    if (error != nullptr)
        error->clear();
    out.swi_windows = geometry.swi_windows;

    struct PendingDraw
    {
        std::size_t model = 0;
        u16 shader_id = 0;
        u32 sector = ps3geom::kNoSectorVisual;
        bool alpha_test = false;
        float model_matrix[16] = {};
        float raw_xform[16] = {};
        float raw_scale[5] = {};
        float raw_bias[5] = {};
        float sphere_center[3] = {};
        float sphere_radius = 0.0f;
    };

    std::vector<TreeModel> models;
    std::vector<PendingDraw> pending;
    std::map<std::tuple<u32, u32, u32, u32, u32>, std::size_t> model_lookup;
    u32 total_vertices = 0;
    u32 total_indices = 0;

    for (std::size_t visual_index = 0; visual_index < level.visuals.size(); ++visual_index)
    {
        const ps3geom::Visual& visual = level.visuals[visual_index];
        if (visual.type != 7 && visual.type != 11)
            continue;
        if (!visual.has_container || !visual.has_treedef || visual.v_count == 0 ||
            visual.i_count == 0)
            continue;
        if (visual.vb_index >= geometry.vertex_buffers.size() ||
            visual.ib_index >= geometry.index_buffers.size())
        {
            ++out.skipped;
            continue;
        }
        const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[visual.vb_index];
        const ps3geom::IndexBuffer& ib = geometry.index_buffers[visual.ib_index];
        if (std::uint64_t(visual.v_base) + visual.v_count > vb.vertex_count ||
            std::uint64_t(visual.i_base) + visual.i_count > ib.index_count ||
            visual.v_count > 0x10000u)
        {
            ++out.skipped;
            continue;
        }

        const u32 range_count = visual.i_count;
        bool has_lod_windows = false;
        u32 swi_first_window = 0;
        u32 swi_window_count = 0;
        u32 bake_offset = 0;
        u32 bake_count = range_count;
        if (visual.type == 11)
        {
            if (!visual.has_swi_id || visual.swi_id >= geometry.swis.size())
            {
                ++out.skipped;
                continue;
            }
            const ps3geom::SwiItem& item = geometry.swis[visual.swi_id];
            if (item.window_count == 0 ||
                item.first_window + item.window_count > geometry.swi_windows.size())
            {
                ++out.skipped;
                continue;
            }
            const ps3geom::SwiWindow& coarse =
                geometry.swi_windows[item.first_window + item.window_count - 1];
            bake_offset = coarse.offset;
            bake_count = static_cast<u32>(coarse.num_tris) * 3;
            if (bake_count == 0 ||
                std::uint64_t(bake_offset) + bake_count > visual.i_count)
            {
                ++out.skipped;
                continue;
            }
            has_lod_windows = true;
            swi_first_window = item.first_window;
            swi_window_count = item.window_count;
        }
        if ((range_count % 3) != 0)
        {
            ++out.skipped;
            continue;
        }

        const u32 absolute_i_base = visual.i_base;
        const std::tuple<u32, u32, u32, u32, u32> key(visual.vb_index, visual.v_base,
            visual.ib_index, absolute_i_base, range_count);
        std::size_t model_index = 0;
        auto found = model_lookup.find(key);
        if (found == model_lookup.end())
        {
            model_index = models.size();
            TreeModel model;
            model.vb_index = visual.vb_index;
            model.v_base = visual.v_base;
            model.v_count = visual.v_count;
            model.ib_index = visual.ib_index;
            model.i_base = absolute_i_base;
            model.index_count = range_count;
            model.bake_offset = bake_offset;
            model.bake_count = bake_count;
            model.has_lod_windows = has_lod_windows;
            model.swi_first_window = swi_first_window;
            model.swi_window_count = swi_window_count;
            model.dst_vertex = total_vertices;
            model.dst_index = total_indices;
            if (std::uint64_t(total_vertices) + visual.v_count > 0xffffffffu ||
                std::uint64_t(total_indices) + range_count > 0xffffffffu)
                return fail(error, "tree model buffers exceed 32-bit offsets");
            total_vertices += visual.v_count;
            total_indices += range_count;
            if (has_lod_windows)
                ++out.lod_models;
            model_lookup.emplace(key, model_index);
            models.push_back(model);
        }
        else
        {
            model_index = found->second;
            if (models[model_index].v_count != visual.v_count)
            {
                ++out.skipped;
                continue;
            }
        }

        PendingDraw draw;
        draw.model = model_index;
        draw.shader_id = visual.shader_id;
        if (scene != nullptr && visual_index < scene->visual_sector.size())
            draw.sector = scene->visual_sector[visual_index];
        if (visual.shader_id < level.shaders.size())
            draw.alpha_test = classify_level_material(level.shaders[visual.shader_id]).alpha_test;
        for (int i = 0; i < 16; ++i)
            draw.raw_xform[i] = visual.tree_xform[i];
        ps3geom::tree_model_matrix(visual.tree_xform, draw.model_matrix);
        for (int i = 0; i < 5; ++i)
        {
            draw.raw_scale[i] = visual.tree_scale[i];
            draw.raw_bias[i] = visual.tree_bias[i];
        }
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
        pending.push_back(draw);
    }

    out.models = static_cast<u32>(models.size());
    out.draws.reserve(pending.size());
    if (models.empty())
        return true;

    const std::size_t vertex_bytes = std::size_t(total_vertices) * ps3geom::kTreeVertexStride;
    const std::size_t index_bytes = std::size_t(total_indices) * sizeof(u16);
    if (vertex_bytes == 0 || vertex_bytes > 0xffffffffu || index_bytes == 0 ||
        index_bytes > 0xffffffffu)
        return fail(error, "tree buffers are empty or exceed 32-bit offsets");

    std::vector<std::uint8_t> vertex_cpu(vertex_bytes);
    std::vector<u16> index_cpu(total_indices);

    std::size_t staging_size = 0;
    for (const ps3geom::VertexBuffer& buffer : geometry.vertex_buffers)
        staging_size = std::max(staging_size, buffer.data_size);
    for (const ps3geom::IndexBuffer& buffer : geometry.index_buffers)
        staging_size = std::max(staging_size, buffer.data_size);
    std::vector<std::uint8_t> staging(staging_size);

    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        bool needed = false;
        for (const TreeModel& model : models)
            if (model.vb_index == i)
                needed = true;
        if (!needed)
            continue;
        const ps3geom::VertexBuffer& buffer = geometry.vertex_buffers[i];
        if (buffer.data_size == 0 || buffer.data_size > staging.size())
            return fail(error, "tree vertex buffer is unreadable");
        if (!source.read(buffer.data_offset, staging.data(), buffer.data_size))
            return fail(error, "tree vertex buffer is unreadable");
        if (!ps3geom::swap_vertex_payload(staging.data(), buffer.vertex_count, buffer.stride,
                buffer.decl, 0))
            return fail(error, "tree vertex buffer declaration does not convert");
        for (const TreeModel& model : models)
        {
            if (model.vb_index != i)
                continue;
            std::vector<ps3geom::TreeVertex> vertices;
            std::string repack_error;
            if (!ps3geom::repack_tree_vertices(staging.data(), buffer.data_size, buffer,
                    model.v_base, model.v_count, vertices, repack_error))
                return fail(error, "tree model does not repack: " + repack_error);
            std::memcpy(vertex_cpu.data() + std::size_t(model.dst_vertex) *
                    ps3geom::kTreeVertexStride, vertices.data(),
                std::size_t(model.v_count) * ps3geom::kTreeVertexStride);
        }
    }

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        bool needed = false;
        for (const TreeModel& model : models)
            if (model.ib_index == i)
                needed = true;
        if (!needed)
            continue;
        const ps3geom::IndexBuffer& buffer = geometry.index_buffers[i];
        if (buffer.data_size == 0 || buffer.data_size > staging.size())
            return fail(error, "tree index buffer is unreadable");
        if (!source.read(buffer.data_offset, staging.data(), buffer.data_size))
            return fail(error, "tree index buffer is unreadable");
        ps3geom::swap_index_payload(staging.data(), buffer.index_count);
        const u16* const indices = reinterpret_cast<const u16*>(staging.data());
        for (const TreeModel& model : models)
        {
            if (model.ib_index != i)
                continue;
            for (u32 j = 0; j < model.index_count; ++j)
            {
                const u16 value = indices[model.i_base + j];
                if (value >= model.v_count)
                    return fail(error, "tree model index is outside its vertex container");
                index_cpu[model.dst_index + j] = value;
            }
        }
    }

    std::vector<bool> baked_pending(pending.size(), false);
    if (bake != nullptr && bake->budget_bytes > 0 && !pending.empty())
    {
        std::vector<u32> compact_v(models.size(), 0);
        for (std::size_t m = 0; m < models.size(); ++m)
        {
            const TreeModel& model = models[m];
            const u16* const indices = index_cpu.data() + model.dst_index + model.bake_offset;
            u32 largest = 0;
            for (u32 i = 0; i < model.bake_count; ++i)
                if (indices[i] > largest)
                    largest = indices[i];
            compact_v[m] = largest + 1;
        }

        struct BakeGroup
        {
            u32 model = 0;
            u16 shader_id = 0;
            u32 sector = ps3geom::kNoSectorVisual;
            bool alpha_test = false;
            std::vector<std::size_t> instances;
            std::uint64_t vertex_bytes = 0;
            std::uint64_t index_bytes = 0;
            double score = 0.0;
        };
        std::map<std::tuple<u32, u16, u32, bool>, BakeGroup> grouped;
        for (std::size_t i = 0; i < pending.size(); ++i)
        {
            const PendingDraw& draw = pending[i];
            if (draw.model >= models.size() || compact_v[draw.model] == 0 ||
                compact_v[draw.model] > models[draw.model].v_count)
                continue;
            const auto key = std::make_tuple(static_cast<u32>(draw.model), draw.shader_id,
                draw.sector, draw.alpha_test);
            auto found = grouped.find(key);
            if (found == grouped.end())
            {
                BakeGroup group;
                group.model = static_cast<u32>(draw.model);
                group.shader_id = draw.shader_id;
                group.sector = draw.sector;
                group.alpha_test = draw.alpha_test;
                group.instances.push_back(i);
                grouped.emplace(key, std::move(group));
            }
            else
                found->second.instances.push_back(i);
        }

        std::vector<BakeGroup> candidates;
        for (auto& entry : grouped)
        {
            BakeGroup& group = entry.second;
            if (group.instances.size() < 2)
                continue;
            const TreeModel& model = models[group.model];
            group.vertex_bytes = std::uint64_t(group.instances.size()) * compact_v[group.model] *
                kBakedTreeVertexStride;
            group.index_bytes = std::uint64_t(group.instances.size()) * model.bake_count *
                sizeof(u16);
            if (group.vertex_bytes > bake->budget_bytes)
                continue;
            group.score = double(group.instances.size() - 1) /
                double(group.vertex_bytes + group.index_bytes);
            candidates.push_back(std::move(group));
        }
        std::sort(candidates.begin(), candidates.end(), [](const BakeGroup& a, const BakeGroup& b) {
            return a.score > b.score;
        });

        float tree_min_x = 1.0e30f;
        float tree_max_x = -1.0e30f;
        float tree_min_z = 1.0e30f;
        float tree_max_z = -1.0e30f;
        for (const PendingDraw& draw : pending)
        {
            tree_min_x = std::min(tree_min_x, draw.sphere_center[0]);
            tree_max_x = std::max(tree_max_x, draw.sphere_center[0]);
            tree_min_z = std::min(tree_min_z, draw.sphere_center[2]);
            tree_max_z = std::max(tree_max_z, draw.sphere_center[2]);
        }

        std::vector<BakedTreeVertex> baked_vertices;
        std::vector<u16> baked_indices;
        std::uint64_t used_vertex_bytes = 0;
        for (const BakeGroup& candidate : candidates)
        {
            if (used_vertex_bytes + candidate.vertex_bytes > bake->budget_bytes)
                continue;
            const TreeModel& model = models[candidate.model];
            std::vector<std::size_t> instances = candidate.instances;
            std::sort(instances.begin(), instances.end(), [&](std::size_t a, std::size_t b) {
                const float ax = pending[a].sphere_center[0];
                const float az = pending[a].sphere_center[2];
                const float bx = pending[b].sphere_center[0];
                const float bz = pending[b].sphere_center[2];
                const std::uint32_t ka = tree_morton_key(ax, az, tree_min_x, tree_max_x,
                    tree_min_z, tree_max_z);
                const std::uint32_t kb = tree_morton_key(bx, bz, tree_min_x, tree_max_x,
                    tree_min_z, tree_max_z);
                return ka < kb || (ka == kb && a < b);
            });

            const ps3geom::TreeVertex* const model_vertices =
                reinterpret_cast<const ps3geom::TreeVertex*>(vertex_cpu.data() +
                    std::size_t(model.dst_vertex) * ps3geom::kTreeVertexStride);
            const u16* const model_indices =
                index_cpu.data() + model.dst_index + model.bake_offset;
            BakedTreeGroup group;
            group.shader_id = candidate.shader_id;
            group.sector = candidate.sector;
            group.alpha_test = candidate.alpha_test;
            const u32 compact = compact_v[candidate.model];
            const u32 chunk_capacity = std::max(1u, 65535u / compact);
            std::size_t chunk_start = 0;
            while (chunk_start < instances.size())
            {
                const u32 chunk_count = static_cast<u32>(std::min<std::size_t>(chunk_capacity,
                    instances.size() - chunk_start));
                const u32 chunk_vertex_base = static_cast<u32>(baked_vertices.size());
                for (u32 i = 0; i < chunk_count; ++i)
                {
                    const PendingDraw& draw = pending[instances[chunk_start + i]];
                    const u32 local_vertex_base = i * compact;
                    const std::size_t vertex_start = baked_vertices.size();
                    baked_vertices.resize(vertex_start + compact);
                    for (u32 v = 0; v < compact; ++v)
                        bake_tree_vertex(model_vertices[v], draw.raw_xform, draw.raw_scale,
                            draw.raw_bias, *bake, baked_vertices[vertex_start + v]);

                    const std::size_t index_start = baked_indices.size();
                    for (u32 k = 0; k < model.bake_count; ++k)
                        baked_indices.push_back(static_cast<u16>(model_indices[k] +
                            local_vertex_base));

                    BakedTreeInstance instance;
                    for (int axis = 0; axis < 3; ++axis)
                        instance.sphere_center[axis] = draw.sphere_center[axis];
                    instance.sphere_radius = draw.sphere_radius;
                    instance.vertex_offset = chunk_vertex_base * kBakedTreeVertexStride;
                    instance.index_offset = static_cast<u32>(index_start * sizeof(u16));
                    instance.index_count = model.bake_count;
                    group.instances.push_back(instance);
                    baked_pending[instances[chunk_start + i]] = true;
                    ++out.baked_instances;
                    out.baked_triangles += model.bake_count / 3;
                }
                chunk_start += chunk_count;
            }
            used_vertex_bytes += candidate.vertex_bytes;
            if (!group.instances.empty())
                out.baked_groups.push_back(std::move(group));
        }

        if (!baked_vertices.empty())
        {
            const std::size_t baked_vertex_bytes = baked_vertices.size() * kBakedTreeVertexStride;
            const std::size_t baked_index_bytes = baked_indices.size() * sizeof(u16);
            if (baked_vertex_bytes > 0xffffffffu || baked_index_bytes > 0xffffffffu)
                return fail(error, "baked tree buffers exceed 32-bit offsets");
            void* baked_vertex_memory = rsxMemalign(128,
                static_cast<u32>(baked_vertex_bytes));
            if (baked_vertex_memory == nullptr)
                return fail(error, "out of RSX memory for baked tree vertices");
            std::memcpy(baked_vertex_memory, baked_vertices.data(), baked_vertex_bytes);
            u32 baked_vertex_base = 0;
            if (rsxAddressToOffset(baked_vertex_memory, &baked_vertex_base) != 0)
                return fail(error, "rsxAddressToOffset failed for baked tree vertices");
            void* baked_index_memory = rsxMemalign(128, static_cast<u32>(baked_index_bytes));
            if (baked_index_memory == nullptr)
                return fail(error, "out of RSX memory for baked tree indices");
            std::memcpy(baked_index_memory, baked_indices.data(), baked_index_bytes);
            u32 baked_index_base = 0;
            if (rsxAddressToOffset(baked_index_memory, &baked_index_base) != 0)
                return fail(error, "rsxAddressToOffset failed for baked tree indices");
            for (BakedTreeGroup& group : out.baked_groups)
            {
                for (BakedTreeInstance& instance : group.instances)
                {
                    instance.vertex_offset += baked_vertex_base;
                    instance.index_offset += baked_index_base;
                }
            }
            out.baked_vertices = baked_vertices.size();
            out.baked_indices = baked_indices.size();
        }
    }

    void* vertex_memory = rsxMemalign(128, static_cast<u32>(vertex_bytes));
    if (vertex_memory == nullptr)
        return fail(error, "out of RSX memory for tree vertices");
    std::memcpy(vertex_memory, vertex_cpu.data(), vertex_bytes);
    u32 vertex_base = 0;
    if (rsxAddressToOffset(vertex_memory, &vertex_base) != 0)
        return fail(error, "rsxAddressToOffset failed for tree vertices");

    void* index_memory = rsxMemalign(128, static_cast<u32>(index_bytes));
    if (index_memory == nullptr)
        return fail(error, "out of RSX memory for tree indices");
    std::memcpy(index_memory, index_cpu.data(), index_bytes);
    u32 index_base = 0;
    if (rsxAddressToOffset(index_memory, &index_base) != 0)
        return fail(error, "rsxAddressToOffset failed for tree indices");

    out.total_vertices = total_vertices;
    out.total_indices = total_indices;
    for (std::size_t pending_index = 0; pending_index < pending.size(); ++pending_index)
    {
        if (baked_pending[pending_index])
            continue;
        const PendingDraw& pending_draw = pending[pending_index];
        const TreeModel& model = models[pending_draw.model];
        TreeDraw draw;
        draw.vertex_offset = vertex_base + model.dst_vertex * ps3geom::kTreeVertexStride;
        draw.vertex_count = model.v_count;
        draw.index_offset = index_base + model.dst_index * sizeof(u16);
        draw.index_count = model.index_count;
        draw.shader_id = pending_draw.shader_id;
        draw.sector = pending_draw.sector;
        draw.alpha_test = pending_draw.alpha_test;
        std::memcpy(draw.model_matrix, pending_draw.model_matrix, sizeof(draw.model_matrix));
        std::memcpy(draw.raw_scale, pending_draw.raw_scale, sizeof(draw.raw_scale));
        std::memcpy(draw.raw_bias, pending_draw.raw_bias, sizeof(draw.raw_bias));
        std::memcpy(draw.sphere_center, pending_draw.sphere_center, sizeof(draw.sphere_center));
        draw.sphere_radius = pending_draw.sphere_radius;
        draw.has_lod_windows = model.has_lod_windows;
        draw.swi_first_window = model.swi_first_window;
        draw.swi_window_count = model.swi_window_count;
        out.draws.push_back(draw);
        out.total_triangles += model.bake_count / 3;
    }
    return true;
}

bool TreePipeline::initialize_program(Program& program, const std::uint8_t* vpo_data,
    const std::uint8_t* fpo_data, bool has_detail, bool has_wind)
{
    program = {};
    program.has_detail = has_detail;
    program.has_wind = has_wind;
    program.vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(vpo_data));
    program.fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(fpo_data));

    rsxVertexProgramGetUCode(program.vpo, &program.vp_ucode, &program.vp_ucode_size);
    program.mvp_const = rsxVertexProgramGetConst(program.vpo, "mvp");
    program.model_const = rsxVertexProgramGetConst(program.vpo, "model");
    program.c_scale_const = rsxVertexProgramGetConst(program.vpo, "c_scale");
    program.c_bias_const = rsxVertexProgramGetConst(program.vpo, "c_bias");
    program.c_sun_const = rsxVertexProgramGetConst(program.vpo, "c_sun");
    program.hemi_color_const = rsxVertexProgramGetConst(program.vpo, "L_hemi_color");
    program.sun_color_const = rsxVertexProgramGetConst(program.vpo, "L_sun_color");
    program.sun_dir_const = rsxVertexProgramGetConst(program.vpo, "L_sun_dir_w");
    program.ambient_const = rsxVertexProgramGetConst(program.vpo, "L_ambient");
    program.fog_plane_const = rsxVertexProgramGetConst(program.vpo, "fog_plane");
    if (has_wind)
    {
        program.view_projection_const = rsxVertexProgramGetConst(program.vpo, "view_projection");
        program.wave_const = rsxVertexProgramGetConst(program.vpo, "wave");
        program.wind_const = rsxVertexProgramGetConst(program.vpo, "wind");
        program.consts_const = rsxVertexProgramGetConst(program.vpo, "consts");
    }
    if (has_detail)
    {
        program.eye_position_const = rsxVertexProgramGetConst(program.vpo, "eye_position");
        program.detail_params_const = rsxVertexProgramGetConst(program.vpo, "detail_params");
    }
    program.position_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexPosition");
    program.texcoord_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexTexCoord");
    program.normal_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexNormal");
    program.hemi_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexHemi");
    if (has_wind)
        program.frac_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexFrac");

    rsxFragmentProgramGetUCode(program.fpo, &program.fp_ucode, &program.fp_ucode_size);
    program.alpha_test_const = rsxFragmentProgramGetConst(program.fpo, "alphaTest");
    program.fog_colour_const = rsxFragmentProgramGetConst(program.fpo, "fog_color");
    program.diffuse_attrib = rsxFragmentProgramGetAttrib(program.fpo, "diffuseMap");
    if (has_detail)
        program.detail_attrib = rsxFragmentProgramGetAttrib(program.fpo, "detailMap");

    if ((!has_wind && program.mvp_const == nullptr) || program.model_const == nullptr ||
        program.c_scale_const == nullptr || program.c_bias_const == nullptr ||
        program.c_sun_const == nullptr || program.hemi_color_const == nullptr ||
        program.sun_color_const == nullptr || program.sun_dir_const == nullptr ||
        program.ambient_const == nullptr || program.fog_plane_const == nullptr ||
        program.alpha_test_const == nullptr || program.fog_colour_const == nullptr ||
        program.position_program_attrib == nullptr ||
        program.texcoord_program_attrib == nullptr ||
        program.normal_program_attrib == nullptr || program.hemi_program_attrib == nullptr ||
        program.diffuse_attrib == nullptr ||
        (has_detail && (program.eye_position_const == nullptr ||
            program.detail_params_const == nullptr || program.detail_attrib == nullptr)) ||
        (has_wind && (program.view_projection_const == nullptr ||
            program.wave_const == nullptr || program.wind_const == nullptr ||
            program.consts_const == nullptr || program.frac_program_attrib == nullptr)))
    {
        m_error = "tree shader is missing a uniform, attribute or sampler";
        return false;
    }
    program.position_attrib = program.position_program_attrib->index;
    program.texcoord_attrib = program.texcoord_program_attrib->index;
    program.normal_attrib = program.normal_program_attrib->index;
    program.hemi_attrib = program.hemi_program_attrib->index;
    if (has_wind)
        program.frac_attrib = program.frac_program_attrib->index;
    program.texture_unit = program.diffuse_attrib->index;
    if (has_detail)
        program.detail_unit = program.detail_attrib->index;

    program.fp_buffer = static_cast<u32*>(rsxMemalign(64, program.fp_ucode_size));
    if (program.fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for tree fragment constants";
        return false;
    }
    std::memcpy(program.fp_buffer, program.fp_ucode, program.fp_ucode_size);
    if (rsxAddressToOffset(program.fp_buffer, &program.fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for tree fragment constants";
        return false;
    }
    return true;
}

bool TreePipeline::initialize_baked_program(const std::uint8_t* vpo_data)
{
    m_baked_vp = {};
    m_baked_vp.vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(vpo_data));
    rsxVertexProgramGetUCode(m_baked_vp.vpo, &m_baked_vp.vp_ucode, &m_baked_vp.vp_ucode_size);
    m_baked_vp.mvp_const = rsxVertexProgramGetConst(m_baked_vp.vpo, "mvp");
    m_baked_vp.fog_plane_const = rsxVertexProgramGetConst(m_baked_vp.vpo, "fog_plane");
    m_baked_vp.eye_position_const = rsxVertexProgramGetConst(m_baked_vp.vpo, "eye_position");
    m_baked_vp.detail_params_const = rsxVertexProgramGetConst(m_baked_vp.vpo, "detail_params");
    m_baked_vp.position_attrib = rsxVertexProgramGetAttrib(m_baked_vp.vpo, "vertexPosition");
    m_baked_vp.texcoord_attrib = rsxVertexProgramGetAttrib(m_baked_vp.vpo, "vertexTexCoord");
    m_baked_vp.color_attrib = rsxVertexProgramGetAttrib(m_baked_vp.vpo, "vertexColor");
    if (m_baked_vp.mvp_const == nullptr || m_baked_vp.fog_plane_const == nullptr ||
        m_baked_vp.eye_position_const == nullptr || m_baked_vp.detail_params_const == nullptr ||
        m_baked_vp.position_attrib == nullptr || m_baked_vp.texcoord_attrib == nullptr ||
        m_baked_vp.color_attrib == nullptr)
    {
        m_error = "baked tree shader is missing a uniform or attribute";
        return false;
    }
    m_baked_vp.m_position_attrib = m_baked_vp.position_attrib->index;
    m_baked_vp.m_texcoord_attrib = m_baked_vp.texcoord_attrib->index;
    m_baked_vp.m_color_attrib = m_baked_vp.color_attrib->index;
    return true;
}

bool TreePipeline::initialize(gcmContextData* context)
{
    m_error = nullptr;
    m_ready = false;
    if (context == nullptr)
    {
        m_error = "null RSX context";
        return false;
    }
    m_context = context;
    if (!initialize_program(m_base, tree_vpo, tree_fpo, false, false))
        return false;
    if (!initialize_program(m_detail, tree_dt_vpo, tree_dt_fpo, true, false))
        return false;
    if (!initialize_program(m_base_wind, tree_wind_vpo, tree_fpo, false, true))
        return false;
    if (!initialize_program(m_detail_wind, tree_dt_wind_vpo, tree_dt_fpo, true, true))
        return false;
    if (!initialize_baked_program(tree_baked_vpo))
        return false;
    m_active = &m_base;
    m_detail_program_active = false;
    m_wind_program_active = false;
    m_baked_active = false;
    m_baked_vp_loaded = false;
    m_baked_fragment = nullptr;
    m_baked_alpha_test = -1.0f;
    m_ready = true;
    return true;
}

void TreePipeline::upload_active_constants()
{
    if (m_active == nullptr)
        return;
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->ambient_const, m_ambient);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->hemi_color_const, m_hemi_color);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->sun_color_const, m_sun_color);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->sun_dir_const, m_sun_dir);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->fog_plane_const, m_fog_plane);
    if (m_active->has_wind)
    {
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->view_projection_const,
            m_view_projection);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->wave_const, m_wave);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->wind_const, m_wind);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->consts_const, m_consts);
    }
    if (m_active->has_detail)
    {
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->eye_position_const,
            m_eye_position);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->detail_params_const,
            m_detail_params);
    }
    const float alpha[4] = { m_alpha_test > 0.0f ? m_alpha_test : 0.0f, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->alpha_test_const, alpha,
        m_active->fp_offset, GCM_LOCATION_RSX);
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->fog_colour_const, m_fog_colour,
        m_active->fp_offset, GCM_LOCATION_RSX);
}

void TreePipeline::load_active_program()
{
    if (m_active == nullptr)
        return;
    rsxLoadVertexProgram(m_context, m_active->vpo, m_active->vp_ucode);
    upload_active_constants();
}

void TreePipeline::begin_frame(u32 width, u32 height)
{
    if (!m_ready)
        return;
    const f32 viewport_scale[4] = {
        static_cast<f32>(width) * 0.5f, static_cast<f32>(height) * -0.5f, 0.5f, 0.0f };
    const f32 viewport_offset[4] = {
        static_cast<f32>(width) * 0.5f, static_cast<f32>(height) * 0.5f, 0.5f, 0.0f };
    rsxSetViewport(m_context, 0, 0, static_cast<u16>(width), static_cast<u16>(height), 0.0f, 1.0f,
        viewport_scale, viewport_offset);
    rsxSetViewportClip(m_context, 0, static_cast<u16>(width), static_cast<u16>(height));
    rsxSetScissor(m_context, 0, 0, static_cast<u16>(width), static_cast<u16>(height));
    rsxSetColorMask(m_context, GCM_COLOR_MASK_B | GCM_COLOR_MASK_G | GCM_COLOR_MASK_R | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(m_context, 0);
    rsxSetShadeModel(m_context, GCM_SHADE_MODEL_SMOOTH);
    rsxSetFrontFace(m_context, GCM_FRONTFACE_CCW);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);
    rsxSetCullFace(m_context, GCM_CULL_BACK);
    rsxSetDepthTestEnable(m_context, GCM_TRUE);
    rsxSetDepthFunc(m_context, GCM_LESS);
    rsxSetDepthWriteEnable(m_context, 1);
    rsxSetBlendEnable(m_context, GCM_FALSE);
    rsxSetBlendEquation(m_context, GCM_FUNC_ADD, GCM_FUNC_ADD);
    m_alpha_test = -1.0f;
    m_baked_active = false;
    m_baked_vp_loaded = false;
    m_baked_fragment = nullptr;
    m_baked_alpha_test = -1.0f;
    for (int i = 0; i < kTextureUnitCount; ++i)
        m_bound_valid[i] = false;
    load_active_program();
}

void TreePipeline::set_view_projection(const float mvp[16])
{
    if (!m_ready)
        return;
    std::memcpy(m_view_projection, mvp, sizeof(m_view_projection));
    if (m_active != nullptr && m_active->has_wind)
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->view_projection_const,
            m_view_projection);
    if (m_baked_vp_loaded)
        rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.mvp_const,
            m_view_projection);
}

void TreePipeline::set_environment(const float ambient[3], const float hemi[4],
    const float sun[3], const float sun_dir[3])
{
    if (!m_ready)
        return;
    std::memcpy(m_ambient, ambient, sizeof(float) * 3);
    m_ambient[3] = 0.0f;
    std::memcpy(m_hemi_color, hemi, sizeof(float) * 4);
    std::memcpy(m_sun_color, sun, sizeof(float) * 3);
    m_sun_color[3] = 0.0f;
    std::memcpy(m_sun_dir, sun_dir, sizeof(float) * 3);
    m_sun_dir[3] = 0.0f;
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->ambient_const, m_ambient);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->hemi_color_const, m_hemi_color);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->sun_color_const, m_sun_color);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->sun_dir_const, m_sun_dir);
}

void TreePipeline::set_fog(const float plane[4], const float colour[4])
{
    if (!m_ready)
        return;
    std::memcpy(m_fog_plane, plane, sizeof(m_fog_plane));
    std::memcpy(m_fog_colour, colour, sizeof(m_fog_colour));
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->fog_plane_const, m_fog_plane);
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->fog_colour_const, m_fog_colour,
        m_active->fp_offset, GCM_LOCATION_RSX);
    if (m_baked_vp_loaded)
    {
        rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.fog_plane_const,
            m_fog_plane);
        rsxSetFragmentProgramParameter(m_context, m_base.fpo, m_base.fog_colour_const,
            m_fog_colour, m_base.fp_offset, GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(m_context, m_detail.fpo, m_detail.fog_colour_const,
            m_fog_colour, m_detail.fp_offset, GCM_LOCATION_RSX);
    }
}

void TreePipeline::set_scissor(u32 x, u32 y, u32 width, u32 height)
{
    if (!m_ready)
        return;
    rsxSetScissor(m_context, static_cast<u16>(x), static_cast<u16>(y), static_cast<u16>(width),
        static_cast<u16>(height));
}

void TreePipeline::set_detail(const float eye_position[4], const float detail_params[4])
{
    if (!m_ready)
        return;
    std::memcpy(m_eye_position, eye_position, sizeof(m_eye_position));
    std::memcpy(m_detail_params, detail_params, sizeof(m_detail_params));
    if (m_active->has_detail)
    {
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->eye_position_const,
            m_eye_position);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->detail_params_const,
            m_detail_params);
    }
    if (m_baked_vp_loaded)
    {
        rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.eye_position_const,
            m_eye_position);
        rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.detail_params_const,
            m_detail_params);
    }
}

void TreePipeline::set_wind(const float wave[4], const float wind[4], const float consts[4])
{
    if (!m_ready)
        return;
    std::memcpy(m_wave, wave, sizeof(m_wave));
    std::memcpy(m_wind, wind, sizeof(m_wind));
    std::memcpy(m_consts, consts, sizeof(m_consts));
    if (m_active != nullptr && m_active->has_wind)
    {
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->wave_const, m_wave);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->wind_const, m_wind);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->consts_const, m_consts);
    }
}

void TreePipeline::set_dynamic_light(const float position[3], float range,
    const float colour[3])
{
    if (!m_ready)
        return;
    m_dynamic_pos[0] = position[0];
    m_dynamic_pos[1] = position[1];
    m_dynamic_pos[2] = position[2];
    const float safe_range = range > 1.0e-4f ? range : 1.0e-4f;
    m_dynamic_pos[3] = safe_range;
    m_dynamic_inv_range2 = 1.0f / (safe_range * safe_range);
    m_dynamic_colour[0] = colour[0];
    m_dynamic_colour[1] = colour[1];
    m_dynamic_colour[2] = colour[2];
    m_dynamic_colour[3] = 0.0f;
}

void TreePipeline::use_programs(bool detail, bool wind)
{
    if (!m_ready)
        return;
    Program* target = wind ? (detail ? &m_detail_wind : &m_base_wind) :
        (detail ? &m_detail : &m_base);
    if (m_active == target)
        return;
    m_active = target;
    m_detail_program_active = detail;
    m_wind_program_active = wind;
    m_alpha_test = -1.0f;
    load_active_program();
}

void TreePipeline::bind_texture_unit(u32 unit, const Texture2D& texture)
{
    if (unit >= kTextureUnitCount || texture.width == 0 || texture.height == 0 ||
        texture.pitch == 0)
        return;
    if (m_bound_valid[unit] && same_texture(m_bound_texture[unit], texture))
        return;
    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = static_cast<u8>(texture.gcm_format | GCM_TEXTURE_FORMAT_LIN);
    description.mipmap = static_cast<u8>(texture.mip_count);
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = texture.cubemap ? GCM_TRUE : GCM_FALSE;
    description.remap = kTextureRemap;
    description.width = texture.width;
    description.height = texture.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = texture.pitch;
    description.offset = texture.offset;

    rsxLoadTexture(m_context, static_cast<u8>(unit), &description);
    rsxTextureControl(m_context, static_cast<u8>(unit), GCM_TRUE, 0,
        static_cast<u16>(texture.max_lod << 8), GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(m_context, static_cast<u8>(unit), 0,
        texture.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_NEAREST : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(m_context, static_cast<u8>(unit), GCM_TEXTURE_REPEAT,
        GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
    m_bound_texture[unit] = texture;
    m_bound_valid[unit] = true;
}

void TreePipeline::begin_baked_pass()
{
    if (!m_ready)
        return;
    m_baked_active = true;
    m_baked_vp_loaded = false;
    m_baked_fragment = nullptr;
    m_baked_alpha_test = -1.0f;
    for (int i = 0; i < kTextureUnitCount; ++i)
        m_bound_valid[i] = false;
    rsxLoadVertexProgram(m_context, m_baked_vp.vpo, m_baked_vp.vp_ucode);
    rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.mvp_const,
        m_view_projection);
    rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.fog_plane_const,
        m_fog_plane);
    rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.eye_position_const,
        m_eye_position);
    rsxSetVertexProgramParameter(m_context, m_baked_vp.vpo, m_baked_vp.detail_params_const,
        m_detail_params);
    rsxSetFragmentProgramParameter(m_context, m_base.fpo, m_base.fog_colour_const, m_fog_colour,
        m_base.fp_offset, GCM_LOCATION_RSX);
    rsxSetFragmentProgramParameter(m_context, m_detail.fpo, m_detail.fog_colour_const,
        m_fog_colour, m_detail.fp_offset, GCM_LOCATION_RSX);
    m_baked_vp_loaded = true;
}

void TreePipeline::draw_baked_run(u32 vertex_offset, u32 index_offset, u32 index_count,
    const Texture2D& diffuse, const Texture2D& detail, bool use_detail, bool alpha_test)
{
    if (!m_ready || !m_baked_active || !m_baked_vp_loaded || index_count == 0)
        return;
    if (diffuse.width == 0 || diffuse.height == 0 || diffuse.pitch == 0)
        return;
    Program* const fragment = use_detail ? &m_detail : &m_base;
    if (m_baked_fragment != fragment)
    {
        m_baked_fragment = fragment;
        m_baked_alpha_test = -1.0f;
    }
    const float threshold = alpha_test ? 0.5f : 0.0f;
    if (threshold != m_baked_alpha_test)
    {
        const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
        rsxSetFragmentProgramParameter(m_context, fragment->fpo, fragment->alpha_test_const,
            values, fragment->fp_offset, GCM_LOCATION_RSX);
        m_baked_alpha_test = threshold;
    }
    bind_texture_unit(fragment->texture_unit, diffuse);
    if (use_detail)
        bind_texture_unit(fragment->detail_unit, detail);

    rsxLoadFragmentProgramLocation(m_context, fragment->fpo, fragment->fp_offset,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_baked_vp.m_position_attrib), 0,
        vertex_offset, kBakedTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_baked_vp.m_texcoord_attrib), 0,
        vertex_offset + 12, kBakedTreeVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_baked_vp.m_color_attrib), 0,
        vertex_offset + 20, kBakedTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, index_offset, index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}

void TreePipeline::draw(const TreeDraw& tree, const Texture2D& diffuse, const Texture2D& detail)
{
    draw(tree, diffuse, detail, tree.index_offset, tree.index_count);
}

void TreePipeline::draw(const TreeDraw& tree, const Texture2D& diffuse, const Texture2D& detail,
    u32 index_offset, u32 index_count)
{
    if (!m_ready || index_count == 0 || tree.vertex_count == 0)
        return;
    if (diffuse.width == 0 || diffuse.height == 0 || diffuse.pitch == 0)
        return;

    if (!m_active->has_wind)
    {
        float mvp[16];
        mat4_multiply(m_view_projection, tree.model_matrix, mvp);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->mvp_const, mvp);
    }
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->model_const,
        tree.model_matrix);

    const float kHalfSbc = 1.5f * 0.5f;
    float c_scale[4] = {};
    float c_bias[4] = {};
    float c_sun[2] = {};
    for (int i = 0; i < 3; ++i)
    {
        c_scale[i] = kHalfSbc * tree.raw_scale[i];
        c_bias[i] = kHalfSbc * tree.raw_bias[i] + m_ambient[i];
    }
    c_scale[3] = kHalfSbc * tree.raw_scale[3];
    c_bias[3] = kHalfSbc * tree.raw_bias[3];
    c_sun[0] = kHalfSbc * tree.raw_scale[4];
    c_sun[1] = kHalfSbc * tree.raw_bias[4];
    if (m_dynamic_colour[0] != 0.0f || m_dynamic_colour[1] != 0.0f ||
        m_dynamic_colour[2] != 0.0f)
    {
        const float dx = tree.sphere_center[0] - m_dynamic_pos[0];
        const float dy = tree.sphere_center[1] - m_dynamic_pos[1];
        const float dz = tree.sphere_center[2] - m_dynamic_pos[2];
        const float att = 1.0f - (dx * dx + dy * dy + dz * dz) * m_dynamic_inv_range2;
        if (att > 0.0f)
        {
            // The per-instance bias multiplies the vertex's L_base in the flora
            // program; scale by the average foliage normal response.
            const float kDynamicResponse = 0.35f * att * att;
            c_bias[0] += m_dynamic_colour[0] * kDynamicResponse;
            c_bias[1] += m_dynamic_colour[1] * kDynamicResponse;
            c_bias[2] += m_dynamic_colour[2] * kDynamicResponse;
        }
    }
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->c_scale_const, c_scale);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->c_bias_const, c_bias);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->c_sun_const, c_sun);

    const float threshold = tree.alpha_test ? 0.5f : 0.0f;
    if (threshold != m_alpha_test)
    {
        const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
        rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->alpha_test_const, values,
            m_active->fp_offset, GCM_LOCATION_RSX);
        m_alpha_test = threshold;
    }

    bind_texture_unit(m_active->texture_unit, diffuse);
    if (m_active->has_detail)
        bind_texture_unit(m_active->detail_unit, detail);

    rsxLoadFragmentProgramLocation(m_context, m_active->fpo, m_active->fp_offset,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->position_attrib), 0,
        tree.vertex_offset, ps3geom::kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->texcoord_attrib), 0,
        tree.vertex_offset + 12, ps3geom::kTreeVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->normal_attrib), 0,
        tree.vertex_offset + 20, ps3geom::kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->hemi_attrib), 0,
        tree.vertex_offset + 32, ps3geom::kTreeVertexStride, 1, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    if (m_active->has_wind)
        rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->frac_attrib), 0,
            tree.vertex_offset + 36, ps3geom::kTreeVertexStride, 1, GCM_VERTEX_DATA_TYPE_F32,
            GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, index_offset, index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}
} // namespace ps3render
