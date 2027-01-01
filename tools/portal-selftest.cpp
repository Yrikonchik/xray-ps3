/*
 * Host self-test for ps3/geom/portal_graph.cpp: portal normal/center/radius
 * setup, sector adjacency/components, portal plane facing, frustum clipping,
 * narrowed child frustums, SSA rejection and malformed-portal validation.
 *
 * Build:
 *   g++ -std=c++17 -O2 -Wall -Wextra -I ps3/geom \
 *       tools/portal-selftest.cpp ps3/geom/portal_graph.cpp \
 *       ps3/geom/level_format.cpp -o /tmp/portal-selftest
 */
#include "portal_graph.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace ps3geom;

namespace
{
int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* name)
{
    ++g_checks;
    if (condition)
        std::printf("ok     %s\n", name);
    else
    {
        ++g_failures;
        std::printf("FAILED %s\n", name);
    }
}

Portal make_quad(std::uint16_t front, std::uint16_t back, float x0, float x1,
    float y0, float y1, float z, bool flip_normal = false)
{
    Portal p;
    p.sector_front = front;
    p.sector_back = back;
    p.vertex_count = 4;
    const float xv[4] = {x0, x1, x1, x0};
    const float yv[4] = {y0, y0, y1, y1};
    for (int i = 0; i < 4; ++i)
    {
        p.vertices[i][0] = xv[i];
        p.vertices[i][1] = yv[i];
        p.vertices[i][2] = z;
    }
    if (flip_normal)
    {
        p.vertices[1][0] = x0;
        p.vertices[1][1] = y1;
        p.vertices[2][0] = x1;
        p.vertices[2][1] = y1;
        p.vertices[3][0] = x1;
        p.vertices[3][1] = y0;
    }
    return p;
}

void make_perspective_matrix(float near_plane, float far_plane, float m[16])
{
    std::memset(m, 0, 16 * sizeof(float));
    const float fov = 90.0f * 3.14159265f / 180.0f;
    const float f = 1.0f / std::tan(fov * 0.5f);
    m[0] = f;
    m[5] = f;
    m[10] = (far_plane + near_plane) / (near_plane - far_plane);
    m[11] = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
    m[14] = -1.0f;
}

Frustum make_perspective(float near_plane, float far_plane)
{
    float m[16];
    make_perspective_matrix(near_plane, far_plane, m);
    return frustum_from_view_projection(m);
}

Frustum make_open_frustum()
{
    // Six planes with distance +1 everywhere: nothing is culled, so portal
    // facing/adjacency can be tested without viewing-angle interactions.
    Frustum f = {};
    for (int i = 0; i < 6; ++i)
        f.planes[i][3] = 1.0f;
    return f;
}

Level make_scene()
{
    Level level;
    level.sectors.resize(5);
    level.sectors[0].portals = {0, 2, 3, 4};
    level.sectors[1].portals = {0, 1};
    level.sectors[2].portals = {1, 4};
    level.sectors[3].portals = {2};
    level.sectors[4].portals = {3};

    // 0: room 0 -> room 1, 2x2 portal at z=-10 (normal +Z, viewer at 0 is
    // on sector_front side).
    level.portals.push_back(make_quad(0, 1, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f));
    // 1: room 1 -> room 2 at z=-20, just outside the narrowed cone through
    // portal 0 (cone half-width at z=-20 is 2.0; this portal starts at 2.05).
    level.portals.push_back(make_quad(1, 2, 2.05f, 2.45f, -0.5f, 0.5f, -20.0f));
    // 2: room 0 -> room 3 at z=-10, straddling the 90-degree side plane x=10.
    level.portals.push_back(make_quad(0, 3, 9.0f, 11.0f, -1.0f, 1.0f, -10.0f));
    // 3: room 0 -> room 4 at z=+5 behind the camera; normal -Z so the viewer
    // is on the sector_front side.
    level.portals.push_back(make_quad(0, 4, -1.0f, 1.0f, -1.0f, 1.0f, 5.0f, true));
    // 4: room 2 back to room 0 (cycle); viewer at 0 sees sector_back == 0.
    level.portals.push_back(make_quad(2, 0, -1.0f, 1.0f, -1.0f, 1.0f, -30.0f));
    return level;
}

bool has_sector(const PortalTraversalResult& r, std::uint32_t sector)
{
    return std::find(r.sectors.begin(), r.sectors.end(), sector) != r.sectors.end();
}

