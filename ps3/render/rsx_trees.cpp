#include "rsx_trees.h"

#include "endian_swap.h"
#include "level_material.h"
#include "vertex_repack.h"

#include <rsx/rsx.h>

#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

extern "C"
{
    extern const std::uint8_t tree_vpo[];
    extern const std::uint8_t tree_fpo[];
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
    u32 index_count = 0;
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
} // namespace

bool upload_tree_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, TreeMesh& out, std::string* error,
    const ps3geom::SectorScene* scene)
{
    out = {};
    if (error != nullptr)
        error->clear();

    struct PendingDraw
    {
        std::size_t model = 0;
        u16 shader_id = 0;
        u32 sector = ps3geom::kNoSectorVisual;
        bool alpha_test = false;
        float model_matrix[16] = {};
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

        u32 range_offset = 0;
        u32 range_count = visual.i_count;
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
            // Coarsest window; per-instance MT11 LOD selection is a later slice.
            const ps3geom::SwiWindow& window =
                geometry.swi_windows[item.first_window + item.window_count - 1];
            range_offset = window.offset;
            range_count = static_cast<u32>(window.num_tris) * 3;
            if (range_count == 0 ||
                std::uint64_t(range_offset) + range_count > visual.i_count)
            {
                ++out.skipped;
                continue;
            }
        }
        if ((range_count % 3) != 0)
        {
            ++out.skipped;
            continue;
        }

        const u32 absolute_i_base = visual.i_base + range_offset;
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
            model.dst_vertex = total_vertices;
            model.dst_index = total_indices;
            if (std::uint64_t(total_vertices) + visual.v_count > 0xffffffffu ||
                std::uint64_t(total_indices) + range_count > 0xffffffffu)
                return fail(error, "tree model buffers exceed 32-bit offsets");
            total_vertices += visual.v_count;
            total_indices += range_count;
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
    for (const PendingDraw& pending_draw : pending)
    {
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
        out.draws.push_back(draw);
        out.total_triangles += draw.index_count / 3;
    }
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

    m_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(tree_vpo));
    m_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(tree_fpo));
    rsxVertexProgramGetUCode(m_vpo, &m_vp_ucode, &m_vp_ucode_size);
    m_mvp_const = rsxVertexProgramGetConst(m_vpo, "mvp");
    m_model_const = rsxVertexProgramGetConst(m_vpo, "model");
    m_c_scale_const = rsxVertexProgramGetConst(m_vpo, "c_scale");
    m_c_bias_const = rsxVertexProgramGetConst(m_vpo, "c_bias");
    m_c_sun_const = rsxVertexProgramGetConst(m_vpo, "c_sun");
    m_hemi_color_const = rsxVertexProgramGetConst(m_vpo, "L_hemi_color");
    m_sun_color_const = rsxVertexProgramGetConst(m_vpo, "L_sun_color");
    m_sun_dir_const = rsxVertexProgramGetConst(m_vpo, "L_sun_dir_w");
    m_ambient_const = rsxVertexProgramGetConst(m_vpo, "L_ambient");
    m_fog_plane_const = rsxVertexProgramGetConst(m_vpo, "fog_plane");
    m_position_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexPosition");
    m_texcoord_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexTexCoord");
    m_normal_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexNormal");
    m_hemi_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexHemi");

    rsxFragmentProgramGetUCode(m_fpo, &m_fp_ucode, &m_fp_ucode_size);
    m_alpha_test_const = rsxFragmentProgramGetConst(m_fpo, "alphaTest");
    m_fog_colour_const = rsxFragmentProgramGetConst(m_fpo, "fog_color");
    m_diffuse_attrib = rsxFragmentProgramGetAttrib(m_fpo, "diffuseMap");

    if (m_mvp_const == nullptr || m_model_const == nullptr || m_c_scale_const == nullptr ||
        m_c_bias_const == nullptr || m_c_sun_const == nullptr ||
        m_hemi_color_const == nullptr || m_sun_color_const == nullptr ||
        m_sun_dir_const == nullptr || m_ambient_const == nullptr ||
        m_fog_plane_const == nullptr || m_alpha_test_const == nullptr ||
        m_fog_colour_const == nullptr || m_position_program_attrib == nullptr ||
        m_texcoord_program_attrib == nullptr || m_normal_program_attrib == nullptr ||
        m_hemi_program_attrib == nullptr || m_diffuse_attrib == nullptr)
    {
        m_error = "tree shader is missing a uniform, attribute or sampler";
        return false;
    }
    m_position_attrib = m_position_program_attrib->index;
    m_texcoord_attrib = m_texcoord_program_attrib->index;
    m_normal_attrib = m_normal_program_attrib->index;
    m_hemi_attrib = m_hemi_program_attrib->index;
    m_texture_unit = m_diffuse_attrib->index;

    m_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_fp_ucode_size));
    if (m_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for tree fragment constants";
        return false;
    }
    std::memcpy(m_fp_buffer, m_fp_ucode, m_fp_ucode_size);
    if (rsxAddressToOffset(m_fp_buffer, &m_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for tree fragment constants";
        return false;
    }
    m_ready = true;
    return true;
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
    rsxLoadVertexProgram(m_context, m_vpo, m_vp_ucode);
    m_alpha_test = -1.0f;
    m_bound_valid = false;
}

