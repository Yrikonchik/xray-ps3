#include "level_format.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <utility>

namespace ps3geom
{
MemoryReader::MemoryReader(const void* data, std::uint64_t size)
    : m_data(static_cast<const std::uint8_t*>(data)), m_size(m_data != nullptr ? size : 0)
{
}

std::uint64_t MemoryReader::size() const { return m_size; }

bool MemoryReader::read(std::uint64_t offset, void* destination, std::size_t count)
{
    if (m_data == nullptr || offset > m_size || count > m_size - offset)
        return false;
    if (count != 0)
        std::memcpy(destination, m_data + offset, count);
    return true;
}

namespace
{
// IWriter::w_chunk() sets this on the chunk id when the payload is compressed.
constexpr std::uint32_t kCompressMark = 0x80000000u;

// Chunk ids (Common/LevelStructure.hpp).
constexpr std::uint32_t fsL_SHADERS = 2;
constexpr std::uint32_t fsL_VISUALS = 3;
constexpr std::uint32_t fsL_PORTALS = 4;
constexpr std::uint32_t fsL_SECTORS = 8;
constexpr std::uint32_t fsL_VB = 9;
constexpr std::uint32_t fsL_IB = 10;
constexpr std::uint32_t fsL_SWIS = 11;
constexpr std::uint32_t fsP_Portals = 1;
constexpr std::uint32_t fsP_Root = 2;
constexpr std::uint32_t OGF_HEADER = 1;
constexpr std::uint32_t OGF_SWIDATA = 6;
constexpr std::uint32_t OGF_CHILDREN_L = 10;
constexpr std::uint32_t OGF_TREEDEF2 = 12;
constexpr std::uint32_t OGF_SWICONTAINER = 20;
constexpr std::uint32_t OGF_GCONTAINER = 21;
constexpr std::uint32_t OGF_FASTPATH = 22;

// sizeof(ogf_header): u8 + u8 + u16 + ogf_bbox + ogf_bsphere.
constexpr std::size_t kOgfHeaderSize = 44;
// 6 x u32: vb_index, v_base, v_count, ib_index, i_base, i_count.
constexpr std::size_t kOgfContainerSize = 24;
// FSlideWindowItem on disk: 4 x reserved u32 + u32 count, then count records.
constexpr std::size_t kOgfSwiDataHeaderSize = 20;
constexpr std::size_t kSwiWindowSize = 8;
// Fmatrix (16 floats) + two _5color (Fvector rgb + hemi + sun = 20 bytes).
constexpr std::size_t kOgfTreeDefSize = 64 + 2 * 20;
// (MAXD3DDECLLENGTH + 1) elements are peeked to find the 0xFF terminator, the
// same buffer size LoadBuffers() uses.
constexpr std::size_t kMaxDeclElements = 65;

// Bounds-checked little-endian cursor over a Reader. `pos` is relative to the
// window [base, base + length); pos <= length is an invariant.
struct Cursor
{
    Reader* source = nullptr;
    std::uint64_t base = 0;
    std::uint64_t length = 0;
    std::uint64_t pos = 0;
    bool ok = true;

    bool need(std::uint64_t n)
    {
        if (!ok)
            return false;
        if (n > length - pos)
        {
            ok = false;
            return false;
        }
        return true;
    }

    bool read_at(std::uint64_t at, void* destination, std::size_t n)
    {
        return source->read(base + at, destination, n);
    }

    std::uint16_t u16()
    {
        std::uint8_t bytes[2];
        if (!need(2) || !read_at(pos, bytes, sizeof(bytes)))
        {
            ok = false;
            return 0;
        }
        pos += 2;
        return static_cast<std::uint16_t>(bytes[0] | (bytes[1] << 8));
    }

    std::uint8_t u8()
    {
        std::uint8_t byte = 0;
        if (!need(1) || !read_at(pos, &byte, 1))
        {
            ok = false;
            return 0;
        }
        ++pos;
        return byte;
    }

    std::uint32_t u32()
    {
        std::uint8_t bytes[4];
        if (!need(4) || !read_at(pos, bytes, sizeof(bytes)))
        {
            ok = false;
            return 0;
        }
        pos += 4;
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8)
            | (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
    }

