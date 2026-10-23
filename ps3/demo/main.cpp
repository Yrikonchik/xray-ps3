/*
 * Milestone 5 demo (branch ps3-demo): untextured l01_escape geometry on RSX.
 *
 * The level format work is finished on master (ps3/geom, docs/ps3/STATUS.md
 * step 5), so this program only does the presentation:
 *
 *   1. video + RSX context + two frame buffers + a depth buffer,
 *   2. xrCore brings up the locator, which finds the game's .db archives,
 *   3. `level` (4 MB) is read whole and parsed for the visual -> container
 *      references, `level.geom` (57 MB) is streamed and its 19 vertex and 10
 *      index buffers are copied straight into RSX memory,
 *   4. every MT0/MT2 leaf visual is drawn as one indexed draw: the vertex
 *      attribute offset is (vb_offset + v_base * stride) and the index range is
 *      [i_base, i_base + i_count), which is exactly how the indices are
 *      relative to v_base (proved by tools/level-verify.cpp),
 *   5. the camera orbits the level's own bounding box, the colour is a height
 *      ramp, and the program exits after kDemoSeconds.
 *
 * Deliberately not done yet (each is a later step, see docs/ps3/DEMO.md):
 *   - trees (MT7/MT11): model space + per-instance transforms,
 *   - lighting, textures, sky, culling (both faces are drawn),
 *   - per-visual culling: all 3,272 draws are issued every frame.
 *
 * Memory budget (720p):
 *   2 x 3.5 MiB colour + 3.5 MiB depth      = 10.5 MiB RSX
 *   19 VBs (36 MiB) + 10 IBs (18 MiB)       = 54.5 MiB RSX  (measured, logged)
 *   2 MiB command buffer + 4 MiB host       = 6 MiB main
 *   level (4 MB) + 8 MiB stream window      = 12 MiB main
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
#include "endian_swap.h"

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
constexpr u32 kVertexStride = 32; /* SoC R2 vertex: float3 position at 0 */

/* MT_NORMAL and MT_PROGRESSIVE: the two types whose vertices are baked world
 * space (docs/ps3/STATUS.md, step 5). */
constexpr std::uint8_t kDrawableTypes[] = {0, 2};
constexpr u32 kDrawableGroupCount = sizeof(kDrawableTypes) / sizeof(kDrawableTypes[0]);

/* PS3-DEMO: bring-up aids, see docs/ps3/DEMO.md entries 7 and 8.
 * kMarkerConstant gets its own fragment-constant buffer because the GPU may
 * still be reading a group's buffer when the marker sets its colour. */
constexpr u32 kMarkerConstant = kDrawableGroupCount;
constexpr u32 kFragmentConstantCount = kDrawableGroupCount + 1;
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
};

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

u32 g_fp_ucode_size = 0;
void* g_fp_ucode = nullptr;
rsxProgramConst* g_base_colour_const = nullptr;
rsxProgramConst* g_height_range_const = nullptr;

/* Height range of everything drawn: the fragment program's colour ramp. */
float g_level_min_y = 0.0f;
float g_level_max_y = 0.0f;

/* Fragment-program constant buffers: one per colour group (the colour is
 * rewritten between MT0 and MT2, and the GPU may still be reading the first)
 * plus one for the marker. */
u32* g_fp_buffer[kFragmentConstantCount] = {};
u32 g_fp_offset[kFragmentConstantCount] = {};

/* Vertex-program attribute slot of the position input, taken from the compiled
 * program (rsxVertexProgramGetAttrib) instead of assuming ATTR0. */
u32 g_position_attrib = GCM_VERTEX_ATTRIB_POS;

/* PS3-DEMO: the clip-space marker triangle (entry 7 of docs/ps3/DEMO.md). */
struct MarkerVertex
{
    float position[3];
    float unused[5];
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

    const rsxProgramAttrib* position_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexPosition");
    if (position_attrib == nullptr)
    {
        emit("[ps3] shaders: the vertex program has no vertexPosition attribute\n");
        return false;
    }
    g_position_attrib = position_attrib->index;

    rsxFragmentProgramGetUCode(g_fpo, &g_fp_ucode, &g_fp_ucode_size);
    g_base_colour_const = rsxFragmentProgramGetConst(g_fpo, "baseColour");
    g_height_range_const = rsxFragmentProgramGetConst(g_fpo, "heightRange");

    /* Microcode lengths, not the blob sizes: the 320-byte vpo and 448-byte fpo
     * carry the header and the constant/attribute tables in front of the code,
     * so these numbers are always smaller (and are not a build mismatch). */
    emit("[ps3] shaders: vp microcode %u bytes, fp microcode %u bytes\n", (unsigned)g_vp_ucode_size,
        (unsigned)g_fp_ucode_size);
    emit("[ps3] shaders: vertexPosition is attribute %u\n", (unsigned)g_position_attrib);

