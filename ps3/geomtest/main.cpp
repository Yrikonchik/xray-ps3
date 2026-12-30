/*
 * Milestone 5, step 1: level format probe.
 *
 * Reads l01_escape's `level` and `level.geom` through the engine's locator
 * (so the archive container, LZO decompression and the PS3 mmap stub are all
 * exercised) and parses them with ps3/geom/level_format.cpp. Nothing is
 * rendered: the point is to prove the format understanding on real data and to
 * measure what the files cost in RAM.
 *
 * Reported:
 *   - the top-level chunk table of both files,
 *   - every vertex buffer: vertex count, stride, declaration, byte size,
 *   - every index buffer, and max index vs the paired vertex count,
 *   - SWI items/windows, sectors, portals, visuals, the union bounding box,
 *   - the first few vertices of the first buffer as plain world coordinates,
 *   - user memory before/after each file, and the time each open+parse took.
 *
 * Test data lives in /dev_hdd0/tmp/xrtest (the same tree ps3_fstest builds):
 * the 15 gamedata.db* archives of a legitimately owned copy of the game.
 * Output goes to /dev_hdd0/tmp/ps3_geomtest.log.
 *
 * Build target: ps3_geom_test (added by ps3/ps3-platform.cmake).
 */
#include "Common/Platform.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "ps3_memory_info.h"
#include "stream_reader.h"

#include "level_format.h"
#include "portal_graph.h"

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_geomtest.log",
    "/dev_usb000/ps3_geomtest.log",
    "/dev_usb001/ps3_geomtest.log",
    "ps3_geomtest.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kLevelDirName = "l01_escape";
/* Debug copies, so the PC can inspect the exact bytes the console parsed. */
const char* const kDumpDir = "/dev_hdd0/tmp/xrtest/dump";
const char* const kDumpGeom = "/dev_hdd0/tmp/xrtest/dump/level.geom";
const char* const kDumpLevel = "/dev_hdd0/tmp/xrtest/dump/level";

/* Minimal fsgame.ltx, only written when ps3_fstest has not created the full
 * one already: the aliases this probe needs are $arch_dir$ (the archives),
 * $game_data$ and $game_levels$. */
const char* const kMinimalFsGameLtx =
    "$app_data_root$         = true|  false| $fs_root$|            _appdata_\\\n"
    "$arch_dir$              = false| false| $fs_root$\n"
    "$game_data$             = false| true|  $fs_root$|            gamedata\\\n"
    "$game_levels$           = true|  false| $game_data$|          levels\\\n";

std::FILE* g_log = nullptr;

void emit(const char* format, ...)
{
    char buffer[1024];

    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    std::printf("%s", buffer);
    std::fflush(stdout);

    if (g_log != nullptr)
    {
        std::fputs(buffer, g_log);
        std::fflush(g_log);
    }
}

void open_log()
{
    for (const char* path : kLogCandidates)
    {
        g_log = std::fopen(path, "w");
        if (g_log != nullptr)
        {
            emit("[ps3] log file: %s\n", path);
            return;
        }
    }
}

bool ensure_dir(const char* path)
{
    if (mkdir(path, 0777) == 0)
        return true;
    return errno == EEXIST;
}

bool file_exists(const char* path)
{
    struct stat info;
    return stat(path, &info) == 0;
}

bool write_text_file(const char* path, const char* text)
{
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
        return false;

    const size_t length = std::strlen(text);
    const bool ok = std::fwrite(text, 1, length, file) == length;
    std::fclose(file);
    return ok;
}

/* Finds the l01_escape file whose name ends with `tail` ("level" or
 * "level.geom") and returns it exactly as the locator registered it, so the
 * probe does not have to guess the platform's path separator. */
bool find_level_file(const char* tail, std::string& out)
{
    FS_FileSet files;
    FS.file_list(files, "$game_levels$", FS_ListFiles, "*");

    const size_t tail_length = std::strlen(tail);
    for (const FS_File& file : files)
    {
        const char* const name = file.name.c_str();
        if (std::strstr(name, kLevelDirName) == nullptr)
            continue;

        const size_t length = std::strlen(name);
        if (length < tail_length)
            continue;
        if (0 == xr_stricmp(name + length - tail_length, tail))
        {
            out = name;
            return true;
        }
    }
    return false;
}