    float f32()
    {
        const std::uint32_t bits = u32();
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    void skip(std::uint64_t n)
    {
        if (need(n))
            pos += n;
    }

    // Null-terminated string, bounded by the chunk payload. A string without a
    // terminator inside the payload fails the cursor instead of running on.
    bool string_z(std::string& out)
    {
        out.clear();
        for (;;)
        {
            std::uint8_t byte = 0;
            if (!need(1) || !read_at(pos, &byte, 1))
            {
                ok = false;
                return false;
            }
            ++pos;
            if (byte == 0)
                return true;
            if (out.size() >= 4096)
            {
                ok = false;
                return false;
            }
            out.push_back(static_cast<char>(byte));
        }
    }
};

struct RawChunk
{
    std::uint32_t id = 0;
    bool compressed = false;
    Cursor payload;
};

// Walks the chunk stream at c.pos. Returns false when the stream is truncated
// (the cursor is then left in the failed state and `error` says why).
bool next_chunk(Cursor& c, RawChunk& chunk)
{
    if (!c.need(8))
        return false;

    const std::uint32_t raw_id = c.u32();
    const std::uint32_t chunk_size = c.u32();

    if (!c.ok || !c.need(chunk_size))
        return false;

    chunk.id = raw_id & ~kCompressMark;
    chunk.compressed = (raw_id & kCompressMark) != 0;
    chunk.payload = Cursor{ c.source, c.base + c.pos, chunk_size, 0, true };
    c.pos += chunk_size;
    return true;
}

// Reads the `stream` field of declaration element `index`, which starts at the
// cursor position. Only that u16 is needed to find the 0xFF terminator.
bool peek_decl_stream(const Cursor& c, std::size_t index, std::uint32_t& value)
{
    std::uint8_t bytes[2];
    if (!c.source->read(c.base + c.pos + index * 8, bytes, sizeof(bytes)))
        return false;
    value = static_cast<std::uint32_t>(bytes[0] | (bytes[1] << 8));
    return true;
}

bool fail(std::string& error, const char* message)
{
    if (error.empty())
        error = message;
    return false;
}

bool parse_vb(const Cursor& chunk, Geometry& out, std::string& error)
{
    Cursor c = chunk;
    const std::uint32_t count = c.u32();
    if (!c.ok)
        return fail(error, "fsL_VB: truncated buffer count");
    // Each record needs at least its 8-byte declaration terminator and 4-byte
    // vertex count. Reject impossible counts before reserving anything.
    if (count > (c.length - c.pos) / 12u)
        return fail(error, "fsL_VB: buffer count runs past chunk");

    out.vertex_buffers.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        // Peek up to (MAXD3DDECLLENGTH + 1) elements for the 0xFF terminator.
        if (!c.need(8))
            return fail(error, "fsL_VB: truncated vertex declaration");

        std::size_t elements = 0; // includes the terminator
        while (true)
        {
            if (!c.need((elements + 1) * 8))
                return fail(error, "fsL_VB: vertex declaration runs past the chunk");
            std::uint32_t stream_field = 0;
            if (!peek_decl_stream(c, elements, stream_field))
                return fail(error, "fsL_VB: vertex declaration is unreadable");
            if (stream_field == 0xFF)
            {
                ++elements;
                break;
            }
            ++elements;
            if (elements > kMaxDeclElements)
                return fail(error, "fsL_VB: vertex declaration has no 0xFF terminator");
        }

        VertexBuffer buffer;
        buffer.decl.reserve(elements - 1);
        for (std::size_t e = 0; e + 1 < elements; ++e)
        {
            DeclElement element;
            element.stream = c.u16();
            element.offset = c.u16();
            const std::uint8_t type = static_cast<std::uint8_t>(c.u8());
            element.type = type < static_cast<std::uint8_t>(VertexType::Count) ? static_cast<VertexType>(type) : VertexType::Float1;
            element.method = static_cast<std::uint8_t>(c.u8());
            const std::uint8_t usage = static_cast<std::uint8_t>(c.u8());
            element.usage = usage < static_cast<std::uint8_t>(VertexUsage::Count) ? static_cast<VertexUsage>(usage) : VertexUsage::Position;
            element.usage_index = static_cast<std::uint8_t>(c.u8());
            buffer.decl.push_back(element);
        }
        // Consume the terminator itself.
        c.skip(8);

        buffer.vertex_count = c.u32();
        buffer.stride = decl_stream_stride(buffer.decl, 0);
        const std::uint64_t data_offset = c.base + c.pos;
        const std::uint64_t data_size =
            static_cast<std::uint64_t>(buffer.vertex_count) * static_cast<std::uint64_t>(buffer.stride);

        if (buffer.vertex_count != 0 && buffer.stride == 0)
            return fail(error, "fsL_VB: buffer has vertices but no stream-0 elements");
        if (data_offset > std::numeric_limits<std::size_t>::max() ||
            data_size > std::numeric_limits<std::size_t>::max())
            return fail(error, "fsL_VB: vertex buffer size overflows size_t");

        buffer.data_offset = static_cast<std::size_t>(data_offset);
        buffer.data_size = static_cast<std::size_t>(data_size);
        if (!c.need(data_size))
            return fail(error, "fsL_VB: vertex data runs past the chunk");
        c.pos += data_size;

        out.vertex_bytes += buffer.data_size;
        out.total_vertices += buffer.vertex_count;
        out.vertex_buffers.push_back(std::move(buffer));
    }