    if (g_mvp_const == nullptr || g_base_colour_const == nullptr || g_height_range_const == nullptr)
    {
        emit("[ps3] shaders: a uniform is missing (mvp %d, baseColour %d, heightRange %d)\n",
            g_mvp_const != nullptr ? 1 : 0, g_base_colour_const != nullptr ? 1 : 0,
            g_height_range_const != nullptr ? 1 : 0);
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
    emit("[ps3] shaders: fragment constant buffers ready (offsets %u %u %u)\n", (unsigned)g_fp_offset[0],
        (unsigned)g_fp_offset[1], (unsigned)g_fp_offset[kMarkerConstant]);
    return true;
}

/* PS3-DEMO: a clip-space triangle that does not depend on the level, the
 * camera or any vertex payload. It only needs the vertex program, the viewport
 * and the draw path to work, so "marker visible, level not" and "nothing at
 * all" are different answers. Drawn with mvp = identity, so its positions are
 * already clip coordinates. */
constexpr u32 kMarkerBlockBytes = 4096;
constexpr u32 kMarkerIndexOffset = 128; /* 64-byte aligned, after 3 vertices */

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
     * buffer, sized for the largest payload, serves all 29 of them. */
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
    /* Every failure path below returns early; the size is stated as a budget
     * (2,048 KiB for l01_escape), so it is always released. */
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

    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::VertexBuffer& source = geometry.vertex_buffers[i];
        GpuBuffer& target = vertex_buffers[i];

        /* The draw loop binds one stride for every buffer. l01_escape uses 32
         * bytes for all 19 of them; a level that does not is not drawable by
         * this program. */
        if (source.stride != kVertexStride)
        {
            emit("[ps3] vertex buffer %lu has stride %lu, the demo binds %lu\n", (unsigned long)i,
                (unsigned long)source.stride, (unsigned long)kVertexStride);
            return false;
        }

        target.size = source.data_size;
        emit("[ps3] >> vertex buffer %lu/%lu: %lu bytes\n", (unsigned long)(i + 1),
            (unsigned long)geometry.vertex_buffers.size(), (unsigned long)source.data_size);
        target.memory = gpu_alloc(source.data_size, "vertex buffer");
        if (target.memory == nullptr)
            return false;
        if (!geom_source.read(source.data_offset, staging, source.data_size))
        {
            emit("[ps3] reading vertex buffer %lu failed\n", (unsigned long)i);
            return false;
        }
        if (!ps3geom::swap_vertex_payload(staging, source.vertex_count, source.stride, source.decl, 0))
        {
            emit("[ps3] vertex buffer %lu: declaration does not convert\n", (unsigned long)i);
            return false;
        }

        /* Read the converted positions back on the PPU, which is big-endian
         * like the RSX: the same four bytes give the same float as the GPU
         * fetches. A byte order mistake shows up here, before the first frame,
         * instead of as a triangle soup. */
        unsigned int position_offset = 0;
        bool have_position = false;
        for (const ps3geom::DeclElement& element : source.decl)
        {
            if (element.stream == 0 && element.usage == ps3geom::VertexUsage::Position)
            {
                position_offset = element.offset;
                have_position = true;
                break;
            }
        }
        if (!have_position || position_offset + 12 > source.stride)
        {
            emit("[ps3] vertex buffer %lu has no usable position element\n", (unsigned long)i);
            return false;
        }
        const unsigned char* bytes = static_cast<const unsigned char*>(staging);
        for (u32 vertex = 0; vertex < source.vertex_count; ++vertex)
        {
            const unsigned char* at = bytes + std::size_t(vertex) * source.stride + position_offset;
            for (int axis = 0; axis < 3; ++axis)
            {
                float value = 0.0f;
                std::memcpy(&value, at + axis * 4, sizeof(value));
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

        std::memcpy(target.memory, staging, source.data_size);
        if (rsxAddressToOffset(target.memory, &target.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for vertex buffer %lu\n", (unsigned long)i);
            return false;
        }
        total_uploaded += source.data_size;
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

    /* --- build the draw lists ------------------------------------------- */

    groups.resize(kDrawableGroupCount);
    bool has_bbox = false;
    g_level_min_y = 0.0f;
    g_level_max_y = 0.0f;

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
                g_level_min_y = visual.bb_min[1];
                g_level_max_y = visual.bb_max[1];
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
                if (visual.bb_min[1] < g_level_min_y)
                    g_level_min_y = visual.bb_min[1];
                if (visual.bb_max[1] > g_level_max_y)
                    g_level_max_y = visual.bb_max[1];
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

    for (u32 group = 0; group < groups.size(); ++group)
    {
        /* PS3-DEMO: one colour per geometry kind, so MT0 and MT2 stay
         * distinguishable without any lighting. */
        const float colour[3] = {group == 0 ? 0.72f : 0.45f, group == 0 ? 0.70f : 0.62f,
            group == 0 ? 0.66f : 0.35f};
        const float height_range[4] = {g_level_min_y, g_level_max_y, 0.0f, 0.0f};

        rsxSetFragmentProgramParameter(g_context, g_fpo, g_base_colour_const, colour, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_height_range_const, height_range, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[group], GCM_LOCATION_RSX);

        for (const Draw& draw : groups[group].draws)
        {
            rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, draw.vertex_offset, kVertexStride, 3,
                GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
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
        const float marker_colour[3] = {1.0f, 0.0f, 1.0f};
        const float marker_height[4] = {-1000.0f, -1000.0f, 0.0f, 0.0f}; /* t saturates to 1 */
        rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, identity.m);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_base_colour_const, marker_colour,
            g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_height_range_const, marker_height,
            g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[kMarkerConstant], GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, g_marker_vertex_offset, kVertexStride, 3,
            GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, g_marker_index_offset, kMarkerIndexCount, GCM_INDEX_TYPE_16B,
            GCM_LOCATION_RSX);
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
            emit("[ps3] frame %lu: %.1f fps\n", (unsigned long)frames, (float)frames / elapsed);
            frames = 0;
            last_report = now;
        }
    }

    emit("[ps3] demo finished after %lu frames\n", (unsigned long)total_frames);

    emit("[ps3] Core._destroy()\n");
    Core._destroy();

    return demo_exit(0);
}
