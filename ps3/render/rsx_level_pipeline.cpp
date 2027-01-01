#include "rsx_level_pipeline.h"

#include "vertex_repack.h"

#include <rsx/rsx.h>

#include <cstring>

extern "C"
{
    extern const std::uint8_t level_vpo[];
    extern const std::uint8_t level_fpo[];
    extern const std::uint8_t level_base_vpo[];
    extern const std::uint8_t level_base_fpo[];
}

namespace ps3render
{
namespace
{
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

void bind_unit(gcmContextData* context, u8 unit, const Texture2D& texture, u8 wrap, u8 mip_filter)
{
    if (context == nullptr || texture.width == 0 || texture.height == 0 || texture.pitch == 0)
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

    rsxLoadTexture(context, unit, &description);
    rsxTextureControl(context, unit, GCM_TRUE, 0, static_cast<u16>(texture.max_lod << 8),
        GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(context, unit, 0,
        texture.mip_count > 1 ? mip_filter : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(context, unit, wrap, wrap, wrap, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}
} // namespace

bool LevelPipeline::initialize_program(Program& program, const std::uint8_t* vpo_data,
    const std::uint8_t* fpo_data, bool has_detail)
{
    program = {};
    program.has_detail = has_detail;
    program.vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(vpo_data));
    program.fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(fpo_data));

    rsxVertexProgramGetUCode(program.vpo, &program.vp_ucode, &program.vp_ucode_size);
    program.mvp_const = rsxVertexProgramGetConst(program.vpo, "mvp");
    program.fog_plane_const = rsxVertexProgramGetConst(program.vpo, "fog_plane");
    if (has_detail)
    {
        program.eye_position_const = rsxVertexProgramGetConst(program.vpo, "eye_position");
        program.detail_params_const = rsxVertexProgramGetConst(program.vpo, "detail_params");
    }
    program.position_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexPosition");
    program.texcoord_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexTexCoord");
    program.lightmap_program_attrib = rsxVertexProgramGetAttrib(program.vpo, "vertexLightmap");

    rsxFragmentProgramGetUCode(program.fpo, &program.fp_ucode, &program.fp_ucode_size);
    program.alpha_test_const = rsxFragmentProgramGetConst(program.fpo, "alphaTest");
    program.fog_colour_const = rsxFragmentProgramGetConst(program.fpo, "fog_color");
    program.diffuse_attrib = rsxFragmentProgramGetAttrib(program.fpo, "diffuseMap");
    program.sun_attrib = rsxFragmentProgramGetAttrib(program.fpo, "sunMap");
    program.hemi_attrib = rsxFragmentProgramGetAttrib(program.fpo, "hemiMap");
    if (has_detail)
        program.detail_attrib = rsxFragmentProgramGetAttrib(program.fpo, "detailMap");

    if (program.mvp_const == nullptr || program.fog_plane_const == nullptr ||
        program.alpha_test_const == nullptr || program.fog_colour_const == nullptr ||
        program.position_program_attrib == nullptr ||
        program.texcoord_program_attrib == nullptr ||
        program.lightmap_program_attrib == nullptr || program.diffuse_attrib == nullptr ||
        program.sun_attrib == nullptr || program.hemi_attrib == nullptr ||
        (has_detail && (program.eye_position_const == nullptr ||
            program.detail_params_const == nullptr || program.detail_attrib == nullptr)))
    {
        m_error = "level shader is missing a uniform, attribute or sampler";
        return false;
    }

    program.m_position_attrib = program.position_program_attrib->index;
    program.m_texcoord_attrib = program.texcoord_program_attrib->index;
    program.m_lightmap_attrib = program.lightmap_program_attrib->index;
    program.m_diffuse_unit = program.diffuse_attrib->index;
    program.m_sun_unit = program.sun_attrib->index;
    program.m_hemi_unit = program.hemi_attrib->index;
    if (has_detail)
        program.m_detail_unit = program.detail_attrib->index;

    program.fp_buffer = static_cast<u32*>(rsxMemalign(64, program.fp_ucode_size));
    if (program.fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for level fragment constants";
        return false;
    }
    std::memcpy(program.fp_buffer, program.fp_ucode, program.fp_ucode_size);
    if (rsxAddressToOffset(program.fp_buffer, &program.fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for level fragment constants";
        return false;
    }
    return true;
}

bool LevelPipeline::initialize(gcmContextData* context)
{
    m_error = nullptr;
    m_ready = false;
    if (context == nullptr)
    {
        m_error = "null RSX context";
        return false;
    }
    m_context = context;

    if (!initialize_program(m_detail, level_vpo, level_fpo, true))
        return false;
    if (!initialize_program(m_base, level_base_vpo, level_base_fpo, false))
        return false;
    m_active = &m_detail;
    m_detail_program_active = true;
    m_ready = true;
    return true;
}

void LevelPipeline::upload_active_constants()
{
    if (m_active == nullptr)
        return;
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->mvp_const, m_mvp);
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->fog_plane_const,
        m_fog_plane);
    if (m_active->has_detail)
    {
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->eye_position_const,
            m_eye_position);
        rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->detail_params_const,
            m_detail_params);
    }
    const float alpha[4] = { m_alpha_test, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->alpha_test_const, alpha,
        m_active->fp_offset, GCM_LOCATION_RSX);
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->fog_colour_const,
        m_fog_colour, m_active->fp_offset, GCM_LOCATION_RSX);
}