void test_graph()
{
    Level level = make_scene();
    PortalGraph graph;
    check(build_portal_graph(level, graph), "graph builds");
    check(graph.error.empty(), "graph has no error");
    check(graph.invalid_portals == 0, "all portals are valid");
    check(graph.portals.size() == 5, "graph keeps portal count");
    check(graph.warnings.empty(), "no warnings for a valid scene");
    check(graph.sector_portals.size() == 5, "sector list matches level");

    const PortalGeometry& p0 = graph.portals[0];
    check(p0.valid, "portal 0 valid");
    check(std::fabs(p0.normal[0]) < 1e-6f && std::fabs(p0.normal[1]) < 1e-6f &&
              p0.normal[2] > 0.999f,
        "portal 0 normal points +Z");
    check(std::fabs(p0.plane_d - 10.0f) < 1e-5f, "portal 0 plane d is 10");
    check(std::fabs(p0.center[0]) < 1e-6f && std::fabs(p0.center[2] + 10.0f) < 1e-6f,
        "portal 0 center is (0,0,-10)");
    check(std::fabs(p0.radius - std::sqrt(2.0f)) < 1e-5f, "portal 0 radius is sqrt(2)");

    const PortalGeometry& p3 = graph.portals[3];
    check(p3.normal[2] < -0.999f, "portal 3 normal points -Z");
    check(std::fabs(p3.plane_d - 5.0f) < 1e-5f, "portal 3 plane d is 5");

    check(graph.sector_portals[0].size() == 4 && graph.sector_portals[1].size() == 2 &&
              graph.sector_portals[2].size() == 2 && graph.sector_portals[3].size() == 1 &&
              graph.sector_portals[4].size() == 1,
        "incident portal lists are built for all sectors");
    check(graph.component_count == 1, "all sectors are one connected component");
}

void test_traversal()
{
    Level level = make_scene();
    PortalGraph graph;
    build_portal_graph(level, graph);

    const Frustum perspective = make_perspective(1.0f, 100.0f);
    const float view[3] = {0.0f, 0.0f, 0.0f};
    PortalTraversalResult result;
    check(traverse_portal_graph(graph, 0, view, perspective, {}, result),
        "traverse from sector 0 succeeds");
    check(has_sector(result, 0) && has_sector(result, 1) && has_sector(result, 3),
        "visible sectors are 0, 1 and the partially clipped 3");
    check(!has_sector(result, 2), "sector 2 is culled by the narrowed portal-0 frustum");
    check(!has_sector(result, 4), "sector 4 behind the camera is culled");
    check(result.sectors.size() == 3, "exactly three sectors are returned");
    check(result.sectors[0] == 0, "start sector is first");
    check(result.portals.size() == 2, "portals 0 and 2 are traversed");
    if (result.portals.size() == 2)
    {
        check(result.portals[0].portal == 0 || result.portals[1].portal == 0,
            "portal 0 appears in visits");
        check(result.portals[0].portal == 2 || result.portals[1].portal == 2,
            "partially clipped portal 2 appears in visits");
    }

    // SSA threshold: portal 0 has ssa ~= 0.02 from the origin; portal 1 was
    // already culled; the small-portal test with a high threshold keeps only
    // the start sector.
    PortalTraversalParams params;
    params.ssa_discard = 0.05f;
    check(traverse_portal_graph(graph, 0, view, perspective, params, result),
        "traverse with strict SSA succeeds");
    check(result.sectors.size() == 1 && result.sectors[0] == 0,
        "strict SSA leaves only the start sector");
    params.ssa_discard = 0.01f;
    traverse_portal_graph(graph, 0, view, perspective, params, result);
    check(result.sectors.size() == 2 && has_sector(result, 1) && !has_sector(result, 3),
        "SSA 0.01 keeps portal 0 but drops the smaller portal 2");

    // Facing test: one portal between sectors 0 (front) and 1 (back). A
    // viewer in sector 1 at z=-15 is on the negative side of the +Z plane, so
    // traversal must select sector_front (0); from sector 0 it selects
    // sector_back (1).
    Level facing_level;
    facing_level.sectors.resize(2);
    facing_level.sectors[0].portals = {0};
    facing_level.sectors[1].portals = {0};
    facing_level.portals.push_back(make_quad(0, 1, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f));
    PortalGraph facing_graph;
    build_portal_graph(facing_level, facing_graph);
    const Frustum open = make_open_frustum();
    const float view_back[3] = {0.0f, 0.0f, -15.0f};
    check(traverse_portal_graph(facing_graph, 1, view_back, open, {}, result) &&
              result.sectors.size() == 2 && has_sector(result, 0),
        "portal facing traverses from the back side to sector_front");
    const float view_front[3] = {0.0f, 0.0f, -5.0f};
    check(traverse_portal_graph(facing_graph, 0, view_front, open, {}, result) &&
              result.sectors.size() == 2 && has_sector(result, 1),
        "portal facing traverses from the front side to sector_back");
    check(traverse_portal_graph(facing_graph, 0, view_front, open, {}, result) &&
              result.portals.size() == 1 && result.portals[0].portal == 0,
        "portal is traversed once and returned in the visit list");

    // Invalid arguments.
    PortalTraversalResult bad;
    check(!traverse_portal_graph(graph, 99, view, perspective, {}, bad),
        "invalid start sector is rejected");
    check(!traverse_portal_graph(graph, 0, nullptr, perspective, {}, bad),
        "null view is rejected");

    PortalGraph empty;
    empty.sector_portals.resize(2);
    check(traverse_portal_graph(empty, 1, view, perspective, {}, result) &&
              result.sectors.size() == 1 && result.sectors[0] == 1,
        "a sector with no portals returns only itself");
}


