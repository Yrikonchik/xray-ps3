#include "portal_graph.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ps3geom
{
namespace
{
constexpr float kPortalNormalEpsilon = 1.0e-6f;
constexpr float kClipEpsilon = 1.0e-5f;
constexpr int kMaxClipPlanes = 32;
constexpr int kMaxClippedVertices = 64;

struct ClipFrustum
{
    float planes[kMaxClipPlanes][4] = {};
    int count = 0;
};

struct ClipPoly
{
    float p[kMaxClippedVertices][3] = {};
    int count = 0;
};

float dot3(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

float dist2(const float a[3], const float b[3])
{
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

float plane_distance(const float plane[4], const float p[3])
{
    return plane[0] * p[0] + plane[1] * p[1] + plane[2] * p[2] + plane[3];
}

bool clip_frustum_sphere_outside(const ClipFrustum& frustum, const float center[3], float radius)
{
    for (int i = 0; i < frustum.count; ++i)
    {
        if (plane_distance(frustum.planes[i], center) < -radius)
            return true;
    }
    return false;
}

void add_plane(ClipFrustum& frustum, const float n[3], float d)
{
    if (frustum.count >= kMaxClipPlanes)
        return;
    float* plane = frustum.planes[frustum.count++];
    plane[0] = n[0];
    plane[1] = n[1];
    plane[2] = n[2];
    plane[3] = d;
}

void add_plane_4(ClipFrustum& frustum, const float p[4])
{
    add_plane(frustum, p, p[3]);
}

bool same_point(const float a[3], const float b[3])
{
    return dist2(a, b) < 1.0e-10f;
}

void push_vertex(ClipPoly& poly, const float p[3])
{
    if (poly.count > 0 && same_point(poly.p[poly.count - 1], p))
        return;
    if (poly.count >= kMaxClippedVertices)
        return;
    poly.p[poly.count][0] = p[0];
    poly.p[poly.count][1] = p[1];
    poly.p[poly.count][2] = p[2];
    ++poly.count;
}

bool clip_polygon(const ClipFrustum& frustum, const PortalGeometry& portal, ClipPoly& out)
{
    ClipPoly cur;
    cur.count = static_cast<int>(std::min<std::uint32_t>(portal.vertex_count, 6));
    for (int i = 0; i < cur.count; ++i)
        for (int axis = 0; axis < 3; ++axis)
            cur.p[i][axis] = portal.vertices[i][axis];

    for (int plane_index = 0; plane_index < frustum.count; ++plane_index)
    {
        if (cur.count < 3)
            return false;

        const float* plane = frustum.planes[plane_index];
        ClipPoly next;
        for (int i = 0; i < cur.count; ++i)
        {
            const float* a = cur.p[i];
            const float* b = cur.p[(i + 1) % cur.count];
            const float da = plane_distance(plane, a);
            const float db = plane_distance(plane, b);
            const bool inside_a = da >= -kClipEpsilon;
            const bool inside_b = db >= -kClipEpsilon;

            if (inside_a && inside_b)
            {
                push_vertex(next, b);
            }
            else if (inside_a && !inside_b)
            {
                const float denom = da - db;
                if (std::fabs(denom) > 1.0e-12f)
                {
                    const float t = da / denom;
                    float p[3];
                    for (int axis = 0; axis < 3; ++axis)
                        p[axis] = a[axis] + (b[axis] - a[axis]) * t;
                    push_vertex(next, p);
                }
            }
            else if (!inside_a && inside_b)
            {
                const float denom = da - db;
                if (std::fabs(denom) > 1.0e-12f)
                {
                    const float t = da / denom;
                    float p[3];
                    for (int axis = 0; axis < 3; ++axis)
                        p[axis] = a[axis] + (b[axis] - a[axis]) * t;
                    push_vertex(next, p);
                }
                push_vertex(next, b);
            }
        }
        if (next.count > 1 && same_point(next.p[0], next.p[next.count - 1]))
            --next.count;
        cur = next;
    }

    if (cur.count < 3)
        return false;
    out = cur;
    return true;
}

void make_portal_frustum(const ClipFrustum& parent, const float far_plane[4],
    const ClipPoly& clipped, const float view[3], const PortalGeometry& portal,
    ClipFrustum& out)
{
    (void)parent;
    out.count = 0;

    float centroid[3] = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < clipped.count; ++i)
        for (int axis = 0; axis < 3; ++axis)
            centroid[axis] += clipped.p[i][axis];
    for (int axis = 0; axis < 3; ++axis)
        centroid[axis] /= static_cast<float>(clipped.count);

    for (int i = 0; i < clipped.count; ++i)
    {
        const float* a = clipped.p[i];
        const float* b = clipped.p[(i + 1) % clipped.count];
        const float va[3] = {a[0] - view[0], a[1] - view[1], a[2] - view[2]};
        const float vb[3] = {b[0] - view[0], b[1] - view[1], b[2] - view[2]};
        float n[3] = {
            va[1] * vb[2] - va[2] * vb[1],
            va[2] * vb[0] - va[0] * vb[2],
            va[0] * vb[1] - va[1] * vb[0],
        };
        const float len = std::sqrt(dot3(n, n));
        if (len < kPortalNormalEpsilon)
            continue;
        n[0] /= len;
        n[1] /= len;
        n[2] /= len;
        float d = -dot3(n, view);
        if (dot3(n, centroid) + d < 0.0f)
        {
            n[0] = -n[0];
            n[1] = -n[1];
            n[2] = -n[2];
            d = -d;
        }
        add_plane(out, n, d);
    }

    // Portal plane: keep the side beyond the portal (opposite the viewer).
    const float view_side = dot3(portal.normal, view) + portal.plane_d;
    float pn[3] = {portal.normal[0], portal.normal[1], portal.normal[2]};
    float pd = portal.plane_d;
    if (view_side > 0.0f)
    {
        pn[0] = -pn[0];
        pn[1] = -pn[1];
        pn[2] = -pn[2];
        pd = -pd;
    }
    add_plane(out, pn, pd);

    // Keep the camera projection's far plane from the initial frustum.
    add_plane_4(out, far_plane);
}

bool portal_normal_and_sphere(PortalGeometry& portal)
{
    const std::uint32_t count = portal.vertex_count;
    if (count < 3 || count > 6)
        return false;

    float sum[3] = {0.0f, 0.0f, 0.0f};
    int valid_triangles = 0;
    for (std::uint32_t i = 2; i < count; ++i)
    {
        const float* p0 = portal.vertices[0];
        const float* p1 = portal.vertices[i - 1];
        const float* p2 = portal.vertices[i];
        const float a[3] = {p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]};
        const float b[3] = {p2[0] - p1[0], p2[1] - p1[1], p2[2] - p1[2]};
        float n[3] = {
            a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0],
        };
        const float len = std::sqrt(dot3(n, n));
        if (len <= kPortalNormalEpsilon)
            continue;
        sum[0] += n[0] / len;
        sum[1] += n[1] / len;
        sum[2] += n[2] / len;
        ++valid_triangles;
    }
    if (valid_triangles == 0)
        return false;

    for (int axis = 0; axis < 3; ++axis)
        sum[axis] /= static_cast<float>(valid_triangles);
    const float len = std::sqrt(dot3(sum, sum));
    if (len <= kPortalNormalEpsilon)
        return false;
    for (int axis = 0; axis < 3; ++axis)
        portal.normal[axis] = sum[axis] / len;
    portal.plane_d = -dot3(portal.normal, portal.vertices[0]);

    float mn[3] = {portal.vertices[0][0], portal.vertices[0][1], portal.vertices[0][2]};
    float mx[3] = {portal.vertices[0][0], portal.vertices[0][1], portal.vertices[0][2]};
    for (std::uint32_t i = 1; i < count; ++i)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            mn[axis] = std::min(mn[axis], portal.vertices[i][axis]);
            mx[axis] = std::max(mx[axis], portal.vertices[i][axis]);
        }
    }
    for (int axis = 0; axis < 3; ++axis)
        portal.center[axis] = (mn[axis] + mx[axis]) * 0.5f;
    portal.radius = std::sqrt(dist2(portal.center, mx));
    return true;
}

