#include "rsx_pipeline.h"

#include "rsx_texture.h"

#include <rsx/rsx.h>

#include <cstring>
#include <vector>

extern "C"
{
    extern const std::uint8_t basic_vpo[];
    extern const std::uint8_t basic_fpo[];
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
}

bool BasicPipeline::initialize(gcmContextData* context)
{
    m_error = nullptr;
    m_ready = false;
    if (context == nullptr)
    {
        m_error = "null RSX context";
        return false;
    }
    m_context = context;

    m_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(basic_vpo));
    m_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(basic_fpo));

    rsxVertexProgramGetUCode(m_vpo, &m_vp_ucode, &m_vp_ucode_size);
    m_mvp_const = rsxVertexProgramGetConst(m_vpo, "mvp");
    m_position_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexPosition");
    m_texcoord_program_attrib = rsxVertexProgramGetAttrib(m_vpo, "vertexTexCoord");

    rsxFragmentProgramGetUCode(m_fpo, &m_fp_ucode, &m_fp_ucode_size);
    m_tint_const = rsxFragmentProgramGetConst(m_fpo, "tint");
    m_alpha_test_const = rsxFragmentProgramGetConst(m_fpo, "alphaTest");
    m_diffuse_attrib = rsxFragmentProgramGetAttrib(m_fpo, "diffuseMap");

    if (m_mvp_const == nullptr || m_position_program_attrib == nullptr ||
        m_texcoord_program_attrib == nullptr || m_tint_const == nullptr ||
        m_alpha_test_const == nullptr || m_diffuse_attrib == nullptr)
    {
        m_error = "basic shader is missing a uniform, attribute or sampler";
        return false;
    }

    m_position_attrib = m_position_program_attrib->index;
    m_texcoord_attrib = m_texcoord_program_attrib->index;
    m_texture_unit = m_diffuse_attrib->index;

    m_fp_buffer = static_cast<u32*>(rsxMemalign(64, m_fp_ucode_size));
    if (m_fp_buffer == nullptr)
    {
        m_error = "out of RSX memory for basic fragment constants";
        return false;
    }
    std::memcpy(m_fp_buffer, m_fp_ucode, m_fp_ucode_size);
    if (rsxAddressToOffset(m_fp_buffer, &m_fp_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for basic fragment constants";
        return false;
    }

    m_ready = true;
    return true;
}

void BasicPipeline::begin_frame(u32 width, u32 height)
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

void BasicPipeline::set_mvp(const float mvp[16])
{
    if (!m_ready)
        return;
    rsxSetVertexProgramParameter(m_context, m_vpo, m_mvp_const, mvp);
}

void BasicPipeline::set_tint(const float tint[4])
{
    if (!m_ready)
        return;
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_tint_const, tint, m_fp_offset, GCM_LOCATION_RSX);
}

void BasicPipeline::set_alpha_test(float threshold)
{
    if (!m_ready)
        return;
    const float values[4] = { threshold, 0.0f, 0.0f, 0.0f };
    rsxSetFragmentProgramParameter(m_context, m_fpo, m_alpha_test_const, values, m_fp_offset,
        GCM_LOCATION_RSX);
}

