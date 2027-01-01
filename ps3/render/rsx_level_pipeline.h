/*
 * Shared PS3 RSX level program pipeline.
 *
 * Binds the level vertex/fragment program (ps3/render/shaders/level.{vcg,fcg})
 * for ps3geom::FloatVertex meshes: position + diffuse UV + lightmap UV
 * (28-byte stride) with diffuse, sun-lightmap and hemi-lightmap samplers and
 * per-vertex weather fog. The basic program stays in rsx_pipeline for the
 * simple bring-up tests.
 */
#ifndef PS3_RENDER_RSX_LEVEL_PIPELINE_H
#define PS3_RENDER_RSX_LEVEL_PIPELINE_H

#include "rsx_pipeline.h"
#include "level_material.h"
#include "rsx_texture2d.h"

#include <rsx/rsx.h>

#include <cstdint>

namespace ps3render
{
class LevelPipeline
{
public:
    LevelPipeline() = default;
    ~LevelPipeline() = default;

    LevelPipeline(const LevelPipeline&) = delete;
    LevelPipeline& operator=(const LevelPipeline&) = delete;

    bool initialize(gcmContextData* context);
    bool ready() const { return m_ready; }
    const char* last_error() const { return m_error; }

    void begin_frame(u32 width, u32 height);
    void set_mvp(const float mvp[16]);
    void set_fog(const float plane[4], const float colour[4]);
    void set_alpha_test(float threshold);
    void set_blend_mode(LevelBlend blend);
    void set_depth_write(bool enable);
    void set_detail(const float eye_position[4], const float detail_params[4]);
    void bind_textures(const Texture2D& diffuse, const Texture2D& sun, const Texture2D& hemi,
        const Texture2D& detail);
    void draw(const BasicMesh& mesh);
    void set_scissor(u32 x, u32 y, u32 width, u32 height);

    u32 position_attrib() const { return m_position_attrib; }
    u32 texcoord_attrib() const { return m_texcoord_attrib; }
    u32 lightmap_attrib() const { return m_lightmap_attrib; }
    u32 diffuse_unit() const { return m_diffuse_unit; }
    u32 sun_unit() const { return m_sun_unit; }
    u32 hemi_unit() const { return m_hemi_unit; }
    u32 detail_unit() const { return m_detail_unit; }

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
    rsxProgramConst* m_fog_plane_const = nullptr;
    rsxProgramConst* m_eye_position_const = nullptr;
    rsxProgramConst* m_detail_params_const = nullptr;
    rsxProgramConst* m_alpha_test_const = nullptr;
    rsxProgramConst* m_fog_colour_const = nullptr;
    rsxProgramAttrib* m_position_program_attrib = nullptr;
    rsxProgramAttrib* m_texcoord_program_attrib = nullptr;
    rsxProgramAttrib* m_lightmap_program_attrib = nullptr;
    rsxProgramAttrib* m_diffuse_attrib = nullptr;
    rsxProgramAttrib* m_sun_attrib = nullptr;
    rsxProgramAttrib* m_hemi_attrib = nullptr;
    rsxProgramAttrib* m_detail_attrib = nullptr;
    u32 m_position_attrib = 0;
    u32 m_texcoord_attrib = 0;
    u32 m_lightmap_attrib = 0;
    u32 m_diffuse_unit = 0;
    u32 m_sun_unit = 0;
    u32 m_hemi_unit = 0;
    u32 m_detail_unit = 0;
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_LEVEL_PIPELINE_H