void test_scissors()
{
    Level level = make_scene();
    PortalGraph graph;
    check(build_portal_graph(level, graph), "scissor graph builds");
    float matrix[16];
    make_perspective_matrix(1.0f, 100.0f, matrix);
    const Frustum perspective = frustum_from_view_projection(matrix);
    const float view[3] = {0.0f, 0.0f, 0.0f};
    PortalTraversalParams params;
    params.view_projection = matrix;
    PortalTraversalResult result;
    check(traverse_portal_graph(graph, 0, view, perspective, params, result),
        "scissor traverse succeeds");
    check(result.sectors.size() == 3 && result.scissors.size() == 3,
        "scissors are recorded for each visited sector");
    bool saw_start = false;
    bool saw_sector1 = false;
    bool saw_sector3 = false;
    for (const SectorScissor& entry : result.scissors)
    {
        if (entry.sector == 0)
        {
            saw_start = true;
            check(entry.scissor.min_x == 0.0f && entry.scissor.min_y == 0.0f &&
                      entry.scissor.max_x == 1.0f && entry.scissor.max_y == 1.0f,
                "start sector scissor is the full screen");
        }
        else if (entry.sector == 1)
        {
            saw_sector1 = true;
            check(std::fabs(entry.scissor.min_x - 0.45f) < 0.01f &&
                      std::fabs(entry.scissor.max_x - 0.55f) < 0.01f &&
                      std::fabs(entry.scissor.min_y - 0.45f) < 0.01f &&
                      std::fabs(entry.scissor.max_y - 0.55f) < 0.01f,
                "portal-0 scissor projects to the center 10% of the screen");
            check(entry.scissor.depth > 0.5f && entry.scissor.depth < 1.0f,
                "portal-0 scissor depth is in the second half of NDC depth");
        }
        else if (entry.sector == 3)
        {
            saw_sector3 = true;
            check(entry.scissor.min_x > 0.94f && entry.scissor.min_x < 0.96f &&
                      entry.scissor.max_x <= 1.001f && entry.scissor.max_x > 0.99f &&
                      entry.scissor.min_y >= 0.44f && entry.scissor.max_y <= 0.56f,
                "straddling portal is clipped and its scissor matches the visible sliver");
        }
    }
    check(saw_start && saw_sector1 && saw_sector3, "scissors cover start, sector 1 and sector 3");

    // No matrix => no scissor entries.
    check(traverse_portal_graph(graph, 0, view, perspective, {}, result) &&
              result.scissors.empty(),
        "scissors are only computed when a view-projection matrix is supplied");
}
void test_sector_scene()
{
    Level level;
    level.sectors.resize(5);
    level.visuals.resize(8);

    // 0 = MT1 node -> 1 (MT0 leaf), 2 (MT6 node -> 3 MT2 leaf)
    level.visuals[0].type = 1;
    level.visuals[0].has_header = true;
    level.visuals[0].has_children = true;
    level.visuals[0].children = {1, 2};
    level.visuals[1].type = 0;
    level.visuals[1].has_header = true;
    level.visuals[1].has_container = true;
    level.visuals[1].bb_min[0] = -10.0f; level.visuals[1].bb_max[0] = 0.0f;
    level.visuals[2].type = 6;
    level.visuals[2].has_header = true;
    level.visuals[2].has_children = true;
    level.visuals[2].children = {3};
    level.visuals[3].type = 2;
    level.visuals[3].has_header = true;
    level.visuals[3].has_container = true;
    level.visuals[3].bb_min[0] = 0.0f; level.visuals[3].bb_max[0] = 20.0f;
    // 4 = unused leaf
    level.visuals[4].type = 0;
    level.visuals[4].has_header = true;
    level.visuals[4].has_container = true;
    // 5 <-> 6 cycle
    level.visuals[5].type = 1;
    level.visuals[5].has_children = true;
    level.visuals[5].children = {6};
    level.visuals[6].type = 1;
    level.visuals[6].has_children = true;
    level.visuals[6].children = {5};
    // 7 has an out-of-range child.
    level.visuals[7].type = 1;
    level.visuals[7].has_children = true;
    level.visuals[7].children = {99};

    level.sectors[0].root_visual = 0;
    level.sectors[1].root_visual = 2;
    level.sectors[2].root_visual = 99;
    level.sectors[3].root_visual = 5;
    level.sectors[4].root_visual = 7;

    SectorScene scene;
    check(build_sector_scene(level, scene), "sector scene builds");
    check(scene.error.empty(), "sector scene has no error");
    check(scene.sector_visuals.size() == 5 && scene.sector_bounds.size() == 5,
        "sector scene covers all sectors");
    check(scene.sector_visuals[0].size() == 2 && scene.sector_visuals[1].size() == 1,
        "sector 0 has two leaves and sector 1 has one");
    const bool s0_ok = std::find(scene.sector_visuals[0].begin(), scene.sector_visuals[0].end(), 1u) !=
            scene.sector_visuals[0].end() &&
        std::find(scene.sector_visuals[0].begin(), scene.sector_visuals[0].end(), 3u) !=
            scene.sector_visuals[0].end();
    check(s0_ok, "sector 0 maps leaves 1 and 3 through the node hierarchy");
    check(scene.sector_visuals[1].size() == 1 && scene.sector_visuals[1][0] == 3,
        "sector 1 shares leaf 3");
    check(scene.leaf_entries == 3 && scene.unique_visuals == 2,
        "leaf entries and unique visuals are counted");
    check(scene.visual_sector.size() == 8 && scene.visual_sector[1] == 0 &&
              scene.visual_sector[3] == 0 && scene.visual_sector[4] == kNoSectorVisual,
        "visual sector ownership is recorded");
    check(scene.sector_bounds[0].valid && scene.sector_bounds[0].bb_min[0] == -10.0f &&
              scene.sector_bounds[0].bb_max[0] == 20.0f && scene.sector_bounds[1].valid,
        "sector bounds are unioned from its leaves");
    check(scene.cycle_edges >= 1 && scene.out_of_range_children == 1,
        "cycles and out-of-range children are counted");
    check(!scene.warnings.empty(), "malformed hierarchy emits limited warnings");
}

