#include "rsx_renderer.h"

#include "stdafx.h"

#include "ps3_render_base.h"

#include <rsx/rsx.h>
#include <sysutil/video.h>

#include <cstring>
#include <malloc.h>
#include <unistd.h>

namespace
{
constexpr u32 kCommandBufferSize = 1u * 1024 * 1024;
constexpr u32 kHostBufferSize = 4u * 1024 * 1024;
constexpr u32 kFrameBufferCount = 2;
constexpr u32 kLabelIndex = 255;
constexpr u32 kClearDepthStencil = 0xffffff00;
constexpr u32 kDefaultClearColour = 0x00101820;

class RsxRender final : public ps3render::RenderBase
{
public:
    ~RsxRender() override { Destroy(); }

    void Create(SDL_Window* /*window*/, u32& dwWidth, u32& dwHeight, float& fWidth_2,
        float& fHeight_2) override
    {
        if (!m_ready)
            init_rsx();
        if (m_ready)
        {
            dwWidth = m_width;
            dwHeight = m_height;
            fWidth_2 = float(m_width) / 2.0f;
            fHeight_2 = float(m_height) / 2.0f;
        }
    }

    void Reset(SDL_Window* window, u32& dwWidth, u32& dwHeight, float& fWidth_2,
        float& fHeight_2) override
    {
        if (!m_ready)
        {
            Create(window, dwWidth, dwHeight, fWidth_2, fHeight_2);
            return;
        }

        // PS3-STUB: video-mode switching on Reset is not implemented yet; keep
        // the active display mode and re-arm the current render target.
        dwWidth = m_width;
        dwHeight = m_height;
        fWidth_2 = float(m_width) / 2.0f;
        fHeight_2 = float(m_height) / 2.0f;
        set_render_target(m_current_fb);
    }

    void OnDeviceCreate(pcstr) override {}

    void Begin() override
    {
        if (!m_ready)
            return;
        set_render_target(m_current_fb);
    }

    void Clear() override
    {
        if (!m_ready)
            return;
        rsxSetClearColor(m_context, m_clear_color);
        rsxSetClearDepthStencil(m_context, kClearDepthStencil);
        rsxClearSurface(m_context,
            GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);
    }

    void End() override
    {
        if (!m_ready)
            return;

        if (!m_first_flip)
        {
            while (gcmGetFlipStatus() != 0)
                usleep(200);
            gcmResetFlipStatus();
        }
        else
        {
            gcmResetFlipStatus();
        }

        const u32 drawn_fb = m_current_fb;
        gcmSetFlip(m_context, (u8)drawn_fb);
        rsxFlushBuffer(m_context);
        gcmSetWaitFlip(m_context);

        m_last_fb = drawn_fb;
        m_current_fb ^= 1;
        set_render_target(m_current_fb);
        m_first_flip = false;
        m_has_flipped = true;
        ++m_frames;
    }

    void Destroy() override
    {
        if (m_context != nullptr)
        {
            if (m_has_flipped)
                gcmSetWaitFlip(m_context);
            rsxFinish(m_context, 1);
            m_context = nullptr;
        }
        /* PS3-STUB: keep the 1 MiB-aligned GCM host/IO buffer allocated for
         * the process lifetime (same as the PSL1GHT samples, ps3_rstest and
         * ps3_demo); the GCM context still references it after rsxFinish(). */
        m_ready = false;
        m_has_flipped = false;
        m_first_flip = true;
        m_current_fb = 0;
        m_last_fb = 0;
        m_label = 1;
        m_width = m_height = m_pitch = m_depth_pitch = 0;
        m_color_bytes = m_depth_bytes = 0;
        m_depth_offset = 0;
        m_color_offset[0] = m_color_offset[1] = 0;
        m_color_buffer[0] = m_color_buffer[1] = nullptr;
        m_depth_buffer = nullptr;
    }

    void get_stats(Ps3RsxStats& out) const
    {
        out.ready = m_ready;
        out.width = m_width;
        out.height = m_height;
        out.pitch = m_pitch;
        out.depth_pitch = m_depth_pitch;
        out.color_bytes = m_color_bytes;
        out.depth_bytes = m_depth_bytes;
        out.color_offset[0] = m_color_offset[0];
        out.color_offset[1] = m_color_offset[1];
        out.depth_offset = m_depth_offset;
        out.host_buffer_bytes = kHostBufferSize;
        out.command_buffer_bytes = kCommandBufferSize;
        out.frames = m_frames;
        out.clear_color = m_clear_color;
    }

