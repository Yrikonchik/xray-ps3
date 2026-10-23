/*
 * PS3 texture survey (milestone 6 preparation).
 *
 * Milestone 5 draws the level untextured. The next question is what the level's
 * textures actually are, because the answer decides the whole texture path: the
 * RSX samples DXT1/DXT3/DXT5 natively, so if the archives are DXT the bytes can
 * be uploaded as they are, while an uncompressed or TGA set would need a decode
 * and four times the memory.
 *
 * This program answers it with numbers and touches no GPU code:
 *   - walks every file the locator knows about in $game_data$,
 *   - counts the extension histogram (to see the tree and spot surprises),
 *   - for every .dds, reads the 128-byte header through the real locator
 *     (rs_open first, r_open as the fallback for compressed entries) and parses
 *     it with ps3/tex/dds.cpp,
 *   - reports format / dimension / mip histograms plus on-disk and
 *     GPU-resident byte totals.
 *
 * Everything is logged before it is attempted and progress is printed every
 * 2,000 files, so a truncated log still says how far the walk got.
 *
 * Build target: ps3_tex_test (added by ps3/ps3-platform.cmake).
 * Test data: the same -fsltx root the other probes use
 * (/dev_hdd0/tmp/xrtest/fsgame.ltx with the user's gamedata.db* in it).
 */

#include "Common/Platform.hpp"

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "ps3_memory_info.h"
#include "stream_reader.h"

#include "dds.h"

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_textest.log",
    "/dev_usb000/ps3_textest.log",
    "/dev_usb001/ps3_textest.log",
    "ps3_textest.log",
};
std::FILE* g_log = nullptr;

const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kAlias = "$game_data$";

void emit(const char* format, ...)
{
    std::va_list args;
    va_start(args, format);
    std::vfprintf(stdout, format, args);
    va_end(args);
    std::fflush(stdout);
    if (g_log != nullptr)
    {
        va_start(args, format);
        std::vfprintf(g_log, format, args);
        va_end(args);
        std::fflush(g_log);
    }
}

void open_log()
{
    for (const char* path : kLogCandidates)
    {
        g_log = std::fopen(path, "wb");
        if (g_log != nullptr)
        {
            emit("[ps3] log file: %s\n", path);
            return;
        }
    }
    emit("[ps3] no log file, stdout only\n");
}

void close_log()
{
    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
}

void report_memory(const char* when)
{
    size_t total_bytes = 0;
    size_t available_bytes = 0;
    if (ps3GetUserMemorySize(&total_bytes, &available_bytes) != 0)
    {
        emit("[ps3] user memory (%s): unavailable\n", when);
        return;
    }
    const unsigned long total = (unsigned long)(total_bytes >> 20);
    const unsigned long available = (unsigned long)(available_bytes >> 20);
    emit("[ps3] user memory (%s): total %lu MiB, available %lu MiB, used %lu MiB\n", when, total, available,
        total - available);
}

// "a\\b\\texture.dds" -> "dds". Empty when there is no dot in the file name.
const char* extension_of(const char* name)
{
    const char* last_dot = nullptr;
    for (const char* p = name; *p != '\0'; ++p)
    {
        if (*p == '.')
            last_dot = p;
        else if (*p == '\\' || *p == '/')
            last_dot = nullptr; // a dot in a folder name does not count
    }
    return last_dot != nullptr ? last_dot + 1 : "";
}

bool same_extension(const char* a, const char* b)
{
    for (;; ++a, ++b)
    {
        const char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a - 'A' + 'a') : *a;
        const char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b - 'A' + 'a') : *b;
        if (ca != cb)
            return false;
        if (ca == '\0')
            return true;
    }
}

bool starts_with_folders(const char* name, const char* prefix)
{
    for (; *prefix != '\0'; ++name, ++prefix)
    {
        if (*name == '\0')
            return false;
        const char a = (*name >= 'A' && *name <= 'Z') ? (char)(*name - 'A' + 'a') : *name;
        if (a != *prefix)
            return false;
    }
    return true;
}

bool has_level_prefix(const char* name)
{
    return starts_with_folders(name, "levels\\l01_escape\\") || starts_with_folders(name, "levels/l01_escape/");
}

struct ExtensionCount
{
    char name[8];
    unsigned count;
};

constexpr unsigned kMaxExtensions = 40;

struct DdsResult
{
    bool ok = false;
    const char* error = "not read";
    ps3tex::Header header;
};

