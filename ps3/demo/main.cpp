/*
 * Milestone 6 demo (branch ps3-demo): textured l01_escape geometry on RSX.
 *
 * The level format and texture work is finished on master (ps3/geom, ps3/tex,
 * docs/ps3/STATUS.md), so this program only does the presentation:
 *
 *   1. video + RSX context + two frame buffers + a depth buffer,
 *   2. xrCore brings up the locator, which finds the game's .db archives,
 *   3. `level` (4 MB) is read whole and parsed for the visual -> container and
 *      shader references, `level.geom` (57 MB) is streamed and its 19 vertex
 *      buffers are converted to the demo's float layout (position + diffuse UV,
 *      20 bytes) and its 10 index buffers copied into RSX memory,
 *   4. the level's own diffuse textures (DXT1/3/5, straight from the archive
 *      bytes, byte order fixed up for the RSX) are uploaded with their level-0
 *      mip only,
 *   5. every MT0/MT2 leaf visual is drawn as one indexed draw: the vertex
 *      attribute offset is (vb_offset + v_base * stride) and the index range is
 *      [i_base, i_base + i_count), which is exactly how the indices are
 *      relative to v_base (proved by tools/level-verify.cpp), with the texture
 *      its shader entry names,
 *   6. the camera orbits the level's own bounding box and the program exits
 *      after kDemoSeconds.
 *
 * Deliberately not done yet (each is a later step, see docs/ps3/DEMO.md):
 *   - trees (MT7/MT11): model space + per-instance transforms,
 *   - lighting, lightmaps, mip chains, sky, culling (both faces are drawn),
 *   - per-visual culling: all 3,272 draws are issued every frame.
 *
 * Memory budget (720p), measured against the meter in the log:
 *   2 x 3.5 MiB colour + 3.5 MiB depth      = 10.5 MiB RSX
 *   geometry: 23.3 MiB float vertices + 18.4 MiB indices = 41.7 MiB RSX
 *   textures: ~18 MiB - the 255 base textures at level 0. The level's 26 MiB of
 *     lightmaps and 11 MiB of mip chains are not uploaded yet (DEMO.md 2b).
 *   1 MiB command buffer + 8 MiB host       = 9 MiB main
 *   level (4 MB) + 8 MiB stream window + 4 MiB texture staging
 *     + 2 MiB geometry staging + 1.31 MiB float vertices = 19.3 MiB main
 *
 * Output goes to stdout and /dev_hdd0/tmp/ps3_demo.log.
 */
#include <ppu-types.h>

#include <rsx/rsx.h>
#include <sys/process.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <malloc.h>
#include <unistd.h>

#include "Common/Platform.hpp"

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "ps3_memory_info.h"
#include "stream_reader.h"

#include "level_format.h"
#include "level_textures.h"
#include "endian_swap.h"
#include "vertex_repack.h"
#include "dds.h"
#include "rsx_texture.h"

/* raw2h output: RSX microcode, compiled from ps3/demo/shaders/demo.{vcg,fcg}.
 * The generated headers have no extern "C", so the arrays are declared here. */
extern "C"
{
    extern const std::uint8_t demo_vpo[];
    extern const std::uint8_t demo_fpo[];
}

SYS_PROCESS_PARAM(1000, 0x40000)

namespace
{
constexpr u32 kLabelIndex = 255;
constexpr u32 kCommandBufferSize = 1u * 1024 * 1024;
constexpr u32 kHostBufferSize = 8u * 1024 * 1024;
constexpr u32 kFrameBufferCount = 2;
constexpr u32 kClearColourDepth = 0xffffff00;
constexpr u32 kClearColour = 0x00101820;
constexpr u32 kDemoSeconds = 60;
/* The demo's own vertex layout (ps3/geom/vertex_repack.h): position float3 at
 * byte 0, diffuse UV float2 at byte 12. level.geom's native 32-byte vertex
 * cannot be bound: PSL1GHT exposes only F32 and U8 vertex fetch types, and the
 * texcoord is s16 with the UV fraction inside two D3DCOLOR elements. */
/* PS3-DEMO: 2a - the native 32-byte vertex is repacked, see the comment above. */
constexpr u32 kVertexStride = ps3geom::kFloatVertexStride;

/* Largest level-0 texture in the game is 2048x2048 DXT5 = 4 MiB; the staging
 * buffer the payload is converted in has to hold one of them. */
constexpr u32 kTextureStagingBytes = 4u * 1024 * 1024;

/* MT_NORMAL and MT_PROGRESSIVE: the two types whose vertices are baked world
 * space (docs/ps3/STATUS.md, step 5). */
constexpr std::uint8_t kDrawableTypes[] = {0, 2};
constexpr u32 kDrawableGroupCount = sizeof(kDrawableTypes) / sizeof(kDrawableTypes[0]);

/* PS3-DEMO: bring-up aids, see docs/ps3/DEMO.md entries 7, 8 and 9. The marker
 * and the DXT check quads each get their own fragment-constant buffer: the GPU
 * may still be reading a buffer that was written for an earlier draw in the same
 * frame, so no two draws that set different constants share one. */
constexpr u32 kMarkerConstant = kDrawableGroupCount;
constexpr u32 kCheckConstant = kDrawableGroupCount + 1;
constexpr u32 kFragmentConstantCount = kDrawableGroupCount + 2;
constexpr u32 kMarkerIndexCount = 3;
constexpr u32 kMarkerVertexCount = 3;
/* The frame whose readback is reported (0 = none). The first frames are
 * displayed but the readback costs ~100 ms, so it happens once. */
constexpr u32 kReadbackFrame = 30;
/* The frame the marker block is created on (0 = never). Deliberately after the
 * readback: the marker is an aid, and it must not be able to hide the level's
 * first drawn frames - it writes into RSX memory, which is the one thing in
 * this program that has killed the console. */
constexpr u32 kMarkerFrame = 120;

const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_demo.log",
    "/dev_usb000/ps3_demo.log",
    "/dev_usb001/ps3_demo.log",
    "ps3_demo.log",
};

const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
/* PS3-DEMO: 3 - the level name is hardcoded. */
const char* const kLevelDirName = "l01_escape";

gcmContextData* g_context = nullptr;

u32 g_display_width = 0;
u32 g_display_height = 0;
u32 g_color_pitch = 0;
u32 g_color_offset[kFrameBufferCount] = {};
/* PPU mapping of the colour buffers, for the one-shot frame readback. */
void* g_color_buffer[kFrameBufferCount] = {};
u32 g_depth_pitch = 0;
u32 g_depth_offset = 0;

u32 g_current_frame_buffer = 0;
bool g_first_flip = true;
u32 g_label_value = 1;

bool g_running = true;
std::FILE* g_log = nullptr;

/* --- logging ------------------------------------------------------------ */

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

/* PS3-DEMO: bring-up trace. Every line is flushed, so after a hard crash the
 * last line of the log names the call that was entered. The trace prints
 * *before* a step, never after it, so a step that faulted is never credited.
 * The timestamp is the SDL tick count, which is what the fps lines use too. */
void trace(const char* step)
{
    emit("[ps3] >> %lu ms: %s\n", (unsigned long)SDL_GetTicks(), step);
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
    emit("[ps3] user memory (%s): total %lu MiB, available %lu MiB, used %lu MiB\n", when,
        static_cast<unsigned long>(total / mib), static_cast<unsigned long>(available / mib),
        static_cast<unsigned long>((total - available) / mib));
}

/* --- RSX helpers, following the PSL1GHT sample -------------------------- */

void wait_finish()
{
    rsxSetWriteBackendLabel(g_context, kLabelIndex, g_label_value);
    rsxFlushBuffer(g_context);

    while (*(vu32*)gcmGetLabelAddress(kLabelIndex) != g_label_value)
        usleep(30);

    ++g_label_value;
}

void wait_rsx_idle()
{
    rsxSetWriteBackendLabel(g_context, kLabelIndex, g_label_value);
    rsxSetWaitLabel(g_context, kLabelIndex, g_label_value);

    ++g_label_value;

    wait_finish();
}

void set_render_target(u32 index)
{
    gcmSurface surface = {};

    surface.colorFormat = GCM_SURFACE_X8R8G8B8;
    surface.colorTarget = GCM_SURFACE_TARGET_0;
    surface.colorLocation[0] = GCM_LOCATION_RSX;
    surface.colorOffset[0] = g_color_offset[index];
    surface.colorPitch[0] = g_color_pitch;

    surface.colorLocation[1] = GCM_LOCATION_RSX;
    surface.colorLocation[2] = GCM_LOCATION_RSX;
    surface.colorLocation[3] = GCM_LOCATION_RSX;
    surface.colorOffset[1] = 0;
    surface.colorOffset[2] = 0;
    surface.colorOffset[3] = 0;
    surface.colorPitch[1] = 64;
    surface.colorPitch[2] = 64;
    surface.colorPitch[3] = 64;

    surface.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    surface.depthLocation = GCM_LOCATION_RSX;
    surface.depthOffset = g_depth_offset;
    surface.depthPitch = g_depth_pitch;

    surface.type = GCM_SURFACE_TYPE_LINEAR;
    surface.antiAlias = GCM_SURFACE_CENTER_1;

    surface.width = (u16)g_display_width;
    surface.height = (u16)g_display_height;
    surface.x = 0;
    surface.y = 0;

    rsxSetSurface(g_context, &surface);
}