    if (!c.ok)
        return fail(error, "fsL_VB: truncated");
    if (c.pos != c.length)
        out.warnings.push_back("fsL_VB: trailing bytes after the last buffer");
    return true;
}

bool parse_ib(const Cursor& chunk, Geometry& out, std::string& error)
{
    Cursor c = chunk;
    const std::uint32_t count = c.u32();
    if (!c.ok)
        return fail(error, "fsL_IB: truncated buffer count");
    // Each record has at least its 4-byte index count.
    if (count > (c.length - c.pos) / 4u)
        return fail(error, "fsL_IB: buffer count runs past chunk");

    out.index_buffers.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        IndexBuffer buffer;
        buffer.index_count = c.u32();
        const std::uint64_t data_offset = c.base + c.pos;
        const std::uint64_t data_size = static_cast<std::uint64_t>(buffer.index_count) * 2u;
        if (data_offset > std::numeric_limits<std::size_t>::max() ||
            data_size > std::numeric_limits<std::size_t>::max())
            return fail(error, "fsL_IB: index buffer size overflows size_t");
        buffer.data_offset = static_cast<std::size_t>(data_offset);
        buffer.data_size = static_cast<std::size_t>(data_size);

        if (!c.need(data_size))
            return fail(error, "fsL_IB: index data runs past the chunk");
        c.pos += data_size;

        out.index_bytes += buffer.data_size;
        out.total_indices += buffer.index_count;
        out.index_buffers.push_back(buffer);
    }

