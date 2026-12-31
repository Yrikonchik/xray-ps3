/*
 * Shared PS3 RSX bring-up pipeline: one textured, tinted triangle-list program
 * plus RSX-local vertex/index buffers and a linear A8R8G8B8 texture upload.
 *
 * This is the first geometry/shader slice on top of the RSX renderer module
 * (ps3/render/rsx_renderer.cpp). It owns only the GPU resources and draw
 * calls; the renderer module owns the video mode, display buffers, depth
 * buffer and flips. The compiled shader blobs are
 * ps3/render/shaders/basic_shaders.c (original sources basic.{vcg,fcg}).
 *
 * Vertex layout (20 bytes, the demo's level layout prefix):
 *   byte  0: float3 position
 *   byte 12: float2 texcoord
 *
 * The pipeline does not allocate or free the renderer's host buffer and keeps
 * its small RSX allocations for process lifetime like PSL1GHT's rsxtest
 * sample and ps3_demo.
 */
#ifndef PS3_RENDER_RSX_PIPELINE_H
#define PS3_RENDER_RSX_PIPELINE_H

#include <rsx/rsx.h>

#include <cstddef>
#include <cstdint>

namespace ps3render
{
struct BasicVertex
{
    float position[3];
    float texcoord[2];
};

constexpr u32 kBasicVertexStride = 20;

struct BasicMesh
{
    u32 vertex_offset = 0;
    u32 vertex_count = 0;
    u32 index_offset = 0;
    u32 index_count = 0;
};

struct BasicTexture
{
    u32 offset = 0;
    u32 pitch = 0;
    u16 width = 0;
    u16 height = 0;
};

class BasicPipeline
{
public:
    BasicPipeline() = default;
    ~BasicPipeline() = default;

    BasicPipeline(const BasicPipeline&) = delete;
    BasicPipeline& operator=(const BasicPipeline&) = delete;

    // Resolves the basic vertex/fragment programs and copies the fragment
    // program microcode into an RSX-local constant buffer. The context must
    // already be initialized by rsxInit().
    bool initialize(gcmContextData* context);
    bool ready() const { return m_ready; }

    // Sets the viewport/scissor/depth/blend state and loads the vertex program
    // for the current render target size. Call after IRender::Clear() and
    // before the per-draw state setters.
    void begin_frame(u32 width, u32 height);

    void set_mvp(const float mvp[16]);
    void set_tint(const float tint[4]);
    void set_alpha_test(float threshold);
    void bind_texture(const BasicTexture& texture);
    void draw(const BasicMesh& mesh);

    // Copies a host vertex/index pair into RSX-local memory. Indices are u16,
    // so vertex_count must be <= 65535; index_count is a multiple of 3.
    bool upload_mesh(const BasicVertex* vertices, u32 vertex_count, const u16* indices,
        u32 index_count, BasicMesh& out);

    // Uploads a single-level A8R8G8B8 texture from a little-endian DDS payload
    // (BGRA byte order, as stored by .dds and the X-Ray archive). The payload
    // is converted to the RSX byte order with ps3tex::swap_payload() and
    // copied into RSX-local memory.
    bool upload_a8r8g8b8_texture(const void* dds_payload, std::size_t size, u16 width, u16 height,
        BasicTexture& out);

    u32 position_attrib() const { return m_position_attrib; }
    u32 texcoord_attrib() const { return m_texcoord_attrib; }
    u32 texture_unit() const { return m_texture_unit; }
    const char* last_error() const { return m_error; }

private:
    gcmContextData* m_context = nullptr;
    rsxVertexProgram* m_vpo = nullptr;
    rsxFragmentProgram* m_fpo = nullptr;
    void* m_vp_ucode = nullptr;
    u32 m_vp_ucode_size = 0;
    void* m_fp_ucode = nullptr;
    u32 m_fp_ucode_size = 0;
    u32* m_fp_buffer = nullptr;
    u32 m_fp_offset = 0;
    rsxProgramConst* m_mvp_const = nullptr;
    rsxProgramConst* m_tint_const = nullptr;
    rsxProgramConst* m_alpha_test_const = nullptr;
    rsxProgramAttrib* m_diffuse_attrib = nullptr;
    rsxProgramAttrib* m_position_program_attrib = nullptr;
    rsxProgramAttrib* m_texcoord_program_attrib = nullptr;
    u32 m_position_attrib = 0;
    u32 m_texcoord_attrib = 0;
    u32 m_texture_unit = 0;
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_PIPELINE_H