void BasicPipeline::bind_texture(const BasicTexture& texture)
{
    if (!m_ready || texture.width == 0 || texture.height == 0 || texture.pitch == 0)
        return;

    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = static_cast<u8>(GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN);
    description.mipmap = 1;
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = GCM_FALSE;
    description.remap = kTextureRemap;
    description.width = texture.width;
    description.height = texture.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = texture.pitch;
    description.offset = texture.offset;

    rsxLoadTexture(m_context, static_cast<u8>(m_texture_unit), &description);
    rsxTextureControl(m_context, static_cast<u8>(m_texture_unit), GCM_TRUE, 0 << 8, 0 << 8,
        GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(m_context, static_cast<u8>(m_texture_unit), 0, GCM_TEXTURE_NEAREST,
        GCM_TEXTURE_NEAREST, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(m_context, static_cast<u8>(m_texture_unit), GCM_TEXTURE_CLAMP_TO_EDGE,
        GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

void BasicPipeline::draw(const BasicMesh& mesh)
{
    if (!m_ready || mesh.vertex_count == 0 || mesh.index_count == 0)
        return;

    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_position_attrib), 0, mesh.vertex_offset,
        static_cast<u8>(kBasicVertexStride), 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(m_context, static_cast<u8>(m_texcoord_attrib), 0, mesh.vertex_offset + 12,
        static_cast<u8>(kBasicVertexStride), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(m_context, m_fpo, m_fp_offset, GCM_LOCATION_RSX);
    rsxDrawIndexArray(m_context, GCM_TYPE_TRIANGLES, mesh.index_offset, mesh.index_count,
        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
}

bool BasicPipeline::upload_mesh(const BasicVertex* vertices, u32 vertex_count, const u16* indices,
    u32 index_count, BasicMesh& out)
{
    out = {};
    if (!m_ready || vertices == nullptr || indices == nullptr || vertex_count == 0 ||
        vertex_count > 0xffffu || index_count == 0 || (index_count % 3) != 0)
    {
        m_error = "invalid mesh arguments";
        return false;
    }

    const std::size_t vertex_bytes = static_cast<std::size_t>(vertex_count) * kBasicVertexStride;
    const std::size_t index_bytes = static_cast<std::size_t>(index_count) * sizeof(u16);
    void* vertex_memory = rsxMemalign(128, static_cast<u32>(vertex_bytes));
    void* index_memory = rsxMemalign(128, static_cast<u32>(index_bytes));
    if (vertex_memory == nullptr || index_memory == nullptr)
    {
        m_error = "out of RSX memory for mesh buffers";
        return false;
    }
    std::memcpy(vertex_memory, vertices, vertex_bytes);
    std::memcpy(index_memory, indices, index_bytes);

    BasicMesh mesh;
    mesh.vertex_count = vertex_count;
    mesh.index_count = index_count;
    if (rsxAddressToOffset(vertex_memory, &mesh.vertex_offset) != 0 ||
        rsxAddressToOffset(index_memory, &mesh.index_offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for mesh buffers";
        return false;
    }
    out = mesh;
    return true;
}

bool BasicPipeline::upload_a8r8g8b8_texture(const void* dds_payload, std::size_t size, u16 width,
    u16 height, BasicTexture& out)
{
    out = {};
    if (!m_ready || dds_payload == nullptr || width == 0 || height == 0)
    {
        m_error = "invalid texture arguments";
        return false;
    }
    const std::size_t expected = static_cast<std::size_t>(width) * height * 4;
    if (size != expected)
    {
        m_error = "texture payload size mismatch";
        return false;
    }

    std::vector<std::uint8_t> converted(static_cast<const std::uint8_t*>(dds_payload),
        static_cast<const std::uint8_t*>(dds_payload) + size);
    if (ps3tex::swap_payload(converted.data(), converted.size(), 4) != converted.size())
    {
        m_error = "texture payload is not a whole number of 4-byte texels";
        return false;
    }

    void* memory = rsxMemalign(128, static_cast<u32>(size));
    if (memory == nullptr)
    {
        m_error = "out of RSX memory for texture";
        return false;
    }
    std::memcpy(memory, converted.data(), size);

    BasicTexture texture;
    texture.pitch = static_cast<u32>(width) * 4;
    texture.width = width;
    texture.height = height;
    if (rsxAddressToOffset(memory, &texture.offset) != 0)
    {
        m_error = "rsxAddressToOffset failed for texture";
        return false;
    }
    out = texture;
    rsxInvalidateTextureCache(m_context, GCM_INVALIDATE_TEXTURE);
    return true;
}
} // namespace ps3render
