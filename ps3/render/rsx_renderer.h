/*
 * PS3 RSX renderer module (bring-up).
 *
 * Implements the RendererModule contract with a real PSL1GHT video + RSX
 * device: two X8R8G8B8 display buffers and a Z24S8 depth buffer in RSX memory,
 * VSync flips, and a clear pass. Geometry/shaders are not part of this slice
 * yet; IRender::Begin/Clear/End drive the real RSX frame loop.
 */
#pragma once

class RendererModule;

RendererModule* GetPs3RsxRendererModule();

struct Ps3RsxStats
{
    bool ready;
    unsigned int width;
    unsigned int height;
    unsigned int pitch;
    unsigned int depth_pitch;
    unsigned int color_bytes;
    unsigned int depth_bytes;
    unsigned int color_offset[2];
    unsigned int depth_offset;
    unsigned int host_buffer_bytes;
    unsigned int command_buffer_bytes;
    unsigned int frames;
    unsigned int clear_color;
};

/* Test/bring-up helpers outside the engine's IRender contract. */
void ps3RsxGetStats(Ps3RsxStats& out);
void ps3RsxSetClearColor(unsigned int argb);
struct _gcmCtxData;
struct _gcmCtxData* ps3RsxGetContext();
bool ps3RsxWaitIdle();
bool ps3RsxReadPixel(unsigned int x, unsigned int y, unsigned int& argb);
// Copies the last presented framebuffer (native word 0xAARRGGBB) into `dst`
// with `dst_stride_pixels` words per row. Used by the opt-in debug screenshots.
bool ps3RsxReadPixels(unsigned int* dst, unsigned int dst_stride_pixels);