void report_memory(const char* when)
{
    size_t total = 0;
    size_t available = 0;
    if (ps3GetUserMemorySize(&total, &available) != 0)
    {
        emit("[ps3] user memory (%s): query failed\n", when);
        return;
    }

    const unsigned long mib = 1024ul * 1024ul;
    emit("[ps3] user memory (%s): total %lu MiB, available %lu MiB, used %lu MiB\n",
        when, static_cast<unsigned long>(total / mib), static_cast<unsigned long>(available / mib),
        static_cast<unsigned long>((total - available) / mib));
}

/* level files are little-endian; the PPU is not. */
float read_le_float(const void* at)
{
    const auto* bytes = static_cast<const unsigned char*>(at);
    const unsigned int bits = static_cast<unsigned int>(bytes[0]) | (static_cast<unsigned int>(bytes[1]) << 8)
        | (static_cast<unsigned int>(bytes[2]) << 16) | (static_cast<unsigned int>(bytes[3]) << 24);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

unsigned int read_le_u16(const void* at)
{
    const auto* bytes = static_cast<const unsigned char*>(at);
    return static_cast<unsigned int>(bytes[0]) | (static_cast<unsigned int>(bytes[1]) << 8);
}

void print_decl(const ps3geom::VertexBuffer& buffer)
{
    emit("      decl:");
    for (const ps3geom::DeclElement& element : buffer.decl)
    {
        emit(" %s%d:%s@%u", ps3geom::vertex_usage_name(element.usage), element.usage_index,
            ps3geom::vertex_type_name(element.type), static_cast<unsigned int>(element.offset));
    }
    emit("\n");
}

/* ps3geom::Reader over the engine's paging stream reader. level.geom is 57 MB,
 * so it is never materialized: each read is a seek plus a memcpy out of a 1 MiB
 * window of the archive (CStreamReader, BIG_FILE_READER_WINDOW_SIZE). */
class StreamReaderSource final : public ps3geom::Reader
{
public:
    explicit StreamReaderSource(CStreamReader& stream) : m_stream(stream) {}

    std::uint64_t size() const override { return m_stream.length(); }

    bool read(std::uint64_t offset, void* destination, std::size_t count) override
    {
        const std::uint64_t length = m_stream.length();
        if (offset > length || count > length - offset)
            return false;
        if (count == 0)
            return true;
        m_stream.seek(static_cast<int>(offset));
        m_stream.r(destination, count);
        return true;
    }

private:
    CStreamReader& m_stream;
};

/* Largest index in one index buffer, to prove the buffer pairs up with a
 * vertex buffer of the same number. Read in chunks, so the file is never
 * materialized; false means the source could not deliver the data. */
bool max_index(ps3geom::Reader& source, const ps3geom::IndexBuffer& buffer, unsigned int& largest)
{
    const std::size_t chunk_bytes = 64 * 1024;
    std::vector<unsigned char> chunk(chunk_bytes);

    largest = 0;
    std::uint64_t done = 0;
    while (done < buffer.data_size)
    {
        const std::size_t want =
            static_cast<std::size_t>(std::min<std::uint64_t>(chunk_bytes, buffer.data_size - done));
        if (!source.read(buffer.data_offset + done, chunk.data(), want))
            return false;

        for (std::size_t i = 0; i + 1 < want; i += 2)
        {
            const unsigned int value = read_le_u16(chunk.data() + i);
            if (value > largest)
                largest = value;
        }
        done += want;
    }
    return true;
}

void report_geometry(const ps3geom::Geometry& geometry)
{
    emit("[ps3] geom: %lu chunks:", static_cast<unsigned long>(geometry.chunks.size()));
    for (const ps3geom::Geometry::Chunk& chunk : geometry.chunks)
        emit(" %lu(%lu)", static_cast<unsigned long>(chunk.id), static_cast<unsigned long>(chunk.size));
    emit("\n");

    emit("[ps3] geom: %lu vertex buffers, %lu vertices, %lu bytes\n",
        static_cast<unsigned long>(geometry.vertex_buffers.size()),
        static_cast<unsigned long>(geometry.total_vertices),
        static_cast<unsigned long>(geometry.vertex_bytes));
    emit("[ps3] geom: %lu index buffers, %lu indices (%lu triangles), %lu bytes\n",
        static_cast<unsigned long>(geometry.index_buffers.size()),
        static_cast<unsigned long>(geometry.total_indices),
        static_cast<unsigned long>(geometry.total_indices / 3),
        static_cast<unsigned long>(geometry.index_bytes));

    unsigned long swi_windows = 0;
    for (const ps3geom::SwiItem& item : geometry.swis)
        swi_windows += item.window_count;
    emit("[ps3] geom: %lu SWI items, %lu windows\n", static_cast<unsigned long>(geometry.swis.size()), swi_windows);

    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::VertexBuffer& buffer = geometry.vertex_buffers[i];
        emit("[ps3] geom VB %lu: %lu verts, stride %lu, %lu bytes, at %lu\n", static_cast<unsigned long>(i),
            static_cast<unsigned long>(buffer.vertex_count), static_cast<unsigned long>(buffer.stride),
            static_cast<unsigned long>(buffer.data_size), static_cast<unsigned long>(buffer.data_offset));
        print_decl(buffer);
    }

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& buffer = geometry.index_buffers[i];
        emit("[ps3] geom IB %lu: %lu indices, %lu bytes, at %lu\n", static_cast<unsigned long>(i),
            static_cast<unsigned long>(buffer.index_count), static_cast<unsigned long>(buffer.data_size),
            static_cast<unsigned long>(buffer.data_offset));
    }
}

