/*
 * PS3 RSX clear-screen test - milestone 3.
 *
 * Purpose: prove that the RSX path works at all on the target console before
 * any engine code goes near it. The program brings up a 720p (or SD) video
 * mode, initialises an RSX context, allocates two frame buffers plus a depth
 * buffer in RSX memory, then clears the screen to red, green, blue and white,
 * flipping after each, and exits.
 *
 * Everything is taken from the PSL1GHT graphics sample flow
 * ($PS3DEV/build/PSL1GHT/samples/graphics/rsxtest): videoGetResolution* /
 * videoConfigure, rsxInit, gcmSetDisplayBuffer, rsxSetSurface, rsxSetClearColor,
 * rsxClearSurface, gcmSetFlip. No shaders are involved, so no Cg toolkit.
 *
 * Memory budget (720p):
 *   2 x 1280x720 XRGB8 colour  = 7.0 MiB  (RSX memory)
 *   1 x 1280x720 Z24S8 depth   = 3.5 MiB  (RSX memory)
 *   4 MiB host buffer          = 4.0 MiB  (main memory, RSX command stream)
 *
 * Output goes to stdout (TTY / RPCS3 log) and to the first writable file of
 * kLogCandidates, same as the xrCore link test.
 */
#include <ppu-types.h>

#include <rsx/rsx.h>
#include <sys/process.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>

#include <cstdarg>
#include <cstdio>

#include <malloc.h>
#include <unistd.h>

/* 1000 is the normal priority; 256 KiB of stack is plenty for this. */
SYS_PROCESS_PARAM(1000, 0x40000)

namespace
{
constexpr u32 kLabelIndex = 255;                /* GCM label slot, as in the sample */
constexpr u32 kCommandBufferSize = 0x80000;     /* 512 KiB, PSL1GHT's default */
constexpr u32 kHostBufferSize = 4u * 1024 * 1024;
constexpr u32 kFrameBufferCount = 2;
constexpr u32 kHoldMilliseconds = 2000;
constexpr u32 kClearColourDepth = 0xffffff00;   /* depth 1.0, stencil 0 */

const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_rstest.log",
    "/dev_usb000/ps3_rstest.log",
    "/dev_usb001/ps3_rstest.log",
    "ps3_rstest.log",
};

gcmContextData* g_context = nullptr;

u32 g_display_width = 0;
u32 g_display_height = 0;
u32 g_color_pitch = 0;
u32 g_color_offset[kFrameBufferCount] = {};
u32 g_depth_pitch = 0;
u32 g_depth_offset = 0;

u32 g_current_frame_buffer = 0;
bool g_first_flip = true;
u32 g_label_value = 1;

bool g_running = true;
std::FILE* g_log = nullptr;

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
            emit("[ps3] log file: %s\n", path);
            return;
        }
    }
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

/* --- video -------------------------------------------------------------- */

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
        const s32 available =
            videoGetResolutionAvailability(VIDEO_PRIMARY, candidate, VIDEO_ASPECT_AUTO, 0);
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

    const char* aspect = "auto";
    if (state.displayMode.aspect == VIDEO_ASPECT_16_9)
        aspect = "16:9";
    else if (state.displayMode.aspect == VIDEO_ASPECT_4_3)
        aspect = "4:3";

    emit("[ps3] video: %ux%u %s, pitch %u\n",
        (unsigned)g_display_width, (unsigned)g_display_height, aspect,
        (unsigned)config.pitch);
    return true;
}

/* --- setup -------------------------------------------------------------- */

bool init_rsx(void* host_buffer)
{
    const s32 result = rsxInit(&g_context, kCommandBufferSize, kHostBufferSize, host_buffer);
    if (result != 0)
    {
        emit("[ps3] rsx: rsxInit failed (%d)\n", result);
        return false;
    }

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

        gcmSetDisplayBuffer((u8)i, g_color_offset[i], g_color_pitch,
            (u16)g_display_width, (u16)g_display_height);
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
        (unsigned)(g_display_height * g_color_pitch),
        (unsigned)(g_display_height * g_depth_pitch),
        (unsigned)g_color_pitch);
    return true;
}

void clear_frame(u32 argb)
{
    rsxSetClearColor(g_context, argb);
    rsxSetClearDepthStencil(g_context, kClearColourDepth);
    rsxClearSurface(g_context, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A |
                                 GCM_CLEAR_S | GCM_CLEAR_Z);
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

void hold(u32 milliseconds)
{
    constexpr u32 kStep = 50;
    for (u32 elapsed = 0; elapsed < milliseconds; elapsed += kStep)
    {
        sysUtilCheckCallback();
        usleep(kStep * 1000);
    }
}

void sysutil_callback(u64 status, u64 param, void* userdata)
{
    (void)param;
    (void)userdata;

    if (status == SYSUTIL_EXIT_GAME)
        g_running = false;
}
} // namespace

int main()
{
    open_log();

    void* host_buffer = memalign(1024 * 1024, kHostBufferSize);
    if (host_buffer == nullptr)
    {
        emit("[ps3] out of memory for the %u MiB host buffer\n",
            (unsigned)(kHostBufferSize / (1024 * 1024)));
        return 1;
    }

    emit("[ps3] host buffer: %u MiB at %p\n",
        (unsigned)(kHostBufferSize / (1024 * 1024)), host_buffer);

    if (!init_rsx(host_buffer))
        return 1;

    sysUtilRegisterCallback(0, sysutil_callback, nullptr);

    set_render_target(g_current_frame_buffer);

    static const struct
    {
        u32 argb;
        const char* name;
    } kFrames[] =
    {
        {0x00ff0000, "red"},
        {0x0000ff00, "green"},
        {0x000000ff, "blue"},
        {0x00ffffff, "white"},
    };

    for (const auto& frame : kFrames)
    {
        if (!g_running)
            break;

        clear_frame(frame.argb);
        flip();

        emit("[ps3] cleared %s (0x%08x)\n", frame.name, (unsigned)frame.argb);
        hold(kHoldMilliseconds);
    }

    emit("[ps3] rsx test finished\n");

    gcmSetWaitFlip(g_context);
    rsxFinish(g_context, 1);

    if (g_log != nullptr)
    {
        std::fclose(g_log);
        g_log = nullptr;
    }
    return 0;
}