// Reads one .dds header through the locator. rs_open streams the entry without
// materializing it and only works for uncompressed entries; r_open is the
// fallback and is counted separately, because "textures are compressed in the
// archive" is itself a fact worth knowing.
DdsResult read_dds_header(pcstr name, unsigned& streamed, unsigned& materialized, unsigned long long& file_bytes)
{
    DdsResult result;
    file_bytes = 0;

    std::uint8_t bytes[128];
    bool got = false;
    CStreamReader* stream = FS.rs_open(kAlias, name);
    if (stream != nullptr)
    {
        ++streamed;
        file_bytes = (unsigned long long)stream->length();
        if (stream->length() >= sizeof bytes)
        {
            stream->r(bytes, sizeof bytes);
            got = true;
        }
        FS.r_close(stream);
    }
    else
    {
        IReader* reader = FS.r_open(kAlias, name);
        if (reader == nullptr)
        {
            result.error = "the locator could not open it";
            return result;
        }
        ++materialized;
        file_bytes = (unsigned long long)reader->length();
        if (reader->length() >= sizeof bytes)
        {
            std::memcpy(bytes, reader->pointer(), sizeof bytes);
            got = true;
        }
        FS.r_close(reader);
    }

    if (!got)
    {
        result.error = "shorter than 128 bytes";
        return result;
    }

    const char* error = nullptr;
    if (!ps3tex::parse_header(bytes, sizeof bytes, result.header, &error))
    {
        result.error = error != nullptr ? error : "parse failed";
        return result;
    }
    result.ok = true;
    result.error = "";
    return result;
}

