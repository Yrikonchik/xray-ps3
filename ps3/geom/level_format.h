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

    std::uint32_t vb_index = 0;
    std::uint32_t v_base = 0;
    std::uint32_t v_count = 0;
    std::uint32_t ib_index = 0;
    std::uint32_t i_base = 0;
    std::uint32_t i_count = 0;
};

struct Level
{
    std::vector<Sector> sectors;
    std::vector<Portal> portals;
    std::vector<Visual> visuals;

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