bool init_video()
{
    static const u32 kPreferredResolutions[] =
    {
        VIDEO_RESOLUTION_720,
        VIDEO_RESOLUTION_480,
        VIDEO_RESOLUTION_576,
    };

    videoResolution resolution = {};
    u32 resolution_id = 0;
    bool found = false;

    for (u32 candidate : kPreferredResolutions)
    {
        const s32 available = videoGetResolutionAvailability(VIDEO_PRIMARY, candidate, VIDEO_ASPECT_AUTO, 0);
        emit("[ps3] video: resolution id %u availability %d\n", candidate, available);

        if (available != 1)
            continue;
        if (videoGetResolution(candidate, &resolution) != 0)
            continue;

        resolution_id = candidate;
        found = true;
        break;
    }

    if (!found)
    {
        emit("[ps3] video: no usable resolution\n");
        return false;
    }

    videoConfiguration config = {};
    config.resolution = (u8)resolution_id;
    config.format = VIDEO_BUFFER_FORMAT_XRGB;
    config.aspect = VIDEO_ASPECT_AUTO;
    config.pitch = (u32)resolution.width * 4;

    if (videoConfigure(VIDEO_PRIMARY, &config, nullptr, 0) != 0)
    {
        emit("[ps3] video: videoConfigure failed\n");
        return false;
    }

    videoState state = {};
    if (videoGetState(VIDEO_PRIMARY, 0, &state) != 0)
    {
        emit("[ps3] video: videoGetState failed\n");
        return false;
    }

    g_display_width = resolution.width;
    g_display_height = resolution.height;

    emit("[ps3] video: %ux%u, pitch %u\n", (unsigned)g_display_width, (unsigned)g_display_height,
        (unsigned)config.pitch);
    return true;
}

bool init_rsx(void* host_buffer)
{
    const s32 result = rsxInit(&g_context, kCommandBufferSize, kHostBufferSize, host_buffer);
    if (result != 0)
    {
        emit("[ps3] rsx: rsxInit failed (%d)\n", result);
        return false;
    }

    /* PS3-DEMO: bring-up aid. Every buffer this program writes comes out of
     * rsxMemalign(), which is a PSL1GHT heap laid over this window
     * (librsx/mm.c), so an address that faults has exactly two candidate
     * causes: outside the window, or handed out twice by the heap. Logging the
     * window and the lowest block (gpu_alloc) answers both from one run. */
    gcmConfiguration configuration = {};
    if (gcmGetConfiguration(&configuration) == 0)
        emit("[ps3] rsx: localAddress %lx, localSize %lu MiB\n",
            (unsigned long)(std::uintptr_t)configuration.localAddress,
            (unsigned long)(configuration.localSize >> 20));

    if (!init_video())
        return false;

    wait_rsx_idle();
    gcmSetFlipMode(GCM_FLIP_VSYNC);

    g_color_pitch = g_display_width * 4;
    g_depth_pitch = g_display_width * 4; /* Z24S8 */

    for (u32 i = 0; i < kFrameBufferCount; ++i)
    {
        void* buffer = rsxMemalign(64, g_display_height * g_color_pitch);
        if (buffer == nullptr)
        {
            emit("[ps3] rsx: out of RSX memory for colour buffer %u\n", i);
            return false;
        }

        if (rsxAddressToOffset(buffer, &g_color_offset[i]) != 0)
        {
            emit("[ps3] rsx: rsxAddressToOffset failed for colour buffer %u\n", i);
            return false;
        }

        g_color_buffer[i] = buffer;
        gcmSetDisplayBuffer((u8)i, g_color_offset[i], g_color_pitch, (u16)g_display_width, (u16)g_display_height);
    }

    void* depth_buffer = rsxMemalign(64, g_display_height * g_depth_pitch);
    if (depth_buffer == nullptr)
    {
        emit("[ps3] rsx: out of RSX memory for the depth buffer\n");
        return false;
    }

    if (rsxAddressToOffset(depth_buffer, &g_depth_offset) != 0)
    {
        emit("[ps3] rsx: rsxAddressToOffset failed for the depth buffer\n");
        return false;
    }

    emit("[ps3] rsx: colour %u bytes each, depth %u bytes, pitch %u\n",
        (unsigned)(g_display_height * g_color_pitch), (unsigned)(g_display_height * g_depth_pitch),
        (unsigned)g_color_pitch);
    return true;
}

