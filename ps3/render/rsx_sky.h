/*
 * Shared PS3 RSX sky pass.
 *
 * Draws the R1 single-cubemap sky (ps3/render/shaders/sky.{vcg,fcg}) as one
 * full-screen triangle with depth test/write and blending off. The caller
 * supplies the camera forward/right/up rays with tan(fov/2) and aspect already
 * folded into right/up, the cube map uploaded through rsx_texture2d.cpp, and
 * the R1 sky colour. The fragment program applies the X-Ray half-box sky
 * projection and returns sky_color * texCUBE(cube, direction) * 2.
 */
#ifndef PS3_RENDER_RSX_SKY_H
#define PS3_RENDER_RSX_SKY_H

#include "rsx_texture2d.h"

#include <rsx/rsx.h>

#include <cstdint>

namespace ps3render
{
class SkyPipeline
{
public:
    SkyPipeline() = default;
    ~SkyPipeline() = default;

    SkyPipeline(const SkyPipeline&) = delete;
    SkyPipeline& operator=(const SkyPipeline&) = delete;

    bool initialize(gcmContextData* context);
    bool ready() const { return m_ready; }
    const char* last_error() const { return m_error; }

    void begin_frame(u32 width, u32 height);
    // `rotation_radians` is the weather preset's sky_rotation: the engine
    // rotates the sky box about Y by this angle (Fmatrix::rotateY), so the
    // world rays are transformed into box space before the cube lookup.
    void draw(const Texture2D& cube, const float forward[3], const float right[3],
        const float up[3], const float colour[3], float rotation_radians = 0.0f);
    // R1 sky2 two-cube rule: lerp(cube0, cube1, blend), both with the same
    // half-box sky direction and sky_color * 2. blend 0 selects cube0, 1 cube1.
    void draw_blended(const Texture2D& cube0, const Texture2D& cube1,
        const float forward[3], const float right[3], const float up[3],
        const float colour[3], float rotation_radians, float blend);

    u32 position_attrib() const { return m_position_attrib; }
    u32 sky_texture_unit() const { return m_texture_unit; }
    u32 blend_texture_unit0() const { return m_blend_texture_unit0; }
    u32 blend_texture_unit1() const { return m_blend_texture_unit1; }

private:
    gcmContextData* m_context = nullptr;
    rsxVertexProgram* m_vpo = nullptr;
    rsxFragmentProgram* m_fpo = nullptr;
    rsxFragmentProgram* m_blend_fpo = nullptr;
    void* m_vp_ucode = nullptr;
    u32 m_vp_ucode_size = 0;
    void* m_fp_ucode = nullptr;
    u32 m_fp_ucode_size = 0;
    void* m_blend_fp_ucode = nullptr;
    u32 m_blend_fp_ucode_size = 0;
    u32* m_fp_buffer = nullptr;
    u32 m_fp_offset = 0;
    u32* m_blend_fp_buffer = nullptr;
    u32 m_blend_fp_offset = 0;
    rsxProgramConst* m_forward_const = nullptr;
    rsxProgramConst* m_right_const = nullptr;
    rsxProgramConst* m_up_const = nullptr;
    rsxProgramConst* m_colour_const = nullptr;
    rsxProgramConst* m_blend_colour_const = nullptr;
    rsxProgramConst* m_blend_factor_const = nullptr;
    rsxProgramAttrib* m_position_program_attrib = nullptr;
    rsxProgramAttrib* m_sky_sampler_attrib = nullptr;
    rsxProgramAttrib* m_blend_sampler0_attrib = nullptr;
    rsxProgramAttrib* m_blend_sampler1_attrib = nullptr;
    u32 m_position_attrib = 0;
    u32 m_texture_unit = 0;
    u32 m_blend_texture_unit0 = 0;
    u32 m_blend_texture_unit1 = 0;
    u32 m_vertex_offset = 0;
    bool m_ready = false;
    const char* m_error = nullptr;
};
class CloudPipeline
{
public:
    CloudPipeline() = default;
    ~CloudPipeline() = default;

    CloudPipeline(const CloudPipeline&) = delete;
    CloudPipeline& operator=(const CloudPipeline&) = delete;

    bool initialize(gcmContextData* context);
    bool ready() const { return m_ready; }
    const char* last_error() const { return m_error; }

    // `dome_scale` multiplies the engine dome half-extents (10, 0.4, 10).
    // The angular shape is unchanged; callers with a near plane larger than
    // the default dome's 0.4 m height scale the dome out past it.
    void draw(const Texture2D& clouds, const float eye[3], const float view_projection[16],
        const float colour[4], float rotation_radians, float time_seconds,
        float dome_scale = 1.0f);
    // R1 clouds.ps two-texture rule: sample both textures at both scrolling
    // layers and blend the two sums by blend (0 = clouds0, 1 = clouds1).
    void draw_blended(const Texture2D& clouds0, const Texture2D& clouds1,
        const float eye[3], const float view_projection[16], const float colour[4],
        float rotation_radians, float time_seconds, float dome_scale, float blend);

    u32 position_attrib() const { return m_position_attrib; }
    u32 clouds_texture_unit() const { return m_texture_unit; }
    u32 blend_texture_unit0() const { return m_blend_texture_unit0; }
    u32 blend_texture_unit1() const { return m_blend_texture_unit1; }

private:
    gcmContextData* m_context = nullptr;
    rsxVertexProgram* m_vpo = nullptr;
    rsxFragmentProgram* m_fpo = nullptr;
    rsxFragmentProgram* m_blend_fpo = nullptr;
    void* m_vp_ucode = nullptr;
    u32 m_vp_ucode_size = 0;
    void* m_fp_ucode = nullptr;
    u32 m_fp_ucode_size = 0;
    void* m_blend_fp_ucode = nullptr;
    u32 m_blend_fp_ucode_size = 0;
    u32* m_fp_buffer = nullptr;
    u32 m_fp_offset = 0;
    u32* m_blend_fp_buffer = nullptr;
    u32 m_blend_fp_offset = 0;
    rsxProgramConst* m_view_projection_const = nullptr;
    rsxProgramConst* m_eye_const = nullptr;
    rsxProgramConst* m_params_const = nullptr;
    rsxProgramConst* m_scroll_const = nullptr;
    rsxProgramConst* m_colour_const = nullptr;
    rsxProgramConst* m_blend_const = nullptr;
    rsxProgramAttrib* m_position_program_attrib = nullptr;
    rsxProgramAttrib* m_clouds_sampler_attrib = nullptr;
    rsxProgramAttrib* m_blend_sampler0_attrib = nullptr;
    rsxProgramAttrib* m_blend_sampler1_attrib = nullptr;
    u32 m_position_attrib = 0;
    u32 m_texture_unit = 0;
    u32 m_blend_texture_unit0 = 0;
    u32 m_blend_texture_unit1 = 0;
    u32 m_vertex_offset = 0;
    u32 m_index_offset = 0;
    u32 m_index_count = 0;
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_SKY_H
