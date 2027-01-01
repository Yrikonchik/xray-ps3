/*
 * Shared PS3 RSX level-geometry upload.
 *
 * Turns a parsed ps3geom::Geometry/Level pair into RSX-local vertex and index
 * buffers plus a draw list for the world-space leaf visuals (MT0 normal and
 * MT2 progressive), ready for ps3/render/rsx_pipeline.cpp.
 *
 * The conversion is the same one tools/level-verify.cpp checks on the host:
 * every vertex buffer is read through ps3geom::Reader, byte-swapped to RSX
 * order from its own declaration, repacked into 28-byte FloatVertex records
 * (position + diffuse UV + lightmap UV), and uploaded. MT0 visuals that share
 * a vertex buffer, shader and sector are batched into one merged index buffer
 * with v_base-rebased indices (big-endian u16). MT2 progressive visuals are
 * kept as one draw each so their inline OGF_SWIDATA LOD windows can be picked
 * per frame; each still stores its full rebased range and the window is a
 * sub-range of it. An index value outside the visual's container is rejected
 * rather than drawn as garbage.
 *
 * Trees/instanced visuals, renderer-side culling/LOD selection, lighting, fog
 * and transparency are deliberately left to later slices.
 */
#ifndef PS3_RENDER_RSX_LEVEL_H
#define PS3_RENDER_RSX_LEVEL_H

#include <rsx/rsx.h>

#include "level_format.h"
#include "portal_graph.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ps3render
{
struct LevelBuffer
{
    u32 offset = 0;
    u32 size = 0;
};

// One MT0 visual's index sub-range inside its merged group's index buffer.
// The renderer tests its bounding sphere for SSA discard and frustum culling
// and coalesces consecutive surviving ranges into draws.
struct LevelRange
{
    u32 dst_index = 0; // index offset from the start of the group's merged buffer
    u32 index_count = 0;
    float sphere_center[3] = {};
    float sphere_radius = 0.0f;
};

struct LevelDraw
{
    u32 vertex_offset = 0; // RSX byte offset of v_base
    u32 vertex_count = 0;
    u32 vertex_stride = 0;
    u32 index_offset = 0; // RSX byte offset of i_base
    u32 index_count = 0;
    u16 shader_id = 0;
    u8 type = 0;
    // First owning sector from SectorScene, or kNoSectorVisual for a group
    // that is not reachable from any sector root (always kept visible).
    u32 sector = ps3geom::kNoSectorVisual;
    float sphere_center[3] = {};
    float sphere_radius = 0.0f;
    // Axis-aligned bounds of the merged group's source visuals, for tighter
    // distance-based program selection (detail vs base shader).
    float bb_min[3] = {};
    float bb_max[3] = {};
    // MT2 progressive visuals are one draw each so the renderer can pick a
    // per-visual LOD window from LevelMesh::swi_windows (index offset + count).
    bool has_lod_windows = false;
    u32 swi_first_window = 0;
    u32 swi_window_count = 0;
    // MT0 merged draw: slice of LevelMesh::ranges (empty for MT2 draws).
    u32 first_range = 0;
    u32 range_count = 0;
};

struct LevelMesh
{
    std::vector<LevelBuffer> vertex_buffers;
    std::vector<LevelBuffer> index_buffers;
    std::vector<LevelDraw> draws;
    // Copy of Level::swi_windows referenced by the MT2 draws' LOD fields.
    std::vector<ps3geom::SwiWindow> swi_windows;
    // Per-visual MT0 ranges referenced by LevelDraw::first_range/range_count.
    std::vector<LevelRange> ranges;
    u64 total_vertices = 0;
    u64 total_indices = 0;
    u64 total_triangles = 0;
    u32 source_index_buffers = 0;
    u32 source_draws = 0;
    u32 unmapped_source_visuals = 0;
    u32 skipped_draws = 0;
};

// Reads/repacks/uploads every geometry buffer and builds the merged MT0/MT2
// draw list. `source` must be the level.geom Reader that produced `geometry`.
// When `scene` is supplied, visuals are grouped by (vertex buffer, shader,
// sector) so the renderer can skip draws belonging to invisible sectors; a
// visual not mapped to any sector is grouped under kNoSectorVisual and kept
// visible. Returns false with a reason in *error when a buffer cannot be read,
// converted or uploaded, or when no drawable visual remains.
bool upload_level_geometry(ps3geom::Reader& source, const ps3geom::Geometry& geometry,
    const ps3geom::Level& level, LevelMesh& out, std::string* error = nullptr,
    const ps3geom::SectorScene* scene = nullptr);
} // namespace ps3render

#endif // PS3_RENDER_RSX_LEVEL_H