void TreePipeline::set_view_projection(const float mvp[16])
{
    if (!m_ready)
        return;
    std::memcpy(m_view_projection, mvp, sizeof(m_view_projection));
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
    rsxSetVertexProgramParameter(m_context, m_vpo, m_ambient_const, m_ambient);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_hemi_color_const, m_hemi_color);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_sun_color_const, m_sun_color);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_sun_dir_const, m_sun_dir);
}

void TreePipeline::set_fog(const float plane[4], const float colour[4])
{
    if (!m_ready)
        return;
    std::memcpy(m_fog_colour, colour, sizeof(m_fog_colour));
    rsxSetVertexProgramParameter(m_context, m_vpo, m_fog_plane_const, plane);
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_fog_colour_const, m_fog_colour,
        m_fp_offset, GCM_LOCATION_RSX);
}

void TreePipeline::set_scissor(u32 x, u32 y, u32 width, u32 height)
{
    if (!m_ready)
        return;
    rsxSetScissor(m_context, static_cast<u16>(x), static_cast<u16>(y), static_cast<u16>(width),
        static_cast<u16>(height));
}

void TreePipeline::draw(const TreeDraw& tree, const Texture2D& diffuse)
{
    if (!m_ready || tree.index_count == 0 || tree.vertex_count == 0)
        return;
    if (diffuse.width == 0 || diffuse.height == 0 || diffuse.pitch == 0)
        return;

    float mvp[16];
    mat4_multiply(m_view_projection, tree.model_matrix, mvp);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_mvp_const, mvp);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_model_const, tree.model_matrix);

    // FTreeVisual::Load/Render: both _5color blocks are halved, multiplied by
    // ps_r__Tree_SBC = 1.5 and only the R1 bias adds env.ambient.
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
    rsxSetVertexProgramParameter(m_context, m_vpo, m_c_scale_const, c_scale);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_c_bias_const, c_bias);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_c_sun_const, c_sun);

    const float threshold = tree.alpha_test ? 0.5f : 0.0f;
    if (threshold != m_alpha_test)
    {
        const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
        rsxSetFragmentProgramParameter(m_context, m_fpo, m_alpha_test_const, values, m_fp_offset,
            GCM_LOCATION_RSX);
        m_alpha_test = threshold;
    }

    if (!m_bound_valid || !same_texture(m_bound_texture, diffuse))
    {
        gcmTexture description;
        std::memset(&description, 0, sizeof(description));
        description.format = static_cast<u8>(diffuse.gcm_format | GCM_TEXTURE_FORMAT_LIN);
        description.mipmap = static_cast<u8>(diffuse.mip_count);
        description.dimension = GCM_TEXTURE_DIMS_2D;
        description.cubemap = diffuse.cubemap ? GCM_TRUE : GCM_FALSE;
        description.remap = kTextureRemap;
        description.width = diffuse.width;
        description.height = diffuse.height;
        description.depth = 1;
        description.location = GCM_LOCATION_RSX;
        description.pitch = diffuse.pitch;
        description.offset = diffuse.offset;

        rsxLoadTexture(m_context, static_cast<u8>(m_texture_unit), &description);
        rsxTextureControl(m_context, static_cast<u8>(m_texture_unit), GCM_TRUE, 0,
            static_cast<u16>(diffuse.max_lod << 8), GCM_TEXTURE_MAX_ANISO_1);
        rsxTextureFilter(m_context, static_cast<u8>(m_texture_unit), 0,
            diffuse.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_NEAREST : GCM_TEXTURE_LINEAR,
            GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
        rsxTextureWrapMode(m_context, static_cast<u8>(m_texture_unit), GCM_TEXTURE_REPEAT,
            GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
        m_bound_texture = diffuse;
        m_bound_valid = true;
    }

    rsxLoadFragmentProgramLocation(m_context, m_fpo, m_fp_offset, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0,
        tree.vertex_offset, ps3geom::kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_texcoord_attrib), 0,
        tree.vertex_offset + 12, ps3geom::kTreeVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_normal_attrib), 0,
        tree.vertex_offset + 20, ps3geom::kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_hemi_attrib), 0,
        tree.vertex_offset + 32, ps3geom::kTreeVertexStride, 1, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, tree.index_offset, tree.index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}
} // namespace ps3render