void add_sector_portal(PortalGraph& graph, std::uint32_t sector, std::uint32_t portal)
{
    if (sector >= graph.sector_portals.size())
        return;
    auto& list = graph.sector_portals[sector];
    if (std::find(list.begin(), list.end(), portal) == list.end())
        list.push_back(portal);
}

float portal_ssa(const PortalGeometry& portal, const float view[3])
{
    const float dir[3] = {
        portal.center[0] - view[0],
        portal.center[1] - view[1],
        portal.center[2] - view[2],
    };
    const float distance_sq = dot3(dir, dir);
    if (!(distance_sq > 1.0e-6f))
        return 0.0f;
    const float distance = std::sqrt(distance_sq);
    const float ssa = (portal.radius * portal.radius / distance_sq) *
        std::fabs(dot3(portal.normal, dir) / distance);
    return ssa;
}

bool project_scissor(const float* matrix, const ClipPoly& poly,
    const PortalScissor& parent, PortalScissor& out)
{
    if (poly.count < 3)
        return false;
    float min_x = 1.0e30f;
    float min_y = 1.0e30f;
    float max_x = -1.0e30f;
    float max_y = -1.0e30f;
    float depth = 1.0e30f;
    for (int i = 0; i < poly.count; ++i)
    {
        const float* p = poly.p[i];
        float clip[4];
        for (int row = 0; row < 4; ++row)
        {
            clip[row] = matrix[row * 4 + 0] * p[0] + matrix[row * 4 + 1] * p[1] +
                matrix[row * 4 + 2] * p[2] + matrix[row * 4 + 3];
        }
        if (!(clip[3] > 1.0e-6f))
        {
            // A vertex at/behind the eye after clipping: keep the parent
            // scissor rather than inventing a projective box.
            out = parent;
            return true;
        }
        const float inv_w = 1.0f / clip[3];
        const float ndc_x = clip[0] * inv_w;
        const float ndc_y = clip[1] * inv_w;
        const float ndc_z = clip[2] * inv_w;
        const float u = ndc_x * 0.5f + 0.5f;
        const float v = 0.5f - ndc_y * 0.5f; // screen y down
        if (u < min_x) min_x = u;
        if (u > max_x) max_x = u;
        if (v < min_y) min_y = v;
        if (v > max_y) max_y = v;
        const float mapped_depth = (ndc_z + 1.0f) * 0.5f;
        if (mapped_depth < depth) depth = mapped_depth;
    }
    if (!(min_x < max_x) || !(min_y < max_y))
        return false;

    out.min_x = std::max(min_x, parent.min_x);
    out.min_y = std::max(min_y, parent.min_y);
    out.max_x = std::min(max_x, parent.max_x);
    out.max_y = std::min(max_y, parent.max_y);
    if (!(out.min_x < out.max_x) || !(out.min_y < out.max_y))
        return false;
    out.depth = depth;
    return true;
}
} // namespace