    if (!c.ok)
        return fail(error, "fsL_IB: truncated");
    return true;
}

bool parse_swis(const Cursor& chunk, Geometry& out, std::string& error)
{
    Cursor c = chunk;
    const std::uint32_t item_count = c.u32();
    if (!c.ok)
        return fail(error, "fsL_SWIS: truncated item count");
    // Each item has four reserved u32 values plus a u32 window count.
    if (item_count > (c.length - c.pos) / 20u)
        return fail(error, "fsL_SWIS: item count runs past chunk");

    out.swis.reserve(item_count);
    for (std::uint32_t i = 0; i < item_count; ++i)
    {
        SwiItem item;
        for (std::uint32_t& reserved : item.reserved)
            reserved = c.u32();
        const std::uint32_t window_count = c.u32();
        if (!c.ok)
            return fail(error, "fsL_SWIS: truncated item");

        const std::uint64_t window_bytes =
            static_cast<std::uint64_t>(window_count) * kSwiWindowSize;
        if (window_bytes > c.length - c.pos)
            return fail(error, "fsL_SWIS: window count runs past chunk");
        if (out.swi_windows.size() > std::numeric_limits<std::uint32_t>::max() - window_count)
            return fail(error, "fsL_SWIS: too many windows");

        item.first_window = static_cast<std::uint32_t>(out.swi_windows.size());
        item.window_count = window_count;
        out.swi_windows.reserve(out.swi_windows.size() + window_count);
        for (std::uint32_t w = 0; w < window_count; ++w)
        {
            SwiWindow window;
            window.offset = c.u32();
            window.num_tris = c.u16();
            window.num_verts = c.u16();
            if (!c.ok)
                return fail(error, "fsL_SWIS: truncated window");
            out.swi_windows.push_back(window);
        }
        out.swis.push_back(item);
    }

    if (!c.ok)
        return fail(error, "fsL_SWIS: truncated");
    return true;
}

bool parse_visuals(const Cursor& chunk, Level& out, std::string& error)
{
    Cursor c = chunk;
    while (c.pos < c.length)
    {
        RawChunk visual;
        if (!next_chunk(c, visual))
            return fail(error, "fsL_VISUALS: truncated visual");

        // Each visual is an OGF chunk stream. The probe needs OGF_HEADER
        // (types and bounding boxes) and OGF_GCONTAINER (the reference into
        // level.geom's shared buffers); everything else is skipped.
        Cursor v = visual.payload;
        Visual info;
        bool saw_any = false;
        while (v.pos < v.length)
        {
            RawChunk part;
            if (!next_chunk(v, part))
                return fail(error, "fsL_VISUALS: truncated chunk inside a visual");

            if (part.id == OGF_HEADER)
            {
                if (part.payload.length != kOgfHeaderSize)
                    return fail(error, "fsL_VISUALS: OGF_HEADER is not 44 bytes");

                Cursor h = part.payload;
                info.format_version = h.u8();
                info.type = h.u8();
                info.shader_id = h.u16();
                for (float& value : info.bb_min)
                    value = h.f32();
                for (float& value : info.bb_max)
                    value = h.f32();
                for (float& value : info.bs_center)
                    value = h.f32();
                info.bs_radius = h.f32();
                if (!h.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_HEADER");
                info.has_header = true;
                saw_any = true;
            }
            else if (part.id == OGF_GCONTAINER)
            {
                if (part.payload.length != kOgfContainerSize)
                    return fail(error, "fsL_VISUALS: OGF_GCONTAINER is not 24 bytes");

                Cursor g = part.payload;
                info.vb_index = g.u32();
                info.v_base = g.u32();
                info.v_count = g.u32();
                info.ib_index = g.u32();
                info.i_base = g.u32();
                info.i_count = g.u32();
                if (!g.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_GCONTAINER");
                info.has_container = true;
                saw_any = true;
            }
            else if (part.id == OGF_SWIDATA)
            {
                // FSlideWindowItem as FProgressive::Load reads it: 16 reserved
                // bytes, a u32 count, then count FSlideWindow records.
                if (part.payload.length < kOgfSwiDataHeaderSize)
                    return fail(error, "fsL_VISUALS: OGF_SWIDATA is shorter than its header");

                Cursor s = part.payload;
                for (int i = 0; i < 4; ++i)
                    s.u32(); // reserved
                const std::uint32_t window_count = s.u32();
                if (!s.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_SWIDATA header");
                if (std::uint64_t(window_count) * kSwiWindowSize != part.payload.length - kOgfSwiDataHeaderSize)
                    return fail(error, "fsL_VISUALS: OGF_SWIDATA size does not match its window count");

                if (out.swi_windows.size() > std::numeric_limits<std::uint32_t>::max() - window_count)
                    return fail(error, "fsL_VISUALS: too many SWI windows");
                info.swi_first_window = static_cast<std::uint32_t>(out.swi_windows.size());
                info.swi_window_count = window_count;
                out.swi_windows.reserve(out.swi_windows.size() + window_count);
                for (std::uint32_t w = 0; w < window_count; ++w)
                {
                    SwiWindow window;
                    window.offset = s.u32();
                    window.num_tris = s.u16();
                    window.num_verts = s.u16();
                    if (!s.ok)
                        return fail(error, "fsL_VISUALS: truncated OGF_SWIDATA window");
                    out.swi_windows.push_back(window);
                }
                info.has_swi = true;
                saw_any = true;
            }
            else if (part.id == OGF_TREEDEF2)
            {
                // Fmatrix (16 floats, row 3 is the position) + c_scale + c_bias
                // (FTreeVisual.cpp:56-66). Only the matrix is kept: the demo has
                // no lighting, so the two 5-float colour scales are skipped.
                if (part.payload.length != kOgfTreeDefSize)
                    return fail(error, "fsL_VISUALS: OGF_TREEDEF2 is not 104 bytes");

                Cursor s = part.payload;
                for (float& value : info.tree_xform)
                    value = s.f32();
                for (float& value : info.tree_scale)
                    value = s.f32();
                for (float& value : info.tree_bias)
                    value = s.f32();
                if (!s.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_TREEDEF2");
                info.has_treedef = true;
                saw_any = true;
            }
            else if (part.id == OGF_SWICONTAINER)
            {
                // One u32: the id of a fsL_SWIS item (FTreeVisual.cpp:220-224).
                if (part.payload.length != 4)
                    return fail(error, "fsL_VISUALS: OGF_SWICONTAINER is not 4 bytes");

                Cursor s = part.payload;
                info.swi_id = s.u32();
                if (!s.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_SWICONTAINER");
                info.has_swi_id = true;
                saw_any = true;
            }
            else if (part.id == OGF_FASTPATH)
            {
                info.has_fastpath = true;
            }
            else if (part.id == OGF_CHILDREN_L)
            {
                // FHierrarhyVisual::Load: u32 count, then count u32 visual ids.
                if (part.payload.length < 4)
                    return fail(error, "fsL_VISUALS: OGF_CHILDREN_L is shorter than its count");
                Cursor c = part.payload;
                const std::uint32_t child_count = c.u32();
                if (!c.ok)
                    return fail(error, "fsL_VISUALS: truncated OGF_CHILDREN_L count");
                if (std::uint64_t(child_count) * 4 != part.payload.length - 4)
                    return fail(error, "fsL_VISUALS: OGF_CHILDREN_L size does not match its child count");
                info.children.clear();
                info.children.reserve(child_count);
                for (std::uint32_t child = 0; child < child_count; ++child)
                {
                    info.children.push_back(c.u32());
                    if (!c.ok)
                        return fail(error, "fsL_VISUALS: truncated OGF_CHILDREN_L child");
                }
                info.has_children = true;
                saw_any = true;
            }
        }

        // A window is a sub-range of the visual's own index range, and its
        // vertices are the first num_verts of the visual's vertex range. Checked
        // here because both chunks are in hand; a failure means the window cannot
        // be drawn from this container.
        if (info.has_swi && info.has_container)
        {
            std::uint32_t bad = 0;
            for (std::uint32_t w = 0; w < info.swi_window_count; ++w)
            {
                const SwiWindow& window = out.swi_windows[info.swi_first_window + w];
                if (std::uint64_t(window.offset) + std::uint64_t(window.num_tris) * 3 > info.i_count ||
                    window.num_verts > info.v_count)
                    ++bad;
            }
            if (bad != 0)
            {
                char message[160];
                // Not %zu: the PPU printf prints that literally (ps3/xrlink/main.cpp:105).
                std::snprintf(message, sizeof(message),
                    "fsL_VISUALS: visual %lu has %u of %u SWI windows outside its container range",
                    (unsigned long)out.visuals.size(), bad, info.swi_window_count);
                out.warnings.push_back(message);
            }
        }

        if (info.has_header)
        {
            if (!out.has_bbox)
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    out.bb_min[axis] = info.bb_min[axis];
                    out.bb_max[axis] = info.bb_max[axis];
                }
                out.has_bbox = true;
            }
            else
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    if (info.bb_min[axis] < out.bb_min[axis])
                        out.bb_min[axis] = info.bb_min[axis];
                    if (info.bb_max[axis] > out.bb_max[axis])
                        out.bb_max[axis] = info.bb_max[axis];
                }
            }
        }
        else
        {
            out.warnings.push_back("fsL_VISUALS: visual without OGF_HEADER");
        }

        // Keep every visual in file order: OGF_CHILDREN_L and sector roots
        // index into this array, so skipping an empty/unknown visual would
        // shift every later visual id. A visual without recognized chunks is
        // kept (with its warning if it also lacked OGF_HEADER).
        (void)saw_any;
        out.visuals.push_back(info);
    }
    return c.ok;
}

bool parse_portals(const Cursor& chunk, Level& out, std::string& error)
{
    if (chunk.length % kPortalRecordSize != 0)
        return fail(error, "fsL_PORTALS: size is not a multiple of 80");

    const std::size_t count = static_cast<std::size_t>(chunk.length / kPortalRecordSize);
    out.portals.reserve(count);
    Cursor c = chunk;
    for (std::size_t i = 0; i < count; ++i)
    {
        Portal portal;
        portal.sector_front = c.u16();
        portal.sector_back = c.u16();
        for (auto& vertex : portal.vertices)
            for (float& value : vertex)
                value = c.f32();
        portal.vertex_count = c.u32();
        if (!c.ok)
            return fail(error, "fsL_PORTALS: truncated portal");
        if (portal.vertex_count > 6)
            return fail(error, "fsL_PORTALS: portal has more than 6 vertices");
        out.portals.push_back(portal);
    }
    return true;
}

bool parse_sectors(const Cursor& chunk, Level& out, std::string& error)
{
    Cursor c = chunk;
    while (c.pos < c.length)
    {
        RawChunk sector_chunk;
        if (!next_chunk(c, sector_chunk))
            return fail(error, "fsL_SECTORS: truncated sector");

        Sector sector;
        Cursor s = sector_chunk.payload;
        bool have_root = false;
        while (s.pos < s.length)
        {
            RawChunk part;
            if (!next_chunk(s, part))
                return fail(error, "fsL_SECTORS: truncated chunk inside a sector");

            if (part.id == fsP_Portals)
            {
                if (part.payload.length % 2 != 0)
                    return fail(error, "fsP_Portals: odd size");
                Cursor p = part.payload;
                sector.portals.reserve(static_cast<std::size_t>(part.payload.length / 2));
                while (p.pos < p.length)
                    sector.portals.push_back(p.u16());
                if (!p.ok)
                    return fail(error, "fsP_Portals: truncated");
            }
            else if (part.id == fsP_Root)
            {
                if (part.payload.length != 4)
                    return fail(error, "fsP_Root: not 4 bytes");
                Cursor r = part.payload;
                sector.root_visual = r.u32();
                have_root = r.ok;
            }
        }
        if (!have_root)
            return fail(error, "fsL_SECTORS: sector without fsP_Root");
        out.sectors.push_back(std::move(sector));
    }
    return c.ok;
}

bool parse_shaders(const Cursor& chunk, Level& out, std::string& error)
{
    Cursor c = chunk;
    const std::uint32_t count = c.u32();
    if (!c.ok)
        return fail(error, "fsL_SHADERS: truncated");
    if (count > 65536)
        return fail(error, "fsL_SHADERS: implausible shader count");

    out.shaders.clear();
    out.shaders.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::string name;
        if (!c.string_z(name))
            return fail(error, "fsL_SHADERS: unterminated shader name");
        out.shaders.push_back(std::move(name));
    }
    out.shader_count = count;
    return true;
}
} // namespace

