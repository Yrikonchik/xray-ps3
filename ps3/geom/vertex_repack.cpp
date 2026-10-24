#include "vertex_repack.h"

#include <cstring>

namespace ps3geom
{
namespace
{
const DeclElement* find_element(const std::vector<DeclElement>& decl, VertexUsage usage, std::uint16_t usage_index)
{
    for (const DeclElement& element : decl)
    {
        if (element.stream == 0 && element.usage == usage && element.usage_index == usage_index)
            return &element;
    }
    return nullptr;
}

// The alpha byte of a D3DCOLOR element in native byte order: the value is
// 0xAARRGGBB, so a big-endian word puts the alpha first. In the file (little
// endian) it is the last byte, which is why the payload has to be converted
// before this runs.
unsigned alpha_byte(const std::uint8_t* vertex, const DeclElement* element)
{
    return element != nullptr ? unsigned(vertex[element->offset]) : 0u;
}

/* The payload is in big-endian (RSX) order, so every read here assembles the
 * value from bytes instead of reinterpreting memory: the conversion then means
 * the same thing on the big-endian PPU and on a little-endian host, which is
 * what makes it testable against the real files (tools/level-verify.cpp). */
std::uint32_t read_be32(const std::uint8_t* at)
{
    return (std::uint32_t(at[0]) << 24) | (std::uint32_t(at[1]) << 16) | (std::uint32_t(at[2]) << 8) |
           std::uint32_t(at[3]);
}

std::int16_t read_s16(const std::uint8_t* at)
{
    return static_cast<std::int16_t>(static_cast<std::uint16_t>((std::uint16_t(at[0]) << 8) | std::uint16_t(at[1])));
}

float read_float(const std::uint8_t* at)
{
    const std::uint32_t bits = read_be32(at);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}
} // namespace

bool repack_vertices(const std::uint8_t* payload, std::size_t size, const VertexBuffer& buffer,
                     std::vector<FloatVertex>& out, std::string& error)
{
    error.clear();

    if (payload == nullptr || buffer.stride == 0)
    {
        error = "no payload";
        return false;
    }
    if (size < std::size_t(buffer.vertex_count) * buffer.stride)
    {
        error = "payload shorter than the vertex count";
        return false;
    }

    const DeclElement* const position = find_element(buffer.decl, VertexUsage::Position, 0);
    if (position == nullptr || position->type != VertexType::Float3)
    {
        error = "no float3 position element";
        return false;
    }
    if (std::size_t(position->offset) + 12 > buffer.stride)
    {
        error = "position element outside the stride";
        return false;
    }

    const DeclElement* const texcoord = find_element(buffer.decl, VertexUsage::TexCoord, 0);
    if (texcoord == nullptr)
    {
        error = "no texcoord0 element";
        return false;
    }
    /* s16 pairs, either declared as SHORT2 at 24 or as one SHORT4 covering
     * tc0 and tc1 at 24 (level.geom uses both forms for the same bytes). */
    if (texcoord->type != VertexType::Short2 && texcoord->type != VertexType::Short4)
    {
        error = "texcoord0 is not an s16 pair";
        return false;
    }
    if (std::size_t(texcoord->offset) + 4 > buffer.stride)
    {
        error = "texcoord0 element outside the stride";
        return false;
    }

    /* The fraction byte is the alpha of a D3DCOLOR; any other type would make
     * alpha_byte() read a byte of something else and return a plausible-looking
     * wrong UV, so an unexpected type is refused instead. */
    /* The lightmap UV is texcoord1. level.geom writes it either as its own
     * SHORT2 at 28 or inside one SHORT4 at 24 that covers tc0 and tc1, so the
     * second form is taken from the texcoord0 element's upper half. */
    const DeclElement* lightmap = find_element(buffer.decl, VertexUsage::TexCoord, 1);
    if (lightmap == nullptr && texcoord->type == VertexType::Short4)
    {
        if (std::size_t(texcoord->offset) + 8 > buffer.stride)
        {
            error = "texcoord0 is SHORT4 but the stride ends before texcoord1";
            return false;
        }
        lightmap = texcoord; /* + 4 bytes, handled below */
    }
    else if (lightmap != nullptr &&
             (lightmap->type != VertexType::Short2 || std::size_t(lightmap->offset) + 4 > buffer.stride))
    {
        error = "texcoord1 is not an s16 pair inside the stride";
        return false;
    }

    const DeclElement* const tangent = find_element(buffer.decl, VertexUsage::Tangent, 0);
    const DeclElement* const binormal = find_element(buffer.decl, VertexUsage::Binormal, 0);
    if (tangent != nullptr && (tangent->type != VertexType::D3DColor || std::size_t(tangent->offset) + 4 > buffer.stride))
    {
        error = "tangent is not a D3DCOLOR inside the stride";
        return false;
    }
    if (binormal != nullptr && (binormal->type != VertexType::D3DColor || std::size_t(binormal->offset) + 4 > buffer.stride))
    {
        error = "binormal is not a D3DCOLOR inside the stride";
        return false;
    }

    out.resize(buffer.vertex_count);
    for (std::uint32_t vertex = 0; vertex < buffer.vertex_count; ++vertex)
    {
        const std::uint8_t* const at = payload + std::size_t(vertex) * buffer.stride;
        FloatVertex& target = out[vertex];

        for (int axis = 0; axis < 3; ++axis)
            target.position[axis] = read_float(at + position->offset + axis * 4);

        /* The fraction is a byte per axis, added to the s16 before scaling:
         * uv = (primary + fraction) * 32 / 32768. */
        const float primary_u = float(read_s16(at + texcoord->offset + 0));
        const float primary_v = float(read_s16(at + texcoord->offset + 2));
        const float fraction_u = float(alpha_byte(at, tangent));
        const float fraction_v = float(alpha_byte(at, binormal));

        target.uv[0] = (primary_u + fraction_u) * kDiffuseUVScale;
        target.uv[1] = (primary_v + fraction_v) * kDiffuseUVScale;

        if (lightmap == texcoord)
        {
            /* SHORT4 at 24: tc1 is the upper half of the same element. */
            target.uv_lmap[0] = float(read_s16(at + texcoord->offset + 4)) * kLightmapUVScale;
            target.uv_lmap[1] = float(read_s16(at + texcoord->offset + 6)) * kLightmapUVScale;
        }
        else if (lightmap != nullptr)
        {
            target.uv_lmap[0] = float(read_s16(at + lightmap->offset + 0)) * kLightmapUVScale;
            target.uv_lmap[1] = float(read_s16(at + lightmap->offset + 2)) * kLightmapUVScale;
        }
        else
        {
            target.uv_lmap[0] = 0.0f;
            target.uv_lmap[1] = 0.0f;
        }
    }
    return true;
}

} // namespace ps3geom