bool build_portal_graph(const Level& level, PortalGraph& out)
{
    out = PortalGraph{};
    const std::size_t sector_count = level.sectors.size();
    if (sector_count > 0xFFFFFFFFull)
    {
        out.error = "portal graph: too many sectors";
        return false;
    }

    out.sector_portals.resize(sector_count);
    out.portals.resize(level.portals.size());

    for (std::size_t i = 0; i < level.portals.size(); ++i)
    {
        const Portal& source = level.portals[i];
        PortalGeometry& portal = out.portals[i];
        portal.sector_front = source.sector_front;
        portal.sector_back = source.sector_back;
        portal.vertex_count = source.vertex_count;
        std::memcpy(portal.vertices, source.vertices, sizeof(portal.vertices));

        if (source.vertex_count < 3 || source.vertex_count > 6)
        {
            out.warnings.push_back("portal " + std::to_string(i) + " has invalid vertex count");
            ++out.invalid_portals;
            continue;
        }
        if (source.sector_front >= sector_count || source.sector_back >= sector_count)
        {
            out.warnings.push_back("portal " + std::to_string(i) + " references a missing sector");
            ++out.invalid_portals;
            continue;
        }
        if (source.sector_front == source.sector_back)
        {
            out.warnings.push_back("portal " + std::to_string(i) + " connects a sector to itself");
            ++out.invalid_portals;
            continue;
        }
        if (!portal_normal_and_sphere(portal))
        {
            out.warnings.push_back("portal " + std::to_string(i) + " is degenerate");
            ++out.invalid_portals;
            continue;
        }

        portal.valid = true;
        add_sector_portal(out, source.sector_front, static_cast<std::uint32_t>(i));
        add_sector_portal(out, source.sector_back, static_cast<std::uint32_t>(i));
    }

    // Validate sector->portal references against the portal records.
    for (std::size_t s = 0; s < sector_count; ++s)
    {
        for (const std::uint16_t id : level.sectors[s].portals)
        {
            if (id >= out.portals.size() || !out.portals[id].valid)
            {
                out.warnings.push_back("sector " + std::to_string(s) +
                    " references invalid portal " + std::to_string(id));
                continue;
            }
            const PortalGeometry& portal = out.portals[id];
            if (portal.sector_front != s && portal.sector_back != s)
            {
                out.warnings.push_back("sector " + std::to_string(s) +
                    " references non-incident portal " + std::to_string(id));
            }
        }
    }

    // Connected components over the sector/portal adjacency.
    out.sector_component.assign(sector_count, 0xFFFFFFFFu);
    out.component_count = 0;
    std::vector<std::uint32_t> queue;
    for (std::size_t start = 0; start < sector_count; ++start)
    {
        if (out.sector_component[start] != 0xFFFFFFFFu)
            continue;
        const std::uint32_t component = out.component_count++;
        out.sector_component[start] = component;
        queue.clear();
        queue.push_back(static_cast<std::uint32_t>(start));
        for (std::size_t head = 0; head < queue.size(); ++head)
        {
            const std::uint32_t sector = queue[head];
            for (const std::uint32_t portal_id : out.sector_portals[sector])
            {
                const PortalGeometry& portal = out.portals[portal_id];
                const std::uint32_t next = portal.sector_front == sector ? portal.sector_back
                                                                         : portal.sector_front;
                if (out.sector_component[next] == 0xFFFFFFFFu)
                {
                    out.sector_component[next] = component;
                    queue.push_back(next);
                }
            }
        }
    }
    return true;
}