void clear_frame(u32 argb)
{
    rsxSetClearColor(g_context, argb);
    rsxSetClearDepthStencil(g_context, kClearColourDepth);
    rsxClearSurface(g_context, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
}

void flip()
{
    if (!g_first_flip)
    {
        while (gcmGetFlipStatus() != 0)
            usleep(200);
        gcmResetFlipStatus();
    }
    else
    {
        gcmResetFlipStatus();
    }

    gcmSetFlip(g_context, (u8)g_current_frame_buffer);
    rsxFlushBuffer(g_context);
    gcmSetWaitFlip(g_context);

    g_current_frame_buffer ^= 1;
    set_render_target(g_current_frame_buffer);
    g_first_flip = false;
}

void sysutil_callback(u64 status, u64 param, void* userdata)
{
    (void)param;
    (void)userdata;

    if (status == SYSUTIL_EXIT_GAME)
        g_running = false;
}

/* --- small row-major 4x4 math ------------------------------------------- */

/* Row major, column-vector convention: the shader does mul(M, float4(v, 1)).
 * Cg reads a float4x4 uniform in the order it is written, and mul(M, v) is
 * M * v, so this layout needs no transpose on upload. */
struct Mat4
{
    float m[16] = {};
};

Mat4 mat4_identity()
{
    Mat4 result;
    result.m[0] = result.m[5] = result.m[10] = result.m[15] = 1.0f;
    return result;
}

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
    const float up[3] = {0.0f, 1.0f, 0.0f};

    float forward[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    const float forward_length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    if (forward_length < 1.0e-6f)
        return mat4_identity();
    for (float& value : forward)
        value /= forward_length;

    float side[3] = {forward[1] * up[2] - forward[2] * up[1], forward[2] * up[0] - forward[0] * up[2],
        forward[0] * up[1] - forward[1] * up[0]};
    const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    if (side_length < 1.0e-6f)
        return mat4_identity();
    for (float& value : side)
        value /= side_length;

    const float up_corrected[3] = {side[1] * forward[2] - side[2] * forward[1],
        side[2] * forward[0] - side[0] * forward[2], side[0] * forward[1] - side[1] * forward[0]};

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

/* --- level loading ------------------------------------------------------ */

/* ps3geom::Reader over the engine's paging stream reader (level.geom is 57 MB
 * and is never materialized). Same adapter as the hardware probe. */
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

/* One RSX-resident buffer (a whole VB or IB from level.geom). */
struct GpuBuffer
{
    void* memory = nullptr;
    u32 offset = 0;
    std::size_t size = 0;
};

/* PS3-DEMO: bring-up aid. The lowest and highest address rsxMemalign() has
 * returned, so init_marker() can say where its block sits relative to the
 * 56 MB of geometry rather than only printing the block itself. */
std::uintptr_t g_rsx_low = 0;
std::uintptr_t g_rsx_high = 0;

void* gpu_alloc(std::size_t size, const char* what)
{
    void* memory = rsxMemalign(1024, size);
    if (memory == nullptr)
    {
        emit("[ps3] rsx: out of RSX memory for %s (%lu bytes)\n", what, (unsigned long)size);
        return nullptr;
    }
    const std::uintptr_t address = (std::uintptr_t)memory;
    if (g_rsx_low == 0 || address < g_rsx_low)
        g_rsx_low = address;
    if (address + size > g_rsx_high)
        g_rsx_high = address + size;
    return memory;
}

/* One draw: the container ranges of one visual. */
struct Draw
{
    std::uint32_t vertex_offset; // RSX offset of v_base's first vertex
    std::uint32_t index_offset;  // RSX offset of i_base's first index
    std::uint32_t index_count;
    std::uint32_t texture_index; // index into g_textures
};

/* --- textures ----------------------------------------------------------- */

constexpr u32 kNoTexture = 0xffffffffu;

struct Texture
{
    u32 offset = 0;   // RSX memory offset of level 0
    u32 pitch = 0;    // bytes of one line (a row of blocks when compressed)
    u8 format = 0;    // GCM_TEXTURE_FORMAT_*
    u16 width = 0;
    u16 height = 0;
    std::string alias; // fsgame alias it was opened under ($game_textures$ / $game_levels$)
    std::string path;  // as resolved, for logging and the byte-order check
};

std::vector<Texture> g_textures;

/* ps3tex::RsxFormat -> the GCM constant. The mapping lives here, not in
 * ps3/tex, so that module stays buildable on the host (it has no PSL1GHT). */
u8 gcm_texture_format(ps3tex::RsxFormat format)
{
    switch (format)
    {
    case ps3tex::RsxFormat::dxt1: return GCM_TEXTURE_FORMAT_DXT1;
    case ps3tex::RsxFormat::dxt23: return GCM_TEXTURE_FORMAT_DXT23;
    case ps3tex::RsxFormat::dxt45: return GCM_TEXTURE_FORMAT_DXT45;
    case ps3tex::RsxFormat::a8r8g8b8: return GCM_TEXTURE_FORMAT_A8R8G8B8;
    case ps3tex::RsxFormat::d8r8g8b8: return GCM_TEXTURE_FORMAT_D8R8G8B8;
    case ps3tex::RsxFormat::r5g6b5: return GCM_TEXTURE_FORMAT_R5G6B5;
    case ps3tex::RsxFormat::a1r5g5b5: return GCM_TEXTURE_FORMAT_A1R5G5B5;
    case ps3tex::RsxFormat::none: break;
    }
    return 0;
}

/* gcmTexture.pitch is "the size of a texture line in bytes" (rsx/gcm_sys.h):
 * one row of 4x4 blocks for a compressed texture, one row of pixels otherwise. */
u32 texture_pitch(const ps3tex::Header& header)
{
    const u32 block_bytes = ps3tex::bytes_per_block(header.format);
    if (block_bytes != 0)
        return ((header.width + 3) / 4) * block_bytes;

    u32 pitch = 0;
    switch (ps3tex::rsx_swap_unit(header.format))
    {
    case 4: pitch = header.width * 4; break;
    case 2: pitch = header.width * 2; break;
    default: return 0;
    }
    /* Rows are assumed tightly packed. dwPitchOrLinearSize is not trustworthy
     * (see dds.h), but a file that disagrees with the computed row size is worth
     * a line in the log rather than a silently skewed texture. Not on
     * l01_escape's path: all 264 of its textures are DXT. */
    if (header.pitch != 0 && header.pitch != pitch)
    {
        emit("[ps3] texture row pitch %lu disagrees with width*bytes %lu, assuming packed\n",
            (unsigned long)header.pitch, (unsigned long)pitch);
    }
    return pitch;
}

struct Group
{
    std::uint8_t type = 0;
    std::vector<Draw> draws;
    u32 triangle_count = 0;
};

/* --- demo --------------------------------------------------------------- */

rsxVertexProgram* g_vpo = nullptr;
rsxFragmentProgram* g_fpo = nullptr;

u32 g_vp_ucode_size = 0;
void* g_vp_ucode = nullptr;
rsxProgramConst* g_mvp_const = nullptr;
rsxProgramAttrib* g_texcoord_attrib = nullptr;

u32 g_fp_ucode_size = 0;
void* g_fp_ucode = nullptr;
rsxProgramConst* g_flat_colour_const = nullptr;
rsxProgramConst* g_tint_const = nullptr;

/* The texture unit the fragment program samples from: the index of its
 * sampler2D parameter, which is what rsxLoadTexture() takes. */
u8 g_texture_unit = 0;

/* Texture binds issued by the last frame: each one invalidates the texture cache
 * and writes ~17 RSX words, and the draws are in file order (DEMO.md 4), so this
 * number decides whether sorting by texture is worth doing. */
u32 g_frame_binds = 0;

/* Fragment-program constant buffers: one per colour group (the colour is
 * rewritten between MT0 and MT2, and the GPU may still be reading the first)
 * plus one for the marker. */
u32* g_fp_buffer[kFragmentConstantCount] = {};
u32 g_fp_offset[kFragmentConstantCount] = {};

/* Vertex-program attribute slot of the position input, taken from the compiled
 * program (rsxVertexProgramGetAttrib) instead of assuming ATTR0. */
u32 g_position_attrib = GCM_VERTEX_ATTRIB_POS;

/* PS3-DEMO: the clip-space marker triangle (entry 7 of docs/ps3/DEMO.md). Its
 * UVs are meaningless: the fragment program is told to output a flat colour. */
struct MarkerVertex
{
    float position[3];
    float uv[2];
};
static_assert(sizeof(MarkerVertex) == kVertexStride, "the marker vertex must match kVertexStride");

u32 g_marker_vertex_offset = 0;
u32 g_marker_index_offset = 0;
/* The marker is a bring-up aid: if its allocation fails the level is still
 * drawn, so the flag guards the marker's draw rather than the whole demo. */
bool g_marker_ready = false;

bool init_shaders()
{
    trace("shaders: resolving the program blobs");
    /* The RSX API takes non-const program pointers but does not write through
     * them; the blobs themselves are const. */
    g_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(demo_vpo));
    g_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(demo_fpo));

    rsxVertexProgramGetUCode(g_vpo, &g_vp_ucode, &g_vp_ucode_size);
    g_mvp_const = rsxVertexProgramGetConst(g_vpo, "mvp");

    g_texcoord_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexTexCoord");
    const rsxProgramAttrib* position_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexPosition");
    if (position_attrib == nullptr || g_texcoord_attrib == nullptr)
    {
        emit("[ps3] shaders: the vertex program is missing vertexPosition or vertexTexCoord\n");
        return false;
    }
    g_position_attrib = position_attrib->index;

    rsxFragmentProgramGetUCode(g_fpo, &g_fp_ucode, &g_fp_ucode_size);
    g_flat_colour_const = rsxFragmentProgramGetConst(g_fpo, "flatColour");
    g_tint_const = rsxFragmentProgramGetConst(g_fpo, "tint");

    /* A sampler2D parameter is an *attrib* in the compiled program: its index is
     * the texture unit rsxLoadTexture() binds to (PSL1GHT rsxtest does the
     * same with its "texture" parameter). */
    rsxProgramAttrib* const sampler = rsxFragmentProgramGetAttrib(g_fpo, "diffuseMap");
    if (sampler == nullptr)
    {
        emit("[ps3] shaders: the fragment program has no diffuseMap sampler\n");
        return false;
    }
    g_texture_unit = (u8)sampler->index;

    /* Microcode lengths, not the blob sizes: the vpo and fpo carry the header
     * and the constant/attribute tables in front of the code, so these numbers
     * are always smaller (and are not a build mismatch). */
    emit("[ps3] shaders: vp microcode %u bytes, fp microcode %u bytes\n", (unsigned)g_vp_ucode_size,
        (unsigned)g_fp_ucode_size);
    emit("[ps3] shaders: vertexPosition attribute %u, vertexTexCoord attribute %u, texture unit %u\n",
        (unsigned)g_position_attrib, (unsigned)g_texcoord_attrib->index, (unsigned)g_texture_unit);

    if (g_mvp_const == nullptr || g_flat_colour_const == nullptr || g_tint_const == nullptr)
    {
        emit("[ps3] shaders: a uniform is missing (mvp %d, flatColour %d, tint %d)\n",
            g_mvp_const != nullptr ? 1 : 0, g_flat_colour_const != nullptr ? 1 : 0,
            g_tint_const != nullptr ? 1 : 0);
        return false;
    }

    for (u32 i = 0; i < kFragmentConstantCount; ++i)
    {
        emit("[ps3] >> shaders: allocating fragment constants %u/%u (%u bytes)\n", (unsigned)(i + 1),
            (unsigned)kFragmentConstantCount, (unsigned)g_fp_ucode_size);
        g_fp_buffer[i] = static_cast<u32*>(rsxMemalign(64, g_fp_ucode_size));
        if (g_fp_buffer[i] == nullptr)
        {
            emit("[ps3] shaders: out of RSX memory for fragment constants\n");
            return false;
        }
        emit("[ps3] >> shaders: copying fragment constants %u/%u to %lx\n", (unsigned)(i + 1),
            (unsigned)kFragmentConstantCount, (unsigned long)(std::uintptr_t)g_fp_buffer[i]);
        std::memcpy(g_fp_buffer[i], g_fp_ucode, g_fp_ucode_size);
        emit("[ps3] >> shaders: address to offset for fragment constants %u/%u\n", (unsigned)(i + 1),
            (unsigned)kFragmentConstantCount);
        if (rsxAddressToOffset(g_fp_buffer[i], &g_fp_offset[i]) != 0)
        {
            emit("[ps3] shaders: rsxAddressToOffset failed for fragment constants\n");
            return false;
        }
    }
    emit("[ps3] shaders: fragment constant buffers ready (offsets %u %u %u %u)\n", (unsigned)g_fp_offset[0],
        (unsigned)g_fp_offset[1], (unsigned)g_fp_offset[kMarkerConstant], (unsigned)g_fp_offset[kCheckConstant]);
    return true;
}

/* PS3-DEMO: a clip-space triangle that does not depend on the level, the
 * camera or any vertex payload. It only needs the vertex program, the viewport
 * and the draw path to work, so "marker visible, level not" and "nothing at
 * all" are different answers. Drawn with mvp = identity, so its positions are
 * already clip coordinates. */
constexpr u32 kMarkerBlockBytes = 4096;
constexpr u32 kMarkerIndexOffset = 128; /* 64-byte aligned, after 3 vertices */
static_assert(kMarkerVertexCount * kVertexStride <= kMarkerIndexOffset,
    "the marker's index area must start after its vertices");

bool init_marker()
{
    /* PS3-DEMO: bring-up path. The three vertices and three indices are built
     * in main RAM and copied into RSX memory with std::memcpy, because that is
     * the only write class proven on hardware: the geometry upload copies 56 MB
     * the same way. Step 11 showed that building them in place with a store
     * loop (std::memset + float stores) kills the program, and the address it
     * died on was a legitimate, 64-byte aligned block, so nothing hand-written
     * goes into the RSX window until that is understood. */
    trace("marker: allocating one RSX block");
    std::uint8_t* block = static_cast<std::uint8_t*>(rsxMemalign(64, kMarkerBlockBytes));
    if (block == nullptr)
    {
        emit("[ps3] marker: out of RSX memory\n");
        return false;
    }
    emit("[ps3] >> marker: block at %lx, RSX heap %lx..%lx\n", (unsigned long)(std::uintptr_t)block,
        (unsigned long)g_rsx_low, (unsigned long)g_rsx_high);

    MarkerVertex vertices[kMarkerVertexCount];
    u16 indices[kMarkerIndexCount];

    /* Upper middle of the screen, 0.25 in clip units either side. z = 0.5 is in
     * front of the level (its z is within a percent of the far plane). */
    static const float kTriangle[kMarkerVertexCount][3] =
    {
        {0.00f, 0.55f, 0.5f},
        {-0.25f, 0.10f, 0.5f},
        {0.25f, 0.10f, 0.5f},
    };
    for (u32 vertex = 0; vertex < kMarkerVertexCount; ++vertex)
    {
        std::memset(&vertices[vertex], 0, sizeof(MarkerVertex));
        for (int axis = 0; axis < 3; ++axis)
            vertices[vertex].position[axis] = kTriangle[vertex][axis];
    }
    for (u32 index = 0; index < kMarkerIndexCount; ++index)
        indices[index] = (u16)index;

    trace("marker: memcpy the vertices into the block");
    std::memcpy(block, vertices, sizeof(vertices));
    trace("marker: memcpy the indices into the block");
    std::memcpy(block + kMarkerIndexOffset, indices, sizeof(indices));
    trace("marker: memcpys returned");

    emit("[ps3] >> marker: address to offset\n");
    u32 block_offset = 0;
    if (rsxAddressToOffset(block, &block_offset) != 0)
    {
        emit("[ps3] marker: rsxAddressToOffset failed\n");
        return false;
    }
    g_marker_vertex_offset = block_offset;
    g_marker_index_offset = block_offset + kMarkerIndexOffset;
    g_marker_ready = true;
    emit("[ps3] marker: ready, block offset %u, vertices %u, indices %u\n", (unsigned)block_offset,
        (unsigned)g_marker_vertex_offset, (unsigned)g_marker_index_offset);

    /* PS3-DEMO: bring-up aid. Reading the block back on the PPU proves the
     * memcpy actually landed where the draw will fetch from, instead of the
     * next run having to guess. Word 1 is y = 0.55f (0x3f0cccd big-endian) and
     * entry 1 of the index area is the second index, 1. */
    trace("marker: reading the block back");
    emit("[ps3] marker: block holds %lx %lx, first index %u\n",
        (unsigned long)((volatile const u32*)block)[0], (unsigned long)((volatile const u32*)block)[1],
        (unsigned)((volatile const u16*)(block + kMarkerIndexOffset))[1]);
    trace("marker: readback returned");
    return true;
}