    void set_clear_color(u32 argb) { m_clear_color = argb; }

    gcmContextData* context() const { return m_context; }

    bool wait_idle()
    {
        if (m_context == nullptr)
            return false;
        wait_rsx_idle();
        return true;
    }

    bool read_pixel(u32 x, u32 y, u32& argb) const
    {
        if (!m_ready || !m_has_flipped || m_last_fb >= kFrameBufferCount ||
            m_color_buffer[m_last_fb] == nullptr || x >= m_width || y >= m_height)
            return false;
        const u32* pixels = static_cast<const u32*>(m_color_buffer[m_last_fb]);
        argb = pixels[static_cast<std::size_t>(y) * (m_pitch / 4) + x];
        return true;
    }

    bool read_pixels(u32* dst, u32 dst_stride_pixels) const
    {
        if (!m_ready || !m_has_flipped || m_last_fb >= kFrameBufferCount ||
            m_color_buffer[m_last_fb] == nullptr || dst == nullptr ||
            dst_stride_pixels < m_width)
            return false;
        const u32* pixels = static_cast<const u32*>(m_color_buffer[m_last_fb]);
        const u32 src_stride = m_pitch / 4;
        for (u32 y = 0; y < m_height; ++y)
            std::memcpy(dst + std::size_t(y) * dst_stride_pixels,
                pixels + std::size_t(y) * src_stride, std::size_t(m_width) * sizeof(u32));
        return true;
    }

private:
    void wait_rsx_idle()
    {
        rsxSetWriteBackendLabel(m_context, kLabelIndex, m_label);
        rsxSetWaitLabel(m_context, kLabelIndex, m_label);
        ++m_label;
        rsxSetWriteBackendLabel(m_context, kLabelIndex, m_label);
        rsxFlushBuffer(m_context);
        while (*(vu32*)gcmGetLabelAddress(kLabelIndex) != m_label)
            usleep(30);
        ++m_label;
    }

    bool configure_video()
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
            if (videoGetResolutionAvailability(VIDEO_PRIMARY, candidate, VIDEO_ASPECT_AUTO, 0) != 1)
                continue;
            resolution = {};
            if (videoGetResolution(candidate, &resolution) != 0)
                continue;
            if (resolution.width == 0 || resolution.height == 0)
                continue;
            resolution_id = candidate;
            found = true;
            break;
        }
        if (!found)
            return false;

        videoConfiguration config = {};
        config.resolution = (u8)resolution_id;
        config.format = VIDEO_BUFFER_FORMAT_XRGB;
        config.aspect = VIDEO_ASPECT_AUTO;
        config.pitch = (u32)resolution.width * 4;
        if (videoConfigure(VIDEO_PRIMARY, &config, nullptr, 0) != 0)
            return false;

        videoState state = {};
        if (videoGetState(VIDEO_PRIMARY, 0, &state) != 0)
            return false;