std::uint32_t swi_window_for_lod(std::uint32_t window_count, float lod)
{
    if (window_count == 0)
        return 0;
    if (!(lod > 0.0f)) // also catches NaN
        lod = 0.0f;
    if (lod > 1.0f)
        lod = 1.0f;
    // iFloor((1 - LOD) * (count - 1) + 0.5), FProgressive.cpp:88.
    const float step = (1.0f - lod) * float(window_count - 1) + 0.5f;
    std::uint32_t index = static_cast<std::uint32_t>(step);
    if (index >= window_count)
        index = window_count - 1;
    return index;
}

float visual_lod(float radius, float distance, float screen_width, float screen_height, float fov_degrees,
    float geometry_lod)
{
    const float screen = ssa_screen_size(screen_width, screen_height, fov_degrees, geometry_lod);
    if (!(screen > 0.0f))
        return 0.0f;

    const float ssa_start = (256.0f / 3.0f) * (256.0f / 3.0f) / screen;
    const float ssa_end = (64.0f / 3.0f) * (64.0f / 3.0f) / screen;
    const float ssa = radius / (distance * distance + 0.0000001f);

    float t = (ssa - ssa_end) / (ssa_start - ssa_end);
    if (!(t > 0.0f)) // also catches NaN
        t = 0.0f;
    if (t > 1.0f)
        t = 1.0f;
    return std::sqrt(t);
}