/* Uploads the diffuse texture of every shader entry the drawable visuals use.
 *
 * The archive bytes are the texture: 95.8 % of this game's textures are DXT and
 * the RSX decodes DXT1/DXT3/DXT5 in hardware (docs/ps3/STATUS.md, milestone 6),
 * so the only conversion is the byte order (ps3/tex/rsx_texture.h). Level 0
 * only for now - 44 MiB instead of 55 MiB with the mip chains, and one less
 * unknown in the first textured frame. */
bool upload_textures(const ps3geom::Level& level, std::vector<u32>& shader_texture)
{
    shader_texture.assign(level.shaders.size(), kNoTexture);

    /* Only the shader entries the drawable visuals actually use: that is the
     * 255 base textures + 10 lightmaps measured on hardware (docs/ps3/STATUS.md),
     * not every entry in the level's table. */
    std::vector<bool> used(level.shaders.size(), false);
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.shader_id >= used.size())
            continue;
        bool drawable = false;
        for (std::uint8_t type : kDrawableTypes)
            drawable = drawable || visual.type == type;
        if (drawable)
            used[visual.shader_id] = true;
    }

    void* staging = memalign(128, kTextureStagingBytes);
    if (staging == nullptr)
    {
        emit("[ps3] out of memory for the %lu KiB texture staging buffer\n",
            (unsigned long)(kTextureStagingBytes / 1024));
        return false;
    }
    struct Guard
    {
        void* pointer = nullptr;
        ~Guard() { free(pointer); }
    } guard{staging};

    std::map<std::string, u32> uploaded;
    unsigned missing = 0;
    unsigned unmapped = 0;
    unsigned too_big = 0;
    unsigned unreadable = 0;
    std::size_t bytes = 0;
    const u32 start = SDL_GetTicks();

    for (std::size_t shader = 0; shader < level.shaders.size(); ++shader)
    {
        if (!used[shader])
            continue;
        const std::string name = ps3geom::base_texture_name(level.shaders[shader]);
        if (name.empty())
            continue;

        const auto known = uploaded.find(name);
        if (known != uploaded.end())
        {
            shader_texture[shader] = known->second;
            continue;
        }

        std::string alias;
        std::string path;
        ps3geom::texture_path_for(name, kLevelDirName, alias, path);

        CStreamReader* stream = FS.rs_open(alias.c_str(), path.c_str());
        if (stream == nullptr)
        {
            ++missing;
            emit("[ps3] texture missing: %s\n", path.c_str());
            continue;
        }

        ps3tex::Header header;
        const char* error = nullptr;
        std::uint8_t header_bytes[128];
        if (stream->length() < sizeof(header_bytes))
        {
            ++unreadable;
            emit("[ps3] texture unreadable (shorter than a DDS header): %s\n", path.c_str());
            FS.r_close(stream);
            continue;
        }
        stream->seek(0);
        stream->r(header_bytes, sizeof(header_bytes));
        if (!ps3tex::parse_header(header_bytes, sizeof(header_bytes), header, &error))
        {
            ++unreadable;
            emit("[ps3] texture unreadable (%s): %s\n", error, path.c_str());
            FS.r_close(stream);
            continue;
        }

        const ps3tex::RsxFormat format = ps3tex::rsx_format(header.format);
        const u8 gcm_format = gcm_texture_format(format);
        const std::size_t size = static_cast<std::size_t>(ps3tex::level0_bytes(header));
        const u32 pitch = texture_pitch(header);
        if (gcm_format == 0 || pitch == 0)
        {
            ++unmapped;
            emit("[ps3] texture has no RSX format (%s): %s\n", ps3tex::format_name(header.format), path.c_str());
            FS.r_close(stream);
            continue;
        }
        if (size > kTextureStagingBytes)
        {
            ++too_big;
            emit("[ps3] texture too big for the staging buffer (%lu bytes): %s\n", (unsigned long)size,
                path.c_str());
            FS.r_close(stream);
            continue;
        }
        /* CStreamReader::r() has no end-of-entry guard and the VERIFY in map()
         * is compiled out in release, so a header that overstates its size would
         * read neighbouring archive bytes into the upload. */
        if (std::uint64_t(header.data_offset) + size > stream->length())
        {
            ++unreadable;
            emit("[ps3] texture header overstates its size (%lu + %lu > %lu): %s\n",
                (unsigned long)header.data_offset, (unsigned long)size, (unsigned long)stream->length(),
                path.c_str());
            FS.r_close(stream);
            continue;
        }

        stream->seek(static_cast<int>(header.data_offset));
        stream->r(staging, size);
        /* DXT payloads have no swap unit (their bytes are the RSX bytes); the
         * colour formats are reversed in 4- or 2-byte units. */
        const u32 swap_unit = ps3tex::rsx_swap_unit(header.format);
        if (swap_unit != 0 && ps3tex::swap_payload(staging, size, swap_unit) != size)
        {
            ++unreadable;
            emit("[ps3] texture payload is not a whole number of %u-byte units: %s\n", (unsigned)swap_unit,
                path.c_str());
            FS.r_close(stream);
            continue;
        }

        void* memory = gpu_alloc(size, "texture");
        if (memory == nullptr)
        {
            FS.r_close(stream);
            return false;
        }
        std::memcpy(memory, staging, size);

        Texture texture;
        if (rsxAddressToOffset(memory, &texture.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for %s\n", path.c_str());
            FS.r_close(stream);
            return false;
        }
        texture.pitch = pitch;
        texture.format = gcm_format;
        texture.width = (u16)header.width;
        texture.height = (u16)header.height;
        texture.alias = alias;
        texture.path = path;

        uploaded[name] = (u32)g_textures.size();
        shader_texture[shader] = (u32)g_textures.size();
        g_textures.push_back(texture);
        bytes += size;

        emit("[ps3] texture %lu: %s %ux%u %s, %lu bytes, pitch %lu\n", (unsigned long)g_textures.size(),
            ps3tex::format_name(header.format), (unsigned)header.width, (unsigned)header.height,
            ps3tex::rsx_format_name(format), (unsigned long)size, (unsigned long)pitch);
        FS.r_close(stream);
    }

    emit("[ps3] textures: %lu uploaded for %lu shader entries, %lu KiB, %lu missing, %lu unmapped, "
         "%lu unreadable, %lu too big, in %lu ms\n",
        (unsigned long)g_textures.size(), (unsigned long)level.shaders.size(), (unsigned long)(bytes / 1024),
        (unsigned long)missing, (unsigned long)unmapped, (unsigned long)unreadable, (unsigned long)too_big,
        (unsigned long)(SDL_GetTicks() - start));

    if (g_textures.empty())
    {
        emit("[ps3] no texture uploaded, refusing to draw a textured frame\n");
        return false;
    }
    return true;
}

