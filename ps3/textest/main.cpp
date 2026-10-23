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
#include <map>
#include <string>
#include <vector>

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "ps3_memory_info.h"
#include "stream_reader.h"

#include "level_format.h"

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
DdsResult read_dds_header(pcstr alias, pcstr name, unsigned& streamed, unsigned& materialized,
    unsigned long long& file_bytes)
{
    DdsResult result;
    file_bytes = 0;

    std::uint8_t bytes[128];
    bool got = false;
    CStreamReader* stream = FS.rs_open(alias, name);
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
        IReader* reader = FS.r_open(alias, name);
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

/* --- the texture set one level actually references ----------------------- */

/* The demo's level. Everything below is generic apart from this name, which is
 * only used to build the lightmap path (lightmaps live next to the level). */
const char* const kLevelDirName = "l01_escape";

/* Finds the l01_escape file ending with `tail` ("level") and returns it exactly
 * as the locator registered it, so the probe never has to guess which separator
 * the platform uses. Same helper as ps3/geomtest. */
bool find_level_file(const char* tail, std::string& out)
{
    FS_FileSet files;
    FS.file_list(files, "$game_levels$", FS_ListFiles, "*");

    const std::size_t tail_length = std::strlen(tail);
    for (const FS_File& file : files)
    {
        const char* const name = file.name.c_str();
        if (std::strstr(name, kLevelDirName) == nullptr)
            continue;
        const std::size_t length = std::strlen(name);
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

/* A shader's texture list names textures without a folder. The R1 renderer
 * puts lightmaps ("lmap#N_M") in the level's own directory and the rest in the
 * shared texture tree, so those are the two aliases to try. Both come from
 * res/fsgame.ltx: $game_levels$ is $game_data$/levels/ and $game_textures$ is
 * $game_data$/textures/. */
void texture_path_for(const std::string& name, pcstr& alias, std::string& path)
{
    path = name;
    path += ".dds";
    if (starts_with_folders(name.c_str(), "lmap#"))
    {
        alias = "$game_levels$";
        path = std::string(kLevelDirName) + "\\" + path;
    }
    else
    {
        alias = "$game_textures$";
    }
}

/* Splits "shader/a,b,c" at the '/' and then the list at ','. Returns false when
 * the entry carries no texture list, which is legal (the engine has shaders
 * with none). */
bool split_shader_entry(const std::string& entry, std::string& shader, std::vector<std::string>& textures)
{
    textures.clear();
    const std::size_t slash = entry.find('/');
    if (slash == std::string::npos)
    {
        shader = entry;
        return false;
    }
    shader = entry.substr(0, slash);
    std::string list = entry.substr(slash + 1);
    std::size_t start = 0;
    for (;;)
    {
        const std::size_t comma = list.find(',', start);
        const std::string texture = list.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        if (!texture.empty())
            textures.push_back(texture);
        if (comma == std::string::npos)
            break;
        start = comma + 1;
    }
    return true;
}

void survey_level_textures()
{
    const unsigned start = SDL_GetTicks();

    std::string level_name;
    if (!find_level_file("level", level_name))
    {
        emit("[ps3] $game_levels$ has no %s level, texture set skipped\n", kLevelDirName);
        return;
    }

    IReader* reader = FS.r_open("$game_levels$", level_name.c_str());
    if (reader == nullptr)
    {
        emit("[ps3] r_open(%s) FAILED, texture set skipped\n", level_name.c_str());
        return;
    }

    ps3geom::Level level;
    const bool parsed = ps3geom::parse_level(reader->begin(), reader->length(), level);
    const unsigned long level_bytes = (unsigned long)reader->length();
    FS.r_close(reader);

    emit("[ps3] level %s: %lu bytes, %s, %lu shaders, %lu visuals\n", level_name.c_str(), level_bytes,
        parsed ? "parsed" : "PARSE FAILED", (unsigned long)level.shaders.size(),
        (unsigned long)level.visuals.size());
    if (!parsed)
    {
        emit("[ps3] level error: %s\n", level.error.c_str());
        return;
    }

    /* Draw count per shader entry, drawable types only (the demo's MT0/MT2). */
    std::map<unsigned, unsigned> draws_by_shader;
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (visual.type != 0 && visual.type != 2)
            continue;
        if (visual.shader_id >= level.shaders.size())
            continue;
        ++draws_by_shader[visual.shader_id];
    }

    /* Distinct texture names, with the number of draws that would bind them. */
    std::map<std::string, unsigned> base_textures;
    std::map<std::string, unsigned> lightmaps;
    std::vector<std::string> textures;
    for (const auto& entry : draws_by_shader)
    {
        std::string shader;
        if (!split_shader_entry(level.shaders[entry.first], shader, textures))
            continue;
        for (const std::string& texture : textures)
        {
            if (starts_with_folders(texture.c_str(), "lmap#"))
                lightmaps[texture] += entry.second;
            else
                base_textures[texture] += entry.second;
        }
    }

    emit("[ps3] level textures: %lu distinct base, %lu lightmaps, through %lu shader entries\n",
        (unsigned long)base_textures.size(), (unsigned long)lightmaps.size(),
        (unsigned long)draws_by_shader.size());

    /* Resolve and measure them, the same header read the global survey uses. */
    unsigned resolved = 0;
    unsigned missing = 0;
    unsigned unreadable = 0;
    unsigned long long level0_total = 0;
    unsigned long long chain_total = 0;
    unsigned format_counts[ps3tex::format_count] = {};
    std::vector<std::string> missing_names;

    struct Sample
    {
        unsigned draws = 0;
        std::string path;
        unsigned width = 0;
        unsigned height = 0;
        unsigned mips = 0;
        ps3tex::Format format = ps3tex::format_unknown;
        unsigned long long level0 = 0;
    };
    std::vector<Sample> samples;

    unsigned streamed = 0;
    unsigned materialized = 0;

    std::map<std::string, unsigned>* const groups[2] = {&base_textures, &lightmaps};
    for (int group = 0; group < 2; ++group)
    {
        for (const auto& entry : *groups[group])
        {
            pcstr alias = kAlias;
            std::string path;
            texture_path_for(entry.first, alias, path);

            unsigned long long file_bytes = 0;
            const DdsResult result = read_dds_header(alias, path.c_str(), streamed, materialized, file_bytes);
            if (!result.ok)
            {
                if (std::strcmp(result.error, "the locator could not open it") == 0)
                {
                    ++missing;
                    if (missing_names.size() < 10)
                        missing_names.push_back(path);
                }
                else
                {
                    ++unreadable;
                    if (missing_names.size() < 10)
                    {
                        std::string line = path;
                        line += " (";
                        line += result.error;
                        line += ")";
                        missing_names.push_back(line);
                    }
                }
                continue;
            }

            ++resolved;
            const ps3tex::Header& header = result.header;
            ++format_counts[header.format];
            const unsigned long long level0 = ps3tex::level0_bytes(header);
            level0_total += level0;
            chain_total += ps3tex::mip_chain_bytes(header);

            /* Keep the eight most used base textures: they are what a first
             * textured frame would show most of. */
            if (group == 0)
            {
                Sample sample;
                sample.draws = entry.second;
                sample.path = path;
                sample.width = header.width;
                sample.height = header.height;
                sample.mips = header.mip_count;
                sample.format = header.format;
                sample.level0 = level0;
                samples.push_back(sample);
                if (samples.size() > 8)
                {
                    unsigned lowest = 0;
                    for (unsigned i = 1; i < samples.size(); ++i)
                        if (samples[i].draws < samples[lowest].draws)
                            lowest = i;
                    const unsigned newest = (unsigned)samples.size() - 1;
                    if (samples[newest].draws > samples[lowest].draws)
                        samples[lowest] = samples[newest];
                    samples.pop_back();
                }
            }
        }
    }

    emit("[ps3] level texture files: %u resolved, %u missing, %u unreadable (%u streamed, %u materialized)\n",
        resolved, missing, unreadable, streamed, materialized);
    for (const std::string& name : missing_names)
        emit("[ps3] level texture problem: %s\n", name.c_str());

    emit("[ps3] level texture formats:");
    for (unsigned i = 0; i < ps3tex::format_count; ++i)
        if (format_counts[i] != 0)
            emit(" %s %u", ps3tex::format_name((ps3tex::Format)i), format_counts[i]);
    emit("\n");
    emit("[ps3] level texture bytes: level 0 %lu MiB, full mip chains %lu MiB\n",
        (unsigned long)(level0_total >> 20), (unsigned long)(chain_total >> 20));

    for (const Sample& sample : samples)
        emit("[ps3] level texture hot: %s: %ux%u, %u mips, %s, level 0 %lu bytes, %u draws\n",
            sample.path.c_str(), sample.width, sample.height, sample.mips,
            ps3tex::format_name(sample.format), (unsigned long)sample.level0, sample.draws);

    emit("[ps3] level texture survey took %lu ms\n", (unsigned long)(SDL_GetTicks() - start));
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
        const DdsResult result =
            read_dds_header(kAlias, name, dds_streamed, dds_materialized, file_bytes);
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
    survey_level_textures();

    emit("[ps3] Core._destroy()\n");
    Core._destroy();
    emit("[ps3] texture survey finished\n");

    close_log();
    return 0;
}