float ssa_screen_size(float screen_width, float screen_height, float fov_degrees, float geometry_lod)
{
    const float fov_factor = (90.0f / fov_degrees) * (90.0f / fov_degrees);
    // EPS_S + ps_r__LOD, r2_R_calculate.cpp:72.
    return screen_width * screen_height * fov_factor * (0.0000001f + geometry_lod);
}

bool visual_too_small(float radius, float distance, float screen, float ssa_discard)
{
    if (!(screen > 0.0f))
        return true; // no screen, nothing worth drawing
    const float ssa = radius / (distance * distance + 0.0000001f);
    return ssa <= (ssa_discard * ssa_discard) / screen;
}

Frustum frustum_from_view_projection(const float m[16])
{
    // Rows of the row-major matrix: clip = m * p, so row r contributes
    // m[r*4 + 0..3] * p. Gribb/Hartmann plane extraction:
    //   left   clip.x >= -clip.w  -> row3 + row0
    //   right  clip.x <=  clip.w  -> row3 - row0
    //   bottom clip.y >= -clip.w  -> row3 + row1
    //   top    clip.y <=  clip.w  -> row3 - row1
    //   near   clip.z >= -clip.w  -> row3 + row2 (NDC z -1)
    //   far    clip.z <=  clip.w  -> row3 - row2 (NDC z +1)
    const float* const row0 = m + 0;
    const float* const row1 = m + 4;
    const float* const row2 = m + 8;
    const float* const row3 = m + 12;

    Frustum frustum = {};
    for (int c = 0; c < 4; ++c)
    {
        frustum.planes[0][c] = row3[c] + row0[c];
        frustum.planes[1][c] = row3[c] - row0[c];
        frustum.planes[2][c] = row3[c] + row1[c];
        frustum.planes[3][c] = row3[c] - row1[c];
        frustum.planes[4][c] = row3[c] + row2[c];
        frustum.planes[5][c] = row3[c] - row2[c];
    }
    for (int p = 0; p < 6; ++p)
    {
        const float length = std::sqrt(frustum.planes[p][0] * frustum.planes[p][0] +
            frustum.planes[p][1] * frustum.planes[p][1] + frustum.planes[p][2] * frustum.planes[p][2]);
        if (length > 0.0f)
            for (int c = 0; c < 4; ++c)
                frustum.planes[p][c] /= length;
    }
    return frustum;
}