/* Binds one texture to the fragment program's sampler. */
void bind_texture(u32 index)
{
    if (index >= g_textures.size())
        return;
    const Texture& texture = g_textures[index];

    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = (u8)(texture.format | GCM_TEXTURE_FORMAT_LIN);
    /* PS3-DEMO: level 0 only (DEMO.md 2b). gcm_sys.h documents this field as a
     * boolean, but librsx writes it into NV40TCL_TEX_FORMAT_MIPMAP_COUNT (a
     * count, nv40.h:4867) and every PSL1GHT sample sets 1 for a single-level
     * texture, so 1 is what this uses; the min filter is non-mipmap LINEAR, so
     * no level above 0 can be sampled. */
    description.mipmap = 1;
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = GCM_FALSE;
    description.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
    description.width = texture.width;
    description.height = texture.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = texture.pitch;
    description.offset = texture.offset;

    rsxInvalidateTextureCache(g_context, GCM_INVALIDATE_TEXTURE);
    rsxLoadTexture(g_context, g_texture_unit, &description);
    rsxTextureControl(g_context, g_texture_unit, GCM_TRUE, 0 << 8, 12 << 8, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(g_context, g_texture_unit, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    /* The level tiles its textures: diffuse UVs span +-32 tiles, so REPEAT is
     * the only correct wrap mode. */
    rsxTextureWrapMode(g_context, g_texture_unit, GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, GCM_TEXTURE_REPEAT, 0,
        GCM_TEXTURE_ZFUNC_LESS, 0);
}

/* --- PS3-DEMO: the texture layout check (docs/ps3/DEMO.md, entry 9) ------
 *
 * The first textured run (STATUS milestone 6 step 6) rendered the level as
 * coloured static, so "what exactly does the RSX expect in texture memory" is
 * answered with data this program builds itself: archive bytes cannot help when
 * the correct interpretation of those bytes is the thing in doubt.
 *
 * Four 64x64 textures, each drawn as a 16x16 pixel quad showing 4x4 texels at
 * 1:1 with point sampling:
 *
 *   0: DXT1, every block the same known pattern, uploaded unchanged
 *   1: the same block with every 32-bit word reversed (what step 6 uploaded)
 *   2: A8R8G8B8, four colours in a diagonal pattern, 4-byte swap
 *   3: the same pixels, uploaded unchanged
 *
 * Quads 2 and 3 isolate the sampler/format/pitch setup from the DXT question: if
 * they match and the DXT ones do not, the block layout is the only problem. The
 * frame-30 readback compares all 16 pixels of each quad against the pattern
 * computed on the PPU and prints every pixel read, so one run identifies the
 * layout even if none of the four is right. */

constexpr u32 kCheckQuads = 4;
constexpr u32 kCheckQuadPixels = 16; /* 4x4 texels, 4 pixels per texel */
constexpr u32 kCheckQuadTexels = 4;
constexpr u32 kCheckTextureSize = 64; /* 16x16 blocks, pitch a multiple of 64 */
constexpr u32 kCheckVertexCount = kCheckQuads * 4;
constexpr u32 kCheckIndexCount = kCheckQuads * 6;
constexpr u32 kCheckBlockBytes = 4096;
/* The vertices are 16 * 20 = 320 bytes, so the index area starts at 384 (and
 * the marker's 3 * 20 = 60 bytes are why its own area starts at 128). The first
 * textured run drew a streak across the screen because this offset was smaller
 * than the vertex block and the indices overwrote the last vertices. */
constexpr u32 kCheckIndexOffset = 384;
static_assert(kCheckVertexCount * kVertexStride <= kCheckIndexOffset,
    "the check quads' index area must start after their vertices");
static_assert(kCheckIndexOffset + kCheckIndexCount * 2 <= kCheckBlockBytes,
    "the check quads must fit in their block");

/* The DXT1 pattern block, in DDS order: color0 = 0xF800 (red), color1 = 0x001F
 * (blue), indices 0,1,2,3 repeating. c0 > c1, so 4-colour mode and the palette
 * is red, blue, (2*red+blue)/3, (red+2*blue)/3. */
const std::uint8_t kCheckDxtBlock[8] = {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0xE4, 0xE4, 0xE4};

u32 g_check_vertex_offset = 0;
u32 g_check_index_offset = 0;
u32 g_check_texture[kCheckQuads] = {kNoTexture, kNoTexture, kNoTexture, kNoTexture};
u32 g_check_expected[kCheckQuads][16] = {};
bool g_check_ready = false;

/* DXT1 block -> 16 pixels, read little-endian exactly as the .dds file stores
 * them (independent of what the upload does to the bytes). */
void dxt1_decode_block(const std::uint8_t* block, u32 out[16])
{
    const auto le16 = [](const std::uint8_t* at) { return (u32)at[0] | ((u32)at[1] << 8); };
    const auto expand = [](u32 colour) {
        const u32 r = (colour >> 11) & 0x1f;
        const u32 g = (colour >> 5) & 0x3f;
        const u32 b = colour & 0x1f;
        return (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
    };
    /* (wa * a + wb * b) / w, per channel. */
    const auto mix = [](u32 a, u32 b, u32 wa, u32 wb, u32 w) {
        u32 result = 0;
        for (int shift = 0; shift < 24; shift += 8)
        {
            const u32 ca = (a >> shift) & 0xff;
            const u32 cb = (b >> shift) & 0xff;
            result |= (((wa * ca + wb * cb) / w) & 0xff) << shift;
        }
        return result;
    };

    const u32 c0 = le16(block);
    const u32 c1 = le16(block + 2);
    const u32 indices = (u32)block[4] | ((u32)block[5] << 8) | ((u32)block[6] << 16) | ((u32)block[7] << 24);

    u32 palette[4] = {expand(c0), expand(c1), 0, 0};
    if (c0 > c1)
    {
        palette[2] = mix(palette[0], palette[1], 2, 1, 3);
        palette[3] = mix(palette[0], palette[1], 1, 2, 3);
    }
    else
    {
        palette[2] = mix(palette[0], palette[1], 1, 1, 2);
        palette[3] = 0; /* transparent black in 3-colour mode */
    }
    for (int pixel = 0; pixel < 16; ++pixel)
        out[pixel] = palette[(indices >> (2 * pixel)) & 3];
}

/* Uploads one synthetic texture through the same path the level uses. `unit` is
 * the byte-reversal unit to apply: 0 leaves the payload as it is. */
bool upload_check_texture(const void* payload, std::size_t size, u8 gcm_format, u32 width, u32 height, u32 pitch,
    u32 unit, u32& texture_index)
{
    std::uint8_t* staging = static_cast<std::uint8_t*>(memalign(128, size));
    if (staging == nullptr)
    {
        emit("[ps3] check: out of memory for a %lu byte payload\n", (unsigned long)size);
        return false;
    }
    std::memcpy(staging, payload, size);
    if (unit != 0)
        ps3tex::swap_payload(staging, size, unit);

    void* memory = gpu_alloc(size, "check texture");
    if (memory == nullptr)
    {
        free(staging);
        return false;
    }
    std::memcpy(memory, staging, size);
    free(staging);

    Texture texture;
    if (rsxAddressToOffset(memory, &texture.offset) != 0)
    {
        emit("[ps3] check: rsxAddressToOffset failed\n");
        return false;
    }
    texture.pitch = pitch;
    texture.format = gcm_format;
    texture.width = (u16)width;
    texture.height = (u16)height;
    texture.path = "synthetic";

    texture_index = (u32)g_textures.size();
    g_textures.push_back(texture);
    return true;
}

bool init_texture_check()
{
    trace("check: building the synthetic textures");

    const std::size_t dxt_size = std::size_t(kCheckTextureSize / 4) * (kCheckTextureSize / 4) * 8;
    const std::size_t dxt_pitch = (kCheckTextureSize / 4) * 8;
    std::uint8_t* dxt = static_cast<std::uint8_t*>(memalign(128, dxt_size));
    if (dxt == nullptr)
        return false;
    for (std::size_t at = 0; at + 8 <= dxt_size; at += 8)
        std::memcpy(dxt + at, kCheckDxtBlock, 8);

    const std::size_t rgba_size = std::size_t(kCheckTextureSize) * kCheckTextureSize * 4;
    const std::size_t rgba_pitch = std::size_t(kCheckTextureSize) * 4;
    std::uint8_t* rgba = static_cast<std::uint8_t*>(memalign(128, rgba_size));
    if (rgba == nullptr)
    {
        free(dxt);
        return false;
    }
    /* Four opaque colours in a diagonal pattern, stored the way a .dds stores
     * A8R8G8B8: B,G,R,A per pixel. */
    const std::uint8_t palette[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 255}};
    for (u32 y = 0; y < kCheckTextureSize; ++y)
    {
        for (u32 x = 0; x < kCheckTextureSize; ++x)
        {
            const std::uint8_t* colour = palette[(x + y) & 3];
            std::uint8_t* pixel = rgba + (std::size_t(y) * kCheckTextureSize + x) * 4;
            pixel[0] = colour[2]; /* B */
            pixel[1] = colour[1]; /* G */
            pixel[2] = colour[0]; /* R */
            pixel[3] = 0xff;      /* A */
        }
    }

    bool ok = upload_check_texture(dxt, dxt_size, GCM_TEXTURE_FORMAT_DXT1, kCheckTextureSize, kCheckTextureSize,
                  (u32)dxt_pitch, 0, g_check_texture[0]) &&
              upload_check_texture(dxt, dxt_size, GCM_TEXTURE_FORMAT_DXT1, kCheckTextureSize, kCheckTextureSize,
                  (u32)dxt_pitch, 4, g_check_texture[1]) &&
              upload_check_texture(rgba, rgba_size, GCM_TEXTURE_FORMAT_A8R8G8B8, kCheckTextureSize,
                  kCheckTextureSize, (u32)rgba_pitch, 4, g_check_texture[2]) &&
              upload_check_texture(rgba, rgba_size, GCM_TEXTURE_FORMAT_A8R8G8B8, kCheckTextureSize,
                  kCheckTextureSize, (u32)rgba_pitch, 0, g_check_texture[3]);
    free(dxt);
    free(rgba);
    if (!ok)
        return false;

    /* What the 4x4 window of each quad should show. */
    u32 dxt_pixels[16];
    dxt1_decode_block(kCheckDxtBlock, dxt_pixels);
    for (u32 texel = 0; texel < 16; ++texel)
    {
        g_check_expected[0][texel] = dxt_pixels[texel];
        g_check_expected[1][texel] = dxt_pixels[texel];
        const u32 x = texel & 3;
        const u32 y = texel >> 2;
        const std::uint8_t* colour = palette[(x + y) & 3];
        g_check_expected[2][texel] = ((u32)colour[0] << 16) | ((u32)colour[1] << 8) | colour[2];
        g_check_expected[3][texel] = g_check_expected[2][texel];
    }

    /* Four quads in a row, top left, drawn with an identity mvp. */
    ps3geom::FloatVertex vertices[kCheckVertexCount];
    std::memset(vertices, 0, sizeof(vertices));
    u16 indices[kCheckIndexCount];
    const float u1 = float(kCheckQuadTexels) / float(kCheckTextureSize);
    const auto ndc_x = [](float pixels) { return pixels * 2.0f / float(g_display_width) - 1.0f; };
    const auto ndc_y = [](float pixels) { return 1.0f - pixels * 2.0f / float(g_display_height); };

    for (u32 quad = 0; quad < kCheckQuads; ++quad)
    {
        const float left = float(quad * kCheckQuadPixels);
        const float right = left + float(kCheckQuadPixels);
        const float top = 0.0f;
        const float bottom = float(kCheckQuadPixels);
        const float corners[4][2] = {
            {ndc_x(left), ndc_y(top)},
            {ndc_x(right), ndc_y(top)},
            {ndc_x(right), ndc_y(bottom)},
            {ndc_x(left), ndc_y(bottom)},
        };
        const float uvs[4][2] = {{0.0f, 0.0f}, {u1, 0.0f}, {u1, u1}, {0.0f, u1}};
        for (u32 corner = 0; corner < 4; ++corner)
        {
            ps3geom::FloatVertex& vertex = vertices[quad * 4 + corner];
            vertex.position[0] = corners[corner][0];
            vertex.position[1] = corners[corner][1];
            vertex.position[2] = 0.0f; /* NDC z = 0: in front of the level */
            vertex.uv[0] = uvs[corner][0];
            vertex.uv[1] = uvs[corner][1];
        }
        const u32 base = quad * 4;
        u16* const quad_indices = indices + quad * 6;
        quad_indices[0] = (u16)(base + 0);
        quad_indices[1] = (u16)(base + 1);
        quad_indices[2] = (u16)(base + 2);
        quad_indices[3] = (u16)(base + 0);
        quad_indices[4] = (u16)(base + 2);
        quad_indices[5] = (u16)(base + 3);
    }

    std::uint8_t* block = static_cast<std::uint8_t*>(rsxMemalign(64, kCheckBlockBytes));
    if (block == nullptr)
    {
        emit("[ps3] check: out of RSX memory\n");
        return false;
    }
    std::memcpy(block, vertices, sizeof(vertices));
    std::memcpy(block + kCheckIndexOffset, indices, sizeof(indices));

    u32 block_offset = 0;
    if (rsxAddressToOffset(block, &block_offset) != 0)
    {
        emit("[ps3] check: rsxAddressToOffset failed for the quads\n");
        return false;
    }
    g_check_vertex_offset = block_offset;
    g_check_index_offset = block_offset + kCheckIndexOffset;
    g_check_ready = true;

    emit("[ps3] check: quads ready, DXT expected 0x%06x 0x%06x 0x%06x 0x%06x\n", (unsigned)g_check_expected[0][0],
        (unsigned)g_check_expected[0][1], (unsigned)g_check_expected[0][2], (unsigned)g_check_expected[0][3]);
    emit("[ps3] check: A8R8G8B8 expected 0x%06x 0x%06x 0x%06x 0x%06x\n", (unsigned)g_check_expected[2][0],
        (unsigned)g_check_expected[2][1], (unsigned)g_check_expected[2][2], (unsigned)g_check_expected[2][3]);
    return true;
}

/* Compares each quad's pixels against the pattern and prints what was read. */
void report_texture_check(u32 index)
{
    if (!g_check_ready)
        return;
    wait_rsx_idle();

    const u32* pixels = static_cast<const u32*>(g_color_buffer[index]);
    const u32 stride = g_color_pitch / 4;
    const char* const names[kCheckQuads] = {"DXT1 unchanged", "DXT1 32-bit words reversed", "A8R8G8B8 4-byte swap",
        "A8R8G8B8 unchanged"};

    for (u32 quad = 0; quad < kCheckQuads; ++quad)
    {
        u32 matches = 0;
        u32 worst = 0;
        u32 read[16];
        for (u32 ty = 0; ty < kCheckQuadTexels; ++ty)
        {
            for (u32 tx = 0; tx < kCheckQuadTexels; ++tx)
            {
                /* Well inside the 4x4 pixels that share one texel. */
                const u32 x = quad * kCheckQuadPixels + tx * (kCheckQuadPixels / kCheckQuadTexels) + 1;
                const u32 y = ty * (kCheckQuadPixels / kCheckQuadTexels) + 1;
                const u32 got = pixels[std::size_t(y) * stride + x] & 0x00ffffffu;
                const u32 want = g_check_expected[quad][ty * kCheckQuadTexels + tx];
                read[ty * kCheckQuadTexels + tx] = got;
                u32 error = 0;
                for (int shift = 0; shift < 24; shift += 8)
                {
                    const int a = int((got >> shift) & 0xff);
                    const int b = int((want >> shift) & 0xff);
                    error = std::max(error, (u32)(a > b ? a - b : b - a));
                }
                if (error <= 2)
                    ++matches;
                worst = std::max(worst, error);
            }
        }
        emit("[ps3] check %u (%s): %u of %u texels match, worst channel error %u\n", (unsigned)quad, names[quad],
            (unsigned)matches, (unsigned)(kCheckQuadTexels * kCheckQuadTexels), (unsigned)worst);
        emit("[ps3] check %u read: %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x %06x\n",
            (unsigned)quad, (unsigned)read[0], (unsigned)read[1], (unsigned)read[2], (unsigned)read[3],
            (unsigned)read[4], (unsigned)read[5], (unsigned)read[6], (unsigned)read[7], (unsigned)read[8],
            (unsigned)read[9], (unsigned)read[10], (unsigned)read[11], (unsigned)read[12], (unsigned)read[13],
            (unsigned)read[14], (unsigned)read[15]);
    }
}

bool load_level(std::vector<Group>& groups, float bbox_min[3], float bbox_max[3])
{
    ps3geom::Level level;
    ps3geom::Geometry geometry;

    std::string level_name;
    trace("level: searching $game_levels$ for the level file");
    if (!find_level_file("level", level_name))
    {
        emit("[ps3] level file not found under $game_levels$\n");
        return false;
    }

    const u32 level_start = SDL_GetTicks();
    emit("[ps3] >> level: opening %s\n", level_name.c_str());
    IReader* level_reader = FS.r_open("$game_levels$", level_name.c_str());
    if (level_reader == nullptr)
    {
        emit("[ps3] r_open(%s) failed\n", level_name.c_str());
        return false;
    }

    const std::size_t level_bytes = level_reader->length();
    emit("[ps3] >> level: opened, %lu bytes, parsing\n", (unsigned long)level_bytes);
    ps3geom::MemoryReader level_source(level_reader->pointer(), level_reader->length());
    const bool level_ok = ps3geom::parse_level(level_source, level);
    emit("[ps3] >> level: closing the reader\n");
    FS.r_close(level_reader);

    if (!level_ok)
    {
        emit("[ps3] parse level failed: %s\n", level.error.c_str());
        return false;
    }

    emit("[ps3] level: %lu bytes, %lu visuals, %lu sectors, parsed in %lu ms\n", (unsigned long)level_bytes,
        (unsigned long)level.visuals.size(), (unsigned long)level.sectors.size(),
        (unsigned long)(SDL_GetTicks() - level_start));
    for (const std::string& warning : level.warnings)
        emit("[ps3] level warning: %s\n", warning.c_str());

    /* --- level.geom ---------------------------------------------------- */

    std::string geom_name;
    trace("level.geom: searching $game_levels$ for the geometry file");
    if (!find_level_file("level.geom", geom_name))
    {
        emit("[ps3] level.geom not found under $game_levels$\n");
        return false;
    }

    emit("[ps3] >> level.geom: rs_open %s\n", geom_name.c_str());
    CStreamReader* geom_stream = FS.rs_open("$game_levels$", geom_name.c_str());
    if (geom_stream == nullptr)
    {
        emit("[ps3] rs_open(%s) failed\n", geom_name.c_str());
        return false;
    }

    const u32 geom_start = SDL_GetTicks();
    trace("level.geom: parsing (streamed)");
    StreamReaderSource geom_source(*geom_stream);
    const bool geom_ok = ps3geom::parse_level_geometry(geom_source, geometry);
    emit("[ps3] level.geom: %lu bytes, parsed in %lu ms\n", (unsigned long)geom_stream->length(),
        (unsigned long)(SDL_GetTicks() - geom_start));

    if (!geom_ok)
    {
        emit("[ps3] parse level.geom failed: %s\n", geometry.error.c_str());
        FS.r_close(geom_stream);
        return false;
    }
    for (const std::string& warning : geometry.warnings)
        emit("[ps3] level.geom warning: %s\n", warning.c_str());

    emit("[ps3] geom: %lu VBs (%lu verts), %lu IBs (%lu indices), %lu SWI items\n",
        (unsigned long)geometry.vertex_buffers.size(), (unsigned long)geometry.total_vertices,
        (unsigned long)geometry.index_buffers.size(), (unsigned long)geometry.total_indices,
        (unsigned long)geometry.swis.size());

    /* --- upload to RSX -------------------------------------------------- */

    /* The RSX fetches vertex and index data big-endian (PSL1GHT's own samples
     * reorder bytes for it), and level.geom stores its payloads little-endian
     * like every other engine file, so nothing can be copied to RSX memory as
     * it comes out of the archive - see docs/ps3/STATUS.md, step 7. The swap
     * runs on a cached staging buffer: RSX memory is mapped uncached, so
     * reading it back to convert in place would be the slow way round. One
     * buffer, sized for the largest payload, serves all 29 of them.
     *
     * A second buffer holds the float vertices the repack produces (position +
     * diffuse UV, 20 bytes); the native payload and its conversion are alive at
     * the same time. */
    std::size_t staging_size = 0;
    for (const ps3geom::VertexBuffer& buffer : geometry.vertex_buffers)
        staging_size = std::max(staging_size, static_cast<std::size_t>(buffer.data_size));
    for (const ps3geom::IndexBuffer& buffer : geometry.index_buffers)
        staging_size = std::max(staging_size, static_cast<std::size_t>(buffer.data_size));

    void* staging = memalign(128, staging_size);
    if (staging == nullptr)
    {
        emit("[ps3] out of memory for the %lu KiB upload staging buffer\n",
            (unsigned long)(staging_size / 1024));
        return false;
    }
    emit("[ps3] >> upload: staging buffer %lu KiB at %lx\n", (unsigned long)(staging_size / 1024),
        (unsigned long)(std::uintptr_t)staging);
    /* Every failure path below returns early; the sizes are stated as a budget
     * (2,048 KiB for l01_escape), so they are always released. */
    struct StagingGuard
    {
        void* pointer = nullptr;
        ~StagingGuard() { free(pointer); }
    } staging_guard{staging};

    float vertex_min[3] = {1.0e30f, 1.0e30f, 1.0e30f};
    float vertex_max[3] = {-1.0e30f, -1.0e30f, -1.0e30f};
    u32 insane_positions = 0;

    std::vector<GpuBuffer> vertex_buffers(geometry.vertex_buffers.size());
    std::vector<GpuBuffer> index_buffers(geometry.index_buffers.size());

    std::size_t total_uploaded = 0;
    const u32 upload_start = SDL_GetTicks();

    std::vector<ps3geom::FloatVertex> float_vertices;
    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::VertexBuffer& source = geometry.vertex_buffers[i];
        GpuBuffer& target = vertex_buffers[i];

        const std::size_t converted_size = std::size_t(source.vertex_count) * kVertexStride;
        emit("[ps3] >> vertex buffer %lu/%lu: %lu vertices, %lu native -> %lu float bytes\n",
            (unsigned long)(i + 1), (unsigned long)geometry.vertex_buffers.size(),
            (unsigned long)source.vertex_count, (unsigned long)source.data_size, (unsigned long)converted_size);

        if (!geom_source.read(source.data_offset, staging, source.data_size))
        {
            emit("[ps3] reading vertex buffer %lu failed\n", (unsigned long)i);
            return false;
        }
        /* File byte order -> the order the RSX (and the PPU) reads. */
        if (!ps3geom::swap_vertex_payload(staging, source.vertex_count, source.stride, source.decl, 0))
        {
            emit("[ps3] vertex buffer %lu: declaration does not convert\n", (unsigned long)i);
            return false;
        }

        /* PS3-DEMO: 2a - position + the engine's 24-bit diffuse UV, as floats.
         * The RSX can only be given F32/U8 attributes through PSL1GHT, so the
         * packed s16 form is unpacked here (ps3/geom/vertex_repack.h). */
        std::string repack_error;
        if (!ps3geom::repack_vertices(static_cast<const std::uint8_t*>(staging), source.data_size, source,
                float_vertices, repack_error))
        {
            emit("[ps3] vertex buffer %lu: %s\n", (unsigned long)i, repack_error.c_str());
            return false;
        }

        /* The converted positions are read back on the PPU, which is
         * big-endian like the RSX: a byte order or layout mistake shows up here,
         * before the first frame, instead of as a triangle soup. */
        for (const ps3geom::FloatVertex& vertex : float_vertices)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                const float value = vertex.position[axis];
                /* False for NaN and for both infinities. */
                if (!(value >= -100000.0f && value <= 100000.0f))
                {
                    ++insane_positions;
                    continue;
                }
                vertex_min[axis] = std::min(vertex_min[axis], value);
                vertex_max[axis] = std::max(vertex_max[axis], value);
            }
        }

        target.size = converted_size;
        target.memory = gpu_alloc(converted_size, "vertex buffer");
        if (target.memory == nullptr)
            return false;
        std::memcpy(target.memory, float_vertices.data(), converted_size);
        if (rsxAddressToOffset(target.memory, &target.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for vertex buffer %lu\n", (unsigned long)i);
            return false;
        }
        total_uploaded += converted_size;
    }

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& source = geometry.index_buffers[i];
        GpuBuffer& target = index_buffers[i];

        target.size = source.data_size;
        emit("[ps3] >> index buffer %lu/%lu: %lu bytes\n", (unsigned long)(i + 1),
            (unsigned long)geometry.index_buffers.size(), (unsigned long)source.data_size);
        target.memory = gpu_alloc(source.data_size, "index buffer");
        if (target.memory == nullptr)
            return false;
        if (!geom_source.read(source.data_offset, staging, source.data_size))
        {
            emit("[ps3] reading index buffer %lu failed\n", (unsigned long)i);
            return false;
        }
        ps3geom::swap_index_payload(staging, source.index_count);
        std::memcpy(target.memory, staging, source.data_size);
        if (rsxAddressToOffset(target.memory, &target.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for index buffer %lu\n", (unsigned long)i);
            return false;
        }
        total_uploaded += source.data_size;
    }

    FS.r_close(geom_stream);

    emit("[ps3] uploaded %lu KiB to RSX in %lu ms (payload converted to the RSX byte order)\n",
        (unsigned long)(total_uploaded / 1024), (unsigned long)(SDL_GetTicks() - upload_start));
    emit("[ps3] vertex positions: (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n", vertex_min[0], vertex_min[1],
        vertex_min[2], vertex_max[0], vertex_max[1], vertex_max[2]);
    if (insane_positions != 0)
    {
        /* Not a rendering problem to look at: the payload is wrong. */
        emit("[ps3] %lu vertex positions are not level coordinates, refusing to draw\n",
            (unsigned long)insane_positions);
        return false;
    }
    report_memory("after upload");

    /* --- textures ------------------------------------------------------- */

    trace("textures: uploading the level's diffuse set");
    std::vector<u32> shader_texture;
    if (!upload_textures(level, shader_texture))
        return false;
    report_memory("after textures");

    /* --- build the draw lists ------------------------------------------- */

    groups.resize(kDrawableGroupCount);
    bool has_bbox = false;

    for (u32 group = 0; group < kDrawableGroupCount; ++group)
    {
        groups[group].type = kDrawableTypes[group];
        const std::uint8_t type = kDrawableTypes[group];

        for (const ps3geom::Visual& visual : level.visuals)
        {
            if (visual.type != type || !visual.has_container)
                continue;
            if (visual.vb_index >= vertex_buffers.size() || visual.ib_index >= index_buffers.size())
                continue;
            if (visual.i_count == 0)
                continue;

            /* Bounds were proved by tools/level-verify.cpp; re-check anyway so a
             * different level cannot make the GPU read out of a buffer. */
            const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[visual.vb_index];
            const ps3geom::IndexBuffer& ib = geometry.index_buffers[visual.ib_index];
            if (std::uint64_t(visual.v_base) + visual.v_count > vb.vertex_count
                || std::uint64_t(visual.i_base) + visual.i_count > ib.index_count)
            {
                emit("[ps3] visual out of range, skipped (VB %u %u+%u of %u, IB %u %u+%u of %u)\n",
                    visual.vb_index, visual.v_base, visual.v_count, vb.vertex_count, visual.ib_index,
                    visual.i_base, visual.i_count, ib.index_count);
                continue;
            }

            Draw draw;
            draw.vertex_offset = vertex_buffers[visual.vb_index].offset + visual.v_base * kVertexStride;
            draw.index_offset = index_buffers[visual.ib_index].offset + visual.i_base * 2;
            draw.index_count = visual.i_count;
            draw.texture_index = visual.shader_id < shader_texture.size() ? shader_texture[visual.shader_id]
                                                                         : kNoTexture;
            groups[group].draws.push_back(draw);
            groups[group].triangle_count += visual.i_count / 3;

            if (!visual.has_header)
                continue;

            if (!has_bbox)
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    bbox_min[axis] = visual.bb_min[axis];
                    bbox_max[axis] = visual.bb_max[axis];
                }
                has_bbox = true;
            }
            else
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    if (visual.bb_min[axis] < bbox_min[axis])
                        bbox_min[axis] = visual.bb_min[axis];
                    if (visual.bb_max[axis] > bbox_max[axis])
                        bbox_max[axis] = visual.bb_max[axis];
                }
            }
        }
    }

    u32 total_draws = 0;
    u32 total_triangles = 0;
    for (const Group& group : groups)
    {
        emit("[ps3] MT%u: %lu draws, %lu triangles\n", (unsigned)group.type, (unsigned long)group.draws.size(),
            (unsigned long)group.triangle_count);
        total_draws += (u32)group.draws.size();
        total_triangles += group.triangle_count;
    }
    emit("[ps3] frame: %lu draws, %lu triangles\n", (unsigned long)total_draws, (unsigned long)total_triangles);

    if (has_bbox)
    {
        emit("[ps3] drawable bbox: (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n", bbox_min[0], bbox_min[1], bbox_min[2],
            bbox_max[0], bbox_max[1], bbox_max[2]);
    }
    return total_draws != 0;
}