/* First few world coordinates of the first buffer that has a position element
 * in stream 0: if the stride or the declaration is wrong these are garbage
 * instead of metres inside the level. */
void report_first_vertices(ps3geom::Reader& source, const ps3geom::Geometry& geometry)
{
    for (const ps3geom::VertexBuffer& buffer : geometry.vertex_buffers)
    {
        unsigned int position_offset = 0;
        bool have_position = false;
        for (const ps3geom::DeclElement& element : buffer.decl)
        {
            if (element.stream == 0 && element.usage == ps3geom::VertexUsage::Position)
            {
                position_offset = element.offset;
                have_position = true;
                break;
            }
        }
        if (!have_position || buffer.vertex_count == 0)
            continue;

        if (position_offset + 12 > buffer.stride)
        {
            emit("[ps3] first vertices: position element does not fit the stride (%u + 12 > %lu)\n", position_offset,
                static_cast<unsigned long>(buffer.stride));
            return;
        }

        const unsigned int shown = buffer.vertex_count < 6 ? buffer.vertex_count : 6;
        emit("[ps3] first %u vertices:", shown);
        for (unsigned int i = 0; i < shown; ++i)
        {
            unsigned char vertex[12];
            const std::uint64_t at = buffer.data_offset
                + static_cast<std::uint64_t>(i) * buffer.stride + position_offset;
            if (!source.read(at, vertex, sizeof(vertex)))
            {
                emit(" <unreadable>");
                break;
            }
            emit(" (%.2f %.2f %.2f)", read_le_float(vertex), read_le_float(vertex + 4), read_le_float(vertex + 8));
        }
        emit("\n");
        return;
    }
}

/* Index/vertex pairing: the largest index of IB i must be smaller than the
 * vertex count of VB i. */
void report_pairing(ps3geom::Reader& source, const ps3geom::Geometry& geometry)
{
    bool pairing_ok = true;
    for (std::size_t i = 0; i < geometry.index_buffers.size() && i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& ib = geometry.index_buffers[i];
        const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[i];

        unsigned int largest = 0;
        if (!max_index(source, ib, largest))
        {
            emit("[ps3] PAIRING FAILURE IB %lu: index data is unreadable\n", static_cast<unsigned long>(i));
            pairing_ok = false;
            continue;
        }
        if (largest >= vb.vertex_count)
        {
            emit("[ps3] PAIRING FAILURE IB %lu: max index %lu, VB has %lu vertices\n", static_cast<unsigned long>(i),
                static_cast<unsigned long>(largest), static_cast<unsigned long>(vb.vertex_count));
            pairing_ok = false;
        }
    }
    emit("[ps3] index/vertex pairing: %s\n", pairing_ok ? "ok" : "FAILED");
}

void parse_and_inspect(ps3geom::Reader& source, unsigned int started)
{
    ps3geom::Geometry geometry;
    const bool ok = ps3geom::parse_level_geometry(source, geometry);
    const unsigned int parsed = SDL_GetTicks();
    emit("[ps3] parse level.geom: %s, %lu ms\n", ok ? "ok" : "FAILED", static_cast<unsigned long>(parsed - started));
    if (!ok)
        emit("[ps3] level.geom error: %s\n", geometry.error.c_str());

    for (const std::string& warning : geometry.warnings)
        emit("[ps3] level.geom warning: %s\n", warning.c_str());

    /* Report even a failed parse: the counts and the chunk table are what a
     * failure needs to be diagnosed from. */
    report_geometry(geometry);
    if (!ok)
        return;

    report_first_vertices(source, geometry);
    report_pairing(source, geometry);
}

