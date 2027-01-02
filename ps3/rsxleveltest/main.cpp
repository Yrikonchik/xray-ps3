/*
 * PS3 RSX level-geometry slice test.
 *
 * Loads l01_escape's `level` and `level.geom` through the real xrCore locator,
 * uploads every vertex/index buffer to RSX through ps3/render/rsx_level.cpp
 * (swap -> repack -> RSX memory), loads the diffuse DDS textures for the
 * MT0/MT2 visuals it draws through ps3/render/rsx_texture2d.cpp, and renders
 * the world-space level geometry with the basic RSX pipeline for 60 frames.
 * The final check samples a 16x9 grid from the presented buffer and requires
 * a substantial number of pixels to differ from the clear colour.
 *
 * Output: stdout and /dev_hdd0/tmp/ps3_rsx_level_test.log.
 */
#include "stdafx.h"
#include "Include/xrAPI/xrAPI.h"
#include "Render.h"

#include "rsx_level.h"
#include "level_material.h"
#include "rsx_level_pipeline.h"
#include "rsx_pipeline.h"
#include "rsx_renderer.h"
#include "rsx_sky.h"
#include "rsx_texture2d.h"
#include "rsx_trees.h"

#include "FS.h"
#include "LocatorAPI.h"
#include "stream_reader.h"
#include "xrCore.h"
#include "level_format.h"
#include "level_textures.h"
#include "portal_graph.h"
#include "vertex_repack.h"

#ifdef XRAY_PS3_SCREENSHOTS
#include "screenshot.h"
#endif

#include <SDL.h>
#include <sysutil/sysutil.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace
{
const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_rsx_level_test.log",
    "/dev_usb000/ps3_rsx_level_test.log",
    "/dev_usb001/ps3_rsx_level_test.log",
    "ps3_rsx_level_test.log",
};

const char* const kRoot = "/dev_hdd0/tmp/xrtest";
const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kLevelDirName = "l01_escape";
const char* const kMinimalFsGameLtx =
    "$app_data_root$         = true|  false| $fs_root$|            _appdata_\\\n"
    "$arch_dir$              = false| false| $fs_root$\n"
    "$game_data$             = false| true|  $fs_root$|            gamedata\\\n"
    "$game_textures$         = true|  false| $game_data$|          textures\\\n"
    "$game_levels$           = true|  false| $game_data$|          levels\\\n"
    "$level$                 = false| false| $game_levels$\n"
    "$logs$                  = true|  false| $app_data_root$|      logs\\\n";

constexpr u32 kFrameCount = 60;
constexpr u32 kClearColour = 0x00ff00ff;
constexpr float kAlphaTestRef = 0.5f;
constexpr const char* kTerrainDetailBase = "terrain\\terrain_escape";
constexpr const char* kTerrainDetailTexture = "detail\\detail_grnd_grass";
constexpr float kTerrainDetailScale = 144.0f;
// Engine r__dtex_range (xrRender/TextureDescrManager.cpp:11). Groups whose
// axis-aligned bounds lie entirely beyond this distance use the 3-sampler
// base program instead of the 4-sampler detail program; at this orbit camera
// (hundreds of metres above the level) the detail preflight still exercises
// the detail program, while the timed frames select the base program.
constexpr float kDetailEngineRange = 50.0f;
// r__geometry_lod default used by the engine's SSA LOD curve.
constexpr float kGeometryLod = 0.75f;

std::FILE* g_log = nullptr;
#ifdef XRAY_PS3_SCREENSHOTS
std::string g_log_path;
#endif
bool g_running = true;

void sysutil_callback(u64 status, u64 /*param*/, void* /*userdata*/)
{
    if (status == SYSUTIL_EXIT_GAME)
        g_running = false;
}

void emit(const char* format, ...)
{
    char buffer[512];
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
#ifdef XRAY_PS3_SCREENSHOTS
            g_log_path = path;
#endif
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

bool read_fs_file(const char* alias, const char* path, std::vector<std::uint8_t>& out)
{
    out.clear();
    CStreamReader* stream = FS.rs_open(alias, path);
    if (stream != nullptr)
    {
        const int length = stream->length();
        if (length > 0)
        {
            out.resize(static_cast<std::size_t>(length));
            stream->r(out.data(), out.size());
        }
        FS.r_close(stream);
        return length > 0 && !out.empty();
    }
    IReader* reader = FS.r_open(alias, path);
    if (reader == nullptr)
        return false;
    const int length = reader->length();
    if (length > 0)
    {
        out.resize(static_cast<std::size_t>(length));
        std::memcpy(out.data(), reader->begin(), out.size());
    }
    FS.r_close(reader);
    return length > 0 && !out.empty();
}

struct Mat4
{
    float m[16] = {};
};

Mat4 mat4_multiply(const Mat4& a, const Mat4& b)
{
    Mat4 result;
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k)
                sum += a.m[row * 4 + k] * b.m[k * 4 + column];
            result.m[row * 4 + column] = sum;
        }
    }
    return result;
}

Mat4 mat4_perspective(float fov_y, float aspect, float near_plane, float far_plane)
{
    Mat4 result;
    const float f = 1.0f / std::tan(fov_y * 0.5f);
    result.m[0] = f / aspect;
    result.m[5] = f;
    result.m[10] = (far_plane + near_plane) / (near_plane - far_plane);
    result.m[11] = (2.0f * far_plane * near_plane) / (near_plane - far_plane);
    result.m[14] = -1.0f;
    return result;
}

Mat4 mat4_look_at(const float eye[3], const float target[3])
{
    const float up[3] = { 0.0f, 1.0f, 0.0f };
    float forward[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
    const float forward_length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
        forward[2] * forward[2]);
    Mat4 identity;
    identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
    if (forward_length < 1.0e-6f)
        return identity;
    for (float& value : forward)
        value /= forward_length;
    float side[3] = { up[1] * forward[2] - up[2] * forward[1],
        up[2] * forward[0] - up[0] * forward[2], up[0] * forward[1] - up[1] * forward[0] };
    const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    if (side_length < 1.0e-6f)
        return identity;
    for (float& value : side)
        value /= side_length;
    const float up_corrected[3] = { forward[1] * side[2] - forward[2] * side[1],
        forward[2] * side[0] - forward[0] * side[2], forward[0] * side[1] - forward[1] * side[0] };
    const float dot_side = side[0] * eye[0] + side[1] * eye[1] + side[2] * eye[2];
    const float dot_up = up_corrected[0] * eye[0] + up_corrected[1] * eye[1] + up_corrected[2] * eye[2];
    const float dot_forward = forward[0] * eye[0] + forward[1] * eye[1] + forward[2] * eye[2];
    Mat4 result;
    result.m[0] = side[0];
    result.m[1] = side[1];
    result.m[2] = side[2];
    result.m[3] = -dot_side;
    result.m[4] = up_corrected[0];
    result.m[5] = up_corrected[1];
    result.m[6] = up_corrected[2];
    result.m[7] = -dot_up;
    result.m[8] = -forward[0];
    result.m[9] = -forward[1];
    result.m[10] = -forward[2];
    result.m[11] = dot_forward;
    result.m[15] = 1.0f;
    return result;
}

bool colour_is_clear(u32 pixel, u32 clear)
{
    const int dr = (int)((pixel >> 16) & 0xff) - (int)((clear >> 16) & 0xff);
    const int dg = (int)((pixel >> 8) & 0xff) - (int)((clear >> 8) & 0xff);
    const int db = (int)(pixel & 0xff) - (int)(clear & 0xff);
    return std::abs(dr) <= 2 && std::abs(dg) <= 2 && std::abs(db) <= 2;
}

struct TextureCacheEntry
{
    bool attempted = false;
    bool ok = false;
    ps3render::Texture2D texture;
};

struct ShaderTextures
{
    ps3render::Texture2D diffuse;
    ps3render::Texture2D sun;
    ps3render::Texture2D hemi;
    ps3render::Texture2D detail;
};

std::string ascii_lower(const char* text)
{
    std::string out = text != nullptr ? text : "";
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return out;
}

const CInifile::Sect* find_ini_section(CInifile& ini, const std::string& name)
{
    const std::string wanted = ascii_lower(name.c_str());
    for (CInifile::Sect* section : ini.sections())
    {
        if (section != nullptr && ascii_lower(section->Name.c_str()) == wanted)
            return section;
    }
    return nullptr;
}

bool find_ini_item(const CInifile::Sect& section, const char* key, std::string& value)
{
    const std::string wanted = ascii_lower(key);
    for (const CInifile::Item& item : section.Data)
    {
        if (ascii_lower(item.first.c_str()) == wanted)
        {
            value = item.second.c_str() != nullptr ? item.second.c_str() : "";
            return true;
        }
    }
    return false;
}