void draw_frame(const std::vector<Group>& groups, const Mat4& view_projection)
{
    /* The RSX viewport transform starts at 2048x2048 with an offset of
     * (2048, 2048) - a 4096x4096 target - so without this call a 1280x720
     * frame only shows the top left corner of the projection (which is empty
     * for this scene). rsxSetViewportClip only sets the clip rectangle, it does
     * not touch the scale and offset (librsx/commands_impl.h, SetViewportClip).
     * y is negated so NDC +y is up, exactly as the PSL1GHT rsxtest sample. */
    const f32 viewport_scale[4] = {(f32)g_display_width * 0.5f, (f32)g_display_height * -0.5f, 0.5f, 0.0f};
    const f32 viewport_offset[4] = {(f32)g_display_width * 0.5f, (f32)g_display_height * 0.5f, 0.5f, 0.0f};
    rsxSetViewport(g_context, 0, 0, (u16)g_display_width, (u16)g_display_height, 0.0f, 1.0f, viewport_scale,
        viewport_offset);
    rsxSetViewportClip(g_context, 0, (u16)g_display_width, (u16)g_display_height);
    rsxSetScissor(g_context, 0, 0, (u16)g_display_width, (u16)g_display_height);

    /* Same state as the PSL1GHT sample's setDrawEnv(). */
    rsxSetColorMask(g_context, GCM_COLOR_MASK_B | GCM_COLOR_MASK_G | GCM_COLOR_MASK_R | GCM_COLOR_MASK_A);
    rsxSetShadeModel(g_context, GCM_SHADE_MODEL_SMOOTH);
    rsxSetFrontFace(g_context, GCM_FRONTFACE_CCW);
    rsxSetZMinMaxControl(g_context, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetUserClipPlaneControl(g_context, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE);

    rsxSetDepthTestEnable(g_context, GCM_TRUE);
    rsxSetDepthFunc(g_context, GCM_LESS);
    rsxSetDepthWriteEnable(g_context, 1);
    /* PS3-DEMO: no culling until the level's winding is confirmed on screen;
     * both faces are rasterised. */
    rsxSetCullFaceEnable(g_context, GCM_FALSE);

    rsxLoadVertexProgram(g_context, g_vpo, g_vp_ucode);
    rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, view_projection.m);

    u32 bound_texture = kNoTexture;
    g_frame_binds = 0;
    for (u32 group = 0; group < groups.size(); ++group)
    {
        /* PS3-DEMO: the tint is white and flatColour.a = 0 for both groups, so
         * MT0 and MT2 render identically: this is the level's own diffuse
         * texture with no lighting (DEMO.md 2). */
        const float tint[3] = {1.0f, 1.0f, 1.0f};
        const float flat_colour[4] = {0.0f, 0.0f, 0.0f, 0.0f};

        rsxSetFragmentProgramParameter(g_context, g_fpo, g_tint_const, tint, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_flat_colour_const, flat_colour, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[group], GCM_LOCATION_RSX);

        for (const Draw& draw : groups[group].draws)
        {
            /* A shader entry with no resolved texture (DEMO.md 10) samples
             * texture 0 rather than leaving the unit disabled. */
            const u32 wanted = draw.texture_index == kNoTexture ? 0u : draw.texture_index;
            if (wanted != bound_texture)
            {
                bind_texture(wanted);
                bound_texture = wanted;
                ++g_frame_binds;
            }
            rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, draw.vertex_offset, kVertexStride, 3,
                GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_context, (u8)g_texcoord_attrib->index, 0, draw.vertex_offset + 12,
                kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, draw.index_offset, draw.index_count, GCM_INDEX_TYPE_16B,
                GCM_LOCATION_RSX);
        }
    }

    /* PS3-DEMO: bring-up marker (docs/ps3/DEMO.md, entry 7). Magenta and in
     * front of everything, so a screenshot says whether the draw path works at
     * all. */
    if (g_marker_ready)
    {
        const Mat4 identity = mat4_identity();
        const float marker_colour[4] = {1.0f, 0.0f, 1.0f, 1.0f}; /* a = 1: flat, not the texture */
        const float marker_tint[3] = {1.0f, 1.0f, 1.0f};
        rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, identity.m);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_tint_const, marker_tint,
            g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_flat_colour_const, marker_colour,
            g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        /* The sampler still has to point at a valid texture even though the
         * fragment program ignores it. */
        if (bound_texture == kNoTexture && !g_textures.empty())
            bind_texture(0);
        rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, g_marker_vertex_offset, kVertexStride, 3,
            GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_texcoord_attrib->index, 0, g_marker_vertex_offset + 12,
            kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, g_marker_index_offset, kMarkerIndexCount, GCM_INDEX_TYPE_16B,
            GCM_LOCATION_RSX);
    }

    /* PS3-DEMO: the four texture layout quads, 1:1 and point sampled, along the
     * top edge (docs/ps3/DEMO.md, entry 9). */
    if (g_check_ready)
    {
        const Mat4 identity = mat4_identity();
        const float tint[3] = {1.0f, 1.0f, 1.0f};
        const float flat_colour[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, identity.m);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_tint_const, tint, g_fp_offset[kCheckConstant],
            GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_flat_colour_const, flat_colour,
            g_fp_offset[kCheckConstant], GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[kCheckConstant], GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, g_check_vertex_offset, kVertexStride, 3,
            GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_texcoord_attrib->index, 0, g_check_vertex_offset + 12,
            kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        for (u32 quad = 0; quad < kCheckQuads; ++quad)
        {
            bind_texture(g_check_texture[quad]);
            rsxTextureFilter(g_context, g_texture_unit, 0, GCM_TEXTURE_NEAREST, GCM_TEXTURE_NEAREST,
                GCM_TEXTURE_CONVOLUTION_QUINCUNX);
            rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, g_check_index_offset + quad * 6 * 2, 6,
                GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
        }
        bound_texture = g_check_texture[kCheckQuads - 1];
    }
}

