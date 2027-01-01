#include "rsx_sky.h"

#include <rsx/rsx.h>

#include <cmath>
#include <cstring>

extern "C"
{
    extern const std::uint8_t sky_vpo[];
    extern const std::uint8_t sky_fpo[];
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

// Full-screen clip-space triangle; only .xy reach the ray reconstruction.
const float kSkyVertices[3][4] =
{
    { -1.0f, -1.0f, 1.0f, 1.0f },
    { 3.0f, -1.0f, 1.0f, 1.0f },
    { -1.0f, 3.0f, 1.0f, 1.0f },
};
} // namespace

bool SkyPipeline::initialize(gcmContextData* context)
{
    m_error = nullptr;
    m_ready = false;
    if (context == nullptr)
    {
        m_error = "null RSX context";
        return false;
    }
    m_context = context;

    m_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(sky_vpo));
    m_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(sky_fpo));
    rsxVertexProgramGetUCode(m_vpo, &m_vp_ucode, &m_vp_ucode_size);
    m_forward_const = rsxVertexProgramGetConst(m_vpo, "sky_forward");
    m_right_const = rsxVertexProgramGetConst(m_vpo, "sky_right");
    m_up_const = rsxVertexProgramGetConst(m_vpo, "sky_up");
    m_position_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "clipPosition");

    rsxFragmentProgramGetUCode(m_fpo, &m_fp_ucode, &m_fp_ucode_size);
    m_colour_const = rsxFragmentProgramGetConst(m_fpo, "sky_color");
    m_sky_sampler_attrib = rsxFragmentProgramGetAttrib(m_fpo, "skyMap");

    if (m_forward_const == nullptr || m_right_const == nullptr || m_up_const == nullptr ||
        m_position_program_attrib == nullptr || m_colour_const == nullptr ||
        m_sky_sampler_attrib == nullptr)
    {
        m_error = "sky shader is missing a uniform, attribute or sampler";
        return false;
    }
    m_position_attrib = m_position_program_attrib->index;
    m_texture_unit = m_sky_sampler_attrib->index;

    m_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_fp_ucode_size));
    if (m_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for sky fragment constants";
        return false;
    }
    std::memcpy(m_fp_buffer, m_fp_ucode, m_fp_ucode_size);
    if (rsxAddressToOffset(m_fp_buffer, &m_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for sky fragment constants";
        return false;
    }

    void* vertices = rsxMemalign(128, sizeof(kSkyVertices));
    if (vertices == nullptr)
    {
        m_error = "out of RSX memory for the sky triangle";
        return false;
    }
    std::memcpy(vertices, kSkyVertices, sizeof(kSkyVertices));
    if (rsxAddressToOffset(vertices, &m_vertex_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for the sky triangle";
        return false;
    }

    m_ready = true;
    return true;
}

void SkyPipeline::begin_frame(u32 width, u32 height)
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
    rsxSetBlendEnable(m_context, GCM_FALSE);
    rsxSetDepthTestEnable(m_context, GCM_FALSE);
    rsxSetDepthWriteEnable(m_context, 0);
    rsxLoadVertexProgram(m_context, m_vpo, m_vp_ucode);
}

void SkyPipeline::draw(const Texture2D& cube, const float forward[3], const float right[3],
    const float up[3], const float colour[3], float rotation_radians)
{
    if (!m_ready || cube.width == 0 || cube.height == 0 || cube.pitch == 0)
        return;

    // Fmatrix::rotateY(angle) maps box local -> world with rows
    // (cos,0,-sin), (0,1,0), (sin,0,cos) for D3D row vectors; transform the
    // world-space view basis by its transpose so the cube sees box-local rays.
    float rotated_forward[3] = { forward[0], forward[1], forward[2] };
    float rotated_right[3] = { right[0], right[1], right[2] };
    float rotated_up[3] = { up[0], up[1], up[2] };
    if (rotation_radians != 0.0f)
    {
        const float c = std::cos(rotation_radians);
        const float s = std::sin(rotation_radians);
        auto rotate_y_inverse = [c, s](const float in[3], float out[3]) {
            out[0] = in[0] * c - in[2] * s;
            out[1] = in[1];
            out[2] = in[0] * s + in[2] * c;
        };
        rotate_y_inverse(forward, rotated_forward);
        rotate_y_inverse(right, rotated_right);
        rotate_y_inverse(up, rotated_up);
    }

    rsxSetDepthTestEnable(m_context, GCM_FALSE);
    rsxSetDepthWriteEnable(m_context, 0);
    rsxSetBlendEnable(m_context, GCM_FALSE);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);

    rsxSetVertexProgramParameter(m_context, m_vpo, m_forward_const, rotated_forward);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_right_const, rotated_right);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_up_const, rotated_up);
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_colour_const, colour, m_fp_offset,
        GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_fpo, m_fp_offset, GCM_LOCATION_RSX);

    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = static_cast<u8>(cube.gcm_format | GCM_TEXTURE_FORMAT_LIN);
    description.mipmap = static_cast<u8>(cube.mip_count);
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = cube.cubemap ? GCM_TRUE : GCM_FALSE;
    description.remap = kTextureRemap;
    description.width = cube.width;
    description.height = cube.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = cube.pitch;
    description.offset = cube.offset;

    rsxLoadTexture(m_context, static_cast<u8>(m_texture_unit), &description);
    rsxTextureControl(m_context, static_cast<u8>(m_texture_unit), GCM_TRUE, 0,
        static_cast<u16>(cube.max_lod << 8), GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(m_context, static_cast<u8>(m_texture_unit), 0,
        cube.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(m_context, static_cast<u8>(m_texture_unit), GCM_TEXTURE_CLAMP_TO_EDGE,
        GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, m_vertex_offset, 16, 4,
        GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawVertexArray(m_context, GCM_TYPE_TRIANGLES, 0, 3);

    rsxSetDepthTestEnable(m_context, GCM_TRUE);
    rsxSetDepthWriteEnable(m_context, 1);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);
    rsxSetCullFace(m_context, GCM_CULL_BACK);
}
} // namespace ps3render
