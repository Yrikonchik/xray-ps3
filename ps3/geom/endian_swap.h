/*
 * Little-endian geometry payloads -> the byte order the RSX fetches.
 *
 * level.geom stores its vertex and index payloads little-endian, like every
 * other file the engine reads (the header fields are swapped by
 * level_format.cpp; the payloads are skipped there because a parser has no
 * business rewriting them). The RSX, however, fetches vertex and index data
 * big-endian: PSL1GHT's own graphics sample reorders the bytes of a GIMP RGBA
 * dump from R,G,B,A to A,R,G,B before handing it to
 * GCM_TEXTURE_FORMAT_A8R8G8B8 (samples/graphics/rsxtest/source/main.cpp,
 * loadTexture), which is exactly what a big-endian 32-bit word means. A
 * payload copied to RSX memory unchanged is therefore not the geometry that
 * was uploaded: floats come out with a garbage exponent and 16-bit indices
 * come out byte-swapped.
 *
 * The conversion follows the buffer's own D3D9 declaration instead of assuming
 * a layout, so it is correct for every element type the level files use and
 * keeps working when a renderer binds more than the position.
 *
 * Host-testable: this is plain byte work, no PSL1GHT API involved.
 */

#ifndef PS3GEOM_ENDIAN_SWAP_H
#define PS3GEOM_ENDIAN_SWAP_H

#include "level_format.h"

#include <cstdint>
#include <vector>

namespace ps3geom
{
// Granularity of one declared element: every D3DDECLTYPE is a whole number of
// 16-bit or 32-bit units. Returns false for a type this module cannot convert
// (which is a programming error, not a data error).
bool vertex_element_units(VertexType type, std::uint32_t& unit_bytes, std::uint32_t& unit_count);

// Swap one stream of a packed vertex buffer in place, element by element.
// `stride` and `decl` come from the parsed VertexBuffer. Returns false if an
// element falls outside the stride or has an unknown type; in that case the
// buffer may be partially converted, so callers pass the staging copy.
bool swap_vertex_payload(void* data, std::uint32_t vertex_count, std::uint32_t stride,
    const std::vector<DeclElement>& decl, std::uint16_t stream = 0);

// Swap a u16 index buffer in place (level.geom indices are 16-bit only).
void swap_index_payload(void* data, std::uint32_t index_count);
} // namespace ps3geom

#endif // PS3GEOM_ENDIAN_SWAP_H