bool frustum_sphere_outside(const Frustum& frustum, const float center[3], float radius)
{
    for (int p = 0; p < 6; ++p)
    {
        const float* const plane = frustum.planes[p];
        const float distance =
            plane[0] * center[0] + plane[1] * center[1] + plane[2] * center[2] + plane[3];
        if (distance < -radius)
            return true;
    }
    return false;
}

void tree_model_matrix(const float xform[16], float out_column_major[16])
{
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            out_column_major[row * 4 + column] = xform[column * 4 + row];
}

std::uint8_t vertex_type_size(VertexType type)
{
    switch (type)
    {
    case VertexType::Float1: return 4;
    case VertexType::Float2: return 8;
    case VertexType::Float3: return 12;
    case VertexType::Float4: return 16;
    case VertexType::D3DColor: return 4;
    case VertexType::UByte4: return 4;
    case VertexType::Short2: return 4;
    case VertexType::Short4: return 8;
    case VertexType::UByte4N: return 4;
    case VertexType::Short2N: return 4;
    case VertexType::Short4N: return 8;
    case VertexType::UShort2N: return 4;
    case VertexType::UShort4N: return 8;
    case VertexType::UDec3: return 4;
    case VertexType::Dec3N: return 4;
    case VertexType::Float16_2: return 4;
    case VertexType::Float16_4: return 8;
    case VertexType::Count: break;
    }
    return 0;
}

const char* vertex_type_name(VertexType type)
{
    switch (type)
    {
    case VertexType::Float1: return "float1";
    case VertexType::Float2: return "float2";
    case VertexType::Float3: return "float3";
    case VertexType::Float4: return "float4";
    case VertexType::D3DColor: return "d3dcolor";
    case VertexType::UByte4: return "ubyte4";
    case VertexType::Short2: return "short2";
    case VertexType::Short4: return "short4";
    case VertexType::UByte4N: return "ubyte4n";
    case VertexType::Short2N: return "short2n";
    case VertexType::Short4N: return "short4n";
    case VertexType::UShort2N: return "ushort2n";
    case VertexType::UShort4N: return "ushort4n";
    case VertexType::UDec3: return "udec3";
    case VertexType::Dec3N: return "dec3n";
    case VertexType::Float16_2: return "float16_2";
    case VertexType::Float16_4: return "float16_4";
    case VertexType::Count: break;
    }
    return "?";
}

