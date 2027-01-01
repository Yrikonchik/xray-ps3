/*
 * R1 level material classification for the proper-port renderer.
 *
 * The level's fsL_SHADERS entries are "shader/texture_list". The R1 shader
 * names select alpha-test, blend state, fog and sorting behaviour (derived
 * from the R1 shader scripts and shaders.xr records recorded in docs/ps3/):
 *
 *  - flora\* and any *aref* name: alpha-tested at 0.5;
 *  - def_shaders\def_trans* and def_shaders\def_refl_trans*: alpha blend,
 *    strict back-to-front sorting;
 *  - effects\wallmarkblend: alpha blend;
 *  - effects\lightplanes: additive blend, fog off;
 *  - effects\wallmarkmult: multiply blend;
 *  - everything else: opaque.
 *
 * The module is xrCore-free and PSL1GHT-free so the renderer and host tools
 * can share it.
 */
#ifndef PS3_RENDER_LEVEL_MATERIAL_H
#define PS3_RENDER_LEVEL_MATERIAL_H

#include <cstdint>
#include <string>

namespace ps3render
{
enum class LevelBlend : std::uint8_t
{
    opaque = 0,
    alpha,
    add,
    multiply,
};

struct LevelMaterial
{
    LevelBlend blend = LevelBlend::opaque;
    bool alpha_test = false;
    bool fog = true;
    bool strict_sort = false;
};

LevelMaterial classify_level_material(const std::string& shader_entry);

const char* level_blend_name(LevelBlend blend);
} // namespace ps3render

#endif // PS3_RENDER_LEVEL_MATERIAL_H
