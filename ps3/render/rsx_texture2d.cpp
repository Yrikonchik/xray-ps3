#include "rsx_texture2d.h"

#include "rsx_texture.h"
#include "dds.h"
#include "chain.h"

#include <rsx/rsx.h>

#include <cstring>
#include <vector>

namespace ps3render
{
namespace
{
bool fail(const char** error, const char* reason)
{
    if (error != nullptr)
        *error = reason;
    return false;
}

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
} // namespace

bool upload_dds_texture(gcmContextData* context, const std::uint8_t* data, std::size_t size,
    Texture2D& out, const char** error)
{
    out = {};
    if (error != nullptr)
        *error = nullptr;
    if (context == nullptr)
        return fail(error, "null RSX context");
    if (data == nullptr)
        return fail(error, "no DDS data");

    ps3tex::Header header;
    const char* reason = nullptr;
    if (!ps3tex::parse_header(data, size, header, &reason))
        return fail(error, reason != nullptr ? reason : "DDS header parse failed");

    const ps3tex::RsxFormat format = ps3tex::rsx_format(header.format);
    const u8 gcm_format = gcm_texture_format(format);
    if (gcm_format == 0)
        return fail(error, "DDS format has no RSX equivalent");

    ps3tex::ChainLayout layout;
    if (!ps3tex::chain_layout(header, layout, &reason))
        return fail(error, reason != nullptr ? reason : "DDS chain layout failed");

    // A file whose header claims more mip levels than it stores falls back to
    // level 0 instead of being dropped.
    if (std::uint64_t(header.data_offset) + layout.dds_total > size)
    {
        ps3tex::Header level0 = header;
        level0.mip_count = 1;
        if (!ps3tex::chain_layout(level0, layout, &reason))
            return fail(error, reason != nullptr ? reason : "DDS level-0 layout failed");
        if (std::uint64_t(level0.data_offset) + layout.dds_total > size)
            return fail(error, "DDS level-0 payload is truncated");
        header = level0;
    }

    // RSX cubemap faces are 128-byte aligned (GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET,
    // gcm_sys.h). ps3tex::chain_layout packs faces tightly, which satisfies
    // this for the game's power-of-two sky cubes; reject an unaligned cube
    // instead of letting the hardware address the wrong face offset.
    if (header.cubemap && layout.face_count == 6 &&
        (layout.face_size % GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET) != 0)
        return fail(error, "cubemap face size is not 128-byte aligned");

    std::vector<std::uint8_t> staging(layout.dds_total);
    std::memcpy(staging.data(), data + header.data_offset, layout.dds_total);

    const u32 swap_unit = ps3tex::rsx_swap_unit(header.format);
    if (swap_unit != 0 &&
        ps3tex::swap_payload(staging.data(), staging.size(), swap_unit) != staging.size())
        return fail(error, "DDS payload is not a whole number of byte-swap units");

    void* memory = rsxMemalign(128, layout.total);
    if (memory == nullptr)
        return fail(error, "out of RSX memory for DDS texture");
    if (!ps3tex::repack_chain(layout, staging.data(), staging.size(), static_cast<std::uint8_t*>(memory),
            layout.total, &reason))
        return fail(error, reason != nullptr ? reason : "DDS chain repack failed");

    Texture2D texture;
    texture.pitch = layout.pitch;
    texture.width = static_cast<u16>(header.width);
    texture.height = static_cast<u16>(header.height);
    texture.mip_count = static_cast<u16>(layout.level_count);
    texture.max_lod = texture.mip_count > 0 ? static_cast<u16>(texture.mip_count - 1) : 0;
    texture.gcm_format = gcm_format;
    texture.cubemap = header.cubemap;
    if (rsxAddressToOffset(memory, &texture.offset) != 0)
        return fail(error, "rsxAddressToOffset failed for DDS texture");

    out = texture;
    rsxInvalidateTextureCache(context, GCM_INVALIDATE_TEXTURE);
    return true;
}

bool upload_a8r8g8b8_texture(gcmContextData* context, const void* dds_payload, std::size_t size,
    u16 width, u16 height, Texture2D& out, const char** error)
{
    out = {};
    if (error != nullptr)
        *error = nullptr;
    if (context == nullptr)
        return fail(error, "null RSX context");
    if (dds_payload == nullptr || width == 0 || height == 0)
        return fail(error, "invalid texture arguments");
    const std::size_t expected = static_cast<std::size_t>(width) * height * 4;
    if (size != expected)
        return fail(error, "texture payload size mismatch");

    std::vector<std::uint8_t> converted(static_cast<const std::uint8_t*>(dds_payload),
        static_cast<const std::uint8_t*>(dds_payload) + size);
    if (ps3tex::swap_payload(converted.data(), converted.size(), 4) != converted.size())
        return fail(error, "texture payload is not a whole number of 4-byte texels");

    void* memory = rsxMemalign(128, static_cast<u32>(size));
    if (memory == nullptr)
        return fail(error, "out of RSX memory for texture");
    std::memcpy(memory, converted.data(), size);

    Texture2D texture;
    texture.pitch = static_cast<u32>(width) * 4;
    texture.width = width;
    texture.height = height;
    texture.mip_count = 1;
    texture.max_lod = 0;
    texture.gcm_format = GCM_TEXTURE_FORMAT_A8R8G8B8;
    if (rsxAddressToOffset(memory, &texture.offset) != 0)
        return fail(error, "rsxAddressToOffset failed for texture");
    out = texture;
    rsxInvalidateTextureCache(context, GCM_INVALIDATE_TEXTURE);
    return true;
}
} // namespace ps3render
