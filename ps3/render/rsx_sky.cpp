#include "rsx_sky.h"

#include <rsx/rsx.h>

#include <cmath>
#include <cstring>

extern "C"
{
    extern const std::uint8_t sky_vpo[];
    extern const std::uint8_t sky_fpo[];
    extern const std::uint8_t sky_blend_fpo[];
    extern const std::uint8_t clouds_vpo[];
    extern const std::uint8_t clouds_fpo[];
    extern const std::uint8_t clouds_blend_fpo[];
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

// xrHemisphere quality 2 (xrHemisphere.cpp: hemi_2 / hemi_2v): the cloud dome
// geometry used by the engine's CEnvironment::CloudsVerts/CloudsIndices.
const float kCloudVertices[91][3] =
{
    { 0.273268f, 0.961937f, -0.000000f },
    { 0.084444f, 0.961937f, 0.259892f },
    { 0.000000f, 1.000000f, -0.000000f },
    { 0.525730f, 0.850655f, -0.000000f },
    { 0.361805f, 0.894424f, 0.262865f },
    { 0.162460f, 0.850655f, 0.500000f },
    { -0.221077f, 0.961937f, 0.160622f },
    { -0.138196f, 0.894424f, 0.425324f },
    { -0.425324f, 0.850655f, 0.309015f },
    { -0.221077f, 0.961937f, -0.160623f },
    { -0.447212f, 0.894424f, -0.000001f },
    { -0.425324f, 0.850655f, -0.309017f },
    { 0.084445f, 0.961937f, -0.259892f },
    { -0.138196f, 0.894424f, -0.425327f },
    { 0.162460f, 0.850655f, -0.500000f },
    { 0.361805f, 0.894424f, -0.262865f },
    { 0.447212f, 0.723610f, 0.525730f },
    { 0.638195f, 0.723610f, 0.262865f },
    { 0.688194f, 0.525730f, 0.500000f },
    { -0.361801f, 0.723610f, 0.587784f },
    { -0.052786f, 0.723610f, 0.688187f },
    { -0.262865f, 0.525730f, 0.809013f },
    { -0.670822f, 0.723610f, -0.162460f },
    { -0.670822f, 0.723610f, 0.162458f },
    { -0.850647f, 0.525730f, -0.000001f },
    { -0.052786f, 0.723610f, -0.688194f },
    { -0.361801f, 0.723610f, -0.587788f },
    { -0.262865f, 0.525730f, -0.809021f },
    { 0.638195f, 0.723610f, -0.262865f },
    { 0.447212f, 0.723610f, -0.525734f },
    { 0.688194f, 0.525730f, -0.500000f },
    { 0.738174f, 0.674606f, -0.000000f },
    { 0.822617f, 0.505722f, -0.259892f },
    { 0.894424f, 0.447212f, -0.000000f },
    { 0.822617f, 0.505722f, 0.259892f },
    { 0.228109f, 0.674606f, 0.702049f },
    { 0.501377f, 0.505722f, 0.702049f },
    { 0.276394f, 0.447212f, 0.850647f },
    { 0.007032f, 0.505722f, 0.862671f },
    { -0.597195f, 0.674606f, 0.433887f },
    { -0.512752f, 0.505722f, 0.693779f },
    { -0.723602f, 0.447212f, 0.525730f },
    { -0.818275f, 0.505722f, 0.273266f },
    { -0.597195f, 0.674606f, -0.433887f },
    { -0.818275f, 0.505722f, -0.273268f },
    { -0.723602f, 0.447212f, -0.525734f },
    { -0.512753f, 0.505722f, -0.693779f },
    { 0.228109f, 0.674606f, -0.702049f },
    { 0.007032f, 0.505722f, -0.862671f },
    { 0.276394f, 0.447212f, -0.850655f },
    { 0.501377f, 0.505722f, -0.702049f },
    { 0.861801f, 0.276394f, 0.425323f },
    { 0.959251f, 0.232454f, 0.160622f },
    { 0.951057f, 0.000000f, 0.309017f },
    { 0.449184f, 0.232454f, 0.862671f },
    { 0.670822f, 0.276394f, 0.688187f },
    { 0.587788f, 0.000000f, 0.809013f },
    { -0.138196f, 0.276394f, 0.951057f },
    { 0.143665f, 0.232454f, 0.961937f },
    { 0.000000f, 0.000000f, 1.000000f },
    { -0.681641f, 0.232454f, 0.693779f },
    { -0.447212f, 0.276394f, 0.850647f },
    { -0.587784f, 0.000000f, 0.809013f },
    { -0.947212f, 0.276394f, 0.162458f },
    { -0.870460f, 0.232454f, 0.433887f },
    { -0.951057f, 0.000000f, 0.309015f },
    { -0.870460f, 0.232454f, -0.433887f },
    { -0.947212f, 0.276394f, -0.162460f },
    { -0.951057f, 0.000000f, -0.309017f },
    { -0.447212f, 0.276394f, -0.850655f },
    { -0.681641f, 0.232454f, -0.693779f },
    { -0.587784f, 0.000000f, -0.809021f },
    { 0.143665f, 0.232454f, -0.961937f },
    { -0.138196f, 0.276394f, -0.951057f },
    { 0.000000f, 0.000000f, -1.000000f },
    { 0.670822f, 0.276394f, -0.688194f },
    { 0.449188f, 0.232454f, -0.862671f },
    { 0.587788f, 0.000000f, -0.809013f },
    { 0.959251f, 0.232454f, -0.160623f },
    { 0.861801f, 0.276394f, -0.425327f },
    { 0.951057f, 0.000000f, -0.309017f },
    { 1.000000f, 0.000000f, -0.000000f },
    { 0.809021f, 0.000000f, 0.587784f },
    { 0.309017f, 0.000000f, 0.951057f },
    { -0.309015f, 0.000000f, 0.951057f },
    { -0.809013f, 0.000000f, 0.587784f },
    { -1.000000f, 0.000000f, -0.000001f },
    { -0.809013f, 0.000000f, -0.587788f },
    { -0.309015f, 0.000000f, -0.951057f },
    { 0.309017f, 0.000000f, -0.951057f },
    { 0.809021f, 0.000000f, -0.587788f }
};
const u16 kCloudIndices[480] =
{
    0, 1, 2, 3, 4, 0, 4, 1, 0, 4, 5, 1, 1, 6, 2,
    5, 7, 1, 7, 6, 1, 7, 8, 6, 6, 9, 2, 8, 10, 6,
    10, 9, 6, 10, 11, 9, 9, 12, 2, 11, 13, 9, 13, 12, 9,
    13, 14, 12, 12, 0, 2, 14, 15, 12, 15, 0, 12, 15, 3, 0,
    16, 17, 18, 5, 4, 16, 4, 17, 16, 4, 3, 17, 19, 20, 21,
    8, 7, 19, 7, 20, 19, 7, 5, 20, 22, 23, 24, 11, 10, 22,
    10, 23, 22, 10, 8, 23, 25, 26, 27, 14, 13, 25, 13, 26, 25,
    13, 11, 26, 28, 29, 30, 3, 15, 28, 15, 29, 28, 15, 14, 29,
    28, 31, 3, 30, 32, 28, 32, 31, 28, 32, 33, 31, 31, 17, 3,
    33, 34, 31, 34, 17, 31, 34, 18, 17, 16, 35, 5, 18, 36, 16,
    36, 35, 16, 36, 37, 35, 35, 20, 5, 37, 38, 35, 38, 20, 35,
    38, 21, 20, 19, 39, 8, 21, 40, 19, 40, 39, 19, 40, 41, 39,
    39, 23, 8, 41, 42, 39, 42, 23, 39, 42, 24, 23, 22, 43, 11,
    24, 44, 22, 44, 43, 22, 44, 45, 43, 43, 26, 11, 45, 46, 43,
    46, 26, 43, 46, 27, 26, 25, 47, 14, 27, 48, 25, 48, 47, 25,
    48, 49, 47, 47, 29, 14, 49, 50, 47, 50, 29, 47, 50, 30, 29,
    51, 52, 53, 18, 34, 51, 34, 52, 51, 34, 33, 52, 54, 55, 56,
    37, 36, 54, 36, 55, 54, 36, 18, 55, 57, 58, 59, 21, 38, 57,
    38, 58, 57, 38, 37, 58, 60, 61, 62, 41, 40, 60, 40, 61, 60,
    40, 21, 61, 63, 64, 65, 24, 42, 63, 42, 64, 63, 42, 41, 64,
    66, 67, 68, 45, 44, 66, 44, 67, 66, 44, 24, 67, 69, 70, 71,
    27, 46, 69, 46, 70, 69, 46, 45, 70, 72, 73, 74, 49, 48, 72,
    48, 73, 72, 48, 27, 73, 75, 76, 77, 30, 50, 75, 50, 76, 75,
    50, 49, 76, 78, 79, 80, 33, 32, 78, 32, 79, 78, 32, 30, 79,
    78, 52, 33, 80, 81, 78, 81, 52, 78, 81, 53, 52, 51, 55, 18,
    53, 82, 51, 82, 55, 51, 82, 56, 55, 54, 58, 37, 56, 83, 54,
    83, 58, 54, 83, 59, 58, 57, 61, 21, 59, 84, 57, 84, 61, 57,
    84, 62, 61, 60, 64, 41, 62, 85, 60, 85, 64, 60, 85, 65, 64,
    63, 67, 24, 65, 86, 63, 86, 67, 63, 86, 68, 67, 66, 70, 45,
    68, 87, 66, 87, 70, 66, 87, 71, 70, 69, 73, 27, 71, 88, 69,
    88, 73, 69, 88, 74, 73, 72, 76, 49, 74, 89, 72, 89, 76, 72,
    89, 77, 76, 75, 79, 30, 77, 90, 75, 90, 79, 75, 90, 80, 79
};
} // namespace