void LevelPipeline::load_active_program()
{
    if (m_active == nullptr)
        return;
    rsxLoadVertexProgram(m_context, m_active->vpo, m_active->vp_ucode);
    upload_active_constants();
}

void LevelPipeline::begin_frame(u32 width, u32 height)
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
    rsxSetZMinMaxControl(m_context, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetUserClipPlaneControl(m_context, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetDepthTestEnable(m_context, GCM_TRUE);
    rsxSetDepthFunc(m_context, GCM_LESS);
    rsxSetDepthWriteEnable(m_context, 1);
    rsxSetBlendEnable(m_context, GCM_FALSE);
    rsxSetBlendEquation(m_context, GCM_FUNC_ADD, GCM_FUNC_ADD);
    // The sky and tree passes run before the level pass each frame and bind
    // their own textures on the shared RSX texture units (sky cube and tree
    // diffuse on unit 0, tree detail on unit 1 during the detail preflight).
    // Cached unit state from the previous frame therefore cannot be trusted:
    // a level draw asking for the neutral lightmap would skip its bind and
    // sample whatever the other pass left on the unit (for the first MT2
    // ground draws that is a stale lightmap / tree texture, which renders the
    // whole batch black). Invalidate per frame; binds still coalesce within a
    // frame.
    for (int i = 0; i < kTextureUnitCount; ++i)
        m_bound_valid[i] = false;
    load_active_program();
}

void LevelPipeline::set_mvp(const float mvp[16])
{
    if (!m_ready)
        return;
    std::memcpy(m_mvp, mvp, sizeof(m_mvp));
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->mvp_const, m_mvp);
}

void LevelPipeline::set_fog(const float plane[4], const float colour[4])
{
    if (!m_ready)
        return;
    std::memcpy(m_fog_plane, plane, sizeof(m_fog_plane));
    std::memcpy(m_fog_colour, colour, sizeof(m_fog_colour));
    rsxSetVertexProgramParameter(m_context, m_active->vpo, m_active->fog_plane_const,
        m_fog_plane);
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->fog_colour_const,
        m_fog_colour, m_active->fp_offset, GCM_LOCATION_RSX);
}

void LevelPipeline::set_alpha_test(float threshold)
{
    if (!m_ready)
        return;
    m_alpha_test = threshold;
    const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_active->fpo, m_active->alpha_test_const, values,
        m_active->fp_offset, GCM_LOCATION_RSX);
}

void LevelPipeline::set_blend_mode(LevelBlend blend)
{
    if (!m_ready)
        return;
    switch (blend)
    {
    case LevelBlend::opaque:
        rsxSetBlendEnable(m_context, GCM_FALSE);
        break;
    case LevelBlend::alpha:
        rsxSetBlendEnable(m_context, GCM_TRUE);
        rsxSetBlendFunc(m_context, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA,
            GCM_ONE_MINUS_SRC_ALPHA);
        break;
    case LevelBlend::add:
        rsxSetBlendEnable(m_context, GCM_TRUE);
        rsxSetBlendFunc(m_context, GCM_SRC_ALPHA, GCM_ONE, GCM_ONE, GCM_ONE);
        break;
    case LevelBlend::multiply:
        rsxSetBlendEnable(m_context, GCM_TRUE);
        rsxSetBlendFunc(m_context, GCM_ZERO, GCM_SRC_COLOR, GCM_ZERO, GCM_SRC_ALPHA);
        break;
    }
}