struct WeatherSky
{
    bool ok = false;
    std::string config_path;
    std::string env_section;
    std::string texture;
    float colour[3] = { 0.5f, 0.5f, 0.5f };
    float rotation_degrees = 0.0f;
    std::string clouds_texture;
    float clouds_colour[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float clouds_rotation_degrees = 0.0f;
    float ambient[3] = { 0.0775f, 0.07f, 0.0725f };
    float hemi[4] = { 0.775f, 0.7f, 0.725f, 1.0f };
    float sun[3] = { 0.50f, 0.47f, 0.415f };
    float sun_altitude = -24.0f;
    float sun_heading = 291.0f;
    float tree_amplitude = 0.005f;
    float tree_speed = 1.0f;
    float tree_rotation = 10.0f;
    float tree_wave[3] = { 0.1f, 0.01f, 0.11f };
    float fog_color[3] = { 0.478f, 0.506f, 0.545f };
    float fog_density = 0.9f;
    float fog_distance = 350.0f;
};

int parse_float_list(const std::string& text, float* out, int max_count)
{
    const char* p = text.c_str();
    int count = 0;
    while (*p != '\0' && count < max_count)
    {
        while (*p == ',' || *p == ' ' || *p == '\t')
            ++p;
        if (*p == '\0')
            break;
        char* end = nullptr;
        const double value = std::strtod(p, &end);
        if (end == p)
            break;
        out[count++] = static_cast<float>(value);
        p = end;
    }
    return count;
}

// Parses one environment preset section from system.ltx through the real
// CInifile/FS path, applying the engine CEnvDescriptor::load old-style
// sky_color halving and the field conversions used by the level test.
bool parse_weather_env(CInifile& ini, const std::string& env_section, WeatherSky& out)
{
    const CInifile::Sect* env = find_ini_section(ini, env_section);
    if (env == nullptr)
        return false;

    std::string value;
    if (!find_ini_item(*env, "sky_texture", value) || value.empty())
        return false;
    out.texture = value;
    float colour[3] = { 1.0f, 1.0f, 1.0f };
    if (find_ini_item(*env, "sky_color", value))
    {
        float parsed[3] = { 1.0f, 1.0f, 1.0f };
        if (parse_float_list(value, parsed, 3) == 3)
            std::memcpy(colour, parsed, sizeof(colour));
    }
    // ShoC environment sections are loaded with old_style=true:
    // CEnvDescriptor::load halves sky_color.
    out.colour[0] = colour[0] * 0.5f;
    out.colour[1] = colour[1] * 0.5f;
    out.colour[2] = colour[2] * 0.5f;
    out.rotation_degrees = 0.0f;
    if (find_ini_item(*env, "sky_rotation", value))
        out.rotation_degrees = static_cast<float>(std::strtod(value.c_str(), nullptr));
    out.clouds_rotation_degrees = out.rotation_degrees;
    if (find_ini_item(*env, "clouds_rotation", value))
        out.clouds_rotation_degrees = static_cast<float>(std::strtod(value.c_str(), nullptr));
    out.clouds_texture.clear();
    if (find_ini_item(*env, "clouds_texture", value))
        out.clouds_texture = value;
    if (find_ini_item(*env, "clouds_color", value))
    {
        float parsed[5] = {};
        const int got = parse_float_list(value, parsed, 5);
        if (got >= 4)
        {
            // CEnvDescriptor::load: rgb *= 0.5 * multiplier, alpha kept.
            const float multiplier = got >= 5 ? parsed[4] : 1.0f;
            out.clouds_colour[0] = parsed[0] * 0.5f * multiplier;
            out.clouds_colour[1] = parsed[1] * 0.5f * multiplier;
            out.clouds_colour[2] = parsed[2] * 0.5f * multiplier;
            out.clouds_colour[3] = parsed[3];
        }
    }
    if (find_ini_item(*env, "ambient", value))
    {
        float parsed[3] = {};
        if (parse_float_list(value, parsed, 3) == 3)
            std::memcpy(out.ambient, parsed, sizeof(out.ambient));
    }
    if (find_ini_item(*env, "hemi_color", value))
    {
        float parsed[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        const int got = parse_float_list(value, parsed, 4);
        if (got >= 3)
        {
            if (got == 3)
                parsed[3] = 1.0f;
            std::memcpy(out.hemi, parsed, sizeof(out.hemi));
        }
    }
    if (find_ini_item(*env, "sun_color", value))
    {
        float parsed[3] = {};
        if (parse_float_list(value, parsed, 3) == 3)
            std::memcpy(out.sun, parsed, sizeof(out.sun));
    }
    if (find_ini_item(*env, "sun_dir", value))
    {
        float parsed[2] = { out.sun_altitude, out.sun_heading };
        if (parse_float_list(value, parsed, 2) == 2)
        {
            out.sun_altitude = parsed[0];
            out.sun_heading = parsed[1];
        }
    }
    if (find_ini_item(*env, "trees_amplitude", value))
        out.tree_amplitude = static_cast<float>(std::strtod(value.c_str(), nullptr));
    else if (find_ini_item(*env, "tree_amplitude_intensity", value))
        out.tree_amplitude = static_cast<float>(std::strtod(value.c_str(), nullptr));
    if (find_ini_item(*env, "trees_speed", value))
        out.tree_speed = static_cast<float>(std::strtod(value.c_str(), nullptr));
    if (find_ini_item(*env, "trees_rotation", value))
        out.tree_rotation = static_cast<float>(std::strtod(value.c_str(), nullptr));
    if (find_ini_item(*env, "trees_wave", value))
    {
        float parsed[3] = {};
        if (parse_float_list(value, parsed, 3) == 3)
            std::memcpy(out.tree_wave, parsed, sizeof(out.tree_wave));
    }
    if (find_ini_item(*env, "fog_color", value))
    {
        float parsed[3] = { out.fog_color[0], out.fog_color[1], out.fog_color[2] };
        if (parse_float_list(value, parsed, 3) == 3)
            std::memcpy(out.fog_color, parsed, sizeof(out.fog_color));
    }
    if (find_ini_item(*env, "fog_density", value))
        out.fog_density = static_cast<float>(std::strtod(value.c_str(), nullptr));
    if (find_ini_item(*env, "fog_distance", value))
        out.fog_distance = static_cast<float>(std::strtod(value.c_str(), nullptr));
    out.env_section = env_section;
    out.ok = true;
    return true;
}

struct WeatherCycleEntry
{
    int seconds = 0;
    std::string key;
    std::string env;
};

int parse_weather_time(const std::string& text)
{
    int h = -1;
    int m = -1;
    int s = 0;
    const int got = std::sscanf(text.c_str(), "%d:%d:%d", &h, &m, &s);
    if (got < 2 || h < 0 || h > 24 || m < 0 || m > 59 || s < 0 || s > 59)
        return -1;
    return h * 3600 + m * 60 + s;
}

// Resolves the ShoC `[weathers] default` cycle and returns its 09:00 preset
// plus the following chronological preset (wrapping at midnight). The engine
// lerps Current[0] -> Current[1] by CEnvironment::TimeWeight; the playable
// level test has no clock, so a fixed 0.5 mid-interval weight stands in for
// the 09:30 game time and exercises the two-preset weather blend.
bool load_weather_pair(WeatherSky& a, WeatherSky& b, bool& have_b, float& weight,
    std::string& time_a, std::string& time_b, std::string& cycle_section)
{
    a = {};
    b = {};
    have_b = false;
    weight = 1.0f;
    time_a.clear();
    time_b.clear();
    cycle_section.clear();

    string_path config_path;
    const char* const candidates[4][2] = {
        { "$game_config$", "system.ltx" },
        { "$game_data$", "config\\system.ltx" },
        { "$game_data$", "configs\\system.ltx" },
        { "$game_config$", "configs\\system.ltx" },
    };
    bool found = false;
    for (const auto& candidate : candidates)
    {
        config_path[0] = 0;
        const char* resolved = FS.update_path(config_path, candidate[0], candidate[1], false);
        if (resolved != nullptr && config_path[0] != 0 && FS.exist(config_path))
        {
            found = true;
            break;
        }
    }
    if (!found)
        return false;
    a.config_path = config_path;
    CInifile ini(config_path, true);

    std::string weather_section;
    if (const CInifile::Sect* weathers = find_ini_section(ini, "weathers"))
    {
        std::string value;
        if (find_ini_item(*weathers, "default", value))
            weather_section = ascii_lower(value.c_str());
    }
    cycle_section = weather_section;

    std::vector<WeatherCycleEntry> entries;
    if (!weather_section.empty())
    {
        if (const CInifile::Sect* weather = find_ini_section(ini, weather_section))
        {
            for (const CInifile::Item& item : weather->Data)
            {
                const std::string key = ascii_lower(item.first.c_str());
                const int seconds = parse_weather_time(key);
                if (seconds < 0)
                    continue;
                const char* const raw_env = item.second.c_str();
                if (raw_env == nullptr || raw_env[0] == 0)
                    continue;
                WeatherCycleEntry entry;
                entry.seconds = seconds;
                entry.key = key;
                entry.env = ascii_lower(raw_env);
                entries.push_back(entry);
            }
        }
    }
    std::stable_sort(entries.begin(), entries.end(),
        [](const WeatherCycleEntry& lhs, const WeatherCycleEntry& rhs) {
            return lhs.seconds < rhs.seconds;
        });

    std::size_t a_index = entries.size();
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        if (entries[i].seconds == 9 * 3600)
        {
            a_index = i;
            break;
        }
    }
    std::string env_section;
    if (a_index < entries.size())
    {
        env_section = entries[a_index].env;
        time_a = entries[a_index].key;
    }
    if (env_section.empty())
    {
        for (CInifile::Sect* section : ini.sections())
        {
            if (section == nullptr || section->Name.size() == 0)
                continue;
            const std::string name = ascii_lower(section->Name.c_str());
            if (name.find("09") != std::string::npos && name.find("weather") != std::string::npos)
            {
                env_section = name;
                break;
            }
        }
    }
    if (env_section.empty())
        return false;
    if (!parse_weather_env(ini, env_section, a))
        return false;

    if (a_index < entries.size() && entries.size() > 1)
    {
        const std::size_t b_index = (a_index + 1) % entries.size();
        WeatherSky candidate;
        if (parse_weather_env(ini, entries[b_index].env, candidate))
        {
            candidate.config_path = a.config_path;
            b = candidate;
            have_b = true;
            weight = 0.5f;
            time_b = entries[b_index].key;
        }
    }
    return true;
}

WeatherSky blend_weather(const WeatherSky& a, const WeatherSky& b, float f)
{
    const float fi = 1.0f - f;
    WeatherSky out = a;
    for (int i = 0; i < 3; ++i)
    {
        out.colour[i] = fi * a.colour[i] + f * b.colour[i];
        out.ambient[i] = fi * a.ambient[i] + f * b.ambient[i];
        out.sun[i] = fi * a.sun[i] + f * b.sun[i];
        out.tree_wave[i] = fi * a.tree_wave[i] + f * b.tree_wave[i];
        out.fog_color[i] = fi * a.fog_color[i] + f * b.fog_color[i];
    }
    for (int i = 0; i < 4; ++i)
    {
        out.hemi[i] = fi * a.hemi[i] + f * b.hemi[i];
        out.clouds_colour[i] = fi * a.clouds_colour[i] + f * b.clouds_colour[i];
    }
    out.rotation_degrees = fi * a.rotation_degrees + f * b.rotation_degrees;
    out.clouds_rotation_degrees = fi * a.clouds_rotation_degrees +
        f * b.clouds_rotation_degrees;
    out.fog_density = fi * a.fog_density + f * b.fog_density;
    out.fog_distance = fi * a.fog_distance + f * b.fog_distance;
    out.tree_amplitude = fi * a.tree_amplitude + f * b.tree_amplitude;
    out.tree_speed = fi * a.tree_speed + f * b.tree_speed;
    out.tree_rotation = fi * a.tree_rotation + f * b.tree_rotation;
    // The sun altitude/heading are only for the log; the renderer blends the
    // engine sun_dir vectors instead (see weather_sun_direction()).
    out.sun_altitude = fi * a.sun_altitude + f * b.sun_altitude;
    out.sun_heading = fi * a.sun_heading + f * b.sun_heading;
    if (out.texture.empty())
        out.texture = b.texture;
    if (out.clouds_texture.empty())
        out.clouds_texture = b.clouds_texture;
    out.ok = true;
    return out;
}

void weather_sun_direction(const WeatherSky& weather, float out[3])
{
    const float deg_to_rad = 3.14159265f / 180.0f;
    const float sun_pitch = weather.sun_altitude * deg_to_rad;
    const float sun_heading = weather.sun_heading * deg_to_rad;
    out[0] = -std::cos(sun_pitch) * std::sin(sun_heading);
    out[1] = std::sin(sun_pitch);
    out[2] = std::cos(sun_pitch) * std::cos(sun_heading);
}

void camera_basis(const float eye[3], const float target[3], float forward[3], float right[3],
    float up[3])
{
    const float world_up[3] = { 0.0f, 1.0f, 0.0f };
    for (int axis = 0; axis < 3; ++axis)
        forward[axis] = target[axis] - eye[axis];
    const float forward_length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
        forward[2] * forward[2]);
    if (forward_length < 1.0e-6f)
    {
        forward[0] = 0.0f;
        forward[1] = 0.0f;
        forward[2] = -1.0f;
    }
    else
    {
        for (int axis = 0; axis < 3; ++axis)
            forward[axis] /= forward_length;
    }
    right[0] = world_up[1] * forward[2] - world_up[2] * forward[1];
    right[1] = world_up[2] * forward[0] - world_up[0] * forward[2];
    right[2] = world_up[0] * forward[1] - world_up[1] * forward[0];
    const float right_length = std::sqrt(right[0] * right[0] + right[1] * right[1] +
        right[2] * right[2]);
    if (right_length < 1.0e-6f)
    {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    }
    else
    {
        for (int axis = 0; axis < 3; ++axis)
            right[axis] /= right_length;
    }
    up[0] = forward[1] * right[2] - forward[2] * right[1];
    up[1] = forward[2] * right[0] - forward[0] * right[2];
    up[2] = forward[0] * right[1] - forward[1] * right[0];
}

#ifdef XRAY_PS3_SCREENSHOTS
#ifndef XRAY_PS3_SCREENSHOT_TRIGGER
#define XRAY_PS3_SCREENSHOT_TRIGGER "frame:30"
#endif

constexpr u32 kMaxScreenshotTriggers = ps3shot::kMaxTriggers;
ps3shot::Trigger g_screenshot_triggers[kMaxScreenshotTriggers];
u32 g_screenshot_trigger_count = 0;

void init_screenshot_triggers()
{
    const char* error = nullptr;
    g_screenshot_trigger_count = (u32)ps3shot::parse_triggers(XRAY_PS3_SCREENSHOT_TRIGGER,
        g_screenshot_triggers, kMaxScreenshotTriggers, &error);
    if (g_screenshot_trigger_count == 0)
    {
        emit("[ps3] screenshot: disabled, invalid trigger config \"%s\" (%s)\n",
            XRAY_PS3_SCREENSHOT_TRIGGER, error != nullptr ? error : "empty");
        return;
    }
    emit("[ps3] screenshot: enabled, %u trigger(s): %s\n",
        (unsigned)g_screenshot_trigger_count, XRAY_PS3_SCREENSHOT_TRIGGER);
}

std::string screenshot_path(const char* tag)
{
    std::string path = g_log_path.empty() ? std::string("ps3_rsx_level_test.log") : g_log_path;
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        path.resize(dot);
    path += "_";
    path += tag;
    path += ".png";
    return path;
}

void maybe_take_screenshots(u64 frame, double seconds)
{
    if (g_screenshot_trigger_count == 0)
        return;
    bool fire[kMaxScreenshotTriggers] = {};
    bool any = false;
    for (u32 i = 0; i < g_screenshot_trigger_count; ++i)
    {
        if (ps3shot::check_trigger(g_screenshot_triggers[i], frame, seconds, 0.0))
        {
            fire[i] = true;
            any = true;
        }
    }
    if (!any)
        return;
    if (!ps3RsxWaitIdle())
    {
        emit("[ps3] screenshot: failed (wait idle)\n");
        return;
    }
    Ps3RsxStats stats = {};
    ps3RsxGetStats(stats);
    if (stats.width == 0 || stats.height == 0)
    {
        emit("[ps3] screenshot: failed (no display size)\n");
        return;
    }
    std::vector<std::uint32_t> pixels(std::size_t(stats.width) * stats.height);
    if (!ps3RsxReadPixels(pixels.data(), stats.width))
    {
        emit("[ps3] screenshot: failed (framebuffer read)\n");
        return;
    }
    for (u32 i = 0; i < g_screenshot_trigger_count; ++i)
    {
        if (!fire[i])
            continue;
        const std::string path = screenshot_path(g_screenshot_triggers[i].tag);
        const char* error = nullptr;
        std::size_t bytes = 0;
        if (ps3shot::write_png(path.c_str(), pixels.data(), stats.width, stats.height,
                stats.width, &bytes, &error))
        {
            emit("[ps3] screenshot: %s %ux%u %lu bytes (frame %lu, %.2f s)\n",
                path.c_str(), stats.width, stats.height, (unsigned long)bytes,
                (unsigned long)frame, seconds);
        }
        else
        {
            emit("[ps3] screenshot: failed to write %s (%s)\n", path.c_str(),
                error != nullptr ? error : "unknown");
        }
    }
}
#endif
} // namespace