bool traverse_portal_graph(const PortalGraph& graph, std::uint32_t start_sector,
    const float view[3], const Frustum& view_frustum,
    const PortalTraversalParams& params, PortalTraversalResult& out)
{
    out = PortalTraversalResult{};
    if (view == nullptr)
        return false;
    if (start_sector >= graph.sector_portals.size())
        return false;

    ClipFrustum initial;
    initial.count = 6;
    for (int i = 0; i < 6; ++i)
        for (int c = 0; c < 4; ++c)
            initial.planes[i][c] = view_frustum.planes[i][c];
    float far_plane[4];
    for (int c = 0; c < 4; ++c)
        far_plane[c] = initial.planes[5][c];

    struct StackItem
    {
        std::uint32_t sector;
        ClipFrustum frustum;
        PortalScissor scissor;
    };

    std::vector<StackItem> stack;
    stack.push_back({start_sector, initial, PortalScissor{}});
    std::vector<unsigned char> portal_seen(graph.portals.size(), 0);
    std::vector<unsigned char> sector_seen(graph.sector_portals.size(), 0);

    while (!stack.empty())
    {
        const StackItem item = stack.back();
        stack.pop_back();
        if (item.sector >= graph.sector_portals.size())
            continue;
        if (!sector_seen[item.sector])
        {
            sector_seen[item.sector] = 1;
            out.sectors.push_back(item.sector);
        }
        if (params.view_projection != nullptr)
            out.scissors.push_back({item.sector, item.scissor});

        for (const std::uint32_t portal_id : graph.sector_portals[item.sector])
        {
            if (portal_id >= graph.portals.size())
                continue;
            if (portal_seen[portal_id])
                continue;
            const PortalGeometry& portal = graph.portals[portal_id];
            if (!portal.valid)
                continue;

            const float view_side = dot3(portal.normal, view) + portal.plane_d;
            const std::uint32_t next = view_side > 0.0f ? portal.sector_back : portal.sector_front;
            if (next == item.sector || next == start_sector)
                continue;
            if (clip_frustum_sphere_outside(item.frustum, portal.center, portal.radius))
                continue;

            const float ssa = portal_ssa(portal, view);
            if (params.ssa_discard > 0.0f && ssa < params.ssa_discard)
                continue;

            ClipPoly clipped;
            if (!clip_polygon(item.frustum, portal, clipped))
                continue;

            PortalScissor child_scissor = item.scissor;
            if (params.view_projection != nullptr &&
                !project_scissor(params.view_projection, clipped, item.scissor, child_scissor))
                continue;

            ClipFrustum child;
            make_portal_frustum(item.frustum, far_plane, clipped, view, portal, child);

            portal_seen[portal_id] = 1;
            PortalVisit visit;
            visit.portal = portal_id;
            visit.from_sector = item.sector;
            visit.to_sector = next;
            visit.ssa = ssa;
            out.portals.push_back(visit);

            if (params.max_stack > 0 && stack.size() + 1 >= params.max_stack)
                continue;
            stack.push_back({next, child, child_scissor});
        }
    }
    return true;
}


