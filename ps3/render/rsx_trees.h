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
    void draw(const TreeDraw& tree, const Texture2D& diffuse);

    u32 position_attrib() const { return m_position_attrib; }
    u32 texcoord_attrib() const { return m_texcoord_attrib; }
    u32 normal_attrib() const { return m_normal_attrib; }
    u32 hemi_attrib() const { return m_hemi_attrib; }
    u32 texture_unit() const { return m_texture_unit; }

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
    rsxProgramConst* m_model_const = nullptr;
    rsxProgramConst* m_c_scale_const = nullptr;
    rsxProgramConst* m_c_bias_const = nullptr;
    rsxProgramConst* m_c_sun_const = nullptr;
    rsxProgramConst* m_hemi_color_const = nullptr;
    rsxProgramConst* m_sun_color_const = nullptr;
    rsxProgramConst* m_sun_dir_const = nullptr;
    rsxProgramConst* m_ambient_const = nullptr;
    rsxProgramConst* m_fog_plane_const = nullptr;
    rsxProgramConst* m_alpha_test_const = nullptr;
    rsxProgramConst* m_fog_colour_const = nullptr;
    rsxProgramAttrib* m_position_program_attrib = nullptr;
    rsxProgramAttrib* m_texcoord_program_attrib = nullptr;
    rsxProgramAttrib* m_normal_program_attrib = nullptr;
    rsxProgramAttrib* m_hemi_program_attrib = nullptr;
    rsxProgramAttrib* m_diffuse_attrib = nullptr;
    u32 m_position_attrib = 0;
    u32 m_texcoord_attrib = 0;
    u32 m_normal_attrib = 0;
    u32 m_hemi_attrib = 0;
    u32 m_texture_unit = 0;
    float m_view_projection[16] = {};
    float m_ambient[4] = {};
    float m_hemi_color[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float m_sun_color[4] = {};
    float m_sun_dir[4] = {};
    float m_fog_colour[4] = {};
    float m_alpha_test = -1.0f;
    Texture2D m_bound_texture;
    bool m_bound_valid = false;
    bool m_ready = false;
    const char* m_error = nullptr;
};
} // namespace ps3render

#endif // PS3_RENDER_RSX_TREES_H
