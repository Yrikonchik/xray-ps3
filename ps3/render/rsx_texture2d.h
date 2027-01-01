/*
 * Shared PS3 RSX 2D texture upload helpers.
 *
 * The DDS parser, mip-chain layout and payload byte-order rules live in
 * ps3/tex (host-tested by tools/dds-selftest.cpp); this module performs the
 * GPU side: parse an in-memory .dds, convert the payload to the RSX byte
 * order, repack the chain into the RSX's linear layout, allocate RSX-local
 * memory and describe the result for basic shader sampling.
 *
 * 2D textures and six-face cubemaps are supported; cubemap faces are packed
 * in DDS face order (+X,-X,+Y,-Y,+Z,-Z) with the 128-byte face alignment the
 * RSX requires.
 */
#ifndef PS3_RENDER_RSX_TEXTURE2D_H
#define PS3_RENDER_RSX_TEXTURE2D_H

#include <rsx/rsx.h>

#include <cstddef>
#include <cstdint>

namespace ps3render
{
struct Texture2D
{
    u32 offset = 0;
    u32 pitch = 0;
    u16 width = 0;
    u16 height = 0;
    u16 mip_count = 1;
    u16 max_lod = 0;
    u8 gcm_format = GCM_TEXTURE_FORMAT_A8R8G8B8;
    bool cubemap = false;
};

// Parses a complete in-memory .dds (128-byte header + pixel data) and uploads
// its RSX-supported 2D format. If the header claims more mip levels than the
// file actually contains, the upload falls back to level 0 and reports
// mip_count=1 (matching the demo's robustness rule). Returns false and sets
// *error to a static reason on failure.
bool upload_dds_texture(gcmContextData* context, const std::uint8_t* data, std::size_t size,
    Texture2D& out, const char** error);

// Uploads one level-0 A8R8G8B8 texture from a little-endian DDS payload
// (BGRA bytes), converting through ps3tex::swap_payload().
bool upload_a8r8g8b8_texture(gcmContextData* context, const void* dds_payload, std::size_t size,
    u16 width, u16 height, Texture2D& out, const char** error);
} // namespace ps3render

#endif // PS3_RENDER_RSX_TEXTURE2D_H
