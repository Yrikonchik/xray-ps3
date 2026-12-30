/*
 * Level vertex payload -> the float layout the demo's vertex program binds.
 *
 * level.geom stores 32-byte vertices with the position as float3 but the
 * texcoords as s16 and the UV fraction inside the alpha bytes of two
 * D3DCOLOR elements (see level_textures.h and the engine's
 * src/Common/OGF_GContainer_Vertices.hpp). The RSX can fetch all of that
 * natively - but PSL1GHT exposes only two vertex fetch types
 * (GCM_VERTEX_DATA_TYPE_F32 = 2 and _U8 = 4, see rsx/gcm_sys.h and the
 * NV40TCL_VTXFMT_TYPE_* values in rsx/nv40.h), and neither of them is s16.
 *
 * So the demo converts each vertex buffer into float vertices on the PPU:
 * position + diffuse UV, 20 bytes. That is not a lossy shortcut in any way
 * that matters here - it *shrinks* the geometry (1.17 M vertices: 37.3 MB
 * native -> 23.3 MB float) because the normal, tangent, binormal, colour and
 * lightmap UV are not bound by an unlit demo - and it keeps every byte order
 * and UV question testable on the host instead of on the console.
 *
 * The conversion reads a payload that is in big-endian (RSX) byte order, i.e.
 * after ps3geom::swap_vertex_payload(), which is what the console has in its
 * staging buffer. Every value is assembled from bytes rather than reinterpreted
 * from memory, so the function means the same thing on the big-endian PPU and
 * on a little-endian host - which is what lets tools/level-verify.cpp check it
 * against the real level files. xrCore-free and PSL1GHT-free, like the rest of
 * ps3geom.
 */

#ifndef PS3GEOM_VERTEX_REPACK_H
#define PS3GEOM_VERTEX_REPACK_H

#include "level_format.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps3geom
{
// Position, diffuse UV and lightmap UV of one vertex. 28 bytes, no padding.
struct FloatVertex
{
    float position[3];
    float uv[2];      // diffuse: (tc0 + fraction) / 1024, can exceed one tile
    float uv_lmap[2]; // lightmap: tc1 / 32768, inside one page
};

constexpr std::uint32_t kFloatVertexStride = 28;

static_assert(sizeof(FloatVertex) == kFloatVertexStride, "the vertex program binds 28 bytes per vertex");

// The engine's 24-bit diffuse UV rule
// (r1v_lmap_unpacked::operator= and unpack_tc_base): the s16 texcoord is in
// units of 1/1024 of a texture tile and the fractional bits are the alpha bytes
// of the tangent and binormal D3DCOLOR elements, normalized 0..1 as the vertex
// shader receives D3DCOLOR channels:
//   uv = (tc + alpha_byte / 255.0) * 32 / 32768.
constexpr float kDiffuseUVScale = 32.0f / 32768.0f;

// The lightmap UV (s16_tc_lmap): tc1 is in units of 1/32768 of the page, and a
// vertex without a lightmap gets (0,0) - which is harmless, the sampler is
// bound to a neutral texture for those draws.
constexpr float kLightmapUVScale = 1.0f / 32768.0f;

// Converts one vertex buffer's payload (big-endian / RSX byte order) into float
// vertices.
// `out` is resized to buffer.vertex_count. Fails with a reason in `error` when
// the declaration has no float3 position, no texcoord0, a texcoord type other
// than s16 pairs, an element outside the stride, or a payload shorter than
// vertex_count * stride.
bool repack_vertices(const std::uint8_t* payload, std::size_t size, const VertexBuffer& buffer,
                     std::vector<FloatVertex>& out, std::string& error);

// One tree-model vertex as the flora vertex program needs it: the same position
// as FloatVertex, the model-space diffuse UV (`misc.xy` from the SHORT4
// texcoord, scaled by 1/FTreeVisual_quant = 1/2048 as tree.vs does - model
// vertices are the mu_model_vert layout and carry no tangent/binormal alpha UV
// fraction), plus the **packed normal** (D3DCOLOR, decoded to -1..1 with the
// engine's unpack_normal = 2*v-1), its alpha, which is the per-vertex hemisphere
// base `L_base` (xrRender's tree_wave.vs: `v.nc.w`), and the wind
// rigidity/fraction from TEXCOORD0.z (`v.misc.z`, raw, in units of
// 1/kTreeWindQuant). 40 bytes: position 0, uv 12, normal 20, hemi 32, frac 36.
//
// The vertices are model space; OGF_TREEDEF2 places the instance (see
// tree_model_matrix). Fails when the declaration has no NORMAL D3DCOLOR, i.e.
// the buffer cannot be drawn through the flora program.
struct TreeVertex
{
    float position[3];
    float uv[2];
    float normal[3];
    float hemi;
    float frac; // TEXCOORD0.z: rigid at 0, full displacement at kTreeWindQuant
};

constexpr std::uint32_t kTreeVertexStride = 40;

static_assert(sizeof(TreeVertex) == kTreeVertexStride, "the flora vertex program binds 40 bytes per vertex");

// The engine's per-vertex wind fraction is stored as an s16 in units of
// 1/FTreeVisual_quant; FTreeVisual_quant = 32768 / FTreeVisual_tile = 2048
// (FTreeVisual.h:74-75), and tree_wave.vs scales it by consts.x = 1/quant.
// Measured on l01_escape (docs/ps3/log/2026-10.md step 46): 5..3398 over 279,266 vertices, so the
// engine value can exceed 1 and is deliberately not clamped.
constexpr float kTreeWindQuant = 2048.0f;

// FTreeVisual_tile = 16 -> FTreeVisual_quant = 32768 / 16 = 2048; tree.vs uses
// `(v.misc * consts).xy` for the model UV and `consts.x = 1/2048`.
constexpr float kTreeDiffuseUVScale = 1.0f / 2048.0f;

// Repacks `count` vertices starting at `first` of a tree model out of a payload
// that is already in big-endian order. The range form is what the demo needs:
// tree models share their vertex buffers, and only the models are uploaded to
// the dedicated tree buffer (176 models, not 4,510 instances).
bool repack_tree_vertices(const std::uint8_t* payload, std::size_t size, const VertexBuffer& buffer,
                          std::uint32_t first, std::uint32_t count, std::vector<TreeVertex>& out,
                          std::string& error);

} // namespace ps3geom

#endif // PS3GEOM_VERTEX_REPACK_H