/* PS3-DEMO: one-shot readback of the frame that is still the render target.
 * "Nothing on screen" has too many causes to guess at from a photo; counting
 * the pixels that differ from the clear colour, and where they are, separates
 * "the GPU drew nothing" from "the GPU drew and the display path lost it". */
void report_framebuffer(u32 index)
{
    wait_rsx_idle();

    const u32* pixels = static_cast<const u32*>(g_color_buffer[index]);
    const u32 clear = kClearColour & 0x00ffffffu;
    const u32 width = g_display_width;
    const u32 height = g_display_height;
    const u32 stride = g_color_pitch / 4;

    u32 count = 0;
    u32 min_x = width;
    u32 min_y = height;
    u32 max_x = 0;
    u32 max_y = 0;
    u32 sample = 0;

    for (u32 y = 0; y < height; ++y)
    {
        const u32* row = pixels + std::size_t(y) * stride;
        for (u32 x = 0; x < width; ++x)
        {
            const u32 value = row[x];
            if ((value & 0x00ffffffu) == clear)
                continue;
            if (count == 0)
                sample = value;
            ++count;
            min_x = std::min(min_x, x);
            min_y = std::min(min_y, y);
            max_x = std::max(max_x, x);
            max_y = std::max(max_y, y);
        }
    }

    emit("[ps3] framebuffer %u: corner 0x%08x, %lu of %lu pixels differ from the clear colour (%.1f %%)\n",
        (unsigned)index, (unsigned)pixels[0], (unsigned long)count, (unsigned long)(width * height),
        (float)count * 100.0f / (float)(width * height));
    if (count != 0)
    {
        emit("[ps3] framebuffer %u: drawn pixels x %lu..%lu, y %lu..%lu, first 0x%08x\n", (unsigned)index,
            (unsigned long)min_x, (unsigned long)max_x, (unsigned long)min_y, (unsigned long)max_y,
            (unsigned)sample);
    }
}