void LevelPipeline::set_depth_write(bool enable)
{
    if (!m_ready)
        return;
    rsxSetDepthWriteEnable(m_context, enable ? 1 : 0);
}

void LevelPipeline::set_detail(const float eye_position[4], const float detail_params[4])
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
}

void LevelPipeline::use_detail_program(bool detail)
{
    if (!m_ready)
        return;
    Program* target = detail ? &m_detail : &m_base;
    if (m_active == target)
        return;
    m_active = target;
    m_detail_program_active = detail;
    load_active_program();
}

void LevelPipeline::bind_textures(const Texture2D& diffuse, const Texture2D& sun,
    const Texture2D& hemi, const Texture2D& detail)
{
    if (!m_ready)
        return;
    struct Binding
    {
        u8 unit;
        const Texture2D* texture;
        u8 wrap;
        u8 filter;
    };
    // Detail sits right at the texture-fetch budget on the level pass, and
    // lightmaps are smooth enough that bilinear-with-nearest-mip is visually
    // equivalent to trilinear; only the diffuse map keeps trilinear filtering.
    const Binding bindings[4] = {
        { static_cast<u8>(m_active->m_diffuse_unit), &diffuse, GCM_TEXTURE_REPEAT,
            GCM_TEXTURE_LINEAR_MIPMAP_LINEAR },
        { static_cast<u8>(m_active->m_sun_unit), &sun, GCM_TEXTURE_CLAMP_TO_EDGE,
            GCM_TEXTURE_LINEAR_MIPMAP_NEAREST },
        { static_cast<u8>(m_active->m_hemi_unit), &hemi, GCM_TEXTURE_CLAMP_TO_EDGE,
            GCM_TEXTURE_LINEAR_MIPMAP_NEAREST },
        { static_cast<u8>(m_detail.m_detail_unit), &detail, GCM_TEXTURE_REPEAT,
            GCM_TEXTURE_LINEAR_MIPMAP_NEAREST },
    };
    const int count = m_active->has_detail ? 4 : 3;
    for (int i = 0; i < count; ++i)
    {
        const Binding& binding = bindings[i];
        if (binding.unit >= kTextureUnitCount)
            continue;
        const Texture2D& texture = *binding.texture;
        if (m_bound_valid[binding.unit] &&
            same_texture(m_bound_texture[binding.unit], texture) &&
            m_bound_wrap[binding.unit] == binding.wrap &&
            m_bound_filter[binding.unit] == binding.filter)
            continue;
        bind_unit(m_context, binding.unit, texture, binding.wrap, binding.filter);
        m_bound_texture[binding.unit] = texture;
        m_bound_valid[binding.unit] = true;
        m_bound_wrap[binding.unit] = binding.wrap;
        m_bound_filter[binding.unit] = binding.filter;
    }
}

void LevelPipeline::set_scissor(u32 x, u32 y, u32 width, u32 height)
{
    if (!m_ready)
        return;
    rsxSetScissor(m_context, static_cast<u16>(x), static_cast<u16>(y), static_cast<u16>(width),
        static_cast<u16>(height));
}

void LevelPipeline::draw(const BasicMesh& mesh)
{
    if (!m_ready || mesh.vertex_count == 0 || mesh.index_count == 0)
        return;
    const u32 stride = mesh.vertex_stride != 0 ? mesh.vertex_stride : ps3geom::kFloatVertexStride;
    if (stride > 0xffu)
        return;
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->m_position_attrib), 0,
        mesh.vertex_offset, static_cast<u8>(stride), 3, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->m_texcoord_attrib), 0,
        mesh.vertex_offset + 12, static_cast<u8>(stride), 2, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_active->m_lightmap_attrib), 0,
        mesh.vertex_offset + 20, static_cast<u8>(stride), 2, GCM_VERTEX_DATA_TYPE_F32,
        GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_active->fpo, m_active->fp_offset,
        GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, mesh.index_offset, mesh.index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}
} // namespace ps3render