        m_width = resolution.width;
        m_height = resolution.height;
        m_pitch = m_width * 4;
        m_depth_pitch = m_width * 4;
        return true;
    }

    void set_render_target(u32 index)
    {
        gcmSurface surface = {};
        surface.colorFormat = GCM_SURFACE_X8R8G8B8;
        surface.colorTarget = GCM_SURFACE_TARGET_0;
        surface.colorLocation[0] = GCM_LOCATION_RSX;
        surface.colorOffset[0] = m_color_offset[index];
        surface.colorPitch[0] = m_pitch;

        for (u32 i = 1; i < GCM_MAX_MRT_COUNT; ++i)
        {
            surface.colorLocation[i] = GCM_LOCATION_RSX;
            surface.colorOffset[i] = 0;
            surface.colorPitch[i] = 64;
        }

        surface.depthFormat = GCM_SURFACE_ZETA_Z24S8;
        surface.depthLocation = GCM_LOCATION_RSX;
        surface.depthOffset = m_depth_offset;
        surface.depthPitch = m_depth_pitch;

        surface.type = GCM_SURFACE_TYPE_LINEAR;
        surface.antiAlias = GCM_SURFACE_CENTER_1;
        surface.width = (u16)m_width;
        surface.height = (u16)m_height;
        surface.x = 0;
        surface.y = 0;
        rsxSetSurface(m_context, &surface);
    }

    void init_rsx()
    {
        if (m_host_buffer == nullptr)
            m_host_buffer = memalign(1024 * 1024, kHostBufferSize);
        if (m_host_buffer == nullptr)
            return;

        if (rsxInit(&m_context, kCommandBufferSize, kHostBufferSize, m_host_buffer) != 0)
        {
            m_context = nullptr;
            Destroy();
            return;
        }

        if (!configure_video())
        {
            Destroy();
            return;
        }

        wait_rsx_idle();
        gcmSetFlipMode(GCM_FLIP_VSYNC);

        m_color_bytes = m_height * m_pitch;
        m_depth_bytes = m_height * m_depth_pitch;

        for (u32 i = 0; i < kFrameBufferCount; ++i)
        {
            m_color_buffer[i] = rsxMemalign(64, m_color_bytes);
            if (m_color_buffer[i] == nullptr ||
                rsxAddressToOffset(m_color_buffer[i], &m_color_offset[i]) != 0)
            {
                Destroy();
                return;
            }
            gcmSetDisplayBuffer((u8)i, m_color_offset[i], m_pitch, (u16)m_width, (u16)m_height);
        }

        m_depth_buffer = rsxMemalign(64, m_depth_bytes);
        if (m_depth_buffer == nullptr ||
            rsxAddressToOffset(m_depth_buffer, &m_depth_offset) != 0)
        {
            Destroy();
            return;
        }

        m_current_fb = 0;
        m_first_flip = true;
        m_has_flipped = false;
        m_ready = true;
        set_render_target(m_current_fb);
    }

    gcmContextData* m_context = nullptr;
    void* m_host_buffer = nullptr;
    void* m_color_buffer[kFrameBufferCount] = {};
    void* m_depth_buffer = nullptr;
    u32 m_color_offset[kFrameBufferCount] = {};
    u32 m_depth_offset = 0;
    u32 m_width = 0;
    u32 m_height = 0;
    u32 m_pitch = 0;
    u32 m_depth_pitch = 0;
    u32 m_color_bytes = 0;
    u32 m_depth_bytes = 0;
    u32 m_current_fb = 0;
    u32 m_last_fb = 0;
    u32 m_label = 1;
    u32 m_frames = 0;
    u32 m_clear_color = kDefaultClearColour;
    bool m_ready = false;
    bool m_first_flip = true;
    bool m_has_flipped = false;
};

class RsxRendererModule final : public RendererModule
{
public:
    const xr_vector<std::pair<pcstr, int>>& ObtainSupportedModes() override
    {
        static xr_vector<std::pair<pcstr, int>> modes = { { "renderer_ps3_rsx", 0 } };
        return modes;
    }
    bool CheckGameRequirements() override { return true; }
    void SetupEnv(pcstr) override
    {
        GEnv.Render = &m_render;
        GEnv.RenderFactory = &m_factory;
    }
    void ClearEnv() override
    {
        GEnv.Render = nullptr;
        GEnv.RenderFactory = nullptr;
    }

    RsxRender& render() { return m_render; }

private:
    RsxRender m_render;
    ps3render::RenderFactoryStub m_factory;
};

RsxRendererModule* g_module = nullptr;
} // namespace

RendererModule* GetPs3RsxRendererModule()
{
    static RsxRendererModule module;
    g_module = &module;
    return &module;
}

void ps3RsxGetStats(Ps3RsxStats& out)
{
    out = {};
    if (g_module != nullptr)
        g_module->render().get_stats(out);
}

void ps3RsxSetClearColor(unsigned int argb)
{
    if (g_module != nullptr)
        g_module->render().set_clear_color(argb);
}

gcmContextData* ps3RsxGetContext()
{
    return g_module != nullptr ? g_module->render().context() : nullptr;
}

bool ps3RsxWaitIdle()
{
    return g_module != nullptr && g_module->render().wait_idle();
}

bool ps3RsxReadPixel(unsigned int x, unsigned int y, unsigned int& argb)
{
    return g_module != nullptr && g_module->render().read_pixel(x, y, argb);
}

bool ps3RsxReadPixels(unsigned int* dst, unsigned int dst_stride_pixels)
{
    return g_module != nullptr && g_module->render().read_pixels(dst, dst_stride_pixels);
}