/* PS3-DEMO: bring-up robustness. An early return used to leave the RSX context
 * and the engine threads up, and on the console that is indistinguishable from
 * a hang: no XMB, black screen. Every exit now says so in the log, waits for
 * the last flip, shuts the RSX down and closes the log, so a failed run still
 * returns to the XMB and leaves a readable file. */
int demo_exit(int code)
{
    emit("[ps3] demo exiting with %d\n", code);
    if (g_context != nullptr)
    {
        gcmSetWaitFlip(g_context);
        rsxFinish(g_context, 1);
    }
    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return code;
}
} // namespace

int main()
{
    open_log();
    emit("[ps3] demo starting\n");

    void* host_buffer = memalign(1024 * 1024, kHostBufferSize);
    if (host_buffer == nullptr)
    {
        emit("[ps3] out of memory for the host buffer\n");
        return 1;
    }

    if (!init_rsx(host_buffer))
        return 1;

    sysUtilRegisterCallback(0, sysutil_callback, nullptr);
    set_render_target(g_current_frame_buffer);

    /* Show something immediately: reading 57 MB of level.geom takes seconds. */
    clear_frame(kClearColour);
    flip();

    report_memory("before init");
    emit("[ps3] Core.Initialize(%s)\n", kCmdLine);
    Core.Initialize("xrDemo", kCmdLine, true, kFsLtx, false);
    emit("[ps3] Core.Initialize returned\n");
    report_memory("after init");

    if (!init_shaders())
    {
        Core._destroy();
        return demo_exit(1);
    }
    emit("[ps3] demo: shaders ready\n");

    std::vector<Group> groups;
    float bbox_min[3] = {};
    float bbox_max[3] = {};
    trace("level: load_level()");
    if (!load_level(groups, bbox_min, bbox_max))
    {
        emit("[ps3] demo: no geometry to draw\n");
        Core._destroy();
        return demo_exit(1);
    }

    /* PS3-DEMO: the texture layout check does not depend on the archive. */
    if (!init_texture_check())
        emit("[ps3] demo: no texture layout check this run\n");

    /* The marker is created late on purpose: it is an aid, and a fault in it
     * must not be able to hide the level, which is the thing being measured. */
    bool marker_initialised = kMarkerFrame == 0;
    emit("[ps3] demo: level ready\n");

    const float center[3] = {(bbox_min[0] + bbox_max[0]) * 0.5f, (bbox_min[1] + bbox_max[1]) * 0.5f,
        (bbox_min[2] + bbox_max[2]) * 0.5f};
    float extent = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
        extent = std::max(extent, bbox_max[axis] - bbox_min[axis]);
    const float orbit_radius = extent * 1.10f;

    emit("[ps3] camera: centre (%.1f %.1f %.1f), extent %.1f, orbit %.1f\n", center[0], center[1], center[2],
        extent, orbit_radius);

    const Mat4 projection = mat4_perspective(60.0f * 3.14159265f / 180.0f,
        (float)g_display_width / (float)g_display_height, 5.0f, extent * 3.0f);

    u32 frames = 0;
    u32 total_frames = 0;
    u32 last_report = SDL_GetTicks();
    const u32 start = SDL_GetTicks();

    while (g_running)
    {
        sysUtilCheckCallback();

        const float seconds = (float)(SDL_GetTicks() - start) / 1000.0f;
        if (seconds >= (float)kDemoSeconds)
            break;

        /* PS3-DEMO: 5 - a fixed orbit, no input, no player. */
        const float angle = seconds * 0.25f;
        const float eye[3] = {center[0] + std::cos(angle) * orbit_radius, center[1] + orbit_radius * 0.45f,
            center[2] + std::sin(angle) * orbit_radius};
        const Mat4 view_projection = mat4_multiply(projection, mat4_look_at(eye, center));

        if (total_frames == 0)
            trace("frame 0: clear and draw");
        clear_frame(kClearColour);
        draw_frame(groups, view_projection);

        /* PS3-DEMO: one readback, before the frame is flipped away. */
        if (kReadbackFrame != 0 && total_frames == kReadbackFrame)
        {
            trace("frame 30: framebuffer readback");
            report_framebuffer(g_current_frame_buffer);
            trace("frame 30: texture layout check");
            report_texture_check(g_current_frame_buffer);
        }

        if (!marker_initialised && total_frames == kMarkerFrame)
        {
            trace("marker: init_marker(), after the level has been drawn and measured");
            if (!init_marker())
                emit("[ps3] demo: drawing without the marker\n");
            marker_initialised = true;
            emit("[ps3] demo: marker frame, the level is already on screen\n");
        }

        if (total_frames == 0)
            trace("frame 0: flip");
        flip();
        if (total_frames == 0)
            emit("[ps3] frame 0: presented\n");

        ++frames;
        ++total_frames;
        const u32 now = SDL_GetTicks();
        if (now - last_report >= 5000)
        {
            const float elapsed = (float)(now - last_report) / 1000.0f;
            emit("[ps3] frame %lu: %.1f fps, %lu texture binds in the last frame\n", (unsigned long)frames,
                (float)frames / elapsed, (unsigned long)g_frame_binds);
            frames = 0;
            last_report = now;
        }
    }

    emit("[ps3] demo finished after %lu frames\n", (unsigned long)total_frames);

    emit("[ps3] Core._destroy()\n");
    Core._destroy();

    return demo_exit(0);
}