const char* vertex_usage_name(VertexUsage usage)
{
    switch (usage)
    {
    case VertexUsage::Position: return "position";
    case VertexUsage::BlendWeight: return "blendweight";
    case VertexUsage::BlendIndices: return "blendindices";
    case VertexUsage::Normal: return "normal";
    case VertexUsage::PSize: return "psize";
    case VertexUsage::TexCoord: return "texcoord";
    case VertexUsage::Tangent: return "tangent";
    case VertexUsage::Binormal: return "binormal";
    case VertexUsage::TessFactor: return "tessfactor";
    case VertexUsage::PositionT: return "positiont";
    case VertexUsage::Color: return "color";
    case VertexUsage::Fog: return "fog";
    case VertexUsage::Depth: return "depth";
    case VertexUsage::Sample: return "sample";
    case VertexUsage::Count: break;
    }
    return "?";
}

std::uint32_t decl_stream_stride(const std::vector<DeclElement>& decl, std::uint16_t stream)
{
    std::uint32_t stride = 0;
    for (const DeclElement& element : decl)
    {
        if (element.stream != stream)
            continue;
        const std::uint32_t end = static_cast<std::uint32_t>(element.offset) + vertex_type_size(element.type);
        if (end > stride)
            stride = end;
    }
    return stride;
}

std::uint32_t decl_stream_elements(const std::vector<DeclElement>& decl, std::uint16_t stream)
{
    std::uint32_t count = 0;
    for (const DeclElement& element : decl)
    {
        if (element.stream == stream)
            ++count;
    }
    return count;
}

bool parse_level_geometry(Reader& reader, Geometry& out)
{
    out = Geometry{};
    const std::uint64_t size = reader.size();
    if (size < 8)
    {
        out.error = "level.geom: empty file";
        return false;
    }

    Cursor c{ &reader, 0, size, 0, true };
    while (c.pos < c.length)
    {
        RawChunk chunk;
        if (!next_chunk(c, chunk))
        {
            fail(out.error, "level.geom: truncated top-level chunk");
            return false;
        }
        out.chunks.push_back({ chunk.id, static_cast<std::size_t>(chunk.payload.length) });

        if (chunk.compressed)
        {
            fail(out.error, "level.geom: compressed chunk, not supported");
            return false;
        }

        switch (chunk.id)
        {
        case fsL_VB:
            if (!parse_vb(chunk.payload, out, out.error))
                return false;
            break;
        case fsL_IB:
            if (!parse_ib(chunk.payload, out, out.error))
                return false;
            break;
        case fsL_SWIS:
            if (!parse_swis(chunk.payload, out, out.error))
                return false;
            break;
        default:
            break;
        }
    }

    if (out.vertex_buffers.empty())
    {
        fail(out.error, "level.geom: no fsL_VB chunk");
        return false;
    }
    if (out.index_buffers.empty())
    {
        fail(out.error, "level.geom: no fsL_IB chunk");
        return false;
    }
    // The engine keeps the two lists independent (CRender::LoadBuffers just
    // resizes nVB and nIB from their own counts and never compares them), so a
    // difference is legal. Report it, do not fail: the pairing check below is
    // what actually proves the layout.
    if (out.vertex_buffers.size() != out.index_buffers.size())
        out.warnings.push_back("level.geom: vertex and index buffer counts differ");
    return true;
}

bool parse_level(Reader& reader, Level& out)
{
    out = Level{};
    const std::uint64_t size = reader.size();
    if (size < 8)
    {
        out.error = "level: empty file";
        return false;
    }

    Cursor c{ &reader, 0, size, 0, true };
    while (c.pos < c.length)
    {
        RawChunk chunk;
        if (!next_chunk(c, chunk))
        {
            fail(out.error, "level: truncated top-level chunk");
            return false;
        }
        out.chunks.push_back({ chunk.id, static_cast<std::size_t>(chunk.payload.length) });

        if (chunk.compressed)
        {
            fail(out.error, "level: compressed chunk, not supported");
            return false;
        }

        switch (chunk.id)
        {
        case fsL_SHADERS:
            if (!parse_shaders(chunk.payload, out, out.error))
                return false;
            break;
        case fsL_VISUALS:
            if (!parse_visuals(chunk.payload, out, out.error))
                return false;
            break;
        case fsL_PORTALS:
            if (!parse_portals(chunk.payload, out, out.error))
                return false;
            break;
        case fsL_SECTORS:
            if (!parse_sectors(chunk.payload, out, out.error))
                return false;
            break;
        default:
            break;
        }
    }
    return true;
}
} // namespace ps3geom
