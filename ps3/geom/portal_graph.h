/*
 * Sector/portal graph built from a parsed level and a conservative visibility
 * traversal (portal planes, frustum clipping and per-portal frustum narrowing).
 *
 * This is the shared, xrCore-free part of the proper port's portal traversal:
 * it mirrors the math in
 *   openxray/src/Layers/xrRender/r__sector.cpp          (CPortal::setup)
 *   openxray/src/Layers/xrRender/r__sector_traversal.cpp (portal plane facing,
 *       frustum sphere test, SSA, portal polygon clipping, child frustum)
 * without depending on the renderer, DirectX or xrCore. The renderer can feed
 * its view-projection frustum and draw only the returned sectors.
 *
 * Conventions:
 *  - portal plane normal matches CPortal::setup: positive classify(view) means
 *    the viewer is on the sector_front side, so traversal goes to sector_back;
 *    negative goes to sector_front.
 *  - clip planes use the ps3geom::Frustum convention (inside is a*x+b*y+c*z+d
 *    >= 0) so frustum_from_view_projection() can be passed directly.
 *  - portal triangles/vertices are copied unchanged; no game assets are
 *    required to test the graph/traversal (tools/portal-selftest.cpp).
 */
#ifndef PS3GEOM_PORTAL_GRAPH_H
#define PS3GEOM_PORTAL_GRAPH_H

#include "level_format.h"

#include <cstdint>
#include <string>
#include <vector>

namespace ps3geom
{
struct PortalGeometry
{
    bool valid = false;
    std::uint16_t sector_front = 0;
    std::uint16_t sector_back = 0;
    std::uint32_t vertex_count = 0;
    float vertices[6][3] = {};

    float center[3] = {};
    float radius = 0.0f;
    float normal[3] = {}; // unit plane normal, positive = sector_front side
    float plane_d = 0.0f; // dot(normal, point)
};

struct PortalGraph
{
    // Same size/indexing as Level::portals; invalid entries have valid=false.
    std::vector<PortalGeometry> portals;

    // Per sector (same size as Level::sectors), the incident valid portals.
    std::vector<std::vector<std::uint32_t>> sector_portals;

    // Connected component id per sector (each isolated sector is a component).
    std::vector<std::uint32_t> sector_component;
    std::uint32_t component_count = 0;
    std::size_t invalid_portals = 0;

    std::vector<std::string> warnings;
    std::string error; // non-empty only for a failed build
};

// Builds the graph from a parsed level. Malformed portals / sector references
// are reported in warnings and left out of the graph; this returns false only
// when the level cannot be represented (e.g. a portal index/sector id cannot
// fit the graph). The level is not modified.
bool build_portal_graph(const Level& level, PortalGraph& out);

struct PortalScissor
{
    float min_x = 0.0f;
    float min_y = 0.0f;
    float max_x = 1.0f;
    float max_y = 1.0f;
    float depth = 0.0f;
};

struct PortalTraversalParams
{
    // CPortalTraverser::VQ_SSA threshold: portals whose r^2 / dist^2 projected
    // by the plane dot product is below this are skipped. 0 disables the test.
    float ssa_discard = 0.0f;
    // Optional safety cap on stack entries (0 means no extra cap).
    std::size_t max_stack = 0;
    // Optional row-major view-projection matrix (column vector, same convention
    // as frustum_from_view_projection): when set, portal scissor rectangles are
    // computed in [0,1] screen space (x right, y down) and intersected with the
    // parent scissor, mirroring CPortalTraverser::VQ_SCISSOR.
    const float* view_projection = nullptr;
};

struct SectorScissor
{
    std::uint32_t sector = 0;
    PortalScissor scissor;
};

struct PortalVisit
{
    std::uint32_t portal = 0;
    std::uint32_t from_sector = 0;
    std::uint32_t to_sector = 0;
    float ssa = 0.0f;
};

struct PortalTraversalResult
{
    std::vector<std::uint32_t> sectors; // unique visible sectors, start first
    std::vector<PortalVisit> portals;   // portals actually traversed
    // Populated when params.view_projection != nullptr: one entry per sector
    // stack visit (engine CSector::r_scissors equivalent).
    std::vector<SectorScissor> scissors;
};

// Traverses from start_sector for a camera at view inside view_frustum.
// Returns false only for invalid arguments (missing start/frustum or a graph
// whose sector list does not match); an empty portal graph is a valid result
// containing just start_sector.
bool traverse_portal_graph(const PortalGraph& graph, std::uint32_t start_sector,
    const float view[3], const Frustum& view_frustum,
    const PortalTraversalParams& params, PortalTraversalResult& out);

// Sector membership built from the visual hierarchy: each sector's root
// visual is walked through OGF_CHILDREN_L nodes (MT1/MT6) to the leaf visuals
// with geometry containers. The renderer uses this to restrict drawing to the
// sectors returned by traverse_portal_graph().
struct SectorBounds
{
    bool valid = false;
    float bb_min[3] = {};
    float bb_max[3] = {};
};

struct SectorScene
{
    // One list per sector of leaf visual indices (into Level::visuals) with a
    // geometry container; a visual shared by two sectors appears in both.
    std::vector<std::vector<std::uint32_t>> sector_visuals;
    std::vector<SectorBounds> sector_bounds;
    // First sector that owns each leaf visual, or kNoSectorVisual.
    std::vector<std::uint32_t> visual_sector;
    std::uint32_t leaf_entries = 0;
    std::uint32_t unique_visuals = 0;
    std::uint32_t cycle_edges = 0;
    std::uint32_t out_of_range_children = 0;
    std::vector<std::string> warnings; // capped; counts above are complete
    std::string error; // non-empty only for a failed build
};

constexpr std::uint32_t kNoSectorVisual = 0xffffffffu;

// Walks every sector's visual tree. Cycles and out-of-range child/root ids are
// counted and warned about, never followed forever. Returns false only when
// the level cannot be represented; an empty visual graph is still valid.
bool build_sector_scene(const Level& level, SectorScene& out);

} // namespace ps3geom

#endif // PS3GEOM_PORTAL_GRAPH_H