/* Copies a whole file out of the locator/stream into `path`, in 1 MiB steps,
 * so the same data can be inspected on the PC without another console run.
 * PS3-DEBUG: probe-only, reads the user's own game data and writes it back to
 * the console's tmp folder. */
bool dump_source(ps3geom::Reader& source, const char* path)
{
    const std::size_t step = 1024 * 1024;
    std::vector<unsigned char> buffer(step);

    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr)
        return false;

    bool ok = true;
    std::uint64_t done = 0;
    const std::uint64_t total = source.size();
    while (done < total)
    {
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(step, total - done));
        if (!source.read(done, buffer.data(), want) || std::fwrite(buffer.data(), 1, want, file) != want)
        {
            ok = false;
            break;
        }
        done += want;
    }

    std::fclose(file);
    return ok;
}

} // namespace

int main()
{
    open_log();
    emit("[ps3] geom test starting\n");

    ensure_dir(kRoot);
    if (!file_exists(kFsLtx))
    {
        const bool written = write_text_file(kFsLtx, kMinimalFsGameLtx);
        emit("[ps3] wrote %s: %s\n", kFsLtx, written ? "ok" : "FAILED");
    }
    else
    {
        emit("[ps3] using existing %s\n", kFsLtx);
    }

    report_memory("before init");

    emit("[ps3] Core.Initialize(%s)\n", kCmdLine);
    Core.Initialize("xrGeom test", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");

    report_memory("after init");

    /* --- level.geom ------------------------------------------------------- */
    std::string geom_name;
    if (!find_level_file("level.geom", geom_name))
        emit("[ps3] $game_levels$ has no l01_escape level.geom\n");
    else
        emit("[ps3] level.geom name: %s\n", geom_name.c_str());

    const unsigned int geom_start = SDL_GetTicks();
    emit("[ps3] rs_open(level.geom) ...\n");
    CStreamReader* geom_stream = geom_name.empty() ? nullptr : FS.rs_open("$game_levels$", geom_name.c_str());
    IReader* geom_reader = nullptr;
    if (geom_stream == nullptr)
    {
        /* rs_open streams uncompressed entries only. level.geom is stored
         * uncompressed in these archives, but fall back to the materializing
         * r_open so the probe still reports something if it ever is not. */
        emit("[ps3] rs_open(level.geom) failed, trying r_open ...\n");
        geom_reader = geom_name.empty() ? nullptr : FS.r_open("$game_levels$", geom_name.c_str());
    }
    const unsigned int geom_opened = SDL_GetTicks();

    if (geom_stream != nullptr)
    {
        emit("[ps3] level.geom: %lu bytes, streamed in 1 MiB windows, %lu ms\n",
            static_cast<unsigned long>(geom_stream->length()), static_cast<unsigned long>(geom_opened - geom_start));
        report_memory("with level.geom open");

        StreamReaderSource source(*geom_stream);
        ensure_dir(kDumpDir);
        const unsigned int dump_start = SDL_GetTicks();
        const bool dumped = dump_source(source, kDumpGeom);
        emit("[ps3] dump -> %s: %s, %lu ms\n", kDumpGeom, dumped ? "ok" : "FAILED",
            static_cast<unsigned long>(SDL_GetTicks() - dump_start));

        parse_and_inspect(source, SDL_GetTicks());

        report_memory("with level.geom parsed");
    }
    else if (geom_reader != nullptr)
    {
        emit("[ps3] level.geom: %lu bytes in RAM (materialized), %lu ms\n",
            static_cast<unsigned long>(geom_reader->length()), static_cast<unsigned long>(geom_opened - geom_start));
        report_memory("with level.geom open");

        ps3geom::MemoryReader source(geom_reader->begin(), geom_reader->length());
        ensure_dir(kDumpDir);
        const unsigned int dump_start = SDL_GetTicks();
        const bool dumped = dump_source(source, kDumpGeom);
        emit("[ps3] dump -> %s: %s, %lu ms\n", kDumpGeom, dumped ? "ok" : "FAILED",
            static_cast<unsigned long>(SDL_GetTicks() - dump_start));

        parse_and_inspect(source, SDL_GetTicks());

        report_memory("with level.geom parsed");
    }
    else
    {
        emit("[ps3] level.geom: cannot open\n");
    }

    report_memory("before closing level.geom");

    if (geom_reader != nullptr)
        FS.r_close(geom_reader);
    if (geom_stream != nullptr)
        FS.r_close(geom_stream);
    report_memory("after closing level.geom");

    /* --- level ------------------------------------------------------------ */
    std::string level_name;
    if (!find_level_file("level", level_name))
        emit("[ps3] $game_levels$ has no l01_escape level\n");
    else
        emit("[ps3] level name: %s\n", level_name.c_str());

    const unsigned int level_start = SDL_GetTicks();
    emit("[ps3] r_open(level) ...\n");
    IReader* level_reader = level_name.empty() ? nullptr : FS.r_open("$game_levels$", level_name.c_str());
    const unsigned int level_opened = SDL_GetTicks();
    emit("[ps3] r_open(level): %s, %lu ms\n", level_reader ? "ok" : "FAILED", static_cast<unsigned long>(level_opened - level_start));
    if (level_reader != nullptr)
    {
        emit("[ps3] level: %lu bytes in RAM\n", static_cast<unsigned long>(level_reader->length()));

        ps3geom::MemoryReader level_source(level_reader->begin(), level_reader->length());
        ensure_dir(kDumpDir);
        const unsigned int level_dump_start = SDL_GetTicks();
        const bool level_dumped = dump_source(level_source, kDumpLevel);
        emit("[ps3] dump -> %s: %s, %lu ms\n", kDumpLevel, level_dumped ? "ok" : "FAILED",
            static_cast<unsigned long>(SDL_GetTicks() - level_dump_start));

        ps3geom::Level level;
        const bool ok = ps3geom::parse_level(level_source, level);
        const unsigned int level_parsed = SDL_GetTicks();
        emit("[ps3] parse level: %s, %lu ms\n", ok ? "ok" : "FAILED", static_cast<unsigned long>(level_parsed - level_opened));
        if (!ok)
            emit("[ps3] level error: %s\n", level.error.c_str());

        for (const std::string& warning : level.warnings)
            emit("[ps3] level warning: %s\n", warning.c_str());

        emit("[ps3] level: %lu chunks:", static_cast<unsigned long>(level.chunks.size()));
        for (const ps3geom::Geometry::Chunk& chunk : level.chunks)
            emit(" %lu(%lu)", static_cast<unsigned long>(chunk.id), static_cast<unsigned long>(chunk.size));
        emit("\n");

        emit("[ps3] level: %lu shaders, %lu visuals, %lu portals, %lu sectors\n",
            static_cast<unsigned long>(level.shader_count), static_cast<unsigned long>(level.visuals.size()),
            static_cast<unsigned long>(level.portals.size()), static_cast<unsigned long>(level.sectors.size()));

        unsigned int type_counts[16] = {};
        unsigned long portals_with_vertices = 0;
        for (const ps3geom::Visual& visual : level.visuals)
        {
            if (visual.type < 16)
                ++type_counts[visual.type];
        }
        for (const ps3geom::Portal& portal : level.portals)
        {
            if (portal.vertex_count >= 3)
                ++portals_with_vertices;
        }

        emit("[ps3] visual types:");
        for (unsigned int type = 0; type < 16; ++type)
        {
            if (type_counts[type] != 0)
                emit(" MT%d=%lu", type, static_cast<unsigned long>(type_counts[type]));
        }
        emit("\n");

        // Container summary: what the demo can draw and what it cannot yet.
        unsigned long leaves = 0;
        unsigned long nodes = 0;
        unsigned long trees = 0;
        unsigned long missing_container = 0;
        unsigned long long drawable_indices = 0;
        for (const ps3geom::Visual& visual : level.visuals)
        {
            const bool tree = visual.type == 7 || visual.type == 11;
            const bool node = visual.type == 1 || visual.type == 6;
            if (tree)
                ++trees;
            else if (node)
                ++nodes;
            else
                ++leaves;
            if (!visual.has_container && !node)
                ++missing_container;
            if (visual.has_container && !tree)
                drawable_indices += visual.i_count;
        }
        emit("[ps3] visuals: %lu leaves, %lu trees (model space), %lu nodes, %lu without a container\n", leaves,
            trees, nodes, missing_container);
        emit("[ps3] world-space geometry: %llu indices (%llu triangles) in %lu draws\n", drawable_indices,
            drawable_indices / 3, leaves);

        emit("[ps3] portals with >=3 vertices: %lu\n", portals_with_vertices);

        ps3geom::PortalGraph portal_graph;
        const bool graph_ok = ps3geom::build_portal_graph(level, portal_graph);
        emit("[ps3] portal graph: %s, portals %lu valid of %lu (invalid %lu), sectors %lu, components %lu, warnings %lu\n",
            graph_ok ? "ok" : "FAILED", static_cast<unsigned long>(portal_graph.portals.size() - portal_graph.invalid_portals),
            static_cast<unsigned long>(portal_graph.portals.size()),
            static_cast<unsigned long>(portal_graph.invalid_portals),
            static_cast<unsigned long>(portal_graph.sector_portals.size()),
            static_cast<unsigned long>(portal_graph.component_count),
            static_cast<unsigned long>(portal_graph.warnings.size()));
        if (!portal_graph.error.empty())
            emit("[ps3] portal graph error: %s\n", portal_graph.error.c_str());
        for (std::size_t i = 0; i < portal_graph.warnings.size() && i < 20; ++i)
            emit("[ps3] portal graph warning: %s\n", portal_graph.warnings[i].c_str());
        if (portal_graph.warnings.size() > 20)
            emit("[ps3] ... %lu more portal graph warnings\n",
                static_cast<unsigned long>(portal_graph.warnings.size() - 20));

        if (graph_ok)
        {
            // Walk from the first valid portal's front side with a fully open
            // frustum: the entry portal must be traversed to its back sector.
            const ps3geom::PortalGeometry* entry = nullptr;
            for (const ps3geom::PortalGeometry& portal : portal_graph.portals)
            {
                if (portal.valid)
                {
                    entry = &portal;
                    break;
                }
            }
            if (entry != nullptr)
            {
                ps3geom::Frustum open = {};
                for (int plane = 0; plane < 6; ++plane)
                    open.planes[plane][3] = 1.0f;
                const float scale = entry->radius > 1.0f ? entry->radius : 1.0f;
                const float view[3] = {
                    entry->center[0] + entry->normal[0] * scale,
                    entry->center[1] + entry->normal[1] * scale,
                    entry->center[2] + entry->normal[2] * scale,
                };
                ps3geom::PortalTraversalResult traversal;
                const bool traversed = ps3geom::traverse_portal_graph(portal_graph,
                    entry->sector_front, view, open, {}, traversal);
                bool saw_front = false;
                bool saw_back = false;
                for (std::uint32_t sector : traversal.sectors)
                {
                    if (sector == entry->sector_front)
                        saw_front = true;
                    if (sector == entry->sector_back)
                        saw_back = true;
                }
                emit("[ps3] portal graph traversal from sector %u: %s, sectors %lu, portals %lu, entry back %s\n",
                    static_cast<unsigned int>(entry->sector_front),
                    traversed ? "ok" : "FAILED",
                    static_cast<unsigned long>(traversal.sectors.size()),
                    static_cast<unsigned long>(traversal.portals.size()),
                    saw_front && saw_back ? "reached" : "MISSED");
            }
        }

        if (level.has_bbox)
        {
            emit("[ps3] level bbox: (%.2f %.2f %.2f) .. (%.2f %.2f %.2f)\n", level.bb_min[0], level.bb_min[1],
                level.bb_min[2], level.bb_max[0], level.bb_max[1], level.bb_max[2]);
        }

        const std::size_t shown = level.sectors.size() < 40 ? level.sectors.size() : 40;
        for (std::size_t i = 0; i < shown; ++i)
        {
            const ps3geom::Sector& sector = level.sectors[i];
            emit("[ps3] sector %lu: root visual %lu, %lu portals\n", static_cast<unsigned long>(i),
                static_cast<unsigned long>(sector.root_visual), static_cast<unsigned long>(sector.portals.size()));
        }
        if (level.sectors.size() > shown)
            emit("[ps3] ... %lu more sectors\n", static_cast<unsigned long>(level.sectors.size() - shown));
    }

    report_memory("before closing level");
    if (level_reader != nullptr)
        FS.r_close(level_reader);
    report_memory("after closing level");

    emit("[ps3] Core._destroy()\n");
    Core._destroy();
    emit("[ps3] geom test finished\n");

    if (g_log != nullptr)
        std::fclose(g_log);
    return 0;
}