namespace
{
void bind_sky_cube(gcmContextData* context, u32 unit, const Texture2D& cube)
{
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

    rsxLoadTexture(context, static_cast<u8>(unit), &description);
    rsxTextureControl(context, static_cast<u8>(unit), GCM_TRUE, 0,
        static_cast<u16>(cube.max_lod << 8), GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(context, static_cast<u8>(unit), 0,
        cube.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(context, static_cast<u8>(unit), GCM_TEXTURE_CLAMP_TO_EDGE,
        GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

void bind_cloud_texture(gcmContextData* context, u32 unit, const Texture2D& clouds)
{
    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = static_cast<u8>(clouds.gcm_format | GCM_TEXTURE_FORMAT_LIN);
    description.mipmap = static_cast<u8>(clouds.mip_count);
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = GCM_FALSE;
    description.remap = kTextureRemap;
    description.width = clouds.width;
    description.height = clouds.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = clouds.pitch;
    description.offset = clouds.offset;

    rsxLoadTexture(context, static_cast<u8>(unit), &description);
    rsxTextureControl(context, static_cast<u8>(unit), GCM_TRUE, 0,
        static_cast<u16>(clouds.max_lod << 8), GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(context, static_cast<u8>(unit), 0,
        clouds.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(context, static_cast<u8>(unit), GCM_TEXTURE_REPEAT,
        GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

void rotate_sky_basis(const float forward[3], const float right[3], const float up[3],
    float rotation_radians, float out_forward[3], float out_right[3], float out_up[3])
{
    for (int axis = 0; axis < 3; ++axis)
    {
        out_forward[axis] = forward[axis];
        out_right[axis] = right[axis];
        out_up[axis] = up[axis];
    }
    if (rotation_radians == 0.0f)
        return;
    const float c = std::cos(rotation_radians);
    const float s = std::sin(rotation_radians);
    auto rotate_y_inverse = [c, s](const float in[3], float out[3]) {
        out[0] = in[0] * c - in[2] * s;
        out[1] = in[1];
        out[2] = in[0] * s + in[2] * c;
    };
    rotate_y_inverse(forward, out_forward);
    rotate_y_inverse(right, out_right);
    rotate_y_inverse(up, out_up);
}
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

    m_blend_fpo = reinterpret_cast<rsxFragmentProgram*>(
        const_cast<std::uint8_t*>(sky_blend_fpo));
    rsxFragmentProgramGetUCode(m_blend_fpo, &m_blend_fp_ucode, &m_blend_fp_ucode_size);
    m_blend_colour_const = rsxFragmentProgramGetConst(m_blend_fpo, "sky_color");
    m_blend_factor_const = rsxFragmentProgramGetConst(m_blend_fpo, "sky_blend");
    m_blend_sampler0_attrib = rsxFragmentProgramGetAttrib(m_blend_fpo, "skyMap0");
    m_blend_sampler1_attrib = rsxFragmentProgramGetAttrib(m_blend_fpo, "skyMap1");

    if (m_forward_const == nullptr || m_right_const == nullptr || m_up_const == nullptr ||
        m_position_program_attrib == nullptr || m_colour_const == nullptr ||
        m_sky_sampler_attrib == nullptr || m_blend_colour_const == nullptr ||
        m_blend_factor_const == nullptr || m_blend_sampler0_attrib == nullptr ||
        m_blend_sampler1_attrib == nullptr)
    {
        m_error = "sky shader is missing a uniform, attribute or sampler";
        return false;
    }
    m_position_attrib = m_position_program_attrib->index;
    m_texture_unit = m_sky_sampler_attrib->index;
    m_blend_texture_unit0 = m_blend_sampler0_attrib->index;
    m_blend_texture_unit1 = m_blend_sampler1_attrib->index;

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
    m_blend_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_blend_fp_ucode_size));
    if (m_blend_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for blended sky fragment constants";
        return false;
    }
    std::memcpy(m_blend_fp_buffer, m_blend_fp_ucode, m_blend_fp_ucode_size);
    if (rsxAddressToOffset(m_blend_fp_buffer, &m_blend_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for blended sky fragment constants";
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
    float rotated_forward[3];
    float rotated_right[3];
    float rotated_up[3];
    rotate_sky_basis(forward, right, up, rotation_radians, rotated_forward, rotated_right,
        rotated_up);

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

    bind_sky_cube(m_context, m_texture_unit, cube);

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, m_vertex_offset, 16, 4,
        GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawVertexArray(m_context, GCM_TYPE_TRIANGLES, 0, 3);

    rsxSetDepthTestEnable(m_context, GCM_TRUE);
    rsxSetDepthWriteEnable(m_context, 1);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);
    rsxSetCullFace(m_context, GCM_CULL_BACK);
}

void SkyPipeline::draw_blended(const Texture2D& cube0, const Texture2D& cube1,
    const float forward[3], const float right[3], const float up[3], const float colour[3],
    float rotation_radians, float blend)
{
    if (!m_ready || cube0.width == 0 || cube0.height == 0 || cube0.pitch == 0 ||
        cube1.width == 0 || cube1.height == 0 || cube1.pitch == 0)
        return;

    float rotated_forward[3];
    float rotated_right[3];
    float rotated_up[3];
    rotate_sky_basis(forward, right, up, rotation_radians, rotated_forward, rotated_right,
        rotated_up);

    rsxSetDepthTestEnable(m_context, GCM_FALSE);
    rsxSetDepthWriteEnable(m_context, 0);
    rsxSetBlendEnable(m_context, GCM_FALSE);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);

    rsxSetVertexProgramParameter(m_context, m_vpo, m_forward_const, rotated_forward);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_right_const, rotated_right);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_up_const, rotated_up);

    if (!(blend > 0.0f)) // also catches NaN
        blend = 0.0f;
    if (blend > 1.0f)
        blend = 1.0f;
    const float blend_factor[4] = { blend, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_blend_fpo, m_blend_colour_const, colour,
        m_blend_fp_offset, GCM_LOCATION_RSX);
    rsxSetFragmentProgramParameter(m_context, m_blend_fpo, m_blend_factor_const, blend_factor,
        m_blend_fp_offset, GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_blend_fpo, m_blend_fp_offset, GCM_LOCATION_RSX);

    bind_sky_cube(m_context, m_blend_texture_unit0, cube0);
    bind_sky_cube(m_context, m_blend_texture_unit1, cube1);

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, m_vertex_offset, 16, 4,
        GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawVertexArray(m_context, GCM_TYPE_TRIANGLES, 0, 3);

    rsxSetDepthTestEnable(m_context, GCM_TRUE);
    rsxSetDepthWriteEnable(m_context, 1);
    rsxSetCullFaceEnable(m_context, GCM_FALSE);
    rsxSetCullFace(m_context, GCM_CULL_BACK);
}


bool CloudPipeline::initialize(gcmContextData* context)
{
    m_error = nullptr;
    m_ready = false;
    if (context == nullptr)
    {
        m_error = "null RSX context";
        return false;
    }
    m_context = context;

    m_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(clouds_vpo));
    m_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(clouds_fpo));
    rsxVertexProgramGetUCode(m_vpo, &m_vp_ucode, &m_vp_ucode_size);
    m_view_projection_const = rsxVertexProgramGetConst(m_vpo, "view_projection");
    m_eye_const = rsxVertexProgramGetConst(m_vpo, "eye_position");
    m_params_const = rsxVertexProgramGetConst(m_vpo, "clouds_params");
    m_scroll_const = rsxVertexProgramGetConst(m_vpo, "clouds_scroll");
    m_colour_const = rsxVertexProgramGetConst(m_vpo, "clouds_colour");
    m_position_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexPosition");

    rsxFragmentProgramGetUCode(m_fpo, &m_fp_ucode, &m_fp_ucode_size);
    m_clouds_sampler_attrib = rsxFragmentProgramGetAttrib(m_fpo, "cloudsMap");

    m_blend_fpo = reinterpret_cast<rsxFragmentProgram*>(
        const_cast<std::uint8_t*>(clouds_blend_fpo));
    rsxFragmentProgramGetUCode(m_blend_fpo, &m_blend_fp_ucode, &m_blend_fp_ucode_size);
    m_blend_const = rsxFragmentProgramGetConst(m_blend_fpo, "clouds_blend");
    m_blend_sampler0_attrib = rsxFragmentProgramGetAttrib(m_blend_fpo, "cloudsMap0");
    m_blend_sampler1_attrib = rsxFragmentProgramGetAttrib(m_blend_fpo, "cloudsMap1");

    if (m_view_projection_const == nullptr || m_eye_const == nullptr ||
        m_params_const == nullptr || m_scroll_const == nullptr ||
        m_colour_const == nullptr || m_position_program_attrib == nullptr ||
        m_clouds_sampler_attrib == nullptr || m_blend_const == nullptr ||
        m_blend_sampler0_attrib == nullptr || m_blend_sampler1_attrib == nullptr)
    {
        m_error = "cloud shader is missing a uniform, attribute or sampler";
        return false;
    }
    m_position_attrib = m_position_program_attrib->index;
    m_texture_unit = m_clouds_sampler_attrib->index;
    m_blend_texture_unit0 = m_blend_sampler0_attrib->index;
    m_blend_texture_unit1 = m_blend_sampler1_attrib->index;

    m_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_fp_ucode_size));
    if (m_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for cloud fragment constants";
        return false;
    }
    std::memcpy(m_fp_buffer, m_fp_ucode, m_fp_ucode_size);
    if (rsxAddressToOffset(m_fp_buffer, &m_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for cloud fragment constants";
        return false;
    }
    m_blend_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_blend_fp_ucode_size));
    if (m_blend_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for blended cloud fragment constants";
        return false;
    }
    std::memcpy(m_blend_fp_buffer, m_blend_fp_ucode, m_blend_fp_ucode_size);
    if (rsxAddressToOffset(m_blend_fp_buffer, &m_blend_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for blended cloud fragment constants";
        return false;
    }

    void* vertices = rsxMemalign(128, sizeof(kCloudVertices));
    if (vertices == nullptr)
    {
        m_error = "out of RSX memory for cloud vertices";
        return false;
    }
    std::memcpy(vertices, kCloudVertices, sizeof(kCloudVertices));
    if (rsxAddressToOffset(vertices, &m_vertex_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for cloud vertices";
        return false;
    }

    void* indices = rsxMemalign(128, sizeof(kCloudIndices));
    if (indices == nullptr)
    {
        m_error = "out of RSX memory for cloud indices";
        return false;
    }
    std::memcpy(indices, kCloudIndices, sizeof(kCloudIndices));
    if (rsxAddressToOffset(indices, &m_index_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for cloud indices";
        return false;
    }
    m_index_count = sizeof(kCloudIndices) / sizeof(kCloudIndices[0]);
    m_ready = true;
    return true;
}

namespace
{
void set_cloud_draw_state(gcmContextData* context)
{
    rsxSetDepthTestEnable(context, GCM_FALSE);
    rsxSetDepthWriteEnable(context, 0);
    rsxSetBlendEnable(context, GCM_TRUE);
    rsxSetBlendFunc(context, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA,
        GCM_ONE_MINUS_SRC_ALPHA);
    rsxSetCullFaceEnable(context, GCM_FALSE);
}

void restore_cloud_draw_state(gcmContextData* context)
{
    rsxSetBlendEnable(context, GCM_FALSE);
    rsxSetDepthTestEnable(context, GCM_TRUE);
    rsxSetDepthWriteEnable(context, 1);
    rsxSetCullFaceEnable(context, GCM_FALSE);
    rsxSetCullFace(context, GCM_CULL_BACK);
}

} // namespace

void CloudPipeline::draw(const Texture2D& clouds, const float eye[3],
    const float view_projection[16], const float colour[4], float rotation_radians,
    float time_seconds, float dome_scale)
{
    if (!m_ready || clouds.width == 0 || clouds.height == 0 || clouds.pitch == 0)
        return;

    set_cloud_draw_state(m_context);
    rsxLoadVertexProgram(m_context, m_vpo, m_vp_ucode);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_view_projection_const, view_projection);
    const float eye_position[4] = { eye[0], eye[1], eye[2], 1.0f };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_eye_const, eye_position);
    const float params[4] = { std::cos(rotation_radians), std::sin(rotation_radians),
        10.0f * dome_scale, 0.4f * dome_scale };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_params_const, params);
    // timers.z = t / 10; CLOUD_SPEED0 = 0.1, CLOUD_SPEED1 = 0.05; wind
    // directions d0/d1 from the engine's wd0/wd1 setHP(pi/4 / 3pi/8, 0).
    const float d0x = -0.70710678f;
    const float d0z = 0.70710678f;
    const float d1x = -0.92387953f;
    const float d1z = 0.38268343f;
    const float scroll_time = time_seconds * 0.1f;
    const float scroll[4] = { d0x * scroll_time * 0.1f, d0z * scroll_time * 0.1f,
        d1x * scroll_time * 0.05f, d1z * scroll_time * 0.05f };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_scroll_const, scroll);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_colour_const, colour);

    rsxLoadFragmentProgramLocation(m_context, m_fpo, m_fp_offset, GCM_LOCATION_RSX);
    bind_cloud_texture(m_context, m_texture_unit, clouds);

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, m_vertex_offset, 12,
        3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, m_index_offset, m_index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
    restore_cloud_draw_state(m_context);
}

