#include "rsx_level_pipeline.h"

#include "vertex_repack.h"

#include <rsx/rsx.h>

#include <cstring>

extern "C"
{
    extern const std::uint8_t level_vpo[];
    extern const std::uint8_t level_fpo[];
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

void bind_unit(gcmContextData* context, u8 unit, const Texture2D& texture, u8 wrap)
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
        texture.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(context, unit, wrap, wrap, wrap, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}
} // namespace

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

    m_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(level_vpo));
    m_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(level_fpo));
    rsxVertexProgramGetUCode(m_vpo, &m_vp_ucode, &m_vp_ucode_size);
    m_mvp_const = rsxVertexProgramGetConst(m_vpo, "mvp");
    m_fog_plane_const = rsxVertexProgramGetConst(m_vpo, "fog_plane");
    m_eye_position_const = rsxVertexProgramGetConst(m_vpo, "eye_position");
    m_detail_params_const = rsxVertexProgramGetConst(m_vpo, "detail_params");
    m_position_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexPosition");
    m_texcoord_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexTexCoord");
    m_lightmap_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexLightmap");

    rsxFragmentProgramGetUCode(m_fpo, &m_fp_ucode, &m_fp_ucode_size);
    m_alpha_test_const = rsxFragmentProgramGetConst(m_fpo, "alphaTest");
    m_fog_colour_const = rsxFragmentProgramGetConst(m_fpo, "fog_color");
    m_diffuse_attrib = rsxFragmentProgramGetAttrib(m_fpo, "diffuseMap");
    m_sun_attrib = rsxFragmentProgramGetAttrib(m_fpo, "sunMap");
    m_hemi_attrib = rsxFragmentProgramGetAttrib(m_fpo, "hemiMap");
    m_detail_attrib = rsxFragmentProgramGetAttrib(m_fpo, "detailMap");

    if (m_mvp_const == nullptr || m_fog_plane_const == nullptr || m_eye_position_const == nullptr ||
        m_detail_params_const == nullptr || m_alpha_test_const == nullptr ||
        m_fog_colour_const == nullptr || m_position_program_attrib == nullptr ||
        m_texcoord_program_attrib == nullptr || m_lightmap_program_attrib == nullptr ||
        m_diffuse_attrib == nullptr || m_sun_attrib == nullptr || m_hemi_attrib == nullptr ||
        m_detail_attrib == nullptr)
    {
        m_error = "level shader is missing a uniform, attribute or sampler";
        return false;
    }

    m_position_attrib = m_position_program_attrib->index;
    m_texcoord_attrib = m_texcoord_program_attrib->index;
    m_lightmap_attrib = m_lightmap_program_attrib->index;
    m_diffuse_unit = m_diffuse_attrib->index;
    m_sun_unit = m_sun_attrib->index;
    m_hemi_unit = m_hemi_attrib->index;
    m_detail_unit = m_detail_attrib->index;

    m_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_fp_ucode_size));
    if (m_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for level fragment constants";
        return false;
    }
    std::memcpy(m_fp_buffer, m_fp_ucode, m_fp_ucode_size);
    if (rsxAddressToOffset(m_fp_buffer, &m_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for level fragment constants";
        return false;
    }
    m_ready = true;
    return true;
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
    rsxLoadVertexProgram(m_context, m_vpo, m_vp_ucode);
}

void LevelPipeline::set_mvp(const float mvp[16])
{
    if (!m_ready)
        return;
    rsxSetVertexProgramParameter(m_context, m_vpo, m_mvp_const, mvp);
}

void LevelPipeline::set_fog(const float plane[4], const float colour[4])
{
    if (!m_ready)
        return;
    rsxSetVertexProgramParameter(m_context, m_vpo, m_fog_plane_const, plane);
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_fog_colour_const, colour, m_fp_offset,
        GCM_LOCATION_RSX);
}

void LevelPipeline::set_alpha_test(float threshold)
{
    if (!m_ready)
        return;
    const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_alpha_test_const, values, m_fp_offset,
        GCM_LOCATION_RSX);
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
    rsxSetVertexProgramParameter(m_context, m_vpo, m_eye_position_const, eye_position);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_detail_params_const, detail_params);
}

void LevelPipeline::bind_textures(const Texture2D& diffuse, const Texture2D& sun, const Texture2D& hemi,
    const Texture2D& detail)
{
    if (!m_ready)
        return;
    bind_unit(m_context, static_cast<u8>(m_diffuse_unit), diffuse, GCM_TEXTURE_REPEAT);
    bind_unit(m_context, static_cast<u8>(m_sun_unit), sun, GCM_TEXTURE_CLAMP_TO_EDGE);
    bind_unit(m_context, static_cast<u8>(m_hemi_unit), hemi, GCM_TEXTURE_CLAMP_TO_EDGE);
    bind_unit(m_context, static_cast<u8>(m_detail_unit), detail, GCM_TEXTURE_REPEAT);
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
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, mesh.vertex_offset,
        static_cast<u8>(stride), 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_texcoord_attrib), 0, mesh.vertex_offset + 12,
        static_cast<u8>(stride), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_lightmap_attrib), 0, mesh.vertex_offset + 20,
        static_cast<u8>(stride), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_fpo, m_fp_offset, GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, mesh.index_offset, mesh.index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}
} // namespace ps3render