void test_invalid()
{
    Level level;
    level.sectors.resize(2);
    level.sectors[0].portals = {0, 1, 2, 3, 99};

    Portal missing = make_quad(0, 5, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f);
    level.portals.push_back(missing);

    Portal few = make_quad(0, 1, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f);
    few.vertex_count = 2;
    level.portals.push_back(few);

    Portal degenerate = make_quad(0, 1, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f);
    for (int i = 0; i < 4; ++i)
    {
        degenerate.vertices[i][0] = 0.0f;
        degenerate.vertices[i][1] = 0.0f;
        degenerate.vertices[i][2] = -10.0f;
    }
    level.portals.push_back(degenerate);

    Portal self = make_quad(1, 1, -1.0f, 1.0f, -1.0f, 1.0f, -10.0f);
    level.portals.push_back(self);

    PortalGraph graph;
    check(build_portal_graph(level, graph), "graph with malformed portals still builds");
    check(graph.invalid_portals == 4, "four malformed portals are counted");
    check(graph.warnings.size() >= 6, "malformed portals and references produce warnings");
    check(graph.sector_portals[0].empty() && graph.sector_portals[1].empty(),
        "no malformed portal is added to sector adjacency");
    check(graph.component_count == 2, "isolated sectors are separate components");
    for (const PortalGeometry& p : graph.portals)
        check(!p.valid, "malformed portal is marked invalid");
}
} // namespace

int main()
{
    std::printf("-- portal graph / traversal self-test --\n");
    test_graph();
    test_traversal();
    test_scissors();
    test_sector_scene();
    test_invalid();
    if (g_failures == 0)
        std::printf("-- all %d checks passed --\n", g_checks);
    else
        std::printf("-- FAILED: %d of %d checks --\n", g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