void survey()
{
    const unsigned start = SDL_GetTicks();

    xr_vector<pstr>* entries = FS.file_list_open(kAlias, FS_ListFiles);
    if (entries == nullptr)
    {
        emit("[ps3] file_list_open(%s) FAILED\n", kAlias);
        return;
    }
    emit("[ps3] %s: %lu files\n", kAlias, (unsigned long)entries->size());

    ExtensionCount extensions[kMaxExtensions] = {};
    unsigned extension_count = 0;
    unsigned other_extensions = 0;
    unsigned under_textures = 0;

    unsigned dds_files = 0;
    unsigned dds_parsed = 0;
    unsigned dds_failed = 0;
    unsigned dds_streamed = 0;
    unsigned dds_materialized = 0;
    unsigned tga_files = 0;
    unsigned mipmapped = 0;

    unsigned long long on_disk_bytes = 0;
    unsigned long long level0_bytes = 0;
    unsigned long long chain_bytes = 0;

    unsigned format_counts[ps3tex::format_count] = {};
    unsigned largest_width = 0;
    unsigned largest_height = 0;

    /* Size buckets by the larger dimension: this is what decides how many
     * textures fit in RSX memory, and whether any of them exceed the 4094-pixel
     * limit the RSX textures have. */
    constexpr unsigned kBucketCount = 7;
    const char* const kBucketNames[kBucketCount] = {"<=64", "<=128", "<=256", "<=512", "<=1024", "<=2048", ">2048"};
    unsigned buckets[kBucketCount] = {};

    /* One level's own textures ("levels\l01_escape\*.dds") are what the demo
     * would need first; the 5,000 under textures\ are shared by all levels. */
    unsigned level_dds = 0;
    unsigned long long level_on_disk = 0;
    unsigned long long level_level0 = 0;

    unsigned xr_files = 0;

    unsigned failures_shown = 0;

    unsigned seen = 0;
    for (pstr name : *entries)
    {
        if (++seen % 2000 == 0)
            emit("[ps3] ... %u files walked, %u dds\n", seen, dds_files);

        const char* extension = extension_of(name);

        unsigned slot = 0;
        for (; slot < extension_count; ++slot)
        {
            if (same_extension(extensions[slot].name, extension))
                break;
        }
        if (slot == extension_count)
        {
            if (extension_count < kMaxExtensions)
            {
                std::strncpy(extensions[extension_count].name, extension, sizeof extensions[0].name - 1);
                extensions[extension_count].name[sizeof extensions[0].name - 1] = '\0';
                extensions[extension_count].count = 0;
                ++extension_count;
            }
            else
            {
                ++other_extensions;
                slot = kMaxExtensions;
            }
        }
        if (slot < kMaxExtensions)
            ++extensions[slot].count;

        if (starts_with_folders(name, "textures\\") || starts_with_folders(name, "textures/"))
            ++under_textures;

        /* The six .xr files in the tree are the R1-era libraries (shader and
         * material tables). Listing them costs nothing and tells the next step
         * where the shader names in `level` are resolved from. */
        if (same_extension(extension, "xr") && xr_files < 8)
        {
            emit("[ps3] xr library candidate: %s\n", name);
            ++xr_files;
        }

        if (same_extension(extension, "tga"))
        {
            ++tga_files;
            continue;
        }
        if (!same_extension(extension, "dds"))
            continue;

        ++dds_files;
        unsigned long long file_bytes = 0;
        const DdsResult result = read_dds_header(name, dds_streamed, dds_materialized, file_bytes);
        on_disk_bytes += file_bytes;
        if (!result.ok)
        {
            ++dds_failed;
            if (failures_shown < 5)
            {
                emit("[ps3] dds unreadable: %s (%s)\n", name, result.error);
                ++failures_shown;
            }
            continue;
        }

        ++dds_parsed;
        const ps3tex::Header& header = result.header;

        const unsigned larger = header.width > header.height ? header.width : header.height;
        unsigned bucket = 0;
        while (bucket + 1 < kBucketCount && larger > (64u << bucket))
            ++bucket;
        ++buckets[bucket];
        if (has_level_prefix(name))
        {
            ++level_dds;
            level_on_disk += file_bytes;
            level_level0 += ps3tex::level0_bytes(header);
        }
        ++format_counts[header.format];
        const unsigned long long level0 = ps3tex::level0_bytes(header);
        level0_bytes += level0;
        chain_bytes += ps3tex::mip_chain_bytes(header);
        if (header.mip_count > 1)
            ++mipmapped;
        if (header.width > largest_width)
            largest_width = header.width;
        if (header.height > largest_height)
            largest_height = header.height;

        /* A few real entries, printed as they are read: the summary alone
         * cannot show whether names and sizes make sense together. */
        if (dds_parsed <= 8)
            emit("[ps3] e.g. %s: %ux%u, %u mips, level 0 %lu bytes, %s\n", name, (unsigned)header.width,
                (unsigned)header.height, (unsigned)header.mip_count, (unsigned long)level0,
                ps3tex::format_name(header.format));
    }

    FS.file_list_close(entries);

    emit("[ps3] extensions (%u distinct):", extension_count);
    for (unsigned i = 0; i < extension_count; ++i)
        emit(" %s %u", extensions[i].name[0] != '\0' ? extensions[i].name : "(none)", extensions[i].count);
    if (other_extensions != 0)
        emit(" (other) %u", other_extensions);
    emit("\n");
    emit("[ps3] files under textures\\: %u\n", under_textures);
    emit("[ps3] dds: %u files, %u parsed, %u unreadable, %u streamed, %u materialized\n", dds_files, dds_parsed,
        dds_failed, dds_streamed, dds_materialized);
    emit("[ps3] tga: %u files (headers not read)\n", tga_files);
    emit("[ps3] dds largest %ux%u, %u of %u are mipmapped\n", largest_width, largest_height, mipmapped,
        dds_parsed);

    emit("[ps3] dds formats:");
    for (unsigned i = 0; i < ps3tex::format_count; ++i)
    {
        if (format_counts[i] == 0)
            continue;
        emit(" %s %u (%.1f%%)", ps3tex::format_name((ps3tex::Format)i), format_counts[i],
            dds_parsed != 0 ? 100.0f * (float)format_counts[i] / (float)dds_parsed : 0.0f);
    }
    emit("\n");

    emit("[ps3] dds on disk %lu MiB, level 0 %lu MiB, full mip chains %lu MiB\n",
        (unsigned long)(on_disk_bytes >> 20), (unsigned long)(level0_bytes >> 20),
        (unsigned long)(chain_bytes >> 20));

    emit("[ps3] dds by larger dimension:");
    for (unsigned i = 0; i < kBucketCount; ++i)
        emit(" %s %u", kBucketNames[i], buckets[i]);
    emit("\n");

    emit("[ps3] levels\\l01_escape: %u dds, %lu MiB on disk, %lu MiB level 0\n", level_dds,
        (unsigned long)(level_on_disk >> 20), (unsigned long)(level_level0 >> 20));

    emit("[ps3] survey took %lu ms\n", (unsigned long)(SDL_GetTicks() - start));
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] texture survey starting\n");

    report_memory("before init");
    emit("[ps3] Core.Initialize(%s)\n", kCmdLine);
    Core.Initialize("xrTex survey", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");
    report_memory("after init");

    survey();

    emit("[ps3] Core._destroy()\n");
    Core._destroy();
    emit("[ps3] texture survey finished\n");

    close_log();
    return 0;
}
