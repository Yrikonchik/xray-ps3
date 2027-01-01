/*
 * Shared PS3 RSX instanced tree geometry and pipeline (MT7 static / MT11
 * progressive visuals).
 *
 * Tree visuals reference shared model containers in level.geom and carry an
 * OGF_TREEDEF2 transform plus two _5color lighting blocks. upload_tree_geometry
 * repacks each unique model into ps3geom::TreeVertex (40-byte position, UV,
 * decoded normal, hemisphere base and wind fraction) in one RSX vertex buffer,
 * copies each model's index range (MT11 uses its coarsest OGF_SWICONTAINER
 * window) into one RSX index buffer, and emits one TreeDraw instance per
 * visual. TreePipeline draws the R1 flora lighting/fog/alpha-cutout program
 * (ps3/render/shaders/tree.{vcg,fcg}).
 *
 * Wind displacement and bark detail maps are left for later slices.
 */
#ifndef PS3_RENDER_RSX_TREES_H
#define PS3_RENDER_RSX_TREES_H

#include "level_format.h"
#include "portal_graph.h"
#include "rsx_texture2d.h"

#include <rsx/rsx.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ps3render
{
struct TreeDraw
{
    u32 vertex_offset = 0; // RSX byte offset of this model's first vertex
    u32 vertex_count = 0;
    u32 index_offset = 0; // RSX byte offset of this model's index range
    u32 index_count = 0;
    u16 shader_id = 0;
    u32 sector = ps3geom::kNoSectorVisual;
    bool alpha_test = false;
    float model_matrix[16] = {}; // column-vector M^T from tree_model_matrix
    float raw_scale[5] = {};     // OGF_TREEDEF2 _5color blocks as stored
    float raw_bias[5] = {};
    float sphere_center[3] = {};
    float sphere_radius = 0.0f;
};

struct TreeMesh
{
    std::vector<TreeDraw> draws;
    u32 models = 0;
    u32 total_vertices = 0;
    u32 total_indices = 0;
    u64 total_triangles = 0; // sum over instances at their submitted window
    u32 skipped = 0;
};

// Reads/repacks/uploads all MT7/MT11 tree models and instances through the same
// geometry Reader that produced `geometry`. `scene` optionally maps visuals to
// sectors for portal/sector culling. Returns false with a reason in *error only
// on data/upload failure; an empty tree set (no MT7/MT11 visuals) succeeds.
bool upload_tree_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, TreeMesh& out, std::string* error = nullptr,
    const ps3geom::SectorScene* scene = nullptr);

class TreePipeline
{
public:
    TreePipeline() = default;
    ~TreePipeline() = default;

    TreePipeline(const TreePipeline&) = delete;
    TreePipeline& operator=(const TreePipeline&) = delete;

    bool initialize(gcmContextData* context);
    bool ready() const { return m_ready; }
    const char* last_error() const { return m_error; }

    void begin_frame(u32 width, u32 height);
    void set_view_projection(const float mvp[16]);
    void set_environment(const float ambient[3], const float hemi[4], const float sun[3],
        const float sun_dir[3]);
    void set_fog(const float plane[4], const float colour[4]);
    void set_scissor(u32 x, u32 y, u32 width, u32 height);
    void set_detail(const float eye_position[4], const float detail_params[4]);
    void set_wind(const float wave[4], const float wind[4], const float consts[4]);
    void use_programs(bool detail, bool wind);
    bool detail_program_active() const { return m_detail_program_active; }
    bool wind_program_active() const { return m_wind_program_active; }
    void draw(const TreeDraw& tree, const Texture2D& diffuse, const Texture2D& detail);

    u32 position_attrib() const { return m_base.position_attrib; }
    u32 texcoord_attrib() const { return m_base.texcoord_attrib; }
    u32 normal_attrib() const { return m_base.normal_attrib; }
    u32 hemi_attrib() const { return m_base.hemi_attrib; }
    u32 texture_unit() const { return m_base.texture_unit; }
    u32 detail_unit() const { return m_detail.detail_unit; }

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
        rsxProgramConst* model_const = nullptr;
        rsxProgramConst* c_scale_const = nullptr;
        rsxProgramConst* c_bias_const = nullptr;
        rsxProgramConst* c_sun_const = nullptr;
        rsxProgramConst* hemi_color_const = nullptr;
        rsxProgramConst* sun_color_const = nullptr;
        rsxProgramConst* sun_dir_const = nullptr;
        rsxProgramConst* ambient_const = nullptr;
        rsxProgramConst* fog_plane_const = nullptr;
        rsxProgramConst* view_projection_const = nullptr;
        rsxProgramConst* eye_position_const = nullptr;
        rsxProgramConst* detail_params_const = nullptr;
        rsxProgramConst* wave_const = nullptr;
        rsxProgramConst* wind_const = nullptr;
        rsxProgramConst* consts_const = nullptr;
        rsxProgramConst* alpha_test_const = nullptr;
        rsxProgramConst* fog_colour_const = nullptr;
        rsxProgramAttrib* position_program_attrib = nullptr;
        rsxProgramAttrib* texcoord_program_attrib = nullptr;
        rsxProgramAttrib* normal_program_attrib = nullptr;
        rsxProgramAttrib* hemi_program_attrib = nullptr;
        rsxProgramAttrib* frac_program_attrib = nullptr;
        rsxProgramAttrib* diffuse_attrib = nullptr;
        rsxProgramAttrib* detail_attrib = nullptr;
        u32 position_attrib = 0;
        u32 texcoord_attrib = 0;
        u32 normal_attrib = 0;
        u32 hemi_attrib = 0;
        u32 frac_attrib = 0;
        u32 texture_unit = 0;
        u32 detail_unit = 0;
        bool has_detail = false;
        bool has_wind = false;
    };

    bool initialize_program(Program& program, const std::uint8_t* vpo_data,
        const std::uint8_t* fpo_data, bool has_detail, bool has_wind);
    void load_active_program();
    void upload_active_constants();

    gcmContextData* m_context = nullptr;
    Program m_base;
    Program m_detail;
    Program m_base_wind;
    Program m_detail_wind;
    Program* m_active = nullptr;
    bool m_detail_program_active = false;
    bool m_wind_program_active = false;
    float m_view_projection[16] = {};
    float m_ambient[4] = {};
    float m_hemi_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float m_sun_color[4] = {};
    float m_sun_dir[4] = {};
    float m_fog_plane[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float m_fog_colour[4] = {};
    float m_eye_position[4] = {};
    float m_detail_params[4] = { 1.0f, 1.0f, 0.0f, 1.0f };
    float m_wave[4] = {};
    float m_wind[4] = {};
    float m_consts[4] = { 1.0f / 2048.0f, 1.0f / 2048.0f, 0.0f, 0.0f };
    float m_alpha_test = -1.0f;
    static constexpr int kTextureUnitCount = 16;
    Texture2D m_bound_texture[kTextureUnitCount];
    bool m_bound_valid[kTextureUnitCount] = {};
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_TREES_H