bool build_sector_scene(const Level& level, SectorScene& out)
{
    out = SectorScene{};
    if (level.sectors.size() > 0xFFFFFFFFull || level.visuals.size() > 0xFFFFFFFFull)
    {
        out.error = "sector scene: too many sectors or visuals";
        return false;
    }

    const std::size_t sector_count = level.sectors.size();
    out.sector_visuals.resize(sector_count);
    out.sector_bounds.resize(sector_count);
    out.visual_sector.assign(level.visuals.size(), kNoSectorVisual);

    auto warn = [&out](const char* format, std::uint32_t a, std::uint32_t b) {
        if (out.warnings.size() >= 8)
            return;
        char message[160];
        std::snprintf(message, sizeof(message), format, static_cast<unsigned long>(a),
            static_cast<unsigned long>(b));
        out.warnings.push_back(message);
    };

    struct Frame
    {
        std::uint32_t visual = 0;
        std::uint32_t next_child = 0;
        bool entered = false;
    };
    std::vector<std::uint8_t> state(level.visuals.size(), 0);
    std::vector<Frame> stack;
    stack.reserve(64);

    for (std::uint32_t sector = 0; sector < sector_count; ++sector)
    {
        std::fill(state.begin(), state.end(), 0);
        stack.clear();
        const std::uint32_t root = level.sectors[sector].root_visual;
        if (root >= level.visuals.size())
        {
            warn("sector %lu: root visual %lu out of range", sector, root);
            continue;
        }
        stack.push_back(Frame{root, 0, false});
        while (!stack.empty())
        {
            Frame& frame = stack.back();
            const std::uint32_t visual_index = frame.visual;
            const Visual& visual = level.visuals[visual_index];

            if (!frame.entered)
            {
                if (state[visual_index] == 1)
                {
                    ++out.cycle_edges;
                    warn("sector %lu: visual %lu creates a cycle", sector, visual_index);
                    stack.pop_back();
                    continue;
                }
                if (state[visual_index] == 2)
                {
                    stack.pop_back();
                    continue;
                }
                state[visual_index] = 1;
                frame.entered = true;

                if (visual.has_container)
                {
                    out.sector_visuals[sector].push_back(visual_index);
                    ++out.leaf_entries;
                    if (out.visual_sector[visual_index] == kNoSectorVisual)
                    {
                        out.visual_sector[visual_index] = sector;
                        ++out.unique_visuals;
                    }
                    SectorBounds& bounds = out.sector_bounds[sector];
                    if (visual.has_header)
                    {
                        if (!bounds.valid)
                        {
                            for (int axis = 0; axis < 3; ++axis)
                            {
                                bounds.bb_min[axis] = visual.bb_min[axis];
                                bounds.bb_max[axis] = visual.bb_max[axis];
                            }
                            bounds.valid = true;
                        }
                        else
                        {
                            for (int axis = 0; axis < 3; ++axis)
                            {
                                bounds.bb_min[axis] = std::min(bounds.bb_min[axis], visual.bb_min[axis]);
                                bounds.bb_max[axis] = std::max(bounds.bb_max[axis], visual.bb_max[axis]);
                            }
                        }
                    }
                }
                if (visual.children.empty())
                {
                    state[visual_index] = 2;
                    stack.pop_back();
                    continue;
                }
            }

            if (frame.next_child < level.visuals[visual_index].children.size())
            {
                const std::uint32_t child = level.visuals[visual_index].children[frame.next_child++];
                if (child >= level.visuals.size())
                {
                    ++out.out_of_range_children;
                    warn("sector %lu: child visual %lu out of range", sector, child);
                    continue;
                }
                if (state[child] == 1)
                {
                    ++out.cycle_edges;
                    warn("sector %lu: child visual %lu creates a cycle", sector, child);
                    continue;
                }
                if (state[child] == 0)
                    stack.push_back(Frame{child, 0, false});
            }
            else
            {
                state[visual_index] = 2;
                stack.pop_back();
            }
        }
    }
    return true;
}

} // namespace ps3geom