void CloudPipeline::draw_blended(const Texture2D& clouds0, const Texture2D& clouds1,
    const float eye[3], const float view_projection[16], const float colour[4],
    float rotation_radians, float time_seconds, float dome_scale, float blend)
{
    if (!m_ready || clouds0.width == 0 || clouds0.height == 0 || clouds0.pitch == 0 ||
        clouds1.width == 0 || clouds1.height == 0 || clouds1.pitch == 0)
        return;

    set_cloud_draw_state(m_context);
    rsxLoadVertexProgram(m_context, m_vpo, m_vp_ucode);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_view_projection_const, view_projection);
    const float eye_position[4] = { eye[0], eye[1], eye[2], 1.0f };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_eye_const, eye_position);
    const float params[4] = { std::cos(rotation_radians), std::sin(rotation_radians),
        10.0f * dome_scale, 0.4f * dome_scale };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_params_const, params);
    const float d0x = -0.70710678f;
    const float d0z = 0.70710678f;
    const float d1x = -0.92387953f;
    const float d1z = 0.38268343f;
    const float scroll_time = time_seconds * 0.1f;
    const float scroll[4] = { d0x * scroll_time * 0.1f, d0z * scroll_time * 0.1f,
        d1x * scroll_time * 0.05f, d1z * scroll_time * 0.05f };
    rsxSetVertexProgramParameter(m_context, m_vpo, m_scroll_const, scroll);
    rsxSetVertexProgramParameter(m_context, m_vpo, m_colour_const, colour);

    if (!(blend > 0.0f))
        blend = 0.0f;
    if (blend > 1.0f)
        blend = 1.0f;
    const float blend_value[4] = { blend, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_blend_fpo, m_blend_const, blend_value,
        m_blend_fp_offset, GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_blend_fpo, m_blend_fp_offset, GCM_LOCATION_RSX);
    bind_cloud_texture(m_context, m_blend_texture_unit0, clouds0);
    bind_cloud_texture(m_context, m_blend_texture_unit1, clouds1);

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, m_vertex_offset, 12,
        3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, m_index_offset, m_index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
    restore_cloud_draw_state(m_context);
}
} // namespace ps3render
