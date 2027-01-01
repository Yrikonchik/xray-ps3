#pragma once

/*
 * Parsers for the Shadow of Chernobyl level files, as written by the level
 * compiler (xrLC) on the PC.
 *
 * Everything on disk is little-endian and the PS3 PPU is big-endian, so every
 * field is swapped while parsing. The parsers never copy vertex or index data:
 * they return offsets into the file.
 *
 * The parsers read through the Reader interface instead of a raw buffer, so a
 * 57 MB level.geom can be walked straight out of the archive through the
 * engine's paging CStreamReader (1 MiB windows) without materializing it. Only
 * headers and declarations are actually read; vertex and index payloads are
 * skipped by offset, and MaxIndex-style scans are done by the caller in bulk.
 *
 * Sources, all in openxray/src (the readers are authoritative, not the docs):
 *   Common/LevelStructure.hpp       fsL_* / fsP_* chunk ids, hdrLEVEL
 *   Layers/xrRender_R2/r2_loader.cpp
 *                                   LoadBuffers (VB/IB, line 199), LoadSWIs
 *                                   (line 448), LoadVisuals (line 280),
 *                                   LoadSectors (line 309)
 *   xrCore/FMesh.hpp                FSlideWindow, ogf_header, OGF_* ids
 *   xrCore/FixedVector.h            svector layout, used to size portal records
 *   Layers/xrRender/r__sector.h     CPortal::level_portal_data_t,
 *                                   CSector::level_sector_data_t
 *   sdk/include/DirectXMesh/FlexibleVertexFormat.h
 *                                   D3D9 declarator length and vertex size rules
 *
 * The module deliberately has no xrCore dependency so that the parsers can be
 * compiled and checked with the host compiler (tools/geom-selftest.cpp).
 */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps3geom
{
// Random-access byte source. read() must return false when the requested range
// is not fully available; nothing else may fail silently.
class Reader
{
public:
    virtual ~Reader() = default;
    virtual std::uint64_t size() const = 0;
    virtual bool read(std::uint64_t offset, void* destination, std::size_t count) = 0;
};

// Reader over a buffer that is already in memory (the host selftests, the
// level file, an archive entry small enough to materialize).
class MemoryReader final : public Reader
{
public:
    MemoryReader(const void* data, std::uint64_t size);
    std::uint64_t size() const override;
    bool read(std::uint64_t offset, void* destination, std::size_t count) override;

private:
    const std::uint8_t* m_data = nullptr;
    std::uint64_t m_size = 0;
};

// D3DDECLTYPE, in the order the D3D9 enum uses.
enum class VertexType : std::uint8_t
{
    Float1 = 0,
    Float2,
    Float3,
    Float4,
    D3DColor,
    UByte4,
    Short2,
    Short4,
    UByte4N,
    Short2N,
    Short4N,
    UShort2N,
    UShort4N,
    UDec3,
    Dec3N,
    Float16_2,
    Float16_4,
    Count
};

// D3DDECLUSAGE.
enum class VertexUsage : std::uint8_t
{
    Position = 0,
    BlendWeight,
    BlendIndices,
    Normal,
    PSize,
    TexCoord,
    Tangent,
    Binormal,
    TessFactor,
    PositionT,
    Color,
    Fog,
    Depth,
    Sample,
    Count
};

// Size in bytes of one element of the given type (D3D9 table).
std::uint8_t vertex_type_size(VertexType type);
const char* vertex_type_name(VertexType type);
const char* vertex_usage_name(VertexUsage usage);

// One D3DVERTEXELEMENT9 (8 bytes on disk: u16, u16, u8, u8, u8, u8).
struct DeclElement
{
    std::uint16_t stream = 0;
    std::uint16_t offset = 0;
    VertexType type = VertexType::Float1;
    std::uint8_t method = 0;
    VertexUsage usage = VertexUsage::Position;
    std::uint8_t usage_index = 0;
};

// Vertex size of one stream, i.e. max(offset + vertex_type_size(type)).
// Same rule as FVF::ComputeVertexSize / GetDeclVertexSize(decl, stream).
std::uint32_t decl_stream_stride(const std::vector<DeclElement>& decl, std::uint16_t stream);
std::uint32_t decl_stream_elements(const std::vector<DeclElement>& decl, std::uint16_t stream);

// One entry of the fsL_VB chunk of level.geom.
struct VertexBuffer
{
    std::vector<DeclElement> decl; // without the 0xFF terminator
    std::uint32_t stride = 0;      // decl_stream_stride(decl, 0)
    std::uint32_t vertex_count = 0;
    std::size_t data_offset = 0; // absolute offset in the file
    std::size_t data_size = 0;   // vertex_count * stride
};

// One entry of the fsL_IB chunk of level.geom. The indices are u16 and
// little-endian on disk.
struct IndexBuffer
{
    std::uint32_t index_count = 0;
    std::size_t data_offset = 0;
    std::size_t data_size = 0; // index_count * 2
};

// FSlideWindow: a triangle range inside one VB/IB pair.
struct SwiWindow
{
    std::uint32_t offset = 0; // first vertex
    std::uint16_t num_tris = 0;
    std::uint16_t num_verts = 0;
};

// FSlideWindowItem without the pointer: windows live in Geometry::swi_windows.
struct SwiItem
{
    std::uint32_t reserved[4] = {};
    std::uint32_t first_window = 0;
    std::uint32_t window_count = 0;
};

// Window index for a LOD in 0..1, as FProgressive::Render picks it
// (Layers/xrRender/FProgressive.cpp:88): LOD 1 (near) is window 0, the most
// detailed; LOD 0 (far) is the last window, the coarsest. The two window lists
// (the visual's own OGF_SWIDATA for MT2, fsL_SWIS for MT11) are selected the
// same way, so both use this.
std::uint32_t swi_window_for_lod(std::uint32_t window_count, float lod);

// The screen-space LOD the engine computes for a visual's bounding sphere
// (Layers/xrRender/r__dsgraph_render.cpp:19, with the constants built in
// r2_R_calculate.cpp:71-78 from r__ssa_glod_start 256, r__ssa_glod_end 64,
// (90/FOV)^2 and r__geometry_lod):
//
//   ssa = radius / distance^2
//   LOD = sqrt(clamp((ssa - end) / (start - end), 0, 1))
//
// Used by the host measurement (tools/level-verify.cpp) and the demo, so the
// number the demo draws is the number that was measured.
float visual_lod(float radius, float distance, float screen_width, float screen_height, float fov_degrees,
    float geometry_lod);

// g_fSCREEN (r2_R_calculate.cpp:72): the denominator every SSA threshold is
// divided by - Width * Height * (90/FOV)^2 * (EPS_S + r__geometry_lod). Compute
// it once for a resolution; visual_lod() does the same internally.
float ssa_screen_size(float screen_width, float screen_height, float fov_degrees, float geometry_lod);

// The engine's per-visual "too small to draw" test (r__dsgraph_build.cpp:57-58):
// ssa = radius / distance^2, and the visual is discarded when
// ssa <= ssa_discard^2 / screen, with r__ssa_discard = 3.5 by default. This is
// the rule that decides whether a tree is worth a draw call at a distance, so it
// is shared by the tool and the demo rather than reinvented per path.
bool visual_too_small(float radius, float distance, float screen, float ssa_discard);

// Six clip planes of a view-projection matrix, for per-visual view culling.
// The matrix is row-major with a column vector (m * p), the same convention as
// the demo's Mat4 and the engine's Fmatrix. Inside the frustum is
// a*x + b*y + c*z + d >= 0 for every plane; the planes are normalised, so the
// signed distance of a point is in world units and a bounding sphere with a
// world radius can be tested directly. The projection maps near/far to NDC z
// -1/+1 (OpenGL-style clip depth, which is what the RSX viewport scale 0.5 /
// offset 0.5 and the demo's mat4_perspective use).
struct Frustum
{
    float planes[6][4];
};

Frustum frustum_from_view_projection(const float m[16]);

// True when the sphere is entirely outside at least one clip plane. A sphere
// intersecting a plane is kept (conservative, never culls a visible visual).
bool frustum_sphere_outside(const Frustum& frustum, const float center[3], float radius);

// OGF_TREEDEF2's Fmatrix is row-major with the position in row 3 and it applies
// as a row vector (p * M), which is the convention that reproduces the
// OGF_HEADER bbox from the model vertices. A view-projection multiply and the
// demo's vertex program are column-vector (VP * p), so a tree needs the
// transpose: out = M^T, translation in the fourth column. Using M directly
// leaves the translation in the w row instead, w runs through zero inside a
// triangle and the geometry wraps through infinity (docs/ps3/log/2026-10.md step 29).
void tree_model_matrix(const float xform[16], float out_column_major[16]);

struct Geometry
{
    std::vector<VertexBuffer> vertex_buffers;
    std::vector<IndexBuffer> index_buffers;
    std::vector<SwiItem> swis;
    std::vector<SwiWindow> swi_windows;

    std::size_t vertex_bytes = 0;
    std::size_t index_bytes = 0;
    std::uint64_t total_vertices = 0;
    std::uint64_t total_indices = 0;

    // Chunks found in the file, in file order, for the log.
    struct Chunk
    {
        std::uint32_t id;
        std::size_t size;
    };
    std::vector<Chunk> chunks;

    std::vector<std::string> warnings; // non-fatal oddities
    std::string error;                 // empty when parsing succeeded
};

// level.geom: fsL_VB (9), fsL_IB (10), fsL_SWIS (11).
bool parse_level_geometry(Reader& reader, Geometry& out);
inline bool parse_level_geometry(const void* data, std::size_t size, Geometry& out)
{
    MemoryReader reader(data, size);
    return parse_level_geometry(reader, out);
}

// CPortal::level_portal_data_t, written as one raw struct by xrLC:
//   u16 sector_front, u16 sector_back, Fvector[6] vertices, u32 count
// svector<Fvector,6> is a plain array plus a u32, so the record is 80 bytes on
// every platform (no pointers), only the field order/padding matters.
constexpr std::size_t kPortalRecordSize = 80;

struct Portal
{
    std::uint16_t sector_front = 0;
    std::uint16_t sector_back = 0;
    std::uint32_t vertex_count = 0;
    float vertices[6][3] = {};
};

struct Sector
{
    std::uint32_t root_visual = 0;
    std::vector<std::uint16_t> portals;
};

// ogf_header (44 bytes), the first chunk of every visual in fsL_VISUALS.
// OGF_GCONTAINER (when present) makes the visual a *reference* into the shared
// vertex/index containers of level.geom instead of inline geometry:
//   u32 vb_index, u32 v_base, u32 v_count, u32 ib_index, u32 i_base, u32 i_count
// (FVisual.cpp:36-54, OGF_GCONTAINER = 21 in xrCore/FMesh.hpp).
//
// What the real l01_escape file shows (tools/level-verify.cpp re-checks all of
// this on a dump):
//  - Leaf visuals carry a container; MT1 hierrarhy (children links,
//    OGF_CHILDREN_L) and MT6 LOD (OGF_LODDEF2) are nodes and do not.
//  - MT0 (normal) and MT2 (progressive) vertices are baked world space: the
//    OGF_HEADER bbox equals the bbox of the referenced vertex range.
//  - MT7 (tree static) and MT11 (tree progressive) vertices are model space and
//    instanced: one container is referenced by many visuals, and the OGF_HEADER
//    bbox holds the instance position (world space). They need per-instance
//    transforms (OGF_TREEDEF2) and are not drawable from a container alone.
//  - Indices are u16 relative to v_base: every index of a visual is below its
//    own v_count, so buffer i is *not* paired with buffer i (19 VBs vs 10 IBs).
//  - MT2 (progressive) carries its LOD windows inline: after the container, an
//    OGF_SWIDATA chunk (id 6) holds 4 reserved u32, a u32 count, then `count`
//    FSlideWindow records (8 bytes each: u32 offset, u16 num_tris, u16 num_verts).
//    This is the same record FProgressive::Load reads into nSWI
//    (Layers/xrRender/FProgressive.cpp:40-48), and window k is drawn as
//    indices [i_base + offset, + num_tris * 3) - `offset` is an *index* offset,
//    not a vertex one (FProgressive.cpp:94 passes iBase + SW.offset as the start
//    index). The windows slide over the visual's index range: they overlap and
//    the offsets *decrease* as the window coarsens, so the full i_count draw is
//    not any one LOD but every LOD's indices at once - that is the demo's MT2
//    over-draw. Window 0 is the most detailed and last is the coarsest.
//  - MT11 (tree progressive) instead carries OGF_SWICONTAINER (id 20), a u32 id
//    into level.geom's fsL_SWIS table (FTreeVisual.cpp:220-224). Its windows are
//    Geometry::swis[swi_id] and are shared by every instance of the model.
//  - MT7/MT11 also carry OGF_TREEDEF2 (id 12): a 4x4 Fmatrix followed by two
//    5-float lighting scales, 104 bytes (FTreeVisual.cpp:56-66). Row 3 of the
//    matrix is the instance position in world space; the container vertices are
//    a model around the origin (~3 x 3 x 8 m for a tree), and the OGF_HEADER bbox
//    is that model placed and rotated. So the matrix, not the vertex data, is
//    what puts a tree in the level.
struct Visual
{
    std::uint8_t format_version = 0;
    std::uint8_t type = 0; // MT_*
    std::uint16_t shader_id = 0;
    float bb_min[3] = {};
    float bb_max[3] = {};
    float bs_center[3] = {};
    float bs_radius = 0.0f;

    bool has_header = false;
    bool has_container = false;
    bool has_fastpath = false; // OGF_FASTPATH (22), ignored by the demo

    // OGF_CHILDREN_L (10): a u32 count followed by that many indices into
    // Level::visuals. Hierrarhy nodes (MT1/MT6) point at their child visuals;
    // the parser keeps them so sector visibility can map leaf visuals.
    bool has_children = false;
    std::vector<std::uint32_t> children;

    std::uint32_t vb_index = 0;
    std::uint32_t v_base = 0;
    std::uint32_t v_count = 0;
    std::uint32_t ib_index = 0;
    std::uint32_t i_base = 0;
    std::uint32_t i_count = 0;

    // OGF_SWIDATA (MT2): the visual's own windows, copied into Level::swi_windows.
    bool has_swi = false;
    std::uint32_t swi_first_window = 0;
    std::uint32_t swi_window_count = 0;
    // OGF_SWICONTAINER (MT11): an id into Geometry::swis.
    bool has_swi_id = false;
    std::uint32_t swi_id = 0;

    // OGF_TREEDEF2 (MT7/MT11): the instance transform (a 4x4 row-major matrix
    // whose row 3 is the world position; the model vertices are around the
    // origin, unlike MT0/MT2) followed by two 5-float lighting colour blocks.
    // 116 bytes of the 11,538 visuals' ~1.3 MB.
    bool has_treedef = false;
    float tree_xform[16] = {};
    // The two _5color blocks that follow it, raw as on disk: rgb[3], hemi, sun.
    // FTreeVisual::Load halves them and the render builds c_scale/c_bias/c_sun
    // from them (docs/ps3/log/2026-10.md step 36); the demo applies that, the parser does not.
    float tree_scale[5] = {};
    float tree_bias[5] = {};
};

struct Level
{
    std::vector<Sector> sectors;
    std::vector<Portal> portals;
    std::vector<Visual> visuals;

    // Window pool for the visuals' own OGF_SWIDATA (MT2): one vector instead of
    // 411 small ones. l01_escape: 38,599 windows, 309 KiB. A visual's windows are
    // swi_windows[swi_first_window .. + swi_window_count).
    std::vector<SwiWindow> swi_windows;

    // fsL_SHADERS: one name per shader entry, each of the form
    // "shader/texture_list" (the list is comma separated). A visual's
    // shader_id indexes this vector; entry 0 is empty because the engine
    // reserves it (r2_loader.cpp:33-52, which splits every name at '/' into the
    // shader name and the texture list).
    std::vector<std::string> shaders;
    std::uint32_t shader_count = 0;

    // Union of the visual bounding boxes.
    float bb_min[3] = {};
    float bb_max[3] = {};
    bool has_bbox = false;

    std::vector<Geometry::Chunk> chunks;

    std::vector<std::string> warnings; // non-fatal oddities
    std::string error;                 // empty when parsing succeeded
};

// level: fsL_SHADERS (2), fsL_VISUALS (3), fsL_PORTALS (4), fsL_SECTORS (8).
// fsL_HEADER (1), fsL_LIGHT_DYNAMIC (6) and fsL_GLOWS (7) are only logged.
bool parse_level(Reader& reader, Level& out);
inline bool parse_level(const void* data, std::size_t size, Level& out)
{
    MemoryReader reader(data, size);
    return parse_level(reader, out);
}
} // namespace ps3geom
