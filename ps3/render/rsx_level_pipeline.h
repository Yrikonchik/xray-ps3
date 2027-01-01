/*
 * Shared PS3 RSX level program pipeline.
 *
 * Binds the level vertex/fragment program pair for ps3geom::FloatVertex meshes:
 * position + diffuse UV + lightmap UV (28-byte stride), diffuse/sun/hemi
 * samplers, per-vertex weather fog and R1 material state. Two program variants
 * share the pipeline:
 *   - detail: 4 samplers with the textured detail map and per-vertex distance
 *     fade (ps3/render/shaders/level.{vcg,fcg});
 *   - base: 3 samplers without any detail work
 *     (ps3/render/shaders/level_base.{vcg,fcg}), used for level materials
 *     without a detail association and for draw groups entirely past the R1
 *     detail fade range where the detail factor is identically 1.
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
    void use_detail_program(bool detail);
    bool detail_program_active() const { return m_detail_program_active; }
    void bind_textures(const Texture2D& diffuse, const Texture2D& sun, const Texture2D& hemi,
        const Texture2D& detail);
    void draw(const BasicMesh& mesh);
    void set_scissor(u32 x, u32 y, u32 width, u32 height);

    u32 position_attrib() const { return m_detail.m_position_attrib; }
    u32 texcoord_attrib() const { return m_detail.m_texcoord_attrib; }
    u32 lightmap_attrib() const { return m_detail.m_lightmap_attrib; }
    u32 diffuse_unit() const { return m_detail.m_diffuse_unit; }
    u32 sun_unit() const { return m_detail.m_sun_unit; }
    u32 hemi_unit() const { return m_detail.m_hemi_unit; }
    u32 detail_unit() const { return m_detail.m_detail_unit; }
    u32 base_diffuse_unit() const { return m_base.m_diffuse_unit; }
    u32 base_sun_unit() const { return m_base.m_sun_unit; }
    u32 base_hemi_unit() const { return m_base.m_hemi_unit; }

private:
    struct Program
    {
        rsxVertexProgram* vpo = nullptr;
        rsxFragmentProgram* fpo = nullptr;
        void* vp_ucode = nullptr;
        u32 vp_ucode_size = 0;
        void* fp_ucode = nullptr;
        u32 fp_ucode_size = 0;
        u32* fp_buffer = nullptr;
        u32 fp_offset = 0;
        rsxProgramConst* mvp_const = nullptr;
        rsxProgramConst* fog_plane_const = nullptr;
        rsxProgramConst* eye_position_const = nullptr;
        rsxProgramConst* detail_params_const = nullptr;
        rsxProgramConst* alpha_test_const = nullptr;
        rsxProgramConst* fog_colour_const = nullptr;
        rsxProgramAttrib* position_program_attrib = nullptr;
        rsxProgramAttrib* texcoord_program_attrib = nullptr;
        rsxProgramAttrib* lightmap_program_attrib = nullptr;
        rsxProgramAttrib* diffuse_attrib = nullptr;
        rsxProgramAttrib* sun_attrib = nullptr;
        rsxProgramAttrib* hemi_attrib = nullptr;
        rsxProgramAttrib* detail_attrib = nullptr;
        u32 m_position_attrib = 0;
        u32 m_texcoord_attrib = 0;
        u32 m_lightmap_attrib = 0;
        u32 m_diffuse_unit = 0;
        u32 m_sun_unit = 0;
        u32 m_hemi_unit = 0;
        u32 m_detail_unit = 0;
        bool has_detail = false;
    };

    bool initialize_program(Program& program, const std::uint8_t* vpo_data,
        const std::uint8_t* fpo_data, bool has_detail);
    void load_active_program();
    void upload_active_constants();

    gcmContextData* m_context = nullptr;
    Program m_detail;
    Program m_base;
    Program* m_active = nullptr;
    bool m_detail_program_active = true;
    float m_mvp[16] = {};
    float m_fog_plane[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float m_fog_colour[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float m_alpha_test = 0.0f;
    float m_eye_position[4] = {};
    float m_detail_params[4] = { 1.0f, 1.0f, 0.0f, 1.0f };
    static constexpr int kTextureUnitCount = 16;
    Texture2D m_bound_texture[kTextureUnitCount];
    bool m_bound_valid[kTextureUnitCount] = {};
    u8 m_bound_wrap[kTextureUnitCount] = {};
    u8 m_bound_filter[kTextureUnitCount] = {};
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_LEVEL_PIPELINE_H