int main()
{
    open_log();
#ifdef XRAY_PS3_SCREENSHOTS
    init_screenshot_triggers();
#endif
    emit("[ps3] RSX level-geometry test\n");

    const bool tree_ok = ensure_dir(kRoot) &&
        (file_exists(kFsLtx) || write_text_file(kFsLtx, kMinimalFsGameLtx));
    emit("[ps3] test tree: %s\n", tree_ok ? "ok" : "FAILED");
    if (!tree_ok)
    {
        if (g_log) std::fclose(g_log);
        return 1;
    }

    Core.Initialize("xrRsxLevel test", kCmdLine, true, kFsLtx, false);
    sysUtilRegisterCallback(0, sysutil_callback, nullptr);
    const int init = SDL_Init(SDL_INIT_VIDEO);
    emit("[ps3] SDL_Init = %d\n", init);
    bool ok = init == 0;

    RendererModule* module = GetPs3RsxRendererModule();
    ok = ok && module != nullptr;
    if (module != nullptr)
    {
        const auto& modes = module->ObtainSupportedModes();
        bool mode_ok = false;
        for (const auto& mode : modes)
        {
            if (mode.first != nullptr && std::strcmp(mode.first, "renderer_ps3_rsx") == 0 &&
                mode.second == 0)
                mode_ok = true;
        }
        ok = ok && mode_ok;

        CEngineAPI api;
        std::array<RendererModule*, 2> list = { module, nullptr };
        api.CreateRendererList(list);
        module->SetupEnv(modes.empty() ? "" : modes[0].first);

        if (GEnv.Render != nullptr)
        {
            Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN;
            GEnv.Render->ObtainRequiredWindowFlags(flags);
            SDL_Window* window = SDL_CreateWindow("ps3 rsx level test", SDL_WINDOWPOS_CENTERED,
                SDL_WINDOWPOS_CENTERED, 1280, 720, flags);
            ok = ok && window != nullptr;
            if (window != nullptr)
            {
                u32 width = 1280;
                u32 height = 720;
                float half_w = 0.0f;
                float half_h = 0.0f;
                GEnv.Render->Create(window, width, height, half_w, half_h);

                Ps3RsxStats stats = {};
                ps3RsxGetStats(stats);
                emit("[ps3] Render::Create -> %ux%u half=%.1f,%.1f ready=%d\n", width, height,
                    (double)half_w, (double)half_h, stats.ready ? 1 : 0);
                ok = ok && stats.ready;
                GEnv.Render->OnDeviceCreate("shaders.xr");
                GEnv.Render->SetupStates();

                gcmContextData* context = ps3RsxGetContext();
                ps3render::LevelPipeline pipeline;
                bool pipeline_ok = context != nullptr && pipeline.initialize(context);
                if (!pipeline_ok)
                    emit("[ps3] pipeline init failed: %s\n",
                        pipeline.last_error() != nullptr ? pipeline.last_error() : "no context");
                else
                    emit("[ps3] pipeline ready: position attr %u, texcoord attr %u, lightmap attr %u; "
                         "units diffuse %u, sun %u, hemi %u, detail %u\n",
                        pipeline.position_attrib(), pipeline.texcoord_attrib(),
                        pipeline.lightmap_attrib(), pipeline.diffuse_unit(), pipeline.sun_unit(),
                        pipeline.hemi_unit(), pipeline.detail_unit());

                ps3render::SkyPipeline sky_pipeline;
                bool sky_pipeline_ok = context != nullptr && sky_pipeline.initialize(context);
                if (!sky_pipeline_ok)
                    emit("[ps3] sky pipeline init failed: %s\n",
                        sky_pipeline.last_error() != nullptr ? sky_pipeline.last_error() : "no context");
                else
                    emit("[ps3] sky pipeline ready: position attr %u, sky unit %u, blend units %u,%u\n",
                        sky_pipeline.position_attrib(), sky_pipeline.sky_texture_unit(),
                        sky_pipeline.blend_texture_unit0(), sky_pipeline.blend_texture_unit1());

                ps3render::CloudPipeline cloud_pipeline;
                bool cloud_pipeline_ok = context != nullptr && cloud_pipeline.initialize(context);
                if (!cloud_pipeline_ok)
                    emit("[ps3] cloud pipeline init failed: %s\n",
                        cloud_pipeline.last_error() != nullptr ? cloud_pipeline.last_error() : "no context");
                else
                    emit("[ps3] cloud pipeline ready: position attr %u, clouds unit %u, "
                         "blend units %u,%u\n",
                        cloud_pipeline.position_attrib(), cloud_pipeline.clouds_texture_unit(),
                        cloud_pipeline.blend_texture_unit0(),
                        cloud_pipeline.blend_texture_unit1());

                ps3render::TreePipeline tree_pipeline;
                bool tree_pipeline_ok = context != nullptr && tree_pipeline.initialize(context);
                if (!tree_pipeline_ok)
                    emit("[ps3] tree pipeline init failed: %s\n",
                        tree_pipeline.last_error() != nullptr ? tree_pipeline.last_error() : "no context");
                else
                    emit("[ps3] tree pipeline ready: position attr %u, uv %u, normal %u, hemi %u, "
                         "unit %u, detail unit %u\n",
                        tree_pipeline.position_attrib(), tree_pipeline.texcoord_attrib(),
                        tree_pipeline.normal_attrib(), tree_pipeline.hemi_attrib(),
                        tree_pipeline.texture_unit(), tree_pipeline.detail_unit());

                WeatherSky weather_a;
                WeatherSky weather_b;
                bool weather_has_b = false;
                float weather_blend = 1.0f;
                std::string weather_time_a;
                std::string weather_time_b;
                std::string weather_cycle_section;
                const bool weather_ok = load_weather_pair(weather_a, weather_b,
                    weather_has_b, weather_blend, weather_time_a, weather_time_b,
                    weather_cycle_section);
                WeatherSky weather = weather_a;
                float weather_sun_dir[3] = { 0.0f, -1.0f, 0.0f };
                if (weather_ok)
                {
                    weather_sun_direction(weather_a, weather_sun_dir);
                    if (weather_has_b)
                    {
                        weather = blend_weather(weather_a, weather_b, weather_blend);
                        float sun_dir_b[3] = {};
                        weather_sun_direction(weather_b, sun_dir_b);
                        const float fi = 1.0f - weather_blend;
                        for (int axis = 0; axis < 3; ++axis)
                            weather_sun_dir[axis] = fi * weather_sun_dir[axis] +
                                weather_blend * sun_dir_b[axis];
                        const float sun_len = std::sqrt(weather_sun_dir[0] * weather_sun_dir[0] +
                            weather_sun_dir[1] * weather_sun_dir[1] +
                            weather_sun_dir[2] * weather_sun_dir[2]);
                        if (sun_len > 1.0e-6f)
                        {
                            for (float& value : weather_sun_dir)
                                value /= sun_len;
                        }
                    }
                    emit("[ps3] weather: %s section %s, sky_texture %s, sky_color (%.3f %.3f %.3f) "
                         "(config x0.5 old-style), sky_rotation %.1f deg\n",
                        weather.config_path.c_str(), weather.env_section.c_str(),
                        weather.texture.c_str(), weather.colour[0], weather.colour[1],
                        weather.colour[2], weather.rotation_degrees);
                    emit("[ps3] weather env: ambient (%.4f %.4f %.4f), hemi (%.3f %.3f %.3f %.2f), "
                         "sun (%.3f %.3f %.3f), sun_dir (%.1f %.1f) deg\n",
                        weather.ambient[0], weather.ambient[1], weather.ambient[2],
                        weather.hemi[0], weather.hemi[1], weather.hemi[2], weather.hemi[3],
                        weather.sun[0], weather.sun[1], weather.sun[2], weather.sun_altitude,
                        weather.sun_heading);
                    emit("[ps3] tree wind: amplitude %.4f, speed %.2f, rotation %.1f, "
                         "wave (%.2f %.2f %.2f)\n",
                        weather.tree_amplitude, weather.tree_speed, weather.tree_rotation,
                        weather.tree_wave[0], weather.tree_wave[1], weather.tree_wave[2]);
                    emit("[ps3] weather clouds: texture %s, colour (%.3f %.3f %.3f %.3f), "
                         "rotation %.1f deg\n",
                        weather.clouds_texture.empty() ? "(none)" : weather.clouds_texture.c_str(),
                        weather.clouds_colour[0], weather.clouds_colour[1],
                        weather.clouds_colour[2], weather.clouds_colour[3],
                        weather.clouds_rotation_degrees);
                    if (weather_has_b)
                    {
                        emit("[ps3] weather blend: cycle %s, %s=%s + %s=%s, weight %.2f; "
                             "sky cubes %s / %s (%s); clouds textures %s / %s (%s)\n",
                            weather_cycle_section.c_str(),
                            weather_time_a.c_str(), weather_a.env_section.c_str(),
                            weather_time_b.c_str(), weather_b.env_section.c_str(),
                            weather_blend, weather_a.texture.c_str(),
                            weather_b.texture.c_str(),
                            weather_a.texture == weather_b.texture ? "same" : "distinct",
                            weather_a.clouds_texture.empty() ? "(none)" :
                                weather_a.clouds_texture.c_str(),
                            weather_b.clouds_texture.empty() ? "(none)" :
                                weather_b.clouds_texture.c_str(),
                            weather_a.clouds_texture == weather_b.clouds_texture ?
                                "same" : "distinct");
                    }
                }
                else
                    emit("[ps3] weather: no ShoC 09:00 sky preset found in system.ltx\n");
                ps3render::TreeBakeSettings tree_bake;
                tree_bake.budget_bytes = 16u * 1024u * 1024u;
                for (int axis = 0; axis < 3; ++axis)
                {
                    tree_bake.ambient[axis] = weather.ambient[axis];
                    tree_bake.sun[axis] = weather.sun[axis];
                    tree_bake.sun_dir[axis] = weather_sun_dir[axis];
                }
                for (int axis = 0; axis < 4; ++axis)
                    tree_bake.hemi[axis] = weather.hemi[axis];
                bool sky_ready = false;

                std::string geom_name;
                std::string level_name;
                const bool found_geom = find_level_file("level.geom", geom_name);
                const bool found_level = find_level_file("level", level_name);
                emit("[ps3] level files: geom=%s, level=%s\n",
                    found_geom ? geom_name.c_str() : "MISSING",
                    found_level ? level_name.c_str() : "MISSING");
                pipeline_ok = pipeline_ok && found_geom && found_level;

                ps3geom::Level level;
                ps3geom::Geometry geometry;
                ps3render::LevelMesh level_mesh;
                ps3render::TreeMesh tree_mesh;
                ps3geom::PortalGraph portal_graph;
                ps3geom::SectorScene sector_scene;
                bool portal_scene_ok = false;
                bool level_ok = pipeline_ok;

                CStreamReader* geom_stream = nullptr;
                IReader* geom_reader = nullptr;
                IReader* level_reader = nullptr;
                if (level_ok)
                {
                    const u32 geom_start = SDL_GetTicks();
                    geom_stream = FS.rs_open("$game_levels$", geom_name.c_str());
                    if (geom_stream == nullptr)
                        geom_reader = FS.r_open("$game_levels$", geom_name.c_str());
                    if (geom_stream == nullptr && geom_reader == nullptr)
                    {
                        emit("[ps3] cannot open level.geom\n");
                        level_ok = false;
                    }
                }
                if (level_ok)
                {
                    const u32 parse_start = SDL_GetTicks();
                    bool parsed = false;
                    if (geom_stream != nullptr)
                    {
                        StreamReaderSource source(*geom_stream);
                        parsed = ps3geom::parse_level_geometry(source, geometry);
                        if (!parsed)
                            emit("[ps3] level.geom parse error: %s\n", geometry.error.c_str());
                    }
                    else
                    {
                        ps3geom::MemoryReader source(geom_reader->begin(), geom_reader->length());
                        parsed = ps3geom::parse_level_geometry(source, geometry);
                        if (!parsed)
                            emit("[ps3] level.geom parse error: %s\n", geometry.error.c_str());
                    }
                    emit("[ps3] level.geom parse: %s, %lu ms (%lu VBs, %lu IBs)\n",
                        parsed ? "ok" : "FAILED", (unsigned long)(SDL_GetTicks() - parse_start),
                        (unsigned long)geometry.vertex_buffers.size(),
                        (unsigned long)geometry.index_buffers.size());
                    level_ok = parsed;
                }
                if (level_ok)
                {
                    level_reader = FS.r_open("$game_levels$", level_name.c_str());
                    if (level_reader == nullptr)
                    {
                        emit("[ps3] cannot open level\n");
                        level_ok = false;
                    }
                    else
                    {
                        const u32 parse_start = SDL_GetTicks();
                        ps3geom::MemoryReader source(level_reader->begin(), level_reader->length());
                        const bool parsed = ps3geom::parse_level(source, level);
                        if (!parsed)
                            emit("[ps3] level parse error: %s\n", level.error.c_str());
                        emit("[ps3] level parse: %s, %lu ms (%lu shaders, %lu visuals, %lu sectors)\n",
                            parsed ? "ok" : "FAILED", (unsigned long)(SDL_GetTicks() - parse_start),
                            (unsigned long)level.shaders.size(), (unsigned long)level.visuals.size(),
                            (unsigned long)level.sectors.size());
                        level_ok = parsed;
                    }
                }
                std::map<std::string, ps3geom::DetailAssociation> detail_associations;
                if (level_ok)
                {
                    std::vector<std::uint8_t> ltx;
                    std::string ltx_error;
                    const bool ltx_found = read_fs_file("$game_textures$", "textures.ltx", ltx);
                    bool ltx_parsed = false;
                    if (ltx_found)
                    {
                        ltx_parsed = ps3geom::parse_detail_associations(
                            reinterpret_cast<const char*>(ltx.data()), ltx.size(),
                            detail_associations, &ltx_error);
                        if (!ltx_parsed)
                            emit("[ps3] detail: textures.ltx parse failed (%s)\n", ltx_error.c_str());
                    }
                    else
                    {
                        emit("[ps3] detail: $game_textures$/textures.ltx is missing\n");
                    }
                    const std::string terrain_key =
                        ps3geom::normalize_texture_name(kTerrainDetailBase);
                    if (detail_associations.find(terrain_key) == detail_associations.end())
                    {
                        ps3geom::DetailAssociation fallback;
                        fallback.detail = ps3geom::normalize_texture_name(kTerrainDetailTexture);
                        fallback.scale = kTerrainDetailScale;
                        detail_associations[terrain_key] = fallback;
                    }
                    emit("[ps3] detail: textures.ltx %s, %lu diffuse associations\n",
                        ltx_parsed ? "parsed" : "fallback", (unsigned long)detail_associations.size());
                }
                if (level_ok)
                {
                    const u32 portal_start = SDL_GetTicks();
                    const bool graph_ok = ps3geom::build_portal_graph(level, portal_graph);
                    const bool scene_ok = ps3geom::build_sector_scene(level, sector_scene);
                    emit("[ps3] portal graph: %s, portals %lu/%lu valid, sectors %lu, components %lu, warnings %lu\n",
                        graph_ok ? "ok" : "FAILED",
                        (unsigned long)(portal_graph.portals.size() - portal_graph.invalid_portals),
                        (unsigned long)portal_graph.portals.size(),
                        (unsigned long)portal_graph.sector_portals.size(),
                        (unsigned long)portal_graph.component_count,
                        (unsigned long)portal_graph.warnings.size());
                    emit("[ps3] sector scene: %s, leaf entries %lu, unique visuals %lu, cycle edges %lu, "
                         "bad children %lu, warnings %lu, %lu ms\n",
                        scene_ok ? "ok" : "FAILED", (unsigned long)sector_scene.leaf_entries,
                        (unsigned long)sector_scene.unique_visuals,
                        (unsigned long)sector_scene.cycle_edges,
                        (unsigned long)sector_scene.out_of_range_children,
                        (unsigned long)sector_scene.warnings.size(),
                        (unsigned long)(SDL_GetTicks() - portal_start));
                    for (unsigned long w = 0; w < portal_graph.warnings.size() && w < 3; ++w)
                        emit("[ps3] portal warning: %s\n", portal_graph.warnings[w].c_str());
                    for (unsigned long w = 0; w < sector_scene.warnings.size() && w < 3; ++w)
                        emit("[ps3] sector scene warning: %s\n", sector_scene.warnings[w].c_str());
                    portal_scene_ok = graph_ok && scene_ok &&
                        portal_graph.sector_portals.size() == level.sectors.size() &&
                        sector_scene.sector_visuals.size() == level.sectors.size() &&
                        sector_scene.leaf_entries > 0;
                    ok = ok && portal_scene_ok;
                }
                if (level_ok)
                {
                    const u32 upload_start = SDL_GetTicks();
                    std::string upload_error;
                    std::string tree_upload_error;
                    bool uploaded = false;
                    bool trees_uploaded = true;
                    if (geom_stream != nullptr)
                    {
                        StreamReaderSource source(*geom_stream);
                        uploaded = ps3render::upload_level_geometry(source, geometry, level, level_mesh,
                            &upload_error, &sector_scene);
                        if (uploaded)
                            trees_uploaded = ps3render::upload_tree_geometry(source, geometry, level,
                                tree_mesh, &tree_upload_error, &sector_scene, &tree_bake);
                    }
                    else
                    {
                        ps3geom::MemoryReader source(geom_reader->begin(), geom_reader->length());
                        uploaded = ps3render::upload_level_geometry(source, geometry, level, level_mesh,
                            &upload_error, &sector_scene);
                        if (uploaded)
                            trees_uploaded = ps3render::upload_tree_geometry(source, geometry, level,
                                tree_mesh, &tree_upload_error, &sector_scene, &tree_bake);
                    }
                    if (!uploaded)
                        emit("[ps3] level geometry upload failed: %s\n", upload_error.c_str());
                    else if (!trees_uploaded)
                        emit("[ps3] tree geometry upload failed: %s\n", tree_upload_error.c_str());
                    else
                        emit("[ps3] level geometry uploaded: %lu VBs, %lu source IBs -> %lu merged IBs, "
                             "%llu vertices, %llu indices, %llu triangles, %lu draws (from %lu visuals, "
                             "skipped %lu, unmapped %lu) in %lu ms\n",
                            (unsigned long)level_mesh.vertex_buffers.size(),
                            (unsigned long)level_mesh.source_index_buffers,
                            (unsigned long)level_mesh.index_buffers.size(),
                            (unsigned long long)level_mesh.total_vertices,
                            (unsigned long long)level_mesh.total_indices,
                            (unsigned long long)level_mesh.total_triangles,
                            (unsigned long)level_mesh.draws.size(),
                            (unsigned long)level_mesh.source_draws,
                            (unsigned long)level_mesh.skipped_draws,
                            (unsigned long)level_mesh.unmapped_source_visuals,
                            (unsigned long)(SDL_GetTicks() - upload_start));
                    if (uploaded)
                    {
                        unsigned long lod_draws = 0;
                        for (const ps3render::LevelDraw& draw : level_mesh.draws)
                            if (draw.has_lod_windows)
                                ++lod_draws;
                        emit("[ps3] MT2 LOD: %lu per-visual draws, %lu windows from OGF_SWIDATA\n",
                            lod_draws, (unsigned long)level_mesh.swi_windows.size());
                        emit("[ps3] trees: %lu unbaked instances, %lu models, %lu vertices, "
                             "%lu indices, %llu tris, skipped %lu\n",
                            (unsigned long)tree_mesh.draws.size(),
                            (unsigned long)tree_mesh.models,
                            (unsigned long)tree_mesh.total_vertices,
                            (unsigned long)tree_mesh.total_indices,
                            (unsigned long long)tree_mesh.total_triangles,
                            (unsigned long)tree_mesh.skipped);
                        emit("[ps3] tree LOD: %lu MT11 models, %lu windows from fsL_SWIS\n",
                            (unsigned long)tree_mesh.lod_models,
                            (unsigned long)tree_mesh.swi_windows.size());
                        if (!tree_mesh.baked_groups.empty())
                        {
                            std::stable_sort(tree_mesh.baked_groups.begin(),
                                tree_mesh.baked_groups.end(),
                                [](const ps3render::BakedTreeGroup& a,
                                    const ps3render::BakedTreeGroup& b) {
                                    if (a.alpha_test != b.alpha_test)
                                        return a.alpha_test < b.alpha_test;
                                    return a.shader_id < b.shader_id;
                                });
                            emit("[ps3] tree bake: %lu groups, %lu instances, %llu vertices "
                                 "(%lu KiB), %llu indices (%lu KiB), %llu tris, budget %lu KiB "
                                 "(%lu KiB vertices used)\n",
                                (unsigned long)tree_mesh.baked_groups.size(),
                                (unsigned long)tree_mesh.baked_instances,
                                (unsigned long long)tree_mesh.baked_vertices,
                                (unsigned long)(tree_mesh.baked_vertices *
                                    ps3render::kBakedTreeVertexStride / 1024),
                                (unsigned long long)tree_mesh.baked_indices,
                                (unsigned long)(tree_mesh.baked_indices * 2 / 1024),
                                (unsigned long long)tree_mesh.baked_triangles,
                                (unsigned long)(tree_bake.budget_bytes / 1024),
                                (unsigned long)(tree_mesh.baked_vertices *
                                    ps3render::kBakedTreeVertexStride / 1024));
                        }
                    }
                    level_ok = uploaded && trees_uploaded;
                }
                if (geom_reader != nullptr)
                    FS.r_close(geom_reader);
                if (geom_stream != nullptr)
                    FS.r_close(geom_stream);
                if (level_reader != nullptr)
                    FS.r_close(level_reader);
                ok = ok && level_ok;

                ps3render::Texture2D neutral_texture;
                std::vector<ShaderTextures> shader_textures;
                std::vector<ps3render::LevelMaterial> shader_materials(level.shaders.size());
                for (std::size_t shader = 0; shader < level.shaders.size(); ++shader)
                    shader_materials[shader] =
                        ps3render::classify_level_material(level.shaders[shader]);
                unsigned long diffuse_ok = 0;
                unsigned long diffuse_missing = 0;
                unsigned long sun_ok = 0;
                unsigned long sun_missing = 0;
                unsigned long hemi_ok = 0;
                unsigned long hemi_missing = 0;
                unsigned long neutral_lightmap_entries = 0;
                unsigned long detail_entries = 0;
                unsigned long detail_ok = 0;
                unsigned long detail_missing = 0;
                unsigned long tree_diffuse_ok = 0;
                unsigned long tree_diffuse_missing = 0;
                unsigned long tree_detail_entries = 0;
                unsigned long tree_detail_ok = 0;
                unsigned long tree_detail_missing = 0;
                std::vector<float> shader_detail_scale(level.shaders.size(), 1.0f);
                std::vector<bool> shader_has_detail(level.shaders.size(), false);
                bool textures_ok = level_ok;
                if (level_ok)
                {
                    const char* fallback_error = nullptr;
                    std::vector<std::uint8_t> grey(16 * 16 * 4);
                    for (size_t i = 0; i < 16 * 16; ++i)
                    {
                        grey[i * 4 + 0] = 128;
                        grey[i * 4 + 1] = 128;
                        grey[i * 4 + 2] = 128;
                        grey[i * 4 + 3] = 128;
                    }
                    textures_ok = ps3render::upload_a8r8g8b8_texture(context, grey.data(), grey.size(),
                        16, 16, neutral_texture, &fallback_error);
                    if (!textures_ok)
                        emit("[ps3] neutral texture upload failed: %s\n",
                            fallback_error != nullptr ? fallback_error : "unknown");
                }
                if (textures_ok)
                {
                    shader_textures.resize(level.shaders.size());
                    std::map<std::string, TextureCacheEntry> cache;
                    unsigned long missing_logs = 0;
                    auto resolve = [&](const std::string& name, ps3render::Texture2D& out) -> bool {
                        if (name.empty())
                            return false;
                        auto found = cache.find(name);
                        if (found == cache.end())
                        {
                            TextureCacheEntry entry;
                            entry.attempted = true;
                            std::string alias;
                            std::string path;
                            ps3geom::texture_path_for(name, kLevelDirName, alias, path);
                            std::vector<std::uint8_t> bytes;
                            bool read = read_fs_file(alias.c_str(), path.c_str(), bytes);
                            if (!read)
                            {
                                const size_t slash = name.find_last_of("\\/");
                                const std::string bare =
                                    slash == std::string::npos ? name : name.substr(slash + 1);
                                const std::string candidates[2] = { name, bare };
                                for (int attempt = 0; attempt < 2 && !read &&
                                     !ps3geom::is_lightmap_name(name.c_str()); ++attempt)
                                {
                                    const std::string local =
                                        std::string(kLevelDirName) + "\\" + candidates[attempt] + ".dds";
                                    alias = "$game_levels$";
                                    path = local;
                                    read = read_fs_file(alias.c_str(), path.c_str(), bytes);
                                }
                            }
                            if (read)
                            {
                                const char* error = nullptr;
                                entry.ok = ps3render::upload_dds_texture(context, bytes.data(), bytes.size(),
                                    entry.texture, &error);
                                if (!entry.ok && missing_logs < 5)
                                {
                                    emit("[ps3] texture upload failed for %s: %s\n", name.c_str(),
                                        error != nullptr ? error : "unknown");
                                    ++missing_logs;
                                }
                            }
                            else if (missing_logs < 5)
                            {
                                emit("[ps3] texture missing: %s (%s / %s)\n", name.c_str(),
                                    alias.c_str(), path.c_str());
                                ++missing_logs;
                            }
                            found = cache.emplace(name, entry).first;
                        }
                        if (found->second.ok)
                        {
                            out = found->second.texture;
                            return true;
                        }
                        return false;
                    };

                    const u32 tex_start = SDL_GetTicks();
                    std::vector<unsigned long> resolved(level.shaders.size(), 0);
                    for (const ps3render::LevelDraw& draw : level_mesh.draws)
                    {
                        if (draw.shader_id >= level.shaders.size() || resolved[draw.shader_id] != 0)
                            continue;
                        resolved[draw.shader_id] = 1;
                        ShaderTextures textures;
                        const std::string diffuse_name =
                            ps3geom::base_texture_name(level.shaders[draw.shader_id]);
                        if (resolve(diffuse_name, textures.diffuse))
                            ++diffuse_ok;
                        else
                        {
                            ++diffuse_missing;
                            textures.diffuse = neutral_texture;
                        }

                        std::string shader_name;
                        std::vector<std::string> maps;
                        std::string sun_name;
                        std::string hemi_name;
                        if (ps3geom::split_shader_entry(level.shaders[draw.shader_id], shader_name, maps))
                        {
                            if (maps.size() >= 2)
                                sun_name = maps[1];
                            if (maps.size() >= 3)
                                hemi_name = maps[2];
                        }
                        if (!sun_name.empty() && resolve(sun_name, textures.sun))
                            ++sun_ok;
                        else
                        {
                            if (!sun_name.empty())
                                ++sun_missing;
                            else
                                ++neutral_lightmap_entries;
                            textures.sun = neutral_texture;
                        }
                        if (!hemi_name.empty() && resolve(hemi_name, textures.hemi))
                            ++hemi_ok;
                        else
                        {
                            if (!hemi_name.empty())
                                ++hemi_missing;
                            else
                                ++neutral_lightmap_entries;
                            textures.hemi = neutral_texture;
                        }
                        textures.detail = neutral_texture;
                        const std::string base_key =
                            ps3geom::normalize_texture_name(diffuse_name);
                        const auto association = detail_associations.find(base_key);
                        if (association != detail_associations.end())
                        {
                            ++detail_entries;
                            if (resolve(association->second.detail, textures.detail))
                            {
                                shader_detail_scale[draw.shader_id] = association->second.scale;
                                shader_has_detail[draw.shader_id] = true;
                                ++detail_ok;
                            }
                            else
                            {
                                textures.detail = neutral_texture;
                                ++detail_missing;
                            }
                        }
                        shader_textures[draw.shader_id] = textures;
                    }
                    // Tree/prop shader entries only need their diffuse texture in
                    // this slice (bark detail maps are deferred). Baked groups share
                    // the same shader entries as the unbaked instances.
                    const auto resolve_tree_shader = [&](u16 shader_id) {
                        if (shader_id >= level.shaders.size() || resolved[shader_id] != 0)
                            return;
                        resolved[shader_id] = 1;
                        ShaderTextures textures;
                        const std::string diffuse_name =
                            ps3geom::base_texture_name(level.shaders[shader_id]);
                        if (resolve(diffuse_name, textures.diffuse))
                            ++tree_diffuse_ok;
                        else
                        {
                            ++tree_diffuse_missing;
                            textures.diffuse = neutral_texture;
                        }
                        textures.sun = neutral_texture;
                        textures.hemi = neutral_texture;
                        textures.detail = neutral_texture;
                        const std::string base_key = ps3geom::normalize_texture_name(diffuse_name);
                        const auto association = detail_associations.find(base_key);
                        if (association != detail_associations.end())
                        {
                            ++tree_detail_entries;
                            if (resolve(association->second.detail, textures.detail))
                            {
                                shader_detail_scale[shader_id] = association->second.scale;
                                shader_has_detail[shader_id] = true;
                                ++tree_detail_ok;
                            }
                            else
                            {
                                textures.detail = neutral_texture;
                                ++tree_detail_missing;
                            }
                        }
                        shader_textures[shader_id] = textures;
                    };
                    for (const ps3render::TreeDraw& tree : tree_mesh.draws)
                        resolve_tree_shader(tree.shader_id);
                    for (const ps3render::BakedTreeGroup& group : tree_mesh.baked_groups)
                        resolve_tree_shader(group.shader_id);
                    unsigned long unique_loaded = 0;
                    for (const auto& item : cache)
                        if (item.second.ok)
                            ++unique_loaded;
                    emit("[ps3] level textures: %lu unique DDS uploaded; diffuse %lu ok / %lu missing, "
                         "sun %lu ok / %lu missing, hemi %lu ok / %lu missing, %lu neutral lightmap slots, "
                         "detail %lu ok / %lu missing of %lu associated entries, %lu ms\n",
                        unique_loaded, diffuse_ok, diffuse_missing, sun_ok, sun_missing, hemi_ok,
                        hemi_missing, neutral_lightmap_entries, detail_ok, detail_missing, detail_entries,
                        (unsigned long)(SDL_GetTicks() - tex_start));
                    emit("[ps3] tree textures: diffuse %lu ok / %lu missing across %lu instances; "
                         "detail %lu ok / %lu missing of %lu associated entries\n",
                        tree_diffuse_ok, tree_diffuse_missing,
                        (unsigned long)(tree_mesh.draws.size() + tree_mesh.baked_instances),
                        tree_detail_ok, tree_detail_missing, tree_detail_entries);
                    textures_ok = diffuse_ok > 0;
                }
                ok = ok && textures_ok;

                ps3render::Texture2D sky_cube;
                ps3render::Texture2D sky_cube_b;
                bool sky_blend_ready = false;
                auto upload_sky_cube = [&](const std::string& texture_name,
                    ps3render::Texture2D& out_cube) -> bool {
                    std::string alias;
                    std::string path;
                    ps3geom::texture_path_for(texture_name, kLevelDirName, alias, path);
                    std::vector<std::uint8_t> sky_bytes;
                    if (!read_fs_file(alias.c_str(), path.c_str(), sky_bytes))
                    {
                        emit("[ps3] sky: %s is missing (%s / %s)\n", texture_name.c_str(),
                            alias.c_str(), path.c_str());
                        return false;
                    }
                    const char* sky_error = nullptr;
                    if (!ps3render::upload_dds_texture(context, sky_bytes.data(), sky_bytes.size(),
                            out_cube, &sky_error))
                    {
                        emit("[ps3] sky: upload failed (%s): %s\n",
                            sky_error != nullptr ? sky_error : "unknown", path.c_str());
                        return false;
                    }
                    if (!out_cube.cubemap)
                    {
                        emit("[ps3] sky: %s is not a cubemap\n", path.c_str());
                        return false;
                    }
                    emit("[ps3] sky: %ux%u DXT1 mips=%u pitch=%u gcm_format=%u cubemap=1\n",
                        out_cube.width, out_cube.height, out_cube.mip_count, out_cube.pitch,
                        out_cube.gcm_format);
                    return true;
                };
                if (weather_ok && sky_pipeline_ok && context != nullptr)
                {
                    sky_ready = upload_sky_cube(weather.texture, sky_cube);
                    if (sky_ready && weather_has_b)
                    {
                        if (weather_b.texture == weather_a.texture)
                        {
                            sky_cube_b = sky_cube;
                            sky_blend_ready = true;
                            emit("[ps3] sky blend: %s + %s (same texture), weight %.2f\n",
                                weather_a.texture.c_str(), weather_b.texture.c_str(),
                                weather_blend);
                        }
                        else
                        {
                            const bool b_ready = upload_sky_cube(weather_b.texture, sky_cube_b);
                            sky_blend_ready = b_ready;
                            emit("[ps3] sky blend: %s + %s, weight %.2f -> %s\n",
                                weather_a.texture.c_str(), weather_b.texture.c_str(),
                                weather_blend, b_ready ? "two cubes" : "failed, single cube");
                        }
                    }
                }
                else if (!weather_ok)
                {
                    emit("[ps3] sky: skipped (no weather sky preset)\n");
                }
                ps3render::Texture2D clouds_tex;
                ps3render::Texture2D clouds_tex_b;
                bool clouds_ready = false;
                bool clouds_blend_ready = false;
                auto upload_cloud_texture = [&](const std::string& texture_name,
                    ps3render::Texture2D& out_tex) -> bool {
                    std::string alias;
                    std::string path;
                    ps3geom::texture_path_for(texture_name, kLevelDirName, alias, path);
                    std::vector<std::uint8_t> cloud_bytes;
                    if (!read_fs_file(alias.c_str(), path.c_str(), cloud_bytes))
                    {
                        emit("[ps3] clouds: %s is missing (%s / %s)\n", texture_name.c_str(),
                            alias.c_str(), path.c_str());
                        return false;
                    }
                    const char* cloud_error = nullptr;
                    if (!ps3render::upload_dds_texture(context, cloud_bytes.data(),
                            cloud_bytes.size(), out_tex, &cloud_error))
                    {
                        emit("[ps3] clouds: upload failed (%s): %s\n",
                            cloud_error != nullptr ? cloud_error : "unknown", path.c_str());
                        return false;
                    }
                    if (out_tex.cubemap)
                    {
                        emit("[ps3] clouds: %s is a cubemap, expected a 2D texture\n",
                            path.c_str());
                        return false;
                    }
                    emit("[ps3] clouds: %ux%u mips=%u pitch=%u gcm_format=%u\n",
                        out_tex.width, out_tex.height, out_tex.mip_count, out_tex.pitch,
                        out_tex.gcm_format);
                    return true;
                };
                if (weather_ok && cloud_pipeline_ok && !weather.clouds_texture.empty())
                {
                    clouds_ready = upload_cloud_texture(weather.clouds_texture, clouds_tex);
                    if (clouds_ready && weather_has_b && !weather_b.clouds_texture.empty())
                    {
                        if (weather_b.clouds_texture == weather_a.clouds_texture)
                        {
                            clouds_tex_b = clouds_tex;
                            clouds_blend_ready = true;
                            emit("[ps3] clouds blend: %s + %s (same texture), weight %.2f\n",
                                weather_a.clouds_texture.c_str(),
                                weather_b.clouds_texture.c_str(), weather_blend);
                        }
                        else
                        {
                            const bool b_ready = upload_cloud_texture(weather_b.clouds_texture,
                                clouds_tex_b);
                            clouds_blend_ready = b_ready;
                            emit("[ps3] clouds blend: %s + %s, weight %.2f -> %s\n",
                                weather_a.clouds_texture.c_str(),
                                weather_b.clouds_texture.c_str(), weather_blend,
                                b_ready ? "two textures" : "failed, single texture");
                        }
                    }
                }

                struct SectorPixelRect
                {
                    bool valid = false;
                    u32 x = 0;
                    u32 y = 0;
                    u32 width = 0;
                    u32 height = 0;
                };
                std::vector<bool> sector_visible(level.sectors.size(), false);
                std::vector<bool> sector_has_scissor(level.sectors.size(), false);
                std::vector<SectorPixelRect> sector_rects(level.sectors.size());
                bool portal_cull_ready = false;

                if (stats.ready && level_ok && textures_ok && !level_mesh.draws.empty())
                {
                    float bbox_min[3];
                    float bbox_max[3];
                    if (level.has_bbox)
                    {
                        for (int axis = 0; axis < 3; ++axis)
                        {
                            bbox_min[axis] = level.bb_min[axis];
                            bbox_max[axis] = level.bb_max[axis];
                        }
                    }
                    else
                    {
                        for (int axis = 0; axis < 3; ++axis)
                        {
                            bbox_min[axis] = level_mesh.draws[0].sphere_center[axis] -
                                level_mesh.draws[0].sphere_radius;
                            bbox_max[axis] = level_mesh.draws[0].sphere_center[axis] +
                                level_mesh.draws[0].sphere_radius;
                        }
                        for (const ps3render::LevelDraw& draw : level_mesh.draws)
                            for (int axis = 0; axis < 3; ++axis)
                            {
                                bbox_min[axis] = std::min(bbox_min[axis],
                                    draw.sphere_center[axis] - draw.sphere_radius);
                                bbox_max[axis] = std::max(bbox_max[axis],
                                    draw.sphere_center[axis] + draw.sphere_radius);
                            }
                    }
                    const float center[3] = {
                        (bbox_min[0] + bbox_max[0]) * 0.5f,
                        (bbox_min[1] + bbox_max[1]) * 0.5f,
                        (bbox_min[2] + bbox_max[2]) * 0.5f,
                    };
                    float extent = 0.0f;
                    for (int axis = 0; axis < 3; ++axis)
                        extent = std::max(extent, bbox_max[axis] - bbox_min[axis]);
                    if (extent < 1.0f)
                        extent = 1.0f;
                    const float orbit_radius = extent * 0.45f;
                    const float eye[3] = {
                        center[0] + orbit_radius,
                        center[1] + orbit_radius * 0.45f,
                        center[2],
                    };
                    const float aspect = stats.height > 0 ?
                        (float)stats.width / (float)stats.height : 16.0f / 9.0f;
                    const Mat4 projection = mat4_perspective(60.0f * 3.14159265f / 180.0f, aspect,
                        5.0f, extent * 3.0f);
                    const Mat4 view_projection = mat4_multiply(projection, mat4_look_at(eye, center));
                    const ps3geom::Frustum view_frustum =
                        ps3geom::frustum_from_view_projection(view_projection.m);
                    emit("[ps3] camera: center (%.1f %.1f %.1f), extent %.1f, eye (%.1f %.1f %.1f)\n",
                        center[0], center[1], center[2], extent, eye[0], eye[1], eye[2]);
                    float fog_forward[3] = { center[0] - eye[0], center[1] - eye[1], center[2] - eye[2] };
                    const float fog_length = std::sqrt(fog_forward[0] * fog_forward[0] +
                        fog_forward[1] * fog_forward[1] + fog_forward[2] * fog_forward[2]);
                    if (fog_length > 1.0e-6f)
                        for (float& value : fog_forward)
                            value /= fog_length;
                    // R1 weather fog: colour x ps_r1_fog_luminance (1.1) and
                    // near/far from density/distance (Environment_misc.cpp). The
                    // orbit camera scales the weather distance to 0.7 x extent,
                    // the same documented demo scale, because the player-height
                    // weather distance (350 m) fully fogs the level from orbit.
                    const float fog_luminance = 1.1f;
                    const float fog_distance_scale = 0.7f;
                    const float fog_distance = extent * fog_distance_scale;
                    const float fog_near = (1.0f - weather.fog_density) * 0.85f * fog_distance;
                    const float fog_far = 0.99f * fog_distance;
                    const float fog_inv_range = 1.0f / (fog_far - fog_near);
                    const float eye_depth = fog_forward[0] * eye[0] + fog_forward[1] * eye[1] +
                        fog_forward[2] * eye[2];
                    const float fog_plane[4] = {
                        -fog_forward[0] * fog_inv_range,
                        -fog_forward[1] * fog_inv_range,
                        -fog_forward[2] * fog_inv_range,
                        (fog_far + eye_depth) * fog_inv_range,
                    };
                    const float fog_colour[4] = {
                        weather.fog_color[0] * fog_luminance,
                        weather.fog_color[1] * fog_luminance,
                        weather.fog_color[2] * fog_luminance, 1.0f };
                    emit("[ps3] fog: weather (%.3f %.3f %.3f) x1.1 -> (%.3f %.3f %.3f); density %.2f, "
                         "distance %.1f m (%.1f x extent, weather %.0f m) -> near %.1f m, far %.1f m\n",
                        weather.fog_color[0], weather.fog_color[1], weather.fog_color[2],
                        fog_colour[0], fog_colour[1], fog_colour[2], weather.fog_density,
                        fog_distance, fog_distance_scale, weather.fog_distance, fog_near, fog_far);
                    const float eye_position[4] = { eye[0], eye[1], eye[2], 1.0f };
                    const float detail_range = kDetailEngineRange;
                    const float detail_inv_range = 1.0f / detail_range;
                    emit("[ps3] detail: %lu entries enabled, range %.1f m (engine r__dtex_range)\n",
                        detail_ok, detail_range);
                    float sky_forward[3];
                    float sky_right[3];
                    float sky_up[3];
                    camera_basis(eye, center, sky_forward, sky_right, sky_up);
                    const float sky_tan_half = std::tan(60.0f * 3.14159265f / 180.0f * 0.5f);
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        sky_right[axis] *= sky_tan_half * aspect;
                        sky_up[axis] *= sky_tan_half;
                    }
                    const float sky_rotation_rad =
                        weather.rotation_degrees * (3.14159265f / 180.0f);
                    const float clouds_rotation_rad =
                        weather.clouds_rotation_degrees * (3.14159265f / 180.0f);
                    const float sky_colour[3] = { weather.colour[0], weather.colour[1],
                        weather.colour[2] };
                    if (portal_scene_ok && !sector_scene.sector_bounds.empty())
                    {
                        u32 start_sector = 0;
                        float best_distance = 1.0e30f;
                        for (u32 sector = 0; sector < sector_scene.sector_bounds.size(); ++sector)
                        {
                            const ps3geom::SectorBounds& bounds = sector_scene.sector_bounds[sector];
                            if (!bounds.valid)
                                continue;
                            float distance_sq = 0.0f;
                            for (int axis = 0; axis < 3; ++axis)
                            {
                                float delta = 0.0f;
                                if (eye[axis] < bounds.bb_min[axis])
                                    delta = bounds.bb_min[axis] - eye[axis];
                                else if (eye[axis] > bounds.bb_max[axis])
                                    delta = eye[axis] - bounds.bb_max[axis];
                                distance_sq += delta * delta;
                            }
                            if (distance_sq < best_distance)
                            {
                                best_distance = distance_sq;
                                start_sector = sector;
                            }
                        }
                        ps3geom::PortalTraversalParams traversal_params;
                        traversal_params.view_projection = view_projection.m;
                        ps3geom::PortalTraversalResult traversal;
                        const bool traverse_ok = ps3geom::traverse_portal_graph(portal_graph,
                            start_sector, eye, view_frustum, traversal_params, traversal);
                        unsigned long invalid_scissors = 0;
                        for (const ps3geom::SectorScissor& entry : traversal.scissors)
                        {
                            const ps3geom::PortalScissor& sc = entry.scissor;
                            const bool valid = std::isfinite(sc.min_x) && std::isfinite(sc.min_y) &&
                                std::isfinite(sc.max_x) && std::isfinite(sc.max_y) &&
                                sc.min_x >= -0.001f && sc.min_y >= -0.001f &&
                                sc.max_x <= 1.001f && sc.max_y <= 1.001f &&
                                sc.min_x <= sc.max_x && sc.min_y <= sc.max_y;
                            if (!valid)
                                ++invalid_scissors;
                        }
                        emit("[ps3] portal traversal: start sector %lu (distance %.1f), %s, portals %lu, "
                             "visible sectors %lu/%lu, scissors %lu (invalid %lu)\n",
                            (unsigned long)start_sector, std::sqrt(best_distance),
                            traverse_ok ? "ok" : "FAILED",
                            (unsigned long)traversal.portals.size(),
                            (unsigned long)traversal.sectors.size(),
                            (unsigned long)portal_graph.sector_portals.size(),
                            (unsigned long)traversal.scissors.size(),
                            invalid_scissors);
                        const bool traversal_ok = traverse_ok && !traversal.sectors.empty() &&
                            traversal.sectors[0] == start_sector &&
                            traversal.portals.size() <= portal_graph.portals.size() &&
                            invalid_scissors == 0;
                        emit("[ps3] portal traversal check: %s\n", traversal_ok ? "ok" : "FAILED");
                        ok = ok && traversal_ok;

                        if (traverse_ok && invalid_scissors == 0)
                        {
                            for (const u32 sector : traversal.sectors)
                                if (sector < sector_visible.size())
                                    sector_visible[sector] = true;
                            std::vector<ps3geom::PortalScissor> merged(level.sectors.size());
                            for (const ps3geom::SectorScissor& entry : traversal.scissors)
                            {
                                if (entry.sector >= merged.size())
                                    continue;
                                if (!sector_has_scissor[entry.sector])
                                {
                                    merged[entry.sector] = entry.scissor;
                                    sector_has_scissor[entry.sector] = true;
                                }
                                else
                                {
                                    ps3geom::PortalScissor& dst = merged[entry.sector];
                                    dst.min_x = std::min(dst.min_x, entry.scissor.min_x);
                                    dst.min_y = std::min(dst.min_y, entry.scissor.min_y);
                                    dst.max_x = std::max(dst.max_x, entry.scissor.max_x);
                                    dst.max_y = std::max(dst.max_y, entry.scissor.max_y);
                                    dst.depth = std::min(dst.depth, entry.scissor.depth);
                                }
                            }
                            unsigned long scissor_sectors = 0;
                            for (u32 sector = 0; sector < sector_has_scissor.size(); ++sector)
                            {
                                if (!sector_has_scissor[sector])
                                    continue;
                                const ps3geom::PortalScissor& sc = merged[sector];
                                int x0 = static_cast<int>(std::floor(sc.min_x * stats.width));
                                int y0 = static_cast<int>(std::floor(sc.min_y * stats.height));
                                int x1 = static_cast<int>(std::ceil(sc.max_x * stats.width));
                                int y1 = static_cast<int>(std::ceil(sc.max_y * stats.height));
                                x0 = std::max(0, std::min(static_cast<int>(stats.width), x0));
                                x1 = std::max(0, std::min(static_cast<int>(stats.width), x1));
                                y0 = std::max(0, std::min(static_cast<int>(stats.height), y0));
                                y1 = std::max(0, std::min(static_cast<int>(stats.height), y1));
                                if (x1 > x0 && y1 > y0)
                                {
                                    sector_rects[sector].valid = true;
                                    sector_rects[sector].x = static_cast<u32>(x0);
                                    sector_rects[sector].y = static_cast<u32>(y0);
                                    sector_rects[sector].width = static_cast<u32>(x1 - x0);
                                    sector_rects[sector].height = static_cast<u32>(y1 - y0);
                                    ++scissor_sectors;
                                }
                            }
                            emit("[ps3] portal culling: %lu visible sectors, %lu scissor rects, %lu unmapped visuals\n",
                                (unsigned long)std::count(sector_visible.begin(), sector_visible.end(), true),
                                scissor_sectors,
                                (unsigned long)level_mesh.unmapped_source_visuals);
                            portal_cull_ready = true;
                        }
                    }

                    std::vector<const ps3render::LevelDraw*> opaque_draws;
                    std::vector<const ps3render::LevelDraw*> transparent_draws;
                    unsigned long culled_sector = 0;
                    unsigned long culled_scissor = 0;
                    unsigned long culled_frustum = 0;
                    unsigned long blend_counts[4] = {};
                    unsigned long alpha_test_draws = 0;
                    for (const ps3render::LevelDraw& draw : level_mesh.draws)
                    {
                        const bool mapped_sector = draw.sector != ps3geom::kNoSectorVisual;
                        if (portal_cull_ready && mapped_sector)
                        {
                            if (draw.sector >= sector_visible.size() || !sector_visible[draw.sector])
                            {
                                ++culled_sector;
                                continue;
                            }
                            if (sector_has_scissor[draw.sector] && !sector_rects[draw.sector].valid)
                            {
                                ++culled_scissor;
                                continue;
                            }
                        }
                        if (portal_cull_ready && draw.sphere_radius > 0.0f &&
                            ps3geom::frustum_sphere_outside(view_frustum, draw.sphere_center,
                                draw.sphere_radius))
                        {
                            ++culled_frustum;
                            continue;
                        }
                        ps3render::LevelMaterial material;
                        if (draw.shader_id < shader_materials.size())
                            material = shader_materials[draw.shader_id];
                        ++blend_counts[static_cast<int>(material.blend)];
                        if (material.alpha_test)
                            ++alpha_test_draws;
                        if (material.blend == ps3render::LevelBlend::opaque)
                            opaque_draws.push_back(&draw);
                        else
                            transparent_draws.push_back(&draw);
                    }
                    auto distance_sq = [&eye](const ps3render::LevelDraw* draw) {
                        const float dx = draw->sphere_center[0] - eye[0];
                        const float dy = draw->sphere_center[1] - eye[1];
                        const float dz = draw->sphere_center[2] - eye[2];
                        return dx * dx + dy * dy + dz * dz;
                    };
                    std::stable_sort(transparent_draws.begin(), transparent_draws.end(),
                        [&distance_sq](const ps3render::LevelDraw* a, const ps3render::LevelDraw* b) {
                            return distance_sq(a) > distance_sq(b);
                        });
                    // Opaque draws are grouped by sector (so the portal scissor
                    // changes stay bounded) and ordered near-to-far inside each
                    // group, with the sector groups themselves nearest-first.
                    // Front-to-back submission lets early-z reject occluded
                    // fragments before the four-sampler fragment program runs.
                    if (portal_cull_ready && !opaque_draws.empty())
                    {
                        const u32 sentinel = static_cast<u32>(level.sectors.size());
                        auto sector_index = [&](const ps3render::LevelDraw* draw) -> u32 {
                            return draw->sector == ps3geom::kNoSectorVisual ||
                                draw->sector >= sentinel ? sentinel : draw->sector;
                        };
                        std::vector<float> sector_nearest(sentinel + 1, 1.0e30f);
                        for (const ps3render::LevelDraw* draw : opaque_draws)
                        {
                            const u32 index = sector_index(draw);
                            sector_nearest[index] = std::min(sector_nearest[index], distance_sq(draw));
                        }
                        std::vector<u32> sector_order(sentinel + 1);
                        for (u32 i = 0; i <= sentinel; ++i)
                            sector_order[i] = i;
                        std::stable_sort(sector_order.begin(), sector_order.end(),
                            [&sector_nearest](u32 a, u32 b) {
                                return sector_nearest[a] < sector_nearest[b];
                            });
                        std::vector<u32> sector_rank(sentinel + 1);
                        for (u32 rank = 0; rank <= sentinel; ++rank)
                            sector_rank[sector_order[rank]] = rank;
                        std::stable_sort(opaque_draws.begin(), opaque_draws.end(),
                            [&](const ps3render::LevelDraw* a, const ps3render::LevelDraw* b) {
                                const u32 ra = sector_rank[sector_index(a)];
                                const u32 rb = sector_rank[sector_index(b)];
                                if (ra != rb)
                                    return ra < rb;
                                return distance_sq(a) < distance_sq(b);
                            });
                    }
                    emit("[ps3] materials: %lu opaque, %lu alpha, %lu add, %lu multiply draws; "
                         "%lu alpha-tested; %lu transparent sorted back-to-front\n",
                        blend_counts[0], blend_counts[1], blend_counts[2], blend_counts[3],
                        alpha_test_draws, (unsigned long)transparent_draws.size());
                    emit("[ps3] culling: sector culled %lu, scissor culled %lu, frustum culled %lu; "
                         "submitting %lu opaque (front-to-back) + %lu transparent (back-to-front) "
                         "draws/frame\n",
                        culled_sector, culled_scissor, culled_frustum,
                        (unsigned long)opaque_draws.size(),
                        (unsigned long)transparent_draws.size());

                    struct VisibleTree
                    {
                        const ps3render::TreeDraw* tree = nullptr;
                        u32 index_offset = 0;
                        u32 index_count = 0;
                        bool has_lod = false;
                        u32 finest_index_offset = 0;
                        u32 finest_index_count = 0;
                    };
                    std::vector<VisibleTree> tree_draws;
                    unsigned long tree_sector_culled = 0;
                    unsigned long tree_ssa_culled = 0;
                    unsigned long tree_frustum_culled = 0;
                    unsigned long tree_lod_draws = 0;
                    unsigned long tree_lod_coarsest = 0;
                    unsigned long tree_lod_invalid = 0;
                    unsigned long long tree_triangles = 0;
                    unsigned long long tree_finest_triangles = 0;
                    if (tree_pipeline_ok && !tree_mesh.draws.empty())
                    {
                        const float ssa_screen = ps3geom::ssa_screen_size((float)stats.width,
                            (float)stats.height, 60.0f, kGeometryLod);
                        for (const ps3render::TreeDraw& tree : tree_mesh.draws)
                        {
                            if (portal_cull_ready && tree.sector != ps3geom::kNoSectorVisual)
                            {
                                if (tree.sector >= sector_visible.size() ||
                                    !sector_visible[tree.sector] ||
                                    (sector_has_scissor[tree.sector] &&
                                        !sector_rects[tree.sector].valid))
                                {
                                    ++tree_sector_culled;
                                    continue;
                                }
                            }
                            if (tree.sphere_radius > 0.0f &&
                                ps3geom::frustum_sphere_outside(view_frustum, tree.sphere_center,
                                    tree.sphere_radius))
                            {
                                ++tree_frustum_culled;
                                continue;
                            }
                            const float dx = tree.sphere_center[0] - eye[0];
                            const float dy = tree.sphere_center[1] - eye[1];
                            const float dz = tree.sphere_center[2] - eye[2];
                            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (ps3geom::visual_too_small(tree.sphere_radius, distance, ssa_screen, 3.5f))
                            {
                                ++tree_ssa_culled;
                                continue;
                            }
                            VisibleTree visible;
                            visible.tree = &tree;
                            visible.index_offset = tree.index_offset;
                            visible.index_count = tree.index_count;
                            if (tree.has_lod_windows && tree.swi_window_count > 0)
                            {
                                const float lod = ps3geom::visual_lod(tree.sphere_radius,
                                    distance, (float)stats.width, (float)stats.height, 60.0f,
                                    kGeometryLod);
                                const u32 pick = ps3geom::swi_window_for_lod(
                                    tree.swi_window_count, lod);
                                if (tree.swi_first_window + pick < tree_mesh.swi_windows.size())
                                {
                                    const ps3geom::SwiWindow& window =
                                        tree_mesh.swi_windows[tree.swi_first_window + pick];
                                    const u64 end = std::uint64_t(window.offset) +
                                        std::uint64_t(window.num_tris) * 3;
                                    if (end <= tree.index_count && window.num_tris > 0)
                                    {
                                        visible.index_offset = tree.index_offset +
                                            window.offset * 2;
                                        visible.index_count =
                                            static_cast<u32>(window.num_tris) * 3;
                                        ++tree_lod_draws;
                                        if (pick + 1 == tree.swi_window_count)
                                            ++tree_lod_coarsest;
                                    }
                                    else
                                        ++tree_lod_invalid;
                                }
                                else
                                    ++tree_lod_invalid;
                                const ps3geom::SwiWindow& finest =
                                    tree_mesh.swi_windows[tree.swi_first_window];
                                const u64 finest_end = std::uint64_t(finest.offset) +
                                    std::uint64_t(finest.num_tris) * 3;
                                if (finest.num_tris > 0 && finest_end <= tree.index_count)
                                {
                                    visible.has_lod = true;
                                    visible.finest_index_offset = tree.index_offset +
                                        finest.offset * 2;
                                    visible.finest_index_count =
                                        static_cast<u32>(finest.num_tris) * 3;
                                    tree_finest_triangles += finest.num_tris;
                                }
                            }
                            tree_draws.push_back(visible);
                            tree_triangles += visible.index_count / 3;
                        }
                        std::stable_sort(tree_draws.begin(), tree_draws.end(),
                            [](const VisibleTree& a, const VisibleTree& b) {
                                if (a.tree->sector != b.tree->sector)
                                    return a.tree->sector < b.tree->sector;
                                return a.tree->shader_id < b.tree->shader_id;
                            });
                        emit("[ps3] tree culling: %lu/%lu unbaked instances drawn (%llu tris; "
                             "LOD draws %lu, coarsest %lu, invalid %lu; finest preflight %llu "
                             "tris; sector culled %lu, SSA culled %lu, frustum culled %lu)\n",
                            (unsigned long)tree_draws.size(),
                            (unsigned long)tree_mesh.draws.size(), tree_triangles,
                            tree_lod_draws, tree_lod_coarsest, tree_lod_invalid,
                            tree_finest_triangles, tree_sector_culled, tree_ssa_culled,
                            tree_frustum_culled);
                    }

                    const float tree_light_position[3] = {
                        center[0], center[1] + 22.0f, center[2] };
                    const float tree_light_range = 180.0f;
                    const float tree_light_colour[3] = { 1.0f, 0.5f, 0.15f };
                    unsigned long tree_light_in_range = 0;
                    for (const VisibleTree& visible_tree : tree_draws)
                    {
                        const ps3render::TreeDraw& tree = *visible_tree.tree;
                        const float lx = tree.sphere_center[0] - tree_light_position[0];
                        const float ly = tree.sphere_center[1] - tree_light_position[1];
                        const float lz = tree.sphere_center[2] - tree_light_position[2];
                        const float light_distance = std::sqrt(lx * lx + ly * ly + lz * lz);
                        if (light_distance <= tree_light_range + tree.sphere_radius)
                            ++tree_light_in_range;
                    }
                    emit("[ps3] tree dynamic light: pos (%.1f %.1f %.1f), range %.0f m, "
                         "colour (%.2f %.2f %.2f); %lu visible unbaked instances in range "
                         "(baked trees stay static)\n",
                        tree_light_position[0], tree_light_position[1],
                        tree_light_position[2], tree_light_range, tree_light_colour[0],
                        tree_light_colour[1], tree_light_colour[2], tree_light_in_range);

                    const float level_ssa_screen = ps3geom::ssa_screen_size((float)stats.width,
                        (float)stats.height, 60.0f, kGeometryLod);
                    const Uint32 app_start = SDL_GetTicks();
                    unsigned long last_baked_draws = 0;
                    unsigned long last_baked_instances = 0;
                    unsigned long last_baked_sector_culled = 0;
                    unsigned long last_baked_ssa_culled = 0;
                    unsigned long last_baked_frustum_culled = 0;
                    unsigned long long last_baked_triangles = 0;
                    auto draw_bbox_distance = [&eye](const ps3render::LevelDraw& draw) -> float {
                        if (draw.bb_max[0] < draw.bb_min[0])
                        {
                            const float dx = draw.sphere_center[0] - eye[0];
                            const float dy = draw.sphere_center[1] - eye[1];
                            const float dz = draw.sphere_center[2] - eye[2];
                            const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                            return std::max(0.0f, distance - draw.sphere_radius);
                        }
                        float distance_sq = 0.0f;
                        for (int axis = 0; axis < 3; ++axis)
                        {
                            float delta = 0.0f;
                            if (eye[axis] < draw.bb_min[axis])
                                delta = draw.bb_min[axis] - eye[axis];
                            else if (eye[axis] > draw.bb_max[axis])
                                delta = eye[axis] - draw.bb_max[axis];
                            distance_sq += delta * delta;
                        }
                        return std::sqrt(distance_sq);
                    };
                    auto render_frame = [&](bool force_detail, unsigned long& submitted_out,
                        unsigned long& scissor_out, unsigned long& detail_out,
                        unsigned long long& triangles_out, unsigned long& lod_draws_out,
                        unsigned long& lod_invalid_out, unsigned long& range_ssa_out,
                        unsigned long& range_frustum_out, unsigned long& tree_detail_out,
                        unsigned long& tree_wind_out) {
                        sysUtilCheckCallback();
                        ps3RsxSetClearColor(kClearColour);
                        GEnv.Render->Begin();
                        GEnv.Render->Clear();
                        if (sky_ready)
                        {
                            sky_pipeline.begin_frame(stats.width, stats.height);
                            if (sky_blend_ready)
                                sky_pipeline.draw_blended(sky_cube, sky_cube_b, sky_forward,
                                    sky_right, sky_up, sky_colour, sky_rotation_rad,
                                    weather_blend);
                            else
                                sky_pipeline.draw(sky_cube, sky_forward, sky_right, sky_up,
                                    sky_colour, sky_rotation_rad);
                            if (clouds_ready)
                            {
                                const float clouds_time =
                                    static_cast<float>(SDL_GetTicks() - app_start) * 0.001f;
                                // The engine dome scale (10, 0.4, 10) puts the
                                // top 0.4 m above the eye, inside this test's
                                // 5 m near plane; scale it 20x (top 8 m) so the
                                // whole visible dome survives near clipping.
                                if (clouds_blend_ready)
                                    cloud_pipeline.draw_blended(clouds_tex, clouds_tex_b, eye,
                                        view_projection.m, weather.clouds_colour,
                                        clouds_rotation_rad, clouds_time, 20.0f,
                                        weather_blend);
                                else
                                    cloud_pipeline.draw(clouds_tex, eye, view_projection.m,
                                        weather.clouds_colour, clouds_rotation_rad, clouds_time,
                                        20.0f);
                            }
                        }
                        unsigned long tree_detail_draws = 0;
                        unsigned long tree_wind_draws = 0;
                        unsigned long baked_draws = 0;
                        unsigned long baked_instances_drawn = 0;
                        unsigned long baked_sector_culled = 0;
                        unsigned long baked_ssa_culled = 0;
                        unsigned long baked_frustum_culled = 0;
                        unsigned long long baked_triangles = 0;
                        if (tree_pipeline_ok && (!tree_draws.empty() ||
                                !tree_mesh.baked_groups.empty()))
                        {
                            tree_pipeline.begin_frame(stats.width, stats.height);
                            tree_pipeline.set_view_projection(view_projection.m);
                            tree_pipeline.set_environment(weather.ambient, weather.hemi, weather.sun,
                                weather_sun_dir);
                            tree_pipeline.set_dynamic_light(tree_light_position, tree_light_range,
                                tree_light_colour);
                            tree_pipeline.set_fog(fog_plane, fog_colour);
                            const float pi = 3.14159265f;
                            const float time_seconds =
                                static_cast<float>(SDL_GetTicks() - app_start) * 0.001f;
                            const float rot = weather.tree_rotation != 0.0f ?
                                weather.tree_rotation : 1.0f;
                            const float tm_rot = 2.0f * pi * time_seconds / rot;
                            const float wind[4] = { std::sin(tm_rot) * weather.tree_amplitude, 0.0f,
                                std::cos(tm_rot) * weather.tree_amplitude, 0.0f };
                            const float wave[4] = { weather.tree_wave[0] / (2.0f * pi),
                                weather.tree_wave[1] / (2.0f * pi),
                                weather.tree_wave[2] / (2.0f * pi),
                                time_seconds * weather.tree_speed / (2.0f * pi) };
                            const float consts[4] = { 1.0f / 2048.0f, 1.0f / 2048.0f, 0.0f, 0.0f };
                            tree_pipeline.set_wind(wave, wind, consts);
                            if (!tree_draws.empty())
                            {
                                u32 tree_sector = 0xffffffffu;
                                u32 bound_tree_shader = 0xffffffffu;
                                bool bound_tree_detail = tree_pipeline.detail_program_active();
                                bool bound_tree_wind = tree_pipeline.wind_program_active();
                                bool have_tree_shader = false;
                                for (const VisibleTree& visible_tree : tree_draws)
                                {
                                    const ps3render::TreeDraw* tree = visible_tree.tree;
                                    if (portal_cull_ready && tree->sector != tree_sector)
                                    {
                                        if (tree->sector != ps3geom::kNoSectorVisual &&
                                            tree->sector < sector_rects.size() &&
                                            sector_rects[tree->sector].valid)
                                        {
                                            const SectorPixelRect& rect = sector_rects[tree->sector];
                                            tree_pipeline.set_scissor(rect.x, rect.y, rect.width,
                                                rect.height);
                                        }
                                        else
                                        {
                                            tree_pipeline.set_scissor(0, 0, stats.width,
                                                stats.height);
                                        }
                                        tree_sector = tree->sector;
                                    }
                                    const bool has_detail = tree->shader_id < shader_has_detail.size() &&
                                        shader_has_detail[tree->shader_id];
                                    bool use_detail = has_detail;
                                    if (use_detail && !force_detail)
                                    {
                                        const float dx = tree->sphere_center[0] - eye[0];
                                        const float dy = tree->sphere_center[1] - eye[1];
                                        const float dz = tree->sphere_center[2] - eye[2];
                                        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                                        const float near_distance =
                                            std::max(0.0f, distance - tree->sphere_radius);
                                        use_detail = near_distance <= detail_range;
                                    }
                                    bool use_wind = force_detail;
                                    if (!use_wind)
                                    {
                                        const float dx = tree->sphere_center[0] - eye[0];
                                        const float dy = tree->sphere_center[1] - eye[1];
                                        const float dz = tree->sphere_center[2] - eye[2];
                                        const float distance = std::max(1.0f,
                                            std::sqrt(dx * dx + dy * dy + dz * dz));
                                        const float max_disp = weather.tree_amplitude * 2.0f *
                                            (2.0f * tree->sphere_radius) / 2048.0f;
                                        const float pixels = max_disp * (float)stats.height /
                                            (2.0f * distance *
                                                std::tan(30.0f * pi / 180.0f));
                                        use_wind = pixels >= 0.5f;
                                    }
                                    if (use_detail)
                                        ++tree_detail_draws;
                                    if (use_wind)
                                        ++tree_wind_draws;
                                    const bool program_changed =
                                        use_detail != bound_tree_detail ||
                                        use_wind != bound_tree_wind;
                                    if (program_changed)
                                    {
                                        tree_pipeline.use_programs(use_detail, use_wind);
                                        bound_tree_detail = use_detail;
                                        bound_tree_wind = use_wind;
                                    }
                                    if (!have_tree_shader || tree->shader_id != bound_tree_shader ||
                                        program_changed)
                                    {
                                        const float detail_scale = has_detail ?
                                            shader_detail_scale[tree->shader_id] : 1.0f;
                                        const float detail_params[4] = {
                                            detail_scale, detail_scale, has_detail ? 1.0f : 0.0f,
                                            detail_inv_range,
                                        };
                                        tree_pipeline.set_detail(eye_position, detail_params);
                                        bound_tree_shader = tree->shader_id;
                                        have_tree_shader = true;
                                    }
                                    ps3render::Texture2D diffuse;
                                    ps3render::Texture2D detail;
                                    if (tree->shader_id < shader_textures.size())
                                    {
                                        diffuse = shader_textures[tree->shader_id].diffuse;
                                        detail = shader_textures[tree->shader_id].detail;
                                    }
                                    if (diffuse.width == 0)
                                        diffuse = neutral_texture;
                                    if (detail.width == 0)
                                        detail = neutral_texture;
                                    const bool force_finest =
                                        force_detail && visible_tree.has_lod;
                                    tree_pipeline.draw(*tree, diffuse, detail,
                                        force_finest ? visible_tree.finest_index_offset :
                                            visible_tree.index_offset,
                                        force_finest ? visible_tree.finest_index_count :
                                            visible_tree.index_count);
                                }
                                if (portal_cull_ready && tree_sector != 0xffffffffu)
                                    tree_pipeline.set_scissor(0, 0, stats.width, stats.height);
                            }
                            if (!tree_mesh.baked_groups.empty())
                            {
                                tree_pipeline.begin_baked_pass();
                                u32 baked_sector = 0xffffffffu;
                                for (const ps3render::BakedTreeGroup& group :
                                    tree_mesh.baked_groups)
                                {
                                    if (portal_cull_ready && group.sector != baked_sector)
                                    {
                                        if (group.sector != ps3geom::kNoSectorVisual &&
                                            group.sector < sector_rects.size() &&
                                            sector_rects[group.sector].valid)
                                        {
                                            const SectorPixelRect& rect =
                                                sector_rects[group.sector];
                                            tree_pipeline.set_scissor(rect.x, rect.y, rect.width,
                                                rect.height);
                                        }
                                        else
                                        {
                                            tree_pipeline.set_scissor(0, 0, stats.width,
                                                stats.height);
                                        }
                                        baked_sector = group.sector;
                                    }
                                    if (portal_cull_ready &&
                                        group.sector != ps3geom::kNoSectorVisual)
                                    {
                                        if (group.sector >= sector_visible.size() ||
                                            !sector_visible[group.sector] ||
                                            (sector_has_scissor[group.sector] &&
                                                !sector_rects[group.sector].valid))
                                        {
                                            baked_sector_culled +=
                                                (unsigned long)group.instances.size();
                                            continue;
                                        }
                                    }
                                    const bool has_detail =
                                        group.shader_id < shader_has_detail.size() &&
                                        shader_has_detail[group.shader_id];
                                    const float detail_scale =
                                        group.shader_id < shader_detail_scale.size() ?
                                        shader_detail_scale[group.shader_id] : 1.0f;
                                    const float detail_params[4] = {
                                        detail_scale, detail_scale,
                                        has_detail ? 1.0f : 0.0f, detail_inv_range,
                                    };
                                    tree_pipeline.set_detail(eye_position, detail_params);
                                    ps3render::Texture2D diffuse;
                                    ps3render::Texture2D detail;
                                    if (group.shader_id < shader_textures.size())
                                    {
                                        diffuse = shader_textures[group.shader_id].diffuse;
                                        detail = shader_textures[group.shader_id].detail;
                                    }
                                    if (diffuse.width == 0)
                                        diffuse = neutral_texture;
                                    if (detail.width == 0)
                                        detail = neutral_texture;
                                    bool in_run = false;
                                    bool run_detail = false;
                                    u32 run_vertex_offset = 0;
                                    u32 run_index_offset = 0;
                                    u32 run_index_count = 0;
                                    const auto flush_run = [&]() {
                                        if (!in_run)
                                            return;
                                        tree_pipeline.draw_baked_run(run_vertex_offset,
                                            run_index_offset, run_index_count, diffuse, detail,
                                            run_detail, group.alpha_test);
                                        ++baked_draws;
                                        in_run = false;
                                        run_index_count = 0;
                                    };
                                    for (const ps3render::BakedTreeInstance& instance :
                                        group.instances)
                                    {
                                        if (instance.sphere_radius > 0.0f &&
                                            ps3geom::frustum_sphere_outside(view_frustum,
                                                instance.sphere_center, instance.sphere_radius))
                                        {
                                            ++baked_frustum_culled;
                                            flush_run();
                                            continue;
                                        }
                                        const float dx = instance.sphere_center[0] - eye[0];
                                        const float dy = instance.sphere_center[1] - eye[1];
                                        const float dz = instance.sphere_center[2] - eye[2];
                                        const float distance = std::sqrt(dx * dx + dy * dy +
                                            dz * dz);
                                        if (ps3geom::visual_too_small(instance.sphere_radius,
                                                distance, level_ssa_screen, 3.5f))
                                        {
                                            ++baked_ssa_culled;
                                            flush_run();
                                            continue;
                                        }
                                        bool use_detail = has_detail;
                                        if (use_detail && !force_detail)
                                        {
                                            const float near_distance = std::max(0.0f,
                                                distance - instance.sphere_radius);
                                            use_detail = near_distance <= detail_range;
                                        }
                                        if (use_detail)
                                            ++tree_detail_draws;
                                        ++baked_instances_drawn;
                                        baked_triangles += instance.index_count / 3;
                                        if (in_run &&
                                            (instance.vertex_offset != run_vertex_offset ||
                                                instance.index_offset != run_index_offset +
                                                    run_index_count ||
                                                use_detail != run_detail))
                                            flush_run();
                                        if (!in_run)
                                        {
                                            in_run = true;
                                            run_vertex_offset = instance.vertex_offset;
                                            run_index_offset = instance.index_offset;
                                            run_index_count = instance.index_count;
                                            run_detail = use_detail;
                                        }
                                        else
                                            run_index_count += instance.index_count;
                                    }
                                    flush_run();
                                }
                                if (portal_cull_ready && baked_sector != 0xffffffffu)
                                    tree_pipeline.set_scissor(0, 0, stats.width, stats.height);
                            }
                        }
                        last_baked_draws = baked_draws;
                        last_baked_instances = baked_instances_drawn;
                        last_baked_sector_culled = baked_sector_culled;
                        last_baked_ssa_culled = baked_ssa_culled;
                        last_baked_frustum_culled = baked_frustum_culled;
                        last_baked_triangles = baked_triangles;
                        pipeline.begin_frame(stats.width, stats.height);
                        pipeline.set_mvp(view_projection.m);
                        pipeline.set_fog(fog_plane, fog_colour);
                        pipeline.set_alpha_test(0.0f);
                        u32 bound_shader = 0xffffffffu;
                        bool bound_shader_detail = pipeline.detail_program_active();
                        bool bound_program_detail = pipeline.detail_program_active();
                        bool have_bound_shader = false;
                        u32 current_sector = 0xffffffffu;
                        ps3render::LevelBlend current_blend = ps3render::LevelBlend::opaque;
                        bool current_depth_write = true;
                        bool current_alpha_test = false;
                        bool current_fog = true;
                        unsigned long submitted = 0;
                        unsigned long scissor_changes = 0;
                        unsigned long detail_draws = 0;
                        unsigned long lod_draws = 0;
                        unsigned long lod_invalid = 0;
                        unsigned long range_ssa_culled = 0;
                        unsigned long range_frustum_culled = 0;
                        unsigned long long triangles = 0;
                        auto draw_pass = [&](const std::vector<const ps3render::LevelDraw*>& list) {
                            for (const ps3render::LevelDraw* ptr : list)
                            {
                                const ps3render::LevelDraw& draw = *ptr;
                                const bool mapped_sector = draw.sector != ps3geom::kNoSectorVisual;
                                if (portal_cull_ready && draw.sector != current_sector)
                                {
                                    if (mapped_sector && sector_rects[draw.sector].valid)
                                    {
                                        const SectorPixelRect& rect = sector_rects[draw.sector];
                                        pipeline.set_scissor(rect.x, rect.y, rect.width, rect.height);
                                    }
                                    else
                                    {
                                        pipeline.set_scissor(0, 0, stats.width, stats.height);
                                    }
                                    current_sector = draw.sector;
                                    ++scissor_changes;
                                }
                                ps3render::LevelMaterial material;
                                if (draw.shader_id < shader_materials.size())
                                    material = shader_materials[draw.shader_id];
                                if (material.blend != current_blend)
                                {
                                    pipeline.set_blend_mode(material.blend);
                                    current_blend = material.blend;
                                }
                                const bool depth_write = material.blend == ps3render::LevelBlend::opaque;
                                if (depth_write != current_depth_write)
                                {
                                    pipeline.set_depth_write(depth_write);
                                    current_depth_write = depth_write;
                                }
                                if (material.alpha_test != current_alpha_test)
                                {
                                    pipeline.set_alpha_test(material.alpha_test ? kAlphaTestRef : 0.0f);
                                    current_alpha_test = material.alpha_test;
                                }
                                if (material.fog != current_fog)
                                {
                                    if (material.fog)
                                    {
                                        pipeline.set_fog(fog_plane, fog_colour);
                                    }
                                    else
                                    {
                                        const float no_fog[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
                                        pipeline.set_fog(no_fog, fog_colour);
                                    }
                                    current_fog = material.fog;
                                }
                                const bool has_detail = draw.shader_id < shader_has_detail.size() &&
                                    shader_has_detail[draw.shader_id];
                                const bool use_detail = has_detail &&
                                    (force_detail || draw_bbox_distance(draw) <= detail_range);
                                if (use_detail)
                                    ++detail_draws;
                                if (use_detail != bound_program_detail)
                                {
                                    pipeline.use_detail_program(use_detail);
                                    bound_program_detail = use_detail;
                                }
                                if (!have_bound_shader || draw.shader_id != bound_shader ||
                                    use_detail != bound_shader_detail)
                                {
                                    ShaderTextures textures;
                                    if (draw.shader_id < shader_textures.size())
                                        textures = shader_textures[draw.shader_id];
                                    if (textures.diffuse.width == 0)
                                        textures.diffuse = neutral_texture;
                                    if (textures.sun.width == 0)
                                        textures.sun = neutral_texture;
                                    if (textures.hemi.width == 0)
                                        textures.hemi = neutral_texture;
                                    if (textures.detail.width == 0)
                                        textures.detail = neutral_texture;
                                    pipeline.bind_textures(textures.diffuse, textures.sun, textures.hemi,
                                        textures.detail);
                                    const float detail_scale = has_detail ?
                                        shader_detail_scale[draw.shader_id] : 1.0f;
                                    const float detail_params[4] = {
                                        detail_scale, detail_scale, has_detail ? 1.0f : 0.0f,
                                        detail_inv_range,
                                    };
                                    pipeline.set_detail(eye_position, detail_params);
                                    bound_shader = draw.shader_id;
                                    bound_shader_detail = use_detail;
                                    have_bound_shader = true;
                                }
                                if (draw.range_count != 0 &&
                                    draw.first_range + draw.range_count <= level_mesh.ranges.size())
                                {
                                    u32 run_start = 0;
                                    u32 run_end = 0;
                                    bool have_run = false;
                                    auto flush_run = [&]() {
                                        if (!have_run)
                                            return;
                                        ps3render::BasicMesh run_mesh;
                                        run_mesh.vertex_offset = draw.vertex_offset;
                                        run_mesh.vertex_count = draw.vertex_count;
                                        run_mesh.vertex_stride = draw.vertex_stride;
                                        run_mesh.index_offset = draw.index_offset + run_start * 2;
                                        run_mesh.index_count = run_end - run_start;
                                        pipeline.draw(run_mesh);
                                        ++submitted;
                                        triangles += (run_end - run_start) / 3;
                                        have_run = false;
                                    };
                                    for (u32 r = 0; r < draw.range_count; ++r)
                                    {
                                        const ps3render::LevelRange& range =
                                            level_mesh.ranges[draw.first_range + r];
                                        if (range.dst_index + range.index_count > draw.index_count)
                                            continue;
                                        const float dx = range.sphere_center[0] - eye[0];
                                        const float dy = range.sphere_center[1] - eye[1];
                                        const float dz = range.sphere_center[2] - eye[2];
                                        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                                        if (ps3geom::visual_too_small(range.sphere_radius, distance,
                                                level_ssa_screen, 3.5f))
                                        {
                                            ++range_ssa_culled;
                                            flush_run();
                                            continue;
                                        }
                                        if (range.sphere_radius > 0.0f &&
                                            ps3geom::frustum_sphere_outside(view_frustum,
                                                range.sphere_center, range.sphere_radius))
                                        {
                                            ++range_frustum_culled;
                                            flush_run();
                                            continue;
                                        }
                                        if (have_run && range.dst_index != run_end)
                                            flush_run();
                                        if (!have_run)
                                        {
                                            run_start = range.dst_index;
                                            have_run = true;
                                        }
                                        run_end = range.dst_index + range.index_count;
                                    }
                                    flush_run();
                                    continue;
                                }
                                u32 index_offset = draw.index_offset;
                                u32 index_count = draw.index_count;
                                if (draw.has_lod_windows && draw.swi_window_count > 0)
                                {
                                    const float dx = draw.sphere_center[0] - eye[0];
                                    const float dy = draw.sphere_center[1] - eye[1];
                                    const float dz = draw.sphere_center[2] - eye[2];
                                    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                                    const float lod = ps3geom::visual_lod(draw.sphere_radius, distance,
                                        (float)stats.width, (float)stats.height, 60.0f, kGeometryLod);
                                    const u32 pick = ps3geom::swi_window_for_lod(draw.swi_window_count, lod);
                                    if (draw.swi_first_window + pick < level_mesh.swi_windows.size())
                                    {
                                        const ps3geom::SwiWindow& window =
                                            level_mesh.swi_windows[draw.swi_first_window + pick];
                                        const u64 end = std::uint64_t(window.offset) +
                                            std::uint64_t(window.num_tris) * 3;
                                        if (end <= draw.index_count && window.num_tris > 0)
                                        {
                                            index_offset = draw.index_offset + window.offset * 2;
                                            index_count = static_cast<u32>(window.num_tris) * 3;
                                            ++lod_draws;
                                        }
                                        else
                                        {
                                            ++lod_invalid;
                                        }
                                    }
                                    else
                                    {
                                        ++lod_invalid;
                                    }
                                }
                                ps3render::BasicMesh mesh;
                                mesh.vertex_offset = draw.vertex_offset;
                                mesh.vertex_count = draw.vertex_count;
                                mesh.vertex_stride = draw.vertex_stride;
                                mesh.index_offset = index_offset;
                                mesh.index_count = index_count;
                                pipeline.draw(mesh);
                                ++submitted;
                                triangles += index_count / 3;
                            }
                        };
                        draw_pass(opaque_draws);
                        draw_pass(transparent_draws);
                        if (portal_cull_ready && current_sector != 0xffffffffu)
                            pipeline.set_scissor(0, 0, stats.width, stats.height);
                        GEnv.Render->End();
                        submitted_out = submitted;
                        scissor_out = scissor_changes;
                        detail_out = detail_draws;
                        triangles_out = triangles;
                        lod_draws_out = lod_draws;
                        lod_invalid_out = lod_invalid;
                        range_ssa_out = range_ssa_culled;
                        range_frustum_out = range_frustum_culled;
                        tree_detail_out = tree_detail_draws;
                        tree_wind_out = tree_wind_draws;
                    };

                    const Uint32 start = SDL_GetTicks();
                    u32 frames = 0;
                    unsigned long last_submitted = 0;
                    unsigned long last_scissor_changes = 0;
                    unsigned long last_detail_draws = 0;
                    unsigned long last_lod_draws = 0;
                    unsigned long last_lod_invalid = 0;
                    unsigned long last_range_ssa = 0;
                    unsigned long last_range_frustum = 0;
                    unsigned long last_tree_detail = 0;
                    unsigned long last_tree_wind = 0;
                    unsigned long long last_triangles = 0;
                    for (u32 frame = 0; frame < kFrameCount && g_running; ++frame)
                    {
                        render_frame(false, last_submitted, last_scissor_changes,
                            last_detail_draws, last_triangles, last_lod_draws,
                            last_lod_invalid, last_range_ssa, last_range_frustum,
                            last_tree_detail, last_tree_wind);
#ifdef XRAY_PS3_SCREENSHOTS
                        maybe_take_screenshots(frames,
                            (SDL_GetTicks() - app_start) * 0.001);
#endif
                        ++frames;
                    }
                    const Uint32 elapsed = SDL_GetTicks() - start;
                    emit("[ps3] draw loop: %u frames in %u ms (%.1f fps), %lu/%lu draws/frame "
                         "(%llu tris, MT2 LOD draws %lu, invalid %lu, MT0 ranges culled SSA %lu "
                         "frustum %lu, detail draws %lu, tree detail draws %lu, tree wind draws %lu, "
                         "scissor changes %lu)\n",
                        frames, elapsed,
                        elapsed > 0 ? 1000.0 * (double)frames / (double)elapsed : 0.0,
                        last_submitted, (unsigned long)level_mesh.draws.size(),
                        last_triangles, last_lod_draws, last_lod_invalid,
                        last_range_ssa, last_range_frustum,
                        last_detail_draws, last_tree_detail, last_tree_wind,
                        last_scissor_changes);
                    ok = ok && (frames == kFrameCount || !g_running);
                    if (!tree_mesh.baked_groups.empty())
                        emit("[ps3] tree bake draw: %lu draws/frame from %lu/%lu instances "
                             "(%llu tris; sector culled %lu, SSA culled %lu, frustum culled %lu)\n",
                            last_baked_draws, last_baked_instances,
                            (unsigned long)tree_mesh.baked_instances,
                            last_baked_triangles, last_baked_sector_culled,
                            last_baked_ssa_culled, last_baked_frustum_culled);

                    unsigned long preflight_submitted = 0;
                    unsigned long preflight_scissor = 0;
                    unsigned long preflight_detail = 0;
                    unsigned long preflight_lod_draws = 0;
                    unsigned long preflight_lod_invalid = 0;
                    unsigned long preflight_range_ssa = 0;
                    unsigned long preflight_range_frustum = 0;
                    unsigned long preflight_tree_detail = 0;
                    unsigned long preflight_tree_wind = 0;
                    unsigned long long preflight_triangles = 0;
                    render_frame(true, preflight_submitted, preflight_scissor, preflight_detail,
                        preflight_triangles, preflight_lod_draws, preflight_lod_invalid,
                        preflight_range_ssa, preflight_range_frustum, preflight_tree_detail,
                        preflight_tree_wind);
#ifdef XRAY_PS3_SCREENSHOTS
                    maybe_take_screenshots(frames, (SDL_GetTicks() - app_start) * 0.001);
#endif
                    emit("[ps3] detail preflight: %lu/%lu draws through the 4-sampler detail program "
                         "(%llu tris, MT2 LOD draws %lu, MT0 ranges culled SSA %lu frustum %lu), "
                         "tree detail draws %lu, tree wind draws %lu\n",
                        preflight_detail, preflight_submitted, preflight_triangles,
                        preflight_lod_draws, preflight_range_ssa, preflight_range_frustum,
                        preflight_tree_detail, preflight_tree_wind);

                    const bool idle_ok = ps3RsxWaitIdle();
                    emit("[ps3] wait idle: %s\n", idle_ok ? "ok" : "failed");
                    ok = ok && idle_ok;
                    if (idle_ok)
                    {
                        const u32 cols = 16;
                        const u32 rows = 9;
                        unsigned long sampled = 0;
                        unsigned long non_clear = 0;
                        unsigned long non_black = 0;
                        for (u32 row = 0; row < rows; ++row)
                        {
                            const u32 y = (stats.height * (2 * row + 1)) / (2 * rows);
                            for (u32 col = 0; col < cols; ++col)
                            {
                                const u32 x = (stats.width * (2 * col + 1)) / (2 * cols);
                                u32 pixel = 0;
                                if (!ps3RsxReadPixel(x, y, pixel))
                                    continue;
                                ++sampled;
                                if (!colour_is_clear(pixel, kClearColour))
                                    ++non_clear;
                                if ((pixel & 0x00ffffffu) != 0)
                                    ++non_black;
                            }
                        }
                        emit("[ps3] readback: %lu/%lu sampled pixels differ from clear, %lu non-black\n",
                            non_clear, sampled, non_black);
                        const bool readback_ok = sampled >= (cols * rows) / 2 && non_clear >= 16;
                        emit("[ps3] render check: %s\n", readback_ok ? "ok" : "FAILED");
                        ok = ok && readback_ok;
                    }
                }
                else
                {
                    emit("[ps3] render skipped: ready=%d level=%d textures=%d draws=%lu\n",
                        stats.ready ? 1 : 0, level_ok ? 1 : 0, textures_ok ? 1 : 0,
                        (unsigned long)level_mesh.draws.size());
                }

                GEnv.Render->OnDeviceDestroy(false);
                SDL_DestroyWindow(window);
            }
        }
    }

    SDL_Quit();
    Core._destroy();
    if (GEnv.Render != nullptr)
    {
        GEnv.Render->Destroy();
        Ps3RsxStats final_stats = {};
        ps3RsxGetStats(final_stats);
        emit("[ps3] Render::Destroy -> ready=%d\n", final_stats.ready ? 1 : 0);
        ok = ok && !final_stats.ready;
    }
    if (module != nullptr)
    {
        module->ClearEnv();
        emit("[ps3] ClearEnv: Render=%p Factory=%p\n", (void*)GEnv.Render, (void*)GEnv.RenderFactory);
        ok = ok && GEnv.Render == nullptr && GEnv.RenderFactory == nullptr;
    }

    emit("[ps3] rsx level test finished: %s\n", ok ? "PASS" : "FAILED");
    if (g_log)
        std::fclose(g_log);
    return ok ? 0 : 1;
}
