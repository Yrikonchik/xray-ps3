/*
 * Milestone 6 demo (branch ps3-demo): textured l01_escape geometry on RSX.
 *
 * The level format and texture work is finished on master (ps3/geom, ps3/tex,
 * docs/ps3/CURRENT.md), so this program only does the presentation:
 *
 *   1. video + RSX context + two frame buffers + a depth buffer,
 *   2. xrCore brings up the locator, which finds the game's .db archives,
 *   3. `level` (4 MB) is read whole and parsed for the visual -> container and
 *      shader references, `level.geom` (57 MB) is streamed and its 19 vertex
 *      buffers are converted to the demo's float layout (position + diffuse UV,
 *      20 bytes) and its 10 index buffers copied into RSX memory,
 *   4. the level's own diffuse textures (DXT1/3/5, straight from the archive
 *      bytes, byte order fixed up for the RSX) are uploaded with their level-0
 *      mip only,
 *   5. MT0 and MT2 leaf visuals are drawn from merged index buffers (one per
 *      vertex buffer + shader): the vertex attribute offset is
 *      (vb_offset + v_base * stride) and the index range is the visual's
 *      [i_base, i_base + i_count), rebased by v_base. MT2 draws pick one LOD
 *      window per visual from the camera distance, MT0 draws the whole range.
 *   6. MT7/MT11 trees are model-space models shared by many instances, placed by
 *      their OGF_TREEDEF2 matrix: one draw per instance (surviving the engine's
 *      SSA rule), with the matrix folded into the MVP constant. They get the
 *      engine's per-vertex flora lighting (tree_wave.vs formula) from a dedicated
 *      40-byte vertex buffer, their own vertex/fragment programs and the
 *      per-instance c_scale/c_bias/c_sun constants (docs/ps3/log/2026-10.md
 *      steps 36-39). The buffer's 4th float is the parsed wind fraction, not yet
 *      displaced: the wind was measured on hardware to cost more than its
 *      0.334 px of motion at this orbit, so it is deferred (docs/ps3/log/2026-10.md
 *      steps 46-48).
 *   7. the weather's R1 sky cube (sky\sky_19_cube, six DXT1 faces) is drawn
 *      first as one full-screen ray triangle with the sky2 rule, depth test and
 *      write off (docs/ps3/log/2026-11.md step 50).
 *   8. both level passes apply the R1 weather fog (docs/ps3/log/2026-10.md
 *      step 41): a per-vertex linear factor from the camera depth, the weather
 *      colour and the engine's near/far relation, with the demo's view distance;
 *      `effects\lightplanes` is unfogged per its SDK `fog(false)`
 *      (docs/ps3/log/2026-12.md step 55).
 *   9. the level's blended materials (def_trans*, wallmarkblend, lightplanes)
 *      are drawn in the transparent pass with the R1 blend states
 *      (docs/ps3/log/2026-10.md step 44); strict-sorted def_trans* items go
 *      back-to-front by distance, non-strict wallmarkblend/lightplanes go first
 *      by SSA (docs/ps3/log/2026-12.md step 56). The level fragment program
 *      outputs the diffuse alpha.
 *  10. the camera orbits the level's own bounding box (auto-orbit, or PS3 pad
 *      control: rotate/height/zoom/reset/quit); an untouched run exits after
 *      kDemoSeconds, an interacted run exits on Start (docs/ps3/log/2026-12.md
 *      step 59).
 *      Triangle toggles a near-level free/player camera with yaw/pitch and
 *      horizontal movement/height controls (PS3-DEMO: 70, DEMO.md 27).
 *
 * Deliberately not done yet (each is a later step, see docs/ps3/DEMO.md):
 *   - backface culling (both faces are drawn),
 *   - per-visual culling for MT0: its draws are merged groups, so the engine's
 *     "too small to draw" rule is only applied to MT2 and the trees.
 *
 * Memory budget (720p), measured against the meter in the log:
 *   2 x 3.5 MiB colour + 3.5 MiB depth      = 10.5 MiB RSX
 *   geometry: 23.3 MiB float vertices + 18.4 MiB indices = 41.7 MiB RSX
 *     + 11.17 MB (10.65 MiB) dedicated tree vertices (279,266 x 40 B)
 *   textures: 254 base textures with their mip chains (34.3 MiB at level 0,
 *     measured on hardware, plus ~25 % for the smaller levels) + 768 KiB for
 *     the six-face sky cube. The lightmaps are not uploaded yet (DEMO.md 2b)
 *     and would add ~26 MiB.
 *   1 MiB command buffer + 8 MiB host       = 9 MiB main
 *   level (4 MB) + 8 MiB stream window + 4 MiB texture staging
 *     + 2 MiB geometry staging + 1.31 MiB float vertices
 *     + 11.17 MB (10.65 MiB) tree vertex staging = 30.0 MiB main
 *
 * Output goes to stdout and /dev_hdd0/tmp/ps3_demo.log.
 */
#include <ppu-types.h>

#include <io/pad.h>
#include <rsx/rsx.h>
#include <sys/process.h>
#include <sysutil/sysutil.h>
#include <sysutil/video.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <malloc.h>
#include <time.h>
#include <unistd.h>

#include "Common/Platform.hpp"

#include <SDL.h>

#include "xrCore.h"
#include "LocatorAPI.h"
#include "FS.h"
#include "xrCore/xr_ini.h"
#include "Include/xrAPI/xrAPI.h"
#include "xrSound/Sound.h"
#include "ps3_memory_info.h"
#include "stream_reader.h"

#include "level_format.h"
#include "level_sounds.h"
#include "level_textures.h"
#include "endian_swap.h"
#include "vertex_repack.h"
#include "dds.h"
#include "chain.h"
#include "rsx_texture.h"
#ifdef XRAY_PS3_SCREENSHOTS
#include "screenshot.h"
#endif

/* raw2h output: RSX microcode, compiled from ps3/demo/shaders/demo.{vcg,fcg}.
 * The generated headers have no extern "C", so the arrays are declared here. */
extern "C"
{
    extern const std::uint8_t demo_vpo[];
    extern const std::uint8_t demo_fpo[];
    extern const std::uint8_t tree_vpo[];
    extern const std::uint8_t tree_fpo[];
    extern const std::uint8_t tree_baked_vpo[];
    extern const std::uint8_t sky_vpo[];
    extern const std::uint8_t sky_fpo[];
}

SYS_PROCESS_PARAM(1000, 0x40000)

namespace
{
constexpr u32 kLabelIndex = 255;
constexpr u32 kCommandBufferSize = 1u * 1024 * 1024;
constexpr u32 kHostBufferSize = 8u * 1024 * 1024;

/* PS3-DEMO: bring-up aid. SDL_GetTicks() has 1 ms resolution, which is too coarse
 * to split a 33 ms frame; CLOCK_MONOTONIC is the PPU timebase (ps3compat), so it
 * is exact enough to average. */
u64 now_us()
{
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000ull + (u64)ts.tv_nsec / 1000ull;
}
constexpr u32 kFrameBufferCount = 2;
constexpr u32 kClearColourDepth = 0xffffff00;
constexpr u32 kClearColour = 0x00101820;
constexpr u32 kDemoSeconds = 60;
/* The demo's own vertex layout (ps3/geom/vertex_repack.h): position float3 at
 * byte 0, diffuse UV float2 at byte 12. level.geom's native 32-byte vertex
 * cannot be bound: PSL1GHT exposes only F32 and U8 vertex fetch types, and the
 * texcoord is s16 with the UV fraction inside two D3DCOLOR elements. */
/* PS3-DEMO: 2a - the native 32-byte vertex is repacked, see the comment above. */
constexpr u32 kVertexStride = ps3geom::kFloatVertexStride;
/* PS3-DEMO: 18 - the dedicated tree vertex layout (docs/ps3/log/2026-10.md step 37). */
constexpr u32 kTreeVertexStride = ps3geom::kTreeVertexStride;

/* Two buffers per texture: the .dds chain as stored (tightly packed) and the
 * RSX image (every level padded to the level-0 pitch). Largest in the game is a
 * 2048x2048 DXT5 with 12 levels: 5.6 MiB stored, 8.4 MiB in the RSX layout. */
constexpr u32 kTextureStagingBytes = 8u * 1024 * 1024;
constexpr u32 kTextureImageBytes = 16u * 1024 * 1024;

/* MT_NORMAL and MT_PROGRESSIVE: the two types whose vertices are baked world
 * space (docs/ps3/log/2026-10.md, milestone 5 step 5). MT2 is drawn through its
 * LOD windows. */
constexpr std::uint8_t kNormalType = 0;
constexpr std::uint8_t kProgressiveType = 2;
/* PS3-DEMO: 12 - MT_TREE_ST and MT_TREE_PM. Not just trees: the level puts
 * static props, corpses, walls and vehicles here too. They are drawn as
 * instanced models, so they are not in the merged groups - but their shader
 * entries do need their textures uploaded. */
constexpr std::uint8_t kInstancedTypes[] = {7, 11};
constexpr std::uint8_t kDrawableTypes[] = {kNormalType, kProgressiveType};
constexpr u32 kDrawableGroupCount = sizeof(kDrawableTypes) / sizeof(kDrawableTypes[0]);

/* Every visual type the demo actually draws (merged + instanced). */
bool is_drawn_type(std::uint8_t type)
{
    for (std::uint8_t drawable : kDrawableTypes)
        if (type == drawable)
            return true;
    for (std::uint8_t instanced : kInstancedTypes)
        if (type == instanced)
            return true;
    return false;
}

/* PS3-DEMO: 13/20 - which materials the fragment program alpha-tests. The
 * engine decides from the shader/blender: def_aref* uses an alpha reference,
 * flora* is alpha-tested foliage. Blended materials (def_trans*, wallmarkblend,
 * lightplanes) are handled by material_blend below, not by an alpha test. */
bool material_alpha_test(const std::string& name)
{
    if (name.compare(0, 6, "flora\\") == 0)
        return true;
    return name.find("aref") != std::string::npos;
}

/* PS3-DEMO: 20 - the R1 blend modes of the level's transparent materials.
 *
 * Derived from the SDK, not guessed:
 *  - `def_shaders\def_trans` / `def_trans_v`: the compiled `shaders.xr` record
 *    says "Alpha-Blend" (and "Alpha-blend" for def_trans_v), i.e.
 *    SRC_ALPHA / INV_SRC_ALPHA with depth write off.
 *  - `effects\wallmarkblend`: r1/effects_wallmarkblend.s:
 *    blend(srcalpha, invsrcalpha), zb(true,false).
 *  - `effects\lightplanes`: r1/effects_lightplanes.s:
 *    blend(srcalpha, one), zb(true,false), fog(false).
 *  - `effects\wallmarkmult` is zero/src-color, but it does not occur in
 *    l01_escape; kept for completeness.
 * Everything else is opaque. The level's glass is `def_trans/glas\...`, so it
 * follows the def_trans rule. */
enum class BlendMode : std::uint8_t
{
    opaque = 0,
    alpha,
    add,
    multiply
};

BlendMode material_blend(const std::string& name)
{
    if (name.compare(0, 21, "def_shaders\\def_trans") == 0)
        return BlendMode::alpha;
    if (name.compare(0, 26, "def_shaders\\def_refl_trans") == 0)
        return BlendMode::alpha;
    if (name.compare(0, 21, "effects\\wallmarkblend") == 0)
        return BlendMode::alpha;
    if (name.compare(0, 19, "effects\\lightplanes") == 0)
        return BlendMode::add;
    if (name.compare(0, 20, "effects\\wallmarkmult") == 0)
        return BlendMode::multiply;
    return BlendMode::opaque;
}

/* PS3-DEMO: 20/23 - the SDK state `effects_lightplanes.s` sets `fog(false)`;
 * those glow cards must keep their texture colour through the weather fog.
 * Every other material in the demo keeps the R1 fog. The fog factor is
 * dot(float4(pos, 1), fog_plane); (0,0,0,1) makes it exactly 1 (clear). */
bool material_fog(const std::string& name)
{
    if (name.compare(0, 19, "effects\\lightplanes") == 0)
        return false;
    return true;
}

/* PS3-DEMO: 20/24 - the shader `sorting(priority, strict)` flags, from the
 * runtime sources: the compiled shaders.xr records for def_trans* have
 * Priority 2, Strict sorting 1; the r1 scripts effects_lightplanes.s,
 * effects_wallmarkblend.s and effects_wallmarkmult.s have sorting(2, false).
 * Strict elements go into R_dsgraph's mapSorted, drawn back-to-front by
 * distance after the non-strict priority groups; non-strict blended elements
 * stay in priority group 1 (render_graph) and are ordered front-to-back by
 * SSA within their pass. */
bool material_strict_sort(const std::string& name)
{
    if (name.compare(0, 21, "def_shaders\\def_trans") == 0)
        return true;
    if (name.compare(0, 26, "def_shaders\\def_refl_trans") == 0)
        return true;
    return false;
}

/* Defined below; set_blend_mode is only called from the draw loop. */
extern gcmContextData* g_context;

void set_blend_mode(BlendMode mode)
{
    switch (mode)
    {
    case BlendMode::opaque:
        rsxSetBlendEnable(g_context, GCM_FALSE);
        break;
    case BlendMode::alpha:
        rsxSetBlendEnable(g_context, GCM_TRUE);
        rsxSetBlendFunc(g_context, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA,
            GCM_ONE_MINUS_SRC_ALPHA);
        break;
    case BlendMode::add:
        rsxSetBlendEnable(g_context, GCM_TRUE);
        rsxSetBlendFunc(g_context, GCM_SRC_ALPHA, GCM_ONE, GCM_ONE, GCM_ONE);
        break;
    case BlendMode::multiply:
        rsxSetBlendEnable(g_context, GCM_TRUE);
        rsxSetBlendFunc(g_context, GCM_ZERO, GCM_SRC_COLOR, GCM_ZERO, GCM_SRC_ALPHA);
        break;
    }
}

/* Fragment-program constant buffers: one per colour group (the colour is
 * rewritten between MT0 and MT2, and the GPU may still be reading the first).
 * The tree and sky passes have their own programs and buffers (PS3-DEMO: 18/22),
 * so they are not in this array. */
constexpr u32 kFragmentConstantCount = kDrawableGroupCount;

/* PS3-DEMO: 5 - the orbit radius. 1.10 x the level extent put the camera ~2.9 km
 * out; the engine's own SSA discard then leaves a few thousand triangles on
 * screen (docs/ps3/log/2026-10.md step 26). 0.60 x came next; with MT0 culled
 * per visual (docs/ps3/log/2026-10.md step 32)
 * the frame at 0.60 x is only 242 k triangles, so the orbit is 0.45 x:
 * 1,193 m from the centre, ~683 k triangles at the measured budget, and three
 * times as many tree instances survive the discard as at 0.60 x. */
constexpr float kOrbitFactor = 0.45f;

/* PS3-DEMO: 59 - controllable orbit camera with the PS3 pad. An untouched run
 * keeps the old automatic orbit (0.25 rad/s) and 60 s exit, so screenshot and
 * automated runs are unchanged. Any camera control takes over manually and
 * keeps the demo alive until Start. */
constexpr float kOrbitAutoSpeed = 0.25f;
constexpr float kOrbitTurnSpeed = 1.4f;    // rad/s at full left-stick X
constexpr float kOrbitHeightSpeed = 0.7f;  // height_factor per second at full Y
constexpr float kOrbitZoomSpeed = 1.2f;    // log-radius per second at full Y
constexpr float kOrbitMinFactor = 0.08f;   // closest orbit: 0.08 x extent
constexpr float kOrbitMaxFactor = 0.90f;   // farthest orbit: 0.90 x extent
constexpr float kOrbitMinHeight = 0.05f;   // eye height in units of orbit radius
constexpr float kOrbitMaxHeight = 1.50f;
constexpr float kOrbitInitialHeight = 0.45f;
constexpr float kPadDeadzone = 0.18f;

/* PS3-DEMO: 70 - toggleable free/player camera (DEMO.md 27). The untouched
 * orbit camera stays the default; Triangle detaches to a near-ground free
 * camera with no collision, and Triangle returns to the orbit state. The spawn
 * is a host-measured l01_escape terrain vertex near the level centre
 * (-55.8 -3.2 88.9), 1.7 m above it (the engine's player eye height), facing
 * +X toward the level centre (yaw -90 deg). Input map in free mode:
 *   left stick / D-pad    move forward/back/strafe (horizontal, yaw-relative)
 *   right stick           look yaw/pitch (pitch clamped to +/-85 deg)
 *   R1 / L1               ascend / descend
 *   R2 / L2               fast (x8) / slow (x0.25) movement
 *   Cross                 reset to the spawn position/yaw/pitch
 *   Triangle              back to the orbit camera
 *   Start                 exit
 * The movement is clamped to the level bbox with a small margin, nothing more:
 * there is no terrain/collision query and no gravity. */
constexpr float kFreeSpawnGround[3] = {-55.8f, -3.2f, 88.9f};
constexpr float kFreeEyeHeight = 1.7f;
constexpr float kFreeSpawnPosition[3] = {kFreeSpawnGround[0],
    kFreeSpawnGround[1] + kFreeEyeHeight, kFreeSpawnGround[2]};
constexpr float kFreeSpawnYaw = -3.14159265f * 0.5f;
constexpr float kFreeMoveSpeed = 20.0f;       // m/s at full deflection
constexpr float kFreeFastSpeed = 160.0f;      // m/s while R2 is held
constexpr float kFreeSlowSpeed = 5.0f;        // m/s while L2 is held
constexpr float kFreeVerticalSpeed = 12.0f;   // m/s while R1/L1 is held
constexpr float kFreeLookSpeed = 1.6f;        // rad/s at full right stick
constexpr float kFreePitchLimit = 85.0f * 3.14159265f / 180.0f;
constexpr float kFreeBoundMarginFactor = 0.05f; // bbox margin, in level extents
constexpr float kFreeMaxHeightFactor = 0.50f;   // max y above bbox_max, x extent

enum class CameraMode : std::uint8_t
{
    orbit = 0,
    free_camera
};

/* PS3-DEMO: 12 - a hard cap on tree instances, independent of the engine's SSA
 * rule (which is shared code and applies where a draw is one visual). The cap is
 * the demo's safety net for the frame budget, not engine behaviour: at the 0.6 x
 * orbit the SSA rule already removes everything past ~2 km, so this removes
 * nothing today and only bounds the worst case. */
constexpr float kTreeMaxDistance = 2000.0f;

/* PS3-DEMO: 26 - static tree bake budget and the baked vertex layout. The
 * budget is RSX memory for baked vertices; the per-instance u16 index buffer
 * adds 2,086 KiB for the l01_escape selection (16,348 KiB vertices), so the
 * total step is ~18 MiB and leaves ~53 MiB of the 256 MiB RSX free
 * (docs/ps3/log/2026-12.md step 69). Vertex: world position 3f, diffuse UV 2f,
 * prelit R1 flora colour
 * 3f = 32 bytes; the existing tree.fcg consumes it unchanged. */
constexpr std::size_t kTreeBakeBudgetBytes = 16u * 1024u * 1024u;
struct BakedTreeVertex
{
    float position[3];
    float uv[2];
    float color[3];
};
constexpr u32 kBakedTreeVertexStride = 32;
static_assert(sizeof(BakedTreeVertex) == kBakedTreeVertexStride, "the baked tree vertex program binds 32 bytes per vertex");

/* PS3-DEMO: 13 - the alpha test threshold for materials that need one (foliage
 * cards, alpha-reference surfaces). The engine gets the flag from the shader /
 * blender; without a shader library the demo reads the level's shader name. */
constexpr float kAlphaTestRef = 0.5f;

/* PS3-DEMO: 24 - diffuse detail (DEMO.md 24). The R1 detail pass
 * (r1/lmap_dt.vs + lmap_dt.ps + r1/common.h:calc_detail) is:
 *
 *   dt_params = (scale, scale, scale, 1 / r__dtex_range)
 *   r__dtex_range = 50       (xrRender/TextureDescrManager.cpp:11)
 *   d      = distance(world, eye) * dt_params.w
 *   dtl    = min(d * d, 1)
 *   dt_mul = 1 - dtl
 *   dt_add = 0.5 * dtl
 *   detail = tex2D(s_detail, tc * dt_params.xy) * dt_mul + dt_add
 *   final  = (light * base * 2) * detail * 2
 *
 * The non-detail lmap.ps path is the same with dt_mul = 0 and dt_add = 0.5
 * (detail * 2 = 1). The scale and detail map come from the texture's
 * textures.ltx association (step 65/66; the SDK `.thm` files carry the same
 * data). The terrain fallback is used only if textures.ltx is missing:
 * terrain\terrain_escape -> detail\detail_grnd_grass, scale 144 (step 63).
 *
 * The engine range 50 m is tuned for a ~1.7 m player eye; the demo scales it
 * to 0.2 x the level extent (~484 m for l01_escape), like the fog distance
 * (DEMO.md 19), so the orbit camera sees detail while the default orbit
 * stays neutral. */
constexpr const char* kTerrainDetailBase = "terrain\\terrain_escape";
constexpr const char* kTerrainDetailTexture = "detail\\detail_grnd_grass";
constexpr float kTerrainDetailScale = 144.0f;
constexpr float kDetailEngineRange = 50.0f;
constexpr float kDetailRangeFactor = 0.2f;

/* PS3-DEMO: 24 - 1 / detail fade range, set after the demo extent is known. */
float g_detail_inv_range = 1.0f / kDetailEngineRange;

constexpr u32 kNoTexture = 0xffffffffu;

/* PS3-DEMO: 18 - the flora lighting environment (docs/ps3/log/2026-10.md step 39).
 *
 * l01_escape names the `default` weather set (gamedata/config/game_maps_single.ltx)
 * but the demo has no clock, so this is one documented preset: [default_weather_09]
 * (09:00) in gamedata/config/weathers/weather_default.ltx of the X-Ray SDK 0.4.
 * The values are read, not derived:
 *
 *   ambient    = 0.0775, 0.07,   0.0725
 *   hemi_color = 0.775,  0.7,    0.725, 1.0
 *   sun_color  = 0.50,   0.47,   0.415
 *   sun_dir    = -24.0,  291
 *
 * `sun_dir` is (altitude, heading) in degrees. Environment_misc.cpp:341 does
 * sun_dir.setHP(deg2rad(sunVec.y), deg2rad(sunVec.x)), and _vector3::setHP
 * (utils/xrMiscMath/vector.cpp:415) is
 *   x = -cos(pitch)*sin(heading), y = sin(pitch), z = cos(pitch)*cos(heading).
 * The shaders use -L_sun_dir_w, so the light comes from the opposite side; with
 * this preset that is (0.8529, -0.4067, 0.3274) -> (-0.8529, 0.4067, -0.3274). */
constexpr float kEnvAmbient[3] = {0.0775f, 0.07f, 0.0725f};
constexpr float kEnvHemi[4] = {0.775f, 0.7f, 0.725f, 1.0f};
constexpr float kEnvSun[3] = {0.50f, 0.47f, 0.415f};
constexpr float kEnvSunAltitude = -24.0f;
constexpr float kEnvSunHeading = 291.0f;

/* The R1 tree constants (FTreeVisual.cpp:56-66,148-163): Load halves both
 * _5color blocks, Render multiplies them by ps_r__Tree_SBC = 1.5, and only the
 * R1 bias adds env.ambient. c_sun is (scale.sun, bias.sun) - the shader's x/y. */
constexpr float kTreeScale = 1.5f * 0.5f;
constexpr float kDegToRad = 3.14159265f / 180.0f;

void tree_lighting_constants(const float scale[5], const float bias[5], float c_scale[4],
    float c_bias[4], float c_sun[2])
{
    for (int i = 0; i < 3; ++i)
    {
        c_scale[i] = kTreeScale * scale[i];
        c_bias[i] = kTreeScale * bias[i] + kEnvAmbient[i];
    }
    c_scale[3] = kTreeScale * scale[3];
    c_bias[3] = kTreeScale * bias[3];
    c_sun[0] = kTreeScale * scale[4];
    c_sun[1] = kTreeScale * bias[4];
}

void environment_sun_dir(float altitude_degrees, float heading_degrees, float out[3])
{
    const float pitch = altitude_degrees * kDegToRad;
    const float heading = heading_degrees * kDegToRad;
    out[0] = -std::cos(pitch) * std::sin(heading);
    out[1] = std::sin(pitch);
    out[2] = std::cos(pitch) * std::cos(heading);
}

/* PS3-DEMO: 19/20 - R1 fog (docs/ps3/log/2026-10.md steps 41-42).
 *
 * The weather preset is the same [default_weather_09]: fog_color
 * 0.478/0.506/0.545, fog_density 0.9, fog_distance 350. R1's DX9 fog stage
 * multiplies the colour by ps_r1_fog_luminance = 1.1
 * (dxEnvironmentRender.cpp:213-218). That is the engine's screen colour. Step
 * 42 could not use it because the demo had no sky and it read as a cyan band on
 * the dark clear colour, so it mixed 50/50 with the clear colour and reduced
 * that to a neutral grey.
 *
 * Step 50 draws the real sky cube, so the stand-in is gone: the weather
 * fog_color is the horizon colour the cube was authored against, and the
 * engine's own relation (weather colour x 1.1) is now the fog colour. The
 * density and distance relation below are still the engine's.
 *
 * The demo cannot use the weather's 350 m distance: the orbit is 1.19 km from
 * the centre and the level is 2.42 km across. A host probe over all 7,782
 * drawable visuals and tree instances, triangle-weighted over 32 orbit angles:
 *
 *   weather_09 350 m    mean fog factor 0.1 %, 99.7 % fully fogged
 *   extent      2.42 km mean 54.8 %,          0.0 % fully fogged
 *   2*extent    4.83 km mean 82.1 %,          0.0 % fully fogged, 1.7 % clear
 *
 * 2*extent was the original demo scale; PS3-DEMO 74 pulls it in to 0.7*extent
 * and culls geometry wholly beyond fog_far. The engine's near/far relation is
 * kept exactly:
 *   fog_near = (1-density)*0.85*distance, fog_far = 0.99*distance
 * (Environment_misc.cpp:509-510). */
constexpr float kFogWeather[3] = {0.478f, 0.506f, 0.545f};
constexpr float kFogLuminance = 1.1f;
constexpr float kFogColour[3] = {kFogWeather[0] * kFogLuminance, kFogWeather[1] * kFogLuminance,
    kFogWeather[2] * kFogLuminance};
constexpr float kFogDensity = 0.9f;
/* PS3-DEMO: 74 - fog distance pulled in from 2 x extent (4.83 km) to 0.7 x
 * extent (1.69 km, far plane 1.68 km) at the user's request, and anything
 * whose bounding sphere lies completely beyond the fog far plane is culled:
 * it is 100 % fog-coloured and therefore invisible. Host probe at the default
 * 0.45 x orbit, azimuth 0: 215 of 3,272 drawable MT0/MT2 visuals and 32,970 of
 * 1,340,015 triangles (2.5 %) are beyond the far plane and culled. */
constexpr float kFogDistanceScale = 0.7f;

/* PS3-DEMO: 22 - default_weather_09 sky_color.
 *
 * weather_default.ltx is a ShoC-style weather file (`environment.ltx` maps
 * `default -> sect_default_weather`), and CEnvDescriptor::load() halves
 * sky_color when `old_style` is set (Environment_misc.cpp:297-299).
 * Environment_misc.cpp:581 doubles it again for env_color, which confirms the
 * halving is deliberate. The sky shader therefore sees 0.5,0.5,0.5 for the
 * file's 1,1,1; with sky2.ps's *2 the net result is exactly one cube texture,
 * not two. Step 50's first console frame used 1,1,1 and clipped to white. */
constexpr float kSkyConfigColour[3] = {1.0f, 1.0f, 1.0f};
constexpr float kSkyOldStyleScale = 0.5f;
constexpr float kSkyColour[3] = {kSkyConfigColour[0] * kSkyOldStyleScale,
    kSkyConfigColour[1] * kSkyOldStyleScale, kSkyConfigColour[2] * kSkyOldStyleScale};

/* Linear fog in view depth, as D3D's vertex fog stage does:
 *   factor = (far - dot(p - eye, forward)) / (far - near)
 *          = dot(float4(p, 1), fog_plane)
 * so the vertex shaders need only one dot and the fragment pass does the lerp. */
void fog_plane_from_camera(const float eye[3], const float target[3], float near_plane, float far_plane,
    float out[4])
{
    float forward[3] = {target[0] - eye[0], target[1] - eye[1], target[2] - eye[2]};
    const float length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
        forward[2] * forward[2]);
    if (length < 1.0e-6f)
    {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return;
    }
    const float inv = 1.0f / (far_plane - near_plane);
    float dot_eye = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
    {
        forward[axis] /= length;
        out[axis] = -forward[axis] * inv;
        dot_eye += eye[axis] * forward[axis];
    }
    out[3] = (far_plane + dot_eye) * inv;
}

const char* const kLogCandidates[] =
{
    "/dev_hdd0/tmp/ps3_demo.log",
    "/dev_usb000/ps3_demo.log",
    "/dev_usb001/ps3_demo.log",
    "ps3_demo.log",
};

const char* const kFsLtx = "/dev_hdd0/tmp/xrtest/fsgame.ltx";
const char* const kCmdLine = "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx";
/* PS3-DEMO: 3 - the level name defaults to l01_escape; the diagnostic build
 * option XRAY_PS3_DEMO_LEVEL can override it for a second-scene check. */
#ifndef XRAY_PS3_DEMO_LEVEL
#define XRAY_PS3_DEMO_LEVEL "l01_escape"
#endif
const char* const kLevelDirName = XRAY_PS3_DEMO_LEVEL;

gcmContextData* g_context = nullptr;

u32 g_display_width = 0;
u32 g_display_height = 0;
u32 g_color_pitch = 0;
u32 g_color_offset[kFrameBufferCount] = {};
/* PPU mapping of the colour buffers; the optional debug screenshot writer reads
 * the current frame through these. */
void* g_color_buffer[kFrameBufferCount] = {};
u32 g_depth_pitch = 0;
u32 g_depth_offset = 0;

u32 g_current_frame_buffer = 0;
bool g_first_flip = true;
u32 g_label_value = 1;

bool g_running = true;
std::FILE* g_log = nullptr;
#ifdef XRAY_PS3_SCREENSHOTS
std::string g_log_path;
#endif

/* PS3-DEMO: 59 - pad state. ioPadGetData fills padData only on a change; keep
 * the last non-empty report so held buttons/sticks stay active between events. */
bool g_pad_initialized = false;
bool g_pad_connected = false;
s32 g_pad_port = -1;
padData g_pad_state = {};
u32 g_pad_buttons = 0;
u32 g_pad_prev_buttons = 0;
u32 g_pad_log_tick = 0;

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

/* --- PS3 pad input and the controllable orbit camera (docs/ps3/log/2026-12.md step 59) --- */

struct CameraOrbit
{
    float angle = 0.0f;
    float radius_factor = kOrbitFactor;
    float height_factor = kOrbitInitialHeight;
    bool auto_orbit = true;
    bool interactive = false;
};

/* PS3-DEMO: 70 - free/player camera state (DEMO.md 27). */
struct FreeCamera
{
    float position[3] = {kFreeSpawnPosition[0], kFreeSpawnPosition[1], kFreeSpawnPosition[2]};
    float yaw = kFreeSpawnYaw;
    float pitch = 0.0f;
    bool initialized = false;
};

void reset_free_camera(FreeCamera& free)
{
    free.position[0] = kFreeSpawnPosition[0];
    free.position[1] = kFreeSpawnPosition[1];
    free.position[2] = kFreeSpawnPosition[2];
    free.yaw = kFreeSpawnYaw;
    free.pitch = 0.0f;
    free.initialized = true;
}

void log_free_camera(const char* what, const FreeCamera& free)
{
    emit("[ps3] camera: %s: pos (%.1f %.1f %.1f), yaw %.1f deg, pitch %.1f deg\n", what,
        free.position[0], free.position[1], free.position[2], free.yaw * 180.0f / 3.14159265f,
        free.pitch * 180.0f / 3.14159265f);
}

/* PS3-DEMO: 70a - PSL1GHT's PAD_CTRL_* constants are two 8-bit per-byte
 * masks (digital1 and digital2), so ORing both into one u32 aliases buttons:
 * kPadStart and kPadR1 are both 1<<3, UP/TRIANGLE both 1<<4, and
 * so on. Pressing R1 was therefore read as Start + ascend and exited the demo.
 * The demo uses its own unique bit per physical button in this edge mask. */
enum PadButtonBit : u32
{
    kPadLeft = 1u << 0,
    kPadDown = 1u << 1,
    kPadRight = 1u << 2,
    kPadUp = 1u << 3,
    kPadStart = 1u << 4,
    kPadR3 = 1u << 5,
    kPadL3 = 1u << 6,
    kPadSelect = 1u << 7,
    kPadSquare = 1u << 8,
    kPadCross = 1u << 9,
    kPadCircle = 1u << 10,
    kPadTriangle = 1u << 11,
    kPadR1 = 1u << 12,
    kPadL1 = 1u << 13,
    kPadR2 = 1u << 14,
    kPadL2 = 1u << 15
};

u32 pad_button_mask(const padData& pad)
{
    u32 mask = 0;
    if (pad.BTN_LEFT) mask |= kPadLeft;
    if (pad.BTN_DOWN) mask |= kPadDown;
    if (pad.BTN_RIGHT) mask |= kPadRight;
    if (pad.BTN_UP) mask |= kPadUp;
    if (pad.BTN_START) mask |= kPadStart;
    if (pad.BTN_R3) mask |= kPadR3;
    if (pad.BTN_L3) mask |= kPadL3;
    if (pad.BTN_SELECT) mask |= kPadSelect;
    if (pad.BTN_SQUARE) mask |= kPadSquare;
    if (pad.BTN_CROSS) mask |= kPadCross;
    if (pad.BTN_CIRCLE) mask |= kPadCircle;
    if (pad.BTN_TRIANGLE) mask |= kPadTriangle;
    if (pad.BTN_R1) mask |= kPadR1;
    if (pad.BTN_L1) mask |= kPadL1;
    if (pad.BTN_R2) mask |= kPadR2;
    if (pad.BTN_L2) mask |= kPadL2;
    return mask;
}

float pad_deadzone(float value)
{
    const float magnitude = std::fabs(value);
    if (magnitude <= kPadDeadzone)
        return 0.0f;
    const float scaled = (magnitude - kPadDeadzone) / (1.0f - kPadDeadzone);
    return value < 0.0f ? -scaled : scaled;
}

float pad_axis(u32 raw)
{
    float value = ((float)raw - 128.0f) / 127.0f;
    if (value < -1.0f)
        value = -1.0f;
    if (value > 1.0f)
        value = 1.0f;
    return pad_deadzone(value);
}

bool init_pad()
{
    const s32 result = ioPadInit(7);
    if (result != 0)
    {
        emit("[ps3] pad: ioPadInit(7) failed (%d)\n", (int)result);
        return false;
    }
    g_pad_initialized = true;
    emit("[ps3] pad: ioPadInit(7) ok, waiting for a controller\n");
    return true;
}

void poll_pad()
{
    if (!g_pad_initialized)
        return;

    padInfo info = {};
    if (ioPadGetInfo(&info) != 0)
        return;

    s32 port = -1;
    for (u32 i = 0; i < MAX_PADS; ++i)
    {
        if (info.status[i])
        {
            port = (s32)i;
            break;
        }
    }
    if (port < 0)
    {
        if (g_pad_connected)
        {
            emit("[ps3] pad: controller disconnected\n");
            g_pad_connected = false;
            g_pad_port = -1;
            g_pad_state = {};
            g_pad_buttons = 0;
            g_pad_prev_buttons = 0;
        }
        return;
    }

    if (!g_pad_connected || g_pad_port != port)
    {
        g_pad_connected = true;
        g_pad_port = port;
        g_pad_state = {};
        g_pad_buttons = 0;
        g_pad_prev_buttons = 0;
        ioPadClearBuf((u32)port);
        emit("[ps3] pad: controller connected on port %d\n", (int)port);
    }

    padData fresh = {};
    if (ioPadGetData((u32)port, &fresh) == 0 && fresh.len != 0)
    {
        g_pad_state = fresh;
        g_pad_buttons = pad_button_mask(fresh);
    }
}

/* PS3-DEMO: 70 - applies one frame of camera input; returns false when Start
 * asks to exit. Triangle toggles the free/player camera; the orbit path keeps
 * its step-59 input map and messages unchanged. */
bool update_camera(CameraOrbit& orbit, FreeCamera& free, CameraMode& mode,
    const float bbox_min[3], const float bbox_max[3], float extent, float dt, u32 now_ms)
{
    float yaw = 0.0f;
    float height = 0.0f;
    float zoom = 0.0f;
    float free_forward = 0.0f;
    float free_strafe = 0.0f;
    float free_vertical = 0.0f;
    float free_look_yaw = 0.0f;
    float free_look_pitch = 0.0f;
    bool free_fast = false;
    bool free_slow = false;
    bool quit = false;

    if (g_pad_connected)
    {
        const padData& pad = g_pad_state;
        const u32 pressed = g_pad_buttons & ~g_pad_prev_buttons;
        g_pad_prev_buttons = g_pad_buttons;

        if (pressed & kPadTriangle)
        {
            orbit.interactive = true;
            if (mode == CameraMode::orbit)
            {
                mode = CameraMode::free_camera;
                if (!free.initialized)
                    reset_free_camera(free);
                emit("[ps3] camera: mode free/player (Triangle)\n");
                log_free_camera("free camera", free);
            }
            else
            {
                mode = CameraMode::orbit;
                emit("[ps3] camera: mode orbit (Triangle): angle %.1f deg, radius %.2f x extent, "
                     "height %.2f x radius, auto %d\n",
                    orbit.angle * 180.0f / 3.14159265f, orbit.radius_factor, orbit.height_factor,
                    orbit.auto_orbit ? 1 : 0);
            }
        }

        if (mode == CameraMode::orbit)
        {
            /* Raw PS3 sticks are 0..255 with 128 centred; up is 0, so negate V. */
            const float lx = pad_axis((u32)pad.ANA_L_H);
            const float ly = -pad_axis((u32)pad.ANA_L_V);
            const float ry = -pad_axis((u32)pad.ANA_R_V);
            yaw = lx;
            height = ly;
            zoom = ry;

            if (g_pad_buttons & kPadRight) yaw += 1.0f;
            if (g_pad_buttons & kPadLeft) yaw -= 1.0f;
            if (g_pad_buttons & kPadUp) height += 1.0f;
            if (g_pad_buttons & kPadDown) height -= 1.0f;
            if (g_pad_buttons & (kPadR1 | kPadR2)) zoom += 1.0f;
            if (g_pad_buttons & (kPadL1 | kPadL2)) zoom -= 1.0f;

            yaw = std::max(-1.0f, std::min(1.0f, yaw));
            height = std::max(-1.0f, std::min(1.0f, height));
            zoom = std::max(-1.0f, std::min(1.0f, zoom));

            if (yaw != 0.0f || height != 0.0f || zoom != 0.0f)
            {
                if (orbit.auto_orbit)
                {
                    orbit.auto_orbit = false;
                    emit("[ps3] pad: manual camera control, auto-orbit off\n");
                }
                orbit.interactive = true;
            }

            if (pressed & kPadSquare)
            {
                orbit.auto_orbit = !orbit.auto_orbit;
                orbit.interactive = true;
                emit("[ps3] pad: auto-orbit %s\n", orbit.auto_orbit ? "on" : "off");
            }
            if (pressed & kPadCross)
            {
                orbit.angle = 0.0f;
                orbit.radius_factor = kOrbitFactor;
                orbit.height_factor = kOrbitInitialHeight;
                orbit.auto_orbit = true;
                orbit.interactive = true;
                emit("[ps3] pad: camera reset\n");
            }
            if (pressed & kPadStart)
            {
                emit("[ps3] pad: Start pressed, exiting\n");
                quit = true;
            }

            if ((yaw != 0.0f || height != 0.0f || zoom != 0.0f) &&
                now_ms - g_pad_log_tick >= 1000)
            {
                emit("[ps3] pad: L(%u,%u) R(%u,%u) -> yaw %.2f height %.2f zoom %.2f; "
                     "camera angle %.1f deg, radius %.2f x extent, height %.2f x radius, auto %d\n",
                    (unsigned)pad.ANA_L_H, (unsigned)pad.ANA_L_V, (unsigned)pad.ANA_R_H,
                    (unsigned)pad.ANA_R_V, yaw, height, zoom, orbit.angle * 180.0f / 3.14159265f,
                    orbit.radius_factor, orbit.height_factor, orbit.auto_orbit ? 1 : 0);
                g_pad_log_tick = now_ms;
            }
        }
        else
        {
            const float lx = pad_axis((u32)pad.ANA_L_H);
            const float ly = -pad_axis((u32)pad.ANA_L_V);
            const float rx = pad_axis((u32)pad.ANA_R_H);
            const float ry = -pad_axis((u32)pad.ANA_R_V);
            free_forward = ly;
            free_strafe = lx;
            free_look_yaw = rx;
            free_look_pitch = ry;

            if (g_pad_buttons & kPadUp) free_forward += 1.0f;
            if (g_pad_buttons & kPadDown) free_forward -= 1.0f;
            if (g_pad_buttons & kPadRight) free_strafe += 1.0f;
            if (g_pad_buttons & kPadLeft) free_strafe -= 1.0f;
            if (g_pad_buttons & kPadR1) free_vertical += 1.0f;
            if (g_pad_buttons & kPadL1) free_vertical -= 1.0f;
            free_fast = (g_pad_buttons & kPadR2) != 0;
            free_slow = (g_pad_buttons & kPadL2) != 0;

            free_forward = std::max(-1.0f, std::min(1.0f, free_forward));
            free_strafe = std::max(-1.0f, std::min(1.0f, free_strafe));
            free_look_yaw = std::max(-1.0f, std::min(1.0f, free_look_yaw));
            free_look_pitch = std::max(-1.0f, std::min(1.0f, free_look_pitch));
            free_vertical = std::max(-1.0f, std::min(1.0f, free_vertical));

            const bool moving = free_forward != 0.0f || free_strafe != 0.0f || free_vertical != 0.0f ||
                free_look_yaw != 0.0f || free_look_pitch != 0.0f;
            if (moving)
                orbit.interactive = true;

            if (pressed & kPadCross)
            {
                reset_free_camera(free);
                orbit.interactive = true;
                emit("[ps3] pad: camera reset (free/player)\n");
                log_free_camera("free camera", free);
            }
            if (pressed & kPadStart)
            {
                emit("[ps3] pad: Start pressed, exiting\n");
                quit = true;
            }

            if (moving && now_ms - g_pad_log_tick >= 1000)
            {
                emit("[ps3] pad: free L(%u,%u) R(%u,%u) -> move %.2f/%.2f up %.2f look %.2f/%.2f; "
                     "pos (%.1f %.1f %.1f), yaw %.1f deg, pitch %.1f deg, fast %d slow %d\n",
                    (unsigned)pad.ANA_L_H, (unsigned)pad.ANA_L_V, (unsigned)pad.ANA_R_H,
                    (unsigned)pad.ANA_R_V, free_forward, free_strafe, free_vertical, free_look_yaw,
                    free_look_pitch, free.position[0], free.position[1], free.position[2],
                    free.yaw * 180.0f / 3.14159265f, free.pitch * 180.0f / 3.14159265f,
                    free_fast ? 1 : 0, free_slow ? 1 : 0);
                g_pad_log_tick = now_ms;
            }
        }
    }
    else
    {
        g_pad_prev_buttons = 0;
    }

    if (mode == CameraMode::orbit)
    {
        if (orbit.auto_orbit)
            orbit.angle += kOrbitAutoSpeed * dt;
        orbit.angle += yaw * kOrbitTurnSpeed * dt;
        orbit.height_factor = std::max(kOrbitMinHeight,
            std::min(kOrbitMaxHeight, orbit.height_factor + height * kOrbitHeightSpeed * dt));
        orbit.radius_factor = std::max(kOrbitMinFactor,
            std::min(kOrbitMaxFactor, orbit.radius_factor * std::exp(-zoom * kOrbitZoomSpeed * dt)));
    }
    else
    {
        /* PS3-DEMO: 75 - left-handed X-Ray world: at yaw -90 deg forward is +X
         * and camera-right is cross(up, forward) = -Z, so stick-right (+X)
         * must decrease yaw to turn toward -Z (the camera's right), and
         * stick-left must increase it. */
        free.yaw -= free_look_yaw * kFreeLookSpeed * dt;
        while (free.yaw > 3.14159265f)
            free.yaw -= 2.0f * 3.14159265f;
        while (free.yaw < -3.14159265f)
            free.yaw += 2.0f * 3.14159265f;
        free.pitch = std::max(-kFreePitchLimit,
            std::min(kFreePitchLimit, free.pitch + free_look_pitch * kFreeLookSpeed * dt));

        float speed = kFreeMoveSpeed;
        if (free_fast)
            speed = kFreeFastSpeed;
        else if (free_slow)
            speed = kFreeSlowSpeed;
        const float sin_yaw = std::sin(free.yaw);
        const float cos_yaw = std::cos(free.yaw);
        /* forward = (-sin yaw, sin pitch, cos yaw), horizontal move only;
         * right = cross(up, forward) = (cos yaw, 0, sin yaw) in the
         * left-handed X-Ray world. */
        free.position[0] += (-sin_yaw * free_forward + cos_yaw * free_strafe) * speed * dt;
        free.position[2] += (cos_yaw * free_forward + sin_yaw * free_strafe) * speed * dt;
        free.position[1] += free_vertical * kFreeVerticalSpeed * dt;

        const float margin = extent * kFreeBoundMarginFactor;
        const float min_y = bbox_min[1] + 0.5f;
        const float max_y = bbox_max[1] + extent * kFreeMaxHeightFactor;
        free.position[0] = std::max(bbox_min[0] - margin, std::min(bbox_max[0] + margin, free.position[0]));
        free.position[1] = std::max(min_y, std::min(max_y, free.position[1]));
        free.position[2] = std::max(bbox_min[2] - margin, std::min(bbox_max[2] + margin, free.position[2]));
    }
    return !quit;
}

void open_log()
{
    for (const char* path : kLogCandidates)
    {
        g_log = std::fopen(path, "w");
        if (g_log != nullptr)
        {
#ifdef XRAY_PS3_SCREENSHOTS
            g_log_path = path;
#endif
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

    /* The refresh rates the display reports matter here: a capture card that only
     * offers 30 Hz makes every flip wait 33 ms, which looks exactly like a slow
     * renderer. VIDEO_REFRESH_* are bits (video.h:52-56). */
    const u16 rates = state.displayMode.refreshRates;
    emit("[ps3] video: %ux%u, pitch %u, resolution id %u, scan %u, refresh mask 0x%02x (%s%s%s%s)\n",
        (unsigned)g_display_width, (unsigned)g_display_height, (unsigned)config.pitch,
        (unsigned)state.displayMode.resolution, (unsigned)state.displayMode.scanMode, (unsigned)rates,
        (rates & VIDEO_REFRESH_59_94HZ) ? "59.94 " : "", (rates & VIDEO_REFRESH_60HZ) ? "60 " : "",
        (rates & VIDEO_REFRESH_50HZ) ? "50 " : "", (rates & VIDEO_REFRESH_30HZ) ? "30 " : "");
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

/* PS3-DEMO: flip strategies, measured by the probe in main(). Step 17 showed the
 * frame is ~23 ms even with almost nothing drawn, and the rate jitters between 24
 * and 43 fps instead of locking - the signature of a wait that sometimes misses a
 * vblank. Our flip matches the PSL1GHT sample (rsxutil.cpp:186-203), so the
 * candidates are the 200 us poll in waitflip and the pre-flip wait itself.
 *   0 = sample order: wait previous flip (usleep 200 poll), setFlip, waitFlip
 *   1 = no pre-flip wait: setFlip, waitFlip
 *   2 = pre-flip wait with a tight poll instead of usleep
 */
u32 g_flip_mode = 0;

void flip()
{
    if (!g_first_flip && g_flip_mode != 1)
    {
        while (gcmGetFlipStatus() != 0)
        {
            if (g_flip_mode == 2)
                ; /* tight poll: no sleep between status reads */
            else
                usleep(200);
        }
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

    /* X-Ray is a DirectX left-handed world: camera space has x = right,
     * y = up and z = forward. Fmatrix::build_camera_dir computes
     * right = cross(up, forward) (world +X is screen right when facing +Z),
     * so the opposite cross product mirrors the entire level left/right. */
    float side[3] = {up[1] * forward[2] - up[2] * forward[1], up[2] * forward[0] - up[0] * forward[2],
        up[0] * forward[1] - up[1] * forward[0]};
    const float side_length = std::sqrt(side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
    if (side_length < 1.0e-6f)
        return mat4_identity();
    for (float& value : side)
        value /= side_length;

    const float up_corrected[3] = {forward[1] * side[2] - forward[2] * side[1],
        forward[2] * side[0] - forward[0] * side[2], forward[0] * side[1] - forward[1] * side[0]};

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

/* The same basis mat4_look_at() builds, kept separately because the sky pass
 * needs the world-space forward/right/up vectors, not the view matrix. */
void camera_basis(const float eye[3], const float target[3], float forward[3], float right[3], float up[3])
{
    const float world_up[3] = {0.0f, 1.0f, 0.0f};

    for (int axis = 0; axis < 3; ++axis)
        forward[axis] = target[axis] - eye[axis];
    const float forward_length = std::sqrt(forward[0] * forward[0] + forward[1] * forward[1] +
        forward[2] * forward[2]);
    if (forward_length < 1.0e-6f)
    {
        forward[0] = 0.0f;
        forward[1] = 0.0f;
        forward[2] = -1.0f;
    }
    else
        for (int axis = 0; axis < 3; ++axis)
            forward[axis] /= forward_length;

    right[0] = world_up[1] * forward[2] - world_up[2] * forward[1];
    right[1] = world_up[2] * forward[0] - world_up[0] * forward[2];
    right[2] = world_up[0] * forward[1] - world_up[1] * forward[0];
    const float right_length = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (right_length < 1.0e-6f)
    {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    }
    else
        for (int axis = 0; axis < 3; ++axis)
            right[axis] /= right_length;

    up[0] = forward[1] * right[2] - forward[2] * right[1];
    up[1] = forward[2] * right[0] - forward[0] * right[2];
    up[2] = forward[0] * right[1] - forward[1] * right[0];
}

/* --- MT2 LOD ------------------------------------------------------------- */

/* PS3-DEMO: 11 - the engine's LOD curve is ps3geom::visual_lod() (shared with the
 * host measurement in tools/level-verify.cpp), evaluated with this demo's screen
 * and the engine defaults r__ssa_glod_start 256 / end 64 / r__geometry_lod 0.75.
 * The shortcut is that the demo ignores the engine's other per-visual LOD factors
 * (fog, lod_factor, the shadow-map phase). */
float glod_from_distance(float radius, float distance)
{
    return ps3geom::visual_lod(radius, distance, (float)g_display_width, (float)g_display_height, 60.0f, 0.75f);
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

void* gpu_alloc(std::size_t size, const char* what)
{
    void* memory = rsxMemalign(1024, size);
    if (memory == nullptr)
        emit("[ps3] rsx: out of RSX memory for %s (%lu bytes)\n", what, (unsigned long)size);
    return memory;
}

/* PS3-DEMO: 4 - one merged draw per (vertex buffer, material). The GPU costs ~6 us
 * per draw call (docs/ps3/log/2026-10.md, the draw-call budget), so 3,272 per-visual
 * draws cost ~20 ms of a 16.7 ms frame. Grouping the visuals that share a vertex
 * buffer and a shader and concatenating their indices into one buffer gives 370
 * draws for all of l01_escape.
 *
 * The concatenation rebases each visual's indices by its own v_base, so the whole
 * group can be drawn against the vertex buffer's base. u16 is still enough: a
 * vertex buffer holds at most 65,532 vertices. */
struct MergeRange
{
    std::uint32_t ib_index;
    std::uint32_t i_base;
    std::uint32_t i_count;
    std::uint32_t v_base;
    std::uint32_t dst_index; // first index in the merged buffer
    /* PS3-DEMO: 11 - the visual's LOD windows (MT2), from its OGF_SWIDATA, and the
     * sphere the distance-based pick uses. lod_window_count 0 means the range has
     * no LOD data and is drawn whole. */
    std::uint32_t lod_first_window;
    std::uint32_t lod_window_count;
    float sphere_center[3];
    float sphere_radius;
};

struct MergedDraw
{
    std::uint8_t type = 0;
    std::uint32_t vb_index = 0;
    std::uint32_t shader_id = 0;
    std::uint32_t index_count = 0;
    std::uint32_t rsx_offset = 0;
    std::uint32_t cpu_offset = 0; // byte offset in the merged staging buffer
    std::vector<MergeRange> ranges;
};

/* PS3-DEMO: 12 - one tree instance. Its vertices are a shared, model-space model
 * (the same container is referenced by every instance), placed by its
 * OGF_TREEDEF2 matrix. The index range is that model's own range in the shared
 * tree index buffer, so instances of one model differ only in `xform`. */
struct TreeDraw
{
    std::uint32_t model_index;   // PS3-DEMO: 26 - index into load_level's TreeModel table
    std::uint32_t vertex_offset; // RSX byte offset of the model's first vertex, set on upload
    std::uint32_t index_offset;  // RSX offset of the model's index range
    std::uint32_t index_count;
    std::uint32_t shader_id;
    std::uint32_t texture_index;
    std::uint32_t sun_index;     // unused by the tree fragment program, kept for the sort
    std::uint32_t hemi_index;
    bool alpha_test; // PS3-DEMO: 13 - foliage cards
    /* PS3-DEMO: 25 - bark detail association (tree_wave_dt / vert_dt). */
    u32 detail_texture = kNoTexture;
    float detail_scale = 0.0f;
    float c_scale[4]; // PS3-DEMO: 18 - R1 tree constants, see tree_lighting_constants
    float c_bias[4];
    float c_sun[2];
    float xform[16]; // OGF_TREEDEF2, row 3 is the position
    float sphere_center[3];
    float sphere_radius;
};

/* PS3-DEMO: 26 - one instance inside a statically baked tree group: its
 * precomputed index range in the shared baked index buffer and the RSX byte
 * offset of its vertex chunk (attribute base). */
struct BakedTreeInstance
{
    float sphere_center[3];
    float sphere_radius;
    std::uint32_t vertex_offset;
    std::uint32_t index_offset;
    std::uint32_t index_count;
};

/* A baked group is all instances of one model/material, Morton-ordered; one
 * draw covers each maximal run of contiguous visible instances. */
struct BakedTreeGroup
{
    std::uint32_t texture_index = kNoTexture;
    std::uint32_t sun_index = kNoTexture;
    std::uint32_t hemi_index = kNoTexture;
    std::uint32_t detail_texture = kNoTexture;
    float detail_scale = 0.0f;
    bool alpha_test = false;
    std::vector<BakedTreeInstance> instances;
};

/* One draw: the container ranges of one visual. */
struct Draw
{
    std::uint32_t vertex_offset; // RSX offset of v_base's first vertex
    std::uint32_t index_offset;  // RSX offset of i_base's first index
    std::uint32_t index_count;
    /* PS3-DEMO: 11 - MT2 draws carry the visual's LOD windows: the frame picks
     * one from the camera distance and draws that sub-range of index_offset
     * (docs/ps3/log/2026-10.md, MT2 LOD). lod_window_count 0 = draw the whole range. */
    std::uint32_t lod_first_window;
    std::uint32_t lod_window_count;
    float sphere_center[3];
    float sphere_radius;
    std::uint32_t texture_index; // index into g_textures (diffuse)
    std::uint32_t sun_index;     // s_lmap: the direct-light lightmap, or neutral
    std::uint32_t hemi_index;    // s_hemi: the ambient lightmap, or neutral
    /* PS3-DEMO: 14 - MT0: index/count into Group::ranges. 0 means "one range":
     * the MT2 path, which is already per visual. */
    std::uint32_t first_range;
    std::uint32_t range_count;
    bool alpha_test;             // PS3-DEMO: 13 - discard texels below kAlphaTestRef
    BlendMode blend = BlendMode::opaque; // PS3-DEMO: 20 - R1 blend mode of the material
    bool fog = true;             // PS3-DEMO: 23 - false for effects_lightplanes (SDK fog(false))
    bool strict_sort = false;    // PS3-DEMO: 20 - mapSorted back-to-front vs non-strict group
    /* PS3-DEMO: 24 - diffuse detail association (entry 24): index into
     * g_detail_textures, or kNoTexture; scale is dt_params.xy. */
    u32 detail_texture = kNoTexture;
    float detail_scale = 0.0f;
};

/* PS3-DEMO: 20 - one transparent item in the per-frame back-to-front pass. MT0
 * ranges and MT2 visuals both become one item, so they can be sorted together
 * by distance after all opaque geometry (including the trees) is drawn. */
struct TransparentItem
{
    std::uint32_t group;
    std::uint32_t vertex_offset;
    std::uint32_t index_offset; // absolute RSX byte offset of this item's indices
    std::uint32_t index_count;
    std::uint32_t texture_index;
    std::uint32_t sun_index;
    std::uint32_t hemi_index;
    BlendMode blend;
    bool fog;
    bool strict_sort;
    u32 detail_texture; // PS3-DEMO: 24 - detail association of the material
    float detail_scale;
    float distance_sq;
    float ssa; // PS3-DEMO: 20 - engine's radius / distSQ, for non-strict ordering
};

/* PS3-DEMO: 11/20 - pick the MT2 LOD window for one draw, shared by the opaque
 * and transparent passes so they cannot disagree. The window is a sub-range of
 * index_offset; a window that does not fit falls back to the full range. */
void apply_lod_window(const Draw& draw, const float eye[3],
    const std::vector<ps3geom::SwiWindow>& windows, std::uint32_t& index_offset,
    std::uint32_t& index_count, bool& coarsest)
{
    coarsest = false;
    if (draw.lod_window_count == 0 || windows.empty())
        return;

    const float dx = eye[0] - draw.sphere_center[0];
    const float dy = eye[1] - draw.sphere_center[1];
    const float dz = eye[2] - draw.sphere_center[2];
    const float lod = glod_from_distance(draw.sphere_radius, std::sqrt(dx * dx + dy * dy + dz * dz));
    const std::uint32_t pick = ps3geom::swi_window_for_lod(draw.lod_window_count, lod);
    const std::uint32_t at = draw.lod_first_window + pick;
    if (at >= windows.size())
        return;

    const ps3geom::SwiWindow& window = windows[at];
    const std::uint32_t offset = window.offset;
    const std::uint32_t count = std::uint32_t(window.num_tris) * 3;
    if (std::uint64_t(offset) + count <= draw.index_count)
    {
        index_offset += offset * 2;
        index_count = count;
        coarsest = pick + 1 == draw.lod_window_count;
    }
}

/* --- textures ----------------------------------------------------------- */

struct Texture
{
    u32 offset = 0;   // RSX memory offset of level 0
    u32 pitch = 0;    // bytes of one line (a row of blocks when compressed)
    u8 format = 0;    // GCM_TEXTURE_FORMAT_*
    u16 width = 0;
    u16 height = 0;
    u16 mip_count = 1; // levels uploaded; 1 means the min filter must not use mips
    bool cubemap = false; // the six faces follow at GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET
    /* PS3-DEMO: 15 - fraction of level-0 texels whose alpha is below 0.5, i.e.
     * how much of the texture is an alpha cut-out (ps3tex::alpha_coverage). 0 for
     * lightmaps and for textures without alpha. */
    float alpha_cut = 0.0f;
    /* PS3-DEMO: 16 - the coarsest mip whose alpha is still a cut-out. The
     * sampler's max LOD is clamped to it, because a DXT1 block that drops to
     * the 4-colour mode makes a leaf card solid at distance. 12 = no clamp. */
    u16 max_lod = 12;
    std::string alias; // fsgame alias it was opened under ($game_textures$ / $game_levels$)
    std::string path;  // as resolved, for logging and the byte-order check
};

std::vector<Texture> g_textures;

/* The sky cube is not part of g_textures: the "textures: N uploaded ..." line
 * is the level's texture budget, and the sky has its own line and its own
 * 768 KiB. It is still a Texture so bind_texture_data() describes it the same
 * way, with the cubemap flag set. */
Texture g_sky_texture;
bool g_sky_ready = false;
u32 g_sky_vertex_offset = 0;

/* PS3-DEMO: 24 - the diffuse detail maps (textures.ltx associations). Like
 * the sky they live outside g_textures so the level's texture budget line
 * stays comparable; Draw::detail_texture indexes this vector and the draw loop
 * binds the one the current material needs to the shader's detailMap unit. */
std::vector<Texture> g_detail_textures;

/* A 128-grey page for draws whose material has no lightmap. */
u32 g_neutral_lightmap = kNoTexture;

/* ps3tex::RsxFormat -> the GCM constant. The mapping lives here, not in
 * ps3/tex, so that module stays buildable on the host (it has no PSL1GHT). */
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

struct Group
{
    std::uint8_t type = 0;
    std::vector<Draw> draws;
    /* PS3-DEMO: 14 - MT0: the per-visual ranges of this group's merged index
     * buffer, in dst_index order. The SSA rule needs the per-visual spheres, so
     * the draw loop keeps them here and coalesces runs of surviving ranges. */
    std::vector<MergeRange> ranges;
    u32 triangle_count = 0;
};

/* --- demo --------------------------------------------------------------- */

rsxVertexProgram* g_vpo = nullptr;
rsxFragmentProgram* g_fpo = nullptr;

u32 g_vp_ucode_size = 0;
void* g_vp_ucode = nullptr;
rsxProgramConst* g_mvp_const = nullptr;
rsxProgramConst* g_fog_plane_const = nullptr;
rsxProgramAttrib* g_texcoord_attrib = nullptr;
rsxProgramAttrib* g_lightmap_attrib = nullptr;
/* Vertex-program attribute slot of the position input, taken from the compiled
 * program (rsxVertexProgramGetAttrib) instead of assuming ATTR0. */
u32 g_position_attrib = GCM_VERTEX_ATTRIB_POS;

u32 g_fp_ucode_size = 0;
void* g_fp_ucode = nullptr;
rsxProgramConst* g_alpha_test_const = nullptr;
rsxProgramConst* g_fog_colour_const = nullptr;
/* PS3-DEMO: 24 - level-pass diffuse detail inputs and the 4th sampler unit. */
rsxProgramConst* g_eye_position_const = nullptr;
rsxProgramConst* g_detail_params_const = nullptr;
u8 g_detail_unit = 0;

/* PS3-DEMO: 18 - the tree pass's own pair. It needs the model matrix as well as
 * the MVP (the lighting normal is in world space but the vertices are model
 * space), the per-instance flora constants and the per-frame environment. */
rsxVertexProgram* g_tree_vpo = nullptr;
rsxFragmentProgram* g_tree_fpo = nullptr;
u32 g_tree_vp_ucode_size = 0;
void* g_tree_vp_ucode = nullptr;
rsxProgramConst* g_tree_mvp_const = nullptr;
rsxProgramConst* g_tree_model_const = nullptr;
rsxProgramConst* g_tree_c_scale_const = nullptr;
rsxProgramConst* g_tree_c_bias_const = nullptr;
rsxProgramConst* g_tree_c_sun_const = nullptr;
rsxProgramConst* g_tree_hemi_const = nullptr;
rsxProgramConst* g_tree_sun_colour_const = nullptr;
rsxProgramConst* g_tree_sun_dir_const = nullptr;
rsxProgramConst* g_tree_ambient_const = nullptr;
rsxProgramConst* g_tree_fog_plane_const = nullptr;
/* PS3-DEMO: 25 - tree-pass bark detail inputs and its own sampler unit. */
rsxProgramConst* g_tree_eye_position_const = nullptr;
rsxProgramConst* g_tree_detail_params_const = nullptr;
u8 g_tree_detail_unit = 0;
/* PS3-DEMO: 26 - the baked-tree vertex program (reuses g_tree_fpo). */
rsxVertexProgram* g_tree_baked_vpo = nullptr;
u32 g_tree_baked_vp_ucode_size = 0;
void* g_tree_baked_vp_ucode = nullptr;
rsxProgramConst* g_tree_baked_mvp_const = nullptr;
rsxProgramConst* g_tree_baked_fog_plane_const = nullptr;
rsxProgramConst* g_tree_baked_eye_position_const = nullptr;
rsxProgramConst* g_tree_baked_detail_params_const = nullptr;
rsxProgramAttrib* g_tree_baked_texcoord_attrib = nullptr;
rsxProgramAttrib* g_tree_baked_color_attrib = nullptr;
u32 g_tree_baked_position_attrib = GCM_VERTEX_ATTRIB_POS;
rsxProgramAttrib* g_tree_texcoord_attrib = nullptr;
rsxProgramAttrib* g_tree_normal_attrib = nullptr;
rsxProgramAttrib* g_tree_hemi_attrib = nullptr;
u32 g_tree_position_attrib = GCM_VERTEX_ATTRIB_POS;
u32 g_tree_fp_ucode_size = 0;
void* g_tree_fp_ucode = nullptr;
rsxProgramConst* g_tree_alpha_test_const = nullptr;
rsxProgramConst* g_tree_fog_colour_const = nullptr;
u8 g_tree_texture_unit = 0;
u32* g_tree_fp_buffer = nullptr;
u32 g_tree_fp_offset = 0;
float g_tree_sun_dir[3] = {};

/* PS3-DEMO: 22 - the sky pass's own pair. One full-screen triangle, the camera
 * basis as three vertex constants, and the R1 sky2 rule in the fragment stage. */
rsxVertexProgram* g_sky_vpo = nullptr;
rsxFragmentProgram* g_sky_fpo = nullptr;
u32 g_sky_vp_ucode_size = 0;
void* g_sky_vp_ucode = nullptr;
rsxProgramConst* g_sky_forward_const = nullptr;
rsxProgramConst* g_sky_right_const = nullptr;
rsxProgramConst* g_sky_up_const = nullptr;
u32 g_sky_position_attrib = GCM_VERTEX_ATTRIB_POS;
u32 g_sky_fp_ucode_size = 0;
void* g_sky_fp_ucode = nullptr;
rsxProgramConst* g_sky_colour_const = nullptr;
u8 g_sky_texture_unit = 0;
u32* g_sky_fp_buffer = nullptr;
u32 g_sky_fp_offset = 0;

/* The texture unit the fragment program samples from: the index of its
 * sampler2D parameter, which is what rsxLoadTexture() takes. */
u8 g_texture_unit = 0;
u8 g_lightmap_unit = 0;
u8 g_hemi_unit = 0;

/* Texture binds issued by the last frame: each one invalidates the texture cache
 * and writes ~17 RSX words, and the draws are in file order (DEMO.md 4), so this
 * number decides whether sorting by texture is worth doing. */
u32 g_frame_binds = 0;

/* PS3-DEMO: 11 - what the last frame actually submitted, after the MT2 LOD pick.
 * The load-time line counts full-detail geometry; this is the frame's cost. */
u32 g_frame_draws = 0;
unsigned long long g_frame_triangles = 0;
u32 g_frame_lod_coarsest = 0;
/* PS3-DEMO: 12/23 - what the frame's culling removed: the engine's SSA rule,
 * the view-frustum test, and the demo's tree distance cap. */
u32 g_frame_discarded = 0;
u32 g_frame_frustum_culled = 0;
u32 g_frame_fog_culled = 0;
u32 g_frame_cut = 0;

/* Fragment-program constant buffers: one per colour group (the colour is
 * rewritten between MT0 and MT2, and the GPU may still be reading the first). */
u32* g_fp_buffer[kFragmentConstantCount] = {};
u32 g_fp_offset[kFragmentConstantCount] = {};

bool init_shaders()
{
    trace("shaders: resolving the program blobs");
    /* The RSX API takes non-const program pointers but does not write through
     * them; the blobs themselves are const. */
    g_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(demo_vpo));
    g_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(demo_fpo));

    rsxVertexProgramGetUCode(g_vpo, &g_vp_ucode, &g_vp_ucode_size);
    g_mvp_const = rsxVertexProgramGetConst(g_vpo, "mvp");
    g_fog_plane_const = rsxVertexProgramGetConst(g_vpo, "fog_plane");
    g_eye_position_const = rsxVertexProgramGetConst(g_vpo, "eye_position");
    g_detail_params_const = rsxVertexProgramGetConst(g_vpo, "detail_params");

    g_texcoord_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexTexCoord");
    g_lightmap_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexLightmap");
    const rsxProgramAttrib* position_attrib = rsxVertexProgramGetAttrib(g_vpo, "vertexPosition");
    if (position_attrib == nullptr || g_texcoord_attrib == nullptr || g_lightmap_attrib == nullptr)
    {
        emit("[ps3] shaders: the vertex program is missing vertexPosition, vertexTexCoord or vertexLightmap\n");
        return false;
    }
    g_position_attrib = position_attrib->index;

    rsxFragmentProgramGetUCode(g_fpo, &g_fp_ucode, &g_fp_ucode_size);
    g_alpha_test_const = rsxFragmentProgramGetConst(g_fpo, "alphaTest");
    g_fog_colour_const = rsxFragmentProgramGetConst(g_fpo, "fog_color");

    /* A sampler2D parameter is an *attrib* in the compiled program: its index is
     * the texture unit rsxLoadTexture() binds to (PSL1GHT rsxtest does the
     * same with its "texture" parameter). */
    rsxProgramAttrib* const sampler = rsxFragmentProgramGetAttrib(g_fpo, "diffuseMap");
    rsxProgramAttrib* const sun_sampler = rsxFragmentProgramGetAttrib(g_fpo, "sunMap");
    rsxProgramAttrib* const hemi_sampler = rsxFragmentProgramGetAttrib(g_fpo, "hemiMap");
    rsxProgramAttrib* const detail_sampler = rsxFragmentProgramGetAttrib(g_fpo, "detailMap");
    if (sampler == nullptr || sun_sampler == nullptr || hemi_sampler == nullptr || detail_sampler == nullptr)
    {
        emit("[ps3] shaders: a sampler is missing (diffuseMap %d, sunMap %d, hemiMap %d, detailMap %d)\n",
            sampler != nullptr ? 1 : 0, sun_sampler != nullptr ? 1 : 0, hemi_sampler != nullptr ? 1 : 0,
            detail_sampler != nullptr ? 1 : 0);
        return false;
    }
    g_texture_unit = (u8)sampler->index;
    g_lightmap_unit = (u8)sun_sampler->index;
    g_hemi_unit = (u8)hemi_sampler->index;
    g_detail_unit = (u8)detail_sampler->index;

    /* Microcode lengths, not the blob sizes: the vpo and fpo carry the header
     * and the constant/attribute tables in front of the code, so these numbers
     * are always smaller (and are not a build mismatch). */
    emit("[ps3] shaders: vp microcode %u bytes, fp microcode %u bytes\n", (unsigned)g_vp_ucode_size,
        (unsigned)g_fp_ucode_size);
    emit("[ps3] shaders: attributes position %u, texcoord %u, lightmap %u; units diffuse %u, sun %u, "
         "hemi %u, detail %u\n",
        (unsigned)g_position_attrib, (unsigned)g_texcoord_attrib->index, (unsigned)g_lightmap_attrib->index,
        (unsigned)g_texture_unit, (unsigned)g_lightmap_unit, (unsigned)g_hemi_unit, (unsigned)g_detail_unit);

    if (g_mvp_const == nullptr || g_fog_plane_const == nullptr || g_alpha_test_const == nullptr ||
        g_fog_colour_const == nullptr || g_eye_position_const == nullptr || g_detail_params_const == nullptr)
    {
        emit("[ps3] shaders: a uniform is missing (mvp %d fog_plane %d alphaTest %d fog_color %d "
             "eye_position %d detail_params %d)\n",
            g_mvp_const != nullptr ? 1 : 0, g_fog_plane_const != nullptr ? 1 : 0,
            g_alpha_test_const != nullptr ? 1 : 0, g_fog_colour_const != nullptr ? 1 : 0,
            g_eye_position_const != nullptr ? 1 : 0, g_detail_params_const != nullptr ? 1 : 0);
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
    emit("[ps3] shaders: fragment constant buffers ready (offsets %u %u)\n", (unsigned)g_fp_offset[0],
        (unsigned)g_fp_offset[1]);

    /* PS3-DEMO: 18 - the tree pair. Resolve it exactly like the level pair, so a
     * renamed or optimized-away input fails here instead of drawing garbage. */
    g_tree_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(tree_vpo));
    g_tree_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(tree_fpo));
    rsxVertexProgramGetUCode(g_tree_vpo, &g_tree_vp_ucode, &g_tree_vp_ucode_size);
    g_tree_mvp_const = rsxVertexProgramGetConst(g_tree_vpo, "mvp");
    g_tree_model_const = rsxVertexProgramGetConst(g_tree_vpo, "model");
    g_tree_c_scale_const = rsxVertexProgramGetConst(g_tree_vpo, "c_scale");
    g_tree_c_bias_const = rsxVertexProgramGetConst(g_tree_vpo, "c_bias");
    g_tree_c_sun_const = rsxVertexProgramGetConst(g_tree_vpo, "c_sun");
    g_tree_hemi_const = rsxVertexProgramGetConst(g_tree_vpo, "L_hemi_color");
    g_tree_sun_colour_const = rsxVertexProgramGetConst(g_tree_vpo, "L_sun_color");
    g_tree_sun_dir_const = rsxVertexProgramGetConst(g_tree_vpo, "L_sun_dir_w");
    g_tree_ambient_const = rsxVertexProgramGetConst(g_tree_vpo, "L_ambient");
    g_tree_fog_plane_const = rsxVertexProgramGetConst(g_tree_vpo, "fog_plane");
    g_tree_eye_position_const = rsxVertexProgramGetConst(g_tree_vpo, "eye_position");
    g_tree_detail_params_const = rsxVertexProgramGetConst(g_tree_vpo, "detail_params");

    g_tree_texcoord_attrib = rsxVertexProgramGetAttrib(g_tree_vpo, "vertexTexCoord");
    g_tree_normal_attrib = rsxVertexProgramGetAttrib(g_tree_vpo, "vertexNormal");
    g_tree_hemi_attrib = rsxVertexProgramGetAttrib(g_tree_vpo, "vertexHemi");
    const rsxProgramAttrib* const tree_position = rsxVertexProgramGetAttrib(g_tree_vpo, "vertexPosition");
    if (tree_position == nullptr || g_tree_texcoord_attrib == nullptr || g_tree_normal_attrib == nullptr ||
        g_tree_hemi_attrib == nullptr)
    {
        emit("[ps3] shaders: the tree program is missing vertexPosition, vertexTexCoord, vertexNormal or vertexHemi\n");
        return false;
    }
    g_tree_position_attrib = tree_position->index;

    if (g_tree_mvp_const == nullptr || g_tree_model_const == nullptr || g_tree_c_scale_const == nullptr ||
        g_tree_c_bias_const == nullptr || g_tree_c_sun_const == nullptr || g_tree_hemi_const == nullptr ||
        g_tree_sun_colour_const == nullptr || g_tree_sun_dir_const == nullptr || g_tree_ambient_const == nullptr ||
        g_tree_fog_plane_const == nullptr || g_tree_eye_position_const == nullptr ||
        g_tree_detail_params_const == nullptr)
    {
        emit("[ps3] shaders: a tree vertex uniform is missing (mvp %d model %d c_scale %d c_bias %d c_sun %d "
             "L_hemi_color %d L_sun_color %d L_sun_dir_w %d L_ambient %d fog_plane %d eye_position %d "
             "detail_params %d)\n",
            g_tree_mvp_const != nullptr ? 1 : 0, g_tree_model_const != nullptr ? 1 : 0,
            g_tree_c_scale_const != nullptr ? 1 : 0, g_tree_c_bias_const != nullptr ? 1 : 0,
            g_tree_c_sun_const != nullptr ? 1 : 0, g_tree_hemi_const != nullptr ? 1 : 0,
            g_tree_sun_colour_const != nullptr ? 1 : 0, g_tree_sun_dir_const != nullptr ? 1 : 0,
            g_tree_ambient_const != nullptr ? 1 : 0, g_tree_fog_plane_const != nullptr ? 1 : 0,
            g_tree_eye_position_const != nullptr ? 1 : 0, g_tree_detail_params_const != nullptr ? 1 : 0);
        return false;
    }

    rsxFragmentProgramGetUCode(g_tree_fpo, &g_tree_fp_ucode, &g_tree_fp_ucode_size);
    g_tree_alpha_test_const = rsxFragmentProgramGetConst(g_tree_fpo, "alphaTest");
    g_tree_fog_colour_const = rsxFragmentProgramGetConst(g_tree_fpo, "fog_color");
    const rsxProgramAttrib* const tree_sampler = rsxFragmentProgramGetAttrib(g_tree_fpo, "diffuseMap");
    const rsxProgramAttrib* const tree_detail_sampler = rsxFragmentProgramGetAttrib(g_tree_fpo, "detailMap");
    if (g_tree_alpha_test_const == nullptr || g_tree_fog_colour_const == nullptr || tree_sampler == nullptr ||
        tree_detail_sampler == nullptr)
    {
        emit("[ps3] shaders: the tree fragment program is missing diffuseMap, detailMap, alphaTest or fog_color\n");
        return false;
    }
    g_tree_texture_unit = (u8)tree_sampler->index;
    g_tree_detail_unit = (u8)tree_detail_sampler->index;
    g_tree_fp_buffer = static_cast<u32*>(rsxMemalign(64, g_tree_fp_ucode_size));
    if (g_tree_fp_buffer == nullptr)
    {
        emit("[ps3] shaders: out of RSX memory for the tree fragment constants\n");
        return false;
    }
    std::memcpy(g_tree_fp_buffer, g_tree_fp_ucode, g_tree_fp_ucode_size);
    if (rsxAddressToOffset(g_tree_fp_buffer, &g_tree_fp_offset) != 0)
    {
        emit("[ps3] shaders: rsxAddressToOffset failed for the tree fragment constants\n");
        return false;
    }

    /* PS3-DEMO: 26 - the baked-tree vertex program. It outputs the same varyings
     * as the instanced tree vertex program, so the tree fragment program above
     * is reused unchanged. */
    g_tree_baked_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(tree_baked_vpo));
    rsxVertexProgramGetUCode(g_tree_baked_vpo, &g_tree_baked_vp_ucode, &g_tree_baked_vp_ucode_size);
    g_tree_baked_mvp_const = rsxVertexProgramGetConst(g_tree_baked_vpo, "mvp");
    g_tree_baked_fog_plane_const = rsxVertexProgramGetConst(g_tree_baked_vpo, "fog_plane");
    g_tree_baked_eye_position_const = rsxVertexProgramGetConst(g_tree_baked_vpo, "eye_position");
    g_tree_baked_detail_params_const = rsxVertexProgramGetConst(g_tree_baked_vpo, "detail_params");
    g_tree_baked_texcoord_attrib = rsxVertexProgramGetAttrib(g_tree_baked_vpo, "vertexTexCoord");
    g_tree_baked_color_attrib = rsxVertexProgramGetAttrib(g_tree_baked_vpo, "vertexColor");
    const rsxProgramAttrib* const baked_position = rsxVertexProgramGetAttrib(g_tree_baked_vpo, "vertexPosition");
    if (baked_position == nullptr || g_tree_baked_texcoord_attrib == nullptr || g_tree_baked_color_attrib == nullptr ||
        g_tree_baked_mvp_const == nullptr || g_tree_baked_fog_plane_const == nullptr ||
        g_tree_baked_eye_position_const == nullptr || g_tree_baked_detail_params_const == nullptr)
    {
        emit("[ps3] shaders: the baked tree vertex program is missing a position/texcoord/color input or "
             "mvp/fog_plane/eye_position/detail_params\n");
        return false;
    }
    g_tree_baked_position_attrib = baked_position->index;
    emit("[ps3] shaders: tree baked vp microcode %u bytes; attribs position %u texcoord %u color %u\n",
        (unsigned)g_tree_baked_vp_ucode_size, (unsigned)g_tree_baked_position_attrib,
        (unsigned)g_tree_baked_texcoord_attrib->index, (unsigned)g_tree_baked_color_attrib->index);

    /* PS3-DEMO: 22 - the sky pair. Its vertex program takes only the clip-space
     * triangle and three camera-basis uniforms; the fragment program intersects
     * that world ray with the engine's half box and applies its UV warp before
     * sampling the cube (step 54). */
    g_sky_vpo = reinterpret_cast<rsxVertexProgram*>(const_cast<std::uint8_t*>(sky_vpo));
    g_sky_fpo = reinterpret_cast<rsxFragmentProgram*>(const_cast<std::uint8_t*>(sky_fpo));
    rsxVertexProgramGetUCode(g_sky_vpo, &g_sky_vp_ucode, &g_sky_vp_ucode_size);
    g_sky_forward_const = rsxVertexProgramGetConst(g_sky_vpo, "sky_forward");
    g_sky_right_const = rsxVertexProgramGetConst(g_sky_vpo, "sky_right");
    g_sky_up_const = rsxVertexProgramGetConst(g_sky_vpo, "sky_up");
    const rsxProgramAttrib* const sky_position = rsxVertexProgramGetAttrib(g_sky_vpo, "clipPosition");
    if (sky_position == nullptr || g_sky_forward_const == nullptr || g_sky_right_const == nullptr ||
        g_sky_up_const == nullptr)
    {
        emit("[ps3] shaders: the sky vertex program is missing clipPosition, sky_forward, sky_right or sky_up\n");
        return false;
    }
    g_sky_position_attrib = sky_position->index;

    rsxFragmentProgramGetUCode(g_sky_fpo, &g_sky_fp_ucode, &g_sky_fp_ucode_size);
    g_sky_colour_const = rsxFragmentProgramGetConst(g_sky_fpo, "sky_color");
    const rsxProgramAttrib* const sky_sampler = rsxFragmentProgramGetAttrib(g_sky_fpo, "skyMap");
    if (g_sky_colour_const == nullptr || sky_sampler == nullptr)
    {
        emit("[ps3] shaders: the sky fragment program is missing skyMap or sky_color\n");
        return false;
    }
    g_sky_texture_unit = (u8)sky_sampler->index;
    g_sky_fp_buffer = static_cast<u32*>(rsxMemalign(64, g_sky_fp_ucode_size));
    if (g_sky_fp_buffer == nullptr)
    {
        emit("[ps3] shaders: out of RSX memory for the sky fragment constants\n");
        return false;
    }
    std::memcpy(g_sky_fp_buffer, g_sky_fp_ucode, g_sky_fp_ucode_size);
    if (rsxAddressToOffset(g_sky_fp_buffer, &g_sky_fp_offset) != 0)
    {
        emit("[ps3] shaders: rsxAddressToOffset failed for the sky fragment constants\n");
        return false;
    }

    environment_sun_dir(kEnvSunAltitude, kEnvSunHeading, g_tree_sun_dir);
    emit("[ps3] shaders: sky vp microcode %u bytes, fp %u bytes; position attrib %u, unit sky %u\n",
        (unsigned)g_sky_vp_ucode_size, (unsigned)g_sky_fp_ucode_size, (unsigned)g_sky_position_attrib,
        (unsigned)g_sky_texture_unit);
    emit("[ps3] shaders: tree vp microcode %u bytes, fp %u bytes; attribs position %u texcoord %u normal %u "
         "hemi %u; units diffuse %u, detail %u\n",
        (unsigned)g_tree_vp_ucode_size, (unsigned)g_tree_fp_ucode_size, (unsigned)g_tree_position_attrib,
        (unsigned)g_tree_texcoord_attrib->index, (unsigned)g_tree_normal_attrib->index,
        (unsigned)g_tree_hemi_attrib->index, (unsigned)g_tree_texture_unit, (unsigned)g_tree_detail_unit);
    emit("[ps3] shaders: tree environment ambient (%.4f %.4f %.4f), hemi (%.4f %.4f %.4f), "
         "sun (%.3f %.3f %.3f), sun_dir (%.4f %.4f %.4f)\n",
        kEnvAmbient[0], kEnvAmbient[1], kEnvAmbient[2], kEnvHemi[0], kEnvHemi[1], kEnvHemi[2],
        kEnvSun[0], kEnvSun[1], kEnvSun[2], g_tree_sun_dir[0], g_tree_sun_dir[1], g_tree_sun_dir[2]);
    emit("[ps3] shaders: fog uniforms ready (level plane %d colour %d, tree plane %d colour %d)\n",
        g_fog_plane_const != nullptr ? 1 : 0, g_fog_colour_const != nullptr ? 1 : 0,
        g_tree_fog_plane_const != nullptr ? 1 : 0, g_tree_fog_colour_const != nullptr ? 1 : 0);
    return true;
}

/* The baked-light textures a shader entry binds. X-Ray's R1 level pass takes
 * three (blenders/BlenderDefault.cpp): texture 0 is the diffuse map, 1 is
 * "s_lmap" (the direct/sun lightmap, lmap#N_1) and 2 is "s_hemi" (the ambient
 * lightmap, lmap#N_2). Terrain materials carry only one extra name, the
 * combined "terrain_escape_lm" - that is the sun slot, with a neutral hemi.
 *
 * Measured on l01_escape: 1,200 draws have no lightmap at all (vertex-lit
 * props), 674 have one name (*_lm, the terrain) and 1,398 have two
 * (lmap#N_1 + lmap#N_2). */
void material_maps(const std::string& entry, std::string& sun, std::string& hemi)
{
    sun.clear();
    hemi.clear();

    std::string shader;
    std::vector<std::string> textures;
    if (!ps3geom::split_shader_entry(entry, shader, textures))
        return;
    if (textures.size() >= 2)
        sun = textures[1];
    if (textures.size() >= 3)
        hemi = textures[2];
}

/* Uploads the diffuse texture of every shader entry the drawable visuals use.
 *
 * The archive bytes are the texture: 95.8 % of this game's textures are DXT and
 * the RSX decodes DXT1/DXT3/DXT5 in hardware (docs/ps3/log/2026-10.md, milestone 6),
 * so the only conversion is the byte order (ps3/tex/rsx_texture.h). Level 0
 * only for now - 44 MiB instead of 55 MiB with the mip chains, and one less
 * unknown in the first textured frame. */
bool upload_textures(const ps3geom::Level& level, std::vector<u32>& shader_texture,
    std::vector<u32>& shader_sun, std::vector<u32>& shader_hemi)
{
    shader_texture.assign(level.shaders.size(), kNoTexture);
    shader_sun.assign(level.shaders.size(), kNoTexture);
    shader_hemi.assign(level.shaders.size(), kNoTexture);

    /* Only the shader entries the drawable visuals actually use: that is the
     * 255 base textures + 10 lightmaps measured on hardware (docs/ps3/log/2026-10.md),
     * not every entry in the level's table. */
    std::vector<bool> used(level.shaders.size(), false);
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.shader_id >= used.size())
            continue;
        /* PS3-DEMO: 12 - the instanced types too. Missing them here is why the
         * trees first sampled texture 0 (a blue glow sprite): their 51 shader
         * entries are disjoint from MT0/MT2's, so no material was uploaded. */
        if (is_drawn_type(visual.type))
            used[visual.shader_id] = true;
    }

    void* staging = memalign(128, kTextureStagingBytes);
    void* image = memalign(128, kTextureImageBytes);
    if (staging == nullptr || image == nullptr)
    {
        emit("[ps3] out of memory for the texture buffers (%lu + %lu KiB)\n",
            (unsigned long)(kTextureStagingBytes / 1024), (unsigned long)(kTextureImageBytes / 1024));
        free(staging);
        free(image);
        return false;
    }
    struct Guard
    {
        void* first = nullptr;
        void* second = nullptr;
        ~Guard()
        {
            free(first);
            free(second);
        }
    } guard{staging, image};

    /* PS3-DEMO: 15 - only the instanced materials need the cut-out measurement:
     * they are the cards the alpha test matters for, and measuring all 304
     * textures would spend seconds of PPU time on a decision nothing else uses. */
    std::vector<bool> instanced_shader(level.shaders.size(), false);
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.shader_id >= instanced_shader.size())
            continue;
        for (std::uint8_t type : kInstancedTypes)
            if (visual.type == type)
                instanced_shader[visual.shader_id] = true;
    }
    unsigned cutout_textures = 0;

    std::map<std::string, u32> uploaded;
    unsigned missing = 0;
    unsigned unmapped = 0;
    unsigned too_big = 0;
    unsigned unreadable = 0;
    std::size_t bytes = 0;
    const u32 start = SDL_GetTicks();

    /* The same code uploads all three maps: pass 0 the diffuse texture, pass 1
     * the sun lightmap, pass 2 the hemi lightmap (DEMO.md 2). */
    auto upload_pass = [&](int which, std::vector<u32>& out) -> bool
    {
    for (std::size_t shader = 0; shader < level.shaders.size(); ++shader)
    {
        if (!used[shader])
            continue;
        std::string name;
        if (which == 0)
            name = ps3geom::base_texture_name(level.shaders[shader]);
        else
        {
            std::string sun;
            std::string hemi;
            material_maps(level.shaders[shader], sun, hemi);
            name = which == 1 ? sun : hemi;
        }
        if (name.empty())
            continue;

        const auto known = uploaded.find(name);
        if (known != uploaded.end())
        {
            out[shader] = known->second;
            continue;
        }

        /* ps3geom::texture_path_for knows the two usual places ($game_textures$
         * for shared maps, $game_levels$/<level>/ for lmap#). A few level-local
         * maps are named without the lmap# prefix - the terrain's
         * "terrain_escape_lm" is one - so the level folder is tried with the
         * bare file name as a second candidate. */
        std::string alias;
        std::string path;
        ps3geom::texture_path_for(name, kLevelDirName, alias, path);

        CStreamReader* stream = FS.rs_open(alias.c_str(), path.c_str());

        /* Not every level-local texture is named "lmap#...". The terrain's
         * lightmap is "terrain\terrain_escape_lm" and lives inside the level's
         * own folder - in the game's archives (X-Ray SDK 0.4 has it at
         * gamedata\levels\l01_escape\terrain\terrain_escape_lm.dds) or, if a
         * build omits it, as a loose file next to the level. So the level folder
         * is tried with the name as it is and then with just its file name. */
        const std::size_t slash = name.find_last_of("\\/");
        const std::string bare = slash == std::string::npos ? name : name.substr(slash + 1);
        const std::string local_names[2] = {name, bare};
        for (int attempt = 0; stream == nullptr && attempt < 2 && !ps3geom::is_lightmap_name(name.c_str());
             ++attempt)
        {
            const std::string local = std::string(kLevelDirName) + "\\" + local_names[attempt] + ".dds";
            stream = FS.rs_open("$game_levels$", local.c_str());
            if (stream != nullptr)
            {
                alias = "$game_levels$";
                path = local;
                emit("[ps3] texture %s resolves in the level folder\n", name.c_str());
            }
        }
        if (stream == nullptr)
        {
            ++missing;
            emit("[ps3] texture missing: %s (tried %s, %s\\%s.dds, %s\\%s.dds)\n", path.c_str(),
                name.c_str(), kLevelDirName, name.c_str(), kLevelDirName, bare.c_str());
            continue;
        }

        ps3tex::Header header;
        const char* error = nullptr;
        std::uint8_t header_bytes[128];
        if (stream->length() < sizeof(header_bytes))
        {
            ++unreadable;
            emit("[ps3] texture unreadable (shorter than a DDS header): %s\n", path.c_str());
            FS.r_close(stream);
            continue;
        }
        stream->seek(0);
        stream->r(header_bytes, sizeof(header_bytes));
        if (!ps3tex::parse_header(header_bytes, sizeof(header_bytes), header, &error))
        {
            ++unreadable;
            emit("[ps3] texture unreadable (%s): %s\n", error, path.c_str());
            FS.r_close(stream);
            continue;
        }

        const ps3tex::RsxFormat format = ps3tex::rsx_format(header.format);
        const u8 gcm_format = gcm_texture_format(format);
        /* The RSX's linear texture layout gives every mip level the *level-0*
         * pitch, so a tightly packed .dds chain has to be repacked - uploading
         * it as it is gets level 0 right and every level above it wrong
         * (docs/ps3/log/2026-10.md, milestone 6 step 9). A file that holds fewer levels than its
         * header claims falls back to level 0 instead of being dropped. */
        ps3tex::ChainLayout layout;
        const char* layout_error = nullptr;
        const bool laid_out =
            ps3tex::chain_layout(header, layout, &layout_error) &&
            std::uint64_t(header.data_offset) + layout.dds_total <= std::uint64_t(stream->length()) &&
            layout.total <= kTextureImageBytes && layout.dds_total <= kTextureStagingBytes;
        if (!laid_out)
        {
            ps3tex::Header level0_header = header;
            level0_header.mip_count = 1;
            const std::size_t level0 = static_cast<std::size_t>(ps3tex::level0_bytes(header));
            if (!ps3tex::chain_layout(level0_header, layout, &layout_error) ||
                std::uint64_t(header.data_offset) + level0 > std::uint64_t(stream->length()))
            {
                ++unreadable;
                emit("[ps3] texture shorter than its level 0 (%lu + %lu > %lu): %s\n",
                    (unsigned long)header.data_offset, (unsigned long)level0, (unsigned long)stream->length(),
                    path.c_str());
                FS.r_close(stream);
                continue;
            }
            emit("[ps3] texture holds %lu bytes but %u levels need %lu: uploading level 0 only: %s\n",
                (unsigned long)(stream->length() - header.data_offset), (unsigned)header.mip_count,
                (unsigned long)ps3tex::mip_chain_bytes(header), path.c_str());
        }
        const std::size_t size = layout.total;
        const u16 mip_count = (u16)layout.level_count;
        if (gcm_format == 0)
        {
            ++unmapped;
            emit("[ps3] texture has no RSX format (%s): %s\n", ps3tex::format_name(header.format), path.c_str());
            FS.r_close(stream);
            continue;
        }
        if (size > kTextureImageBytes)
        {
            ++too_big;
            emit("[ps3] texture too big for the RSX image buffer (%lu bytes): %s\n", (unsigned long)size,
                path.c_str());
            FS.r_close(stream);
            continue;
        }
        stream->seek(static_cast<int>(header.data_offset));
        stream->r(staging, layout.dds_total);

        /* PS3-DEMO: 15 - is this a cut-out texture? The fragment program's alpha
         * test can only work on materials whose diffuse alpha is actually a
         * mask; measuring it here answers that from the data instead of guessing
         * from the shader name. Level 0 only: that is what the name says. */
        float alpha_cut = 0.0f;
        u16 max_lod = 12; // no clamp until a cut-out is found to need one
        if (which == 0 && instanced_shader[shader] && ps3tex::is_compressed(header.format))
        {
            ps3tex::AlphaCoverage coverage;
            if (ps3tex::alpha_coverage(header, static_cast<const std::uint8_t*>(staging),
                    static_cast<std::size_t>(ps3tex::level0_bytes(header)), coverage) &&
                coverage.texels != 0)
                alpha_cut = float(coverage.transparent) / float(coverage.texels);
            if (alpha_cut > 0.02f)
            {
                ++cutout_textures;
                /* PS3-DEMO: 16 - follow the cut-out down the chain. The level is
                 * "still a cut-out" while at least a quarter of level 0's share
                 * survives; the last such level becomes the sampler's max LOD. */
                std::uint32_t last_cut_level = 0;
                for (std::uint32_t level = 1; level < layout.level_count && level < ps3tex::kMaxChainLevels; ++level)
                {
                    const std::size_t offset = layout.dds_offset[level];
                    if (offset >= layout.dds_total)
                        break;
                    ps3tex::Header level_header = header;
                    level_header.width = std::max(1u, header.width >> level);
                    level_header.height = std::max(1u, header.height >> level);
                    level_header.mip_count = 1;
                    ps3tex::AlphaCoverage level_coverage;
                    if (!ps3tex::alpha_coverage(level_header,
                            static_cast<const std::uint8_t*>(staging) + offset, layout.dds_total - offset,
                            level_coverage) ||
                        level_coverage.texels == 0)
                        break;
                    const float share =
                        float(level_coverage.transparent) / float(level_coverage.texels);
                    if (share < 0.25f * alpha_cut)
                        break;
                    last_cut_level = level;
                }
                if (last_cut_level + 1 < layout.level_count)
                {
                    /* Clamping to level 0 (the cut-out dies by mip 1) would trade
                     * the solid look for full aliasing, so that case is only
                     * logged; anything later is a safe clamp. */
                    if (last_cut_level >= 1)
                    {
                        max_lod = (u16)last_cut_level;
                        emit("[ps3] texture %s: the alpha cut-out is gone by mip %u, max lod %u\n",
                            path.c_str(), (unsigned)(last_cut_level + 1), (unsigned)last_cut_level);
                    }
                    else
                    {
                        emit("[ps3] texture %s: the alpha cut-out is already gone by mip 1 (solid at distance)\n",
                            path.c_str());
                    }
                }
            }
        }

        /* PS3-DEMO: bring-up probe. Which channel carries the light? The real
         * terrain lightmap decodes to a black RGB and a live alpha, so the log
         * records both means for every page - one line each, no screenshot
         * needed. DXT1 and DXT5, level 0, every 64th block, in file order. */
        if (which != 0 && ps3tex::is_compressed(header.format))
        {
            const std::uint8_t* const blocks = static_cast<const std::uint8_t*>(staging);
            const std::uint32_t block_bytes = (std::uint32_t)ps3tex::bytes_per_block(header.format);
            const std::uint32_t total_blocks = ((header.width + 3) / 4) * ((header.height + 3) / 4);
            const std::uint32_t stride = total_blocks > 256 ? total_blocks / 256 : 1;
            unsigned long long rgb_sum = 0;
            unsigned long long a_sum = 0;
            unsigned samples = 0;
            for (std::uint32_t b = 0; b < total_blocks; b += stride)
            {
                const std::uint8_t* const block = blocks + std::size_t(b) * block_bytes;
                const std::uint8_t* const colour = block + (block_bytes - 8);
                const std::uint32_t c0 = (std::uint32_t)colour[0] | ((std::uint32_t)colour[1] << 8);
                const std::uint32_t c1 = (std::uint32_t)colour[2] | ((std::uint32_t)colour[3] << 8);
                const auto expand = [](std::uint32_t packed) {
                    const std::uint32_t r = (packed >> 11) & 0x1f;
                    const std::uint32_t g = (packed >> 5) & 0x3f;
                    const std::uint32_t bl = packed & 0x1f;
                    return (((r << 3) | (r >> 2)) + ((g << 2) | (g >> 4)) + ((bl << 3) | (bl >> 2))) / 3;
                };
                rgb_sum += (expand(c0) + expand(c1)) / 2;
                if (block_bytes == 16)
                {
                    const std::uint32_t a0 = block[0];
                    const std::uint32_t a1 = block[1];
                    a_sum += (a0 + a1) / 2;
                }
                else
                {
                    a_sum += 255; /* DXT1 has no alpha: the light is the colour */
                }
                ++samples;
            }
            emit("[ps3] probe %s: %u blocks, rgb mean %.1f, alpha mean %.1f of 255\n", path.c_str(),
                (unsigned)samples, samples != 0 ? (float)rgb_sum / (float)samples : 0.0f,
                samples != 0 ? (float)a_sum / (float)samples : 0.0f);
        }

        /* DXT payloads have no swap unit (their bytes are the RSX bytes); the
         * colour formats are reversed in 4- or 2-byte units. The swap runs on
         * the stored chain, before the rows are padded. */
        const u32 swap_unit = ps3tex::rsx_swap_unit(header.format);
        if (swap_unit != 0 && ps3tex::swap_payload(staging, layout.dds_total, swap_unit) != layout.dds_total)
        {
            ++unreadable;
            emit("[ps3] texture payload is not a whole number of %u-byte units: %s\n", (unsigned)swap_unit,
                path.c_str());
            FS.r_close(stream);
            continue;
        }
        if (!ps3tex::repack_chain(layout, static_cast<const std::uint8_t*>(staging), layout.dds_total,
                static_cast<std::uint8_t*>(image), layout.total, &layout_error))
        {
            ++unreadable;
            emit("[ps3] texture chain does not repack (%s): %s\n", layout_error, path.c_str());
            FS.r_close(stream);
            continue;
        }

        void* memory = gpu_alloc(size, "texture");
        if (memory == nullptr)
        {
            FS.r_close(stream);
            if (which != 0)
            {
                /* Lightmaps are 26 MiB of the budget and the diffuse set is
                 * already up; running out here must not lose the level. */
                emit("[ps3] out of RSX memory for lightmaps at %s, the rest of the level stays unlit\n",
                    path.c_str());
                return true;
            }
            return false;
        }
        std::memcpy(memory, image, size);

        Texture texture;
        if (rsxAddressToOffset(memory, &texture.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for %s\n", path.c_str());
            FS.r_close(stream);
            return false;
        }
        texture.pitch = layout.pitch;
        texture.format = gcm_format;
        texture.width = (u16)header.width;
        texture.height = (u16)header.height;
        texture.mip_count = mip_count;
        texture.alpha_cut = alpha_cut;
        texture.max_lod = max_lod;
        texture.alias = alias;
        texture.path = path;

        uploaded[name] = (u32)g_textures.size();
        out[shader] = (u32)g_textures.size();
        g_textures.push_back(texture);
        bytes += size;

        emit("[ps3] texture %lu: %s %ux%u %s, %u mips, %lu bytes (%lu stored), pitch %lu, alpha cut %.0f%%, %s\n",
            (unsigned long)g_textures.size(), ps3tex::format_name(header.format), (unsigned)header.width,
            (unsigned)header.height, ps3tex::rsx_format_name(format), (unsigned)texture.mip_count,
            (unsigned long)size, (unsigned long)layout.dds_total, (unsigned long)texture.pitch,
            double(alpha_cut * 100.0f), path.c_str());
        FS.r_close(stream);
    }
    return true;
    };

    if (!upload_pass(0, shader_texture))
        return false;

    /* A draw whose material has no lightmap samples this instead: 128 in every
     * channel, so the fragment program's ".a * 2" is a no-op multiply. 16x16 so
     * the pitch is 64 bytes, the alignment every PSL1GHT sample uses. */
    {
        std::uint8_t* grey = static_cast<std::uint8_t*>(image);
        for (u32 pixel = 0; pixel < 16 * 16; ++pixel)
        {
            grey[pixel * 4 + 0] = 128; /* B */
            grey[pixel * 4 + 1] = 128; /* G */
            grey[pixel * 4 + 2] = 128; /* R */
            grey[pixel * 4 + 3] = 128; /* A: the light channel */
        }
        const u32 swap_unit = ps3tex::rsx_swap_unit(ps3tex::format_a8r8g8b8);
        ps3tex::swap_payload(grey, 16 * 16 * 4, swap_unit);

        void* memory = gpu_alloc(16 * 16 * 4, "neutral lightmap");
        if (memory == nullptr)
            return false;
        std::memcpy(memory, grey, 16 * 16 * 4);

        Texture neutral;
        if (rsxAddressToOffset(memory, &neutral.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for the neutral lightmap\n");
            return false;
        }
        neutral.pitch = 16 * 4;
        neutral.format = GCM_TEXTURE_FORMAT_A8R8G8B8;
        neutral.width = 16;
        neutral.height = 16;
        neutral.mip_count = 1;
        neutral.path = "neutral lightmap";
        g_neutral_lightmap = (u32)g_textures.size();
        g_textures.push_back(neutral);
    }

    if (!upload_pass(1, shader_sun))
        return false;
    if (!upload_pass(2, shader_hemi))
        return false;

    /* The uploads wrote texture memory through the PPU mapping; the texture
     * cache has to be told once, now that every texture is in place. */
    rsxInvalidateTextureCache(g_context, GCM_INVALIDATE_TEXTURE);

    emit("[ps3] textures: %lu uploaded for %lu shader entries, %lu KiB, %lu missing, %lu unmapped, "
         "%lu unreadable, %lu too big, %u with an alpha cut-out, in %lu ms\n",
        (unsigned long)g_textures.size(), (unsigned long)level.shaders.size(), (unsigned long)(bytes / 1024),
        (unsigned long)missing, (unsigned long)unmapped, (unsigned long)unreadable, (unsigned long)too_big,
        cutout_textures,
        (unsigned long)(SDL_GetTicks() - start));

    if (g_textures.empty())
    {
        emit("[ps3] no texture uploaded, refusing to draw a textured frame\n");
        return false;
    }
    return true;
}

/* PS3-DEMO: 22 - the real R1 sky cube (docs/ps3/log/2026-11.md step 50).
 *
 * weather_default_09 names sky\sky_19_cube: 512x512 DXT1, six faces, no mips,
 * caps2 0xFE00. The DDS faces are sequential (128 + n*131,072) and
 * ps3tex::ChainLayout puts them at 0, 131072, ... in RSX memory; every face is
 * 128-byte aligned (GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET, gcm_sys.h:697). This is
 * deliberately not added to g_textures: the level's "textures: N ... KiB" line
 * stays the level's budget, and the sky gets its own line.
 *
 * DDS stores the faces in D3D9 order +X,-X,+Y,-Y,+Z,-Z. gcm_sys.h does not
 * document the RSX face order; the upload is an identity copy so the first
 * hardware frame answers that one open question instead of guessing here. */
bool upload_sky()
{
    const char* const kSkyName = "sky\\sky_19_cube";

    trace("sky: resolving sky\\sky_19_cube");
    std::string alias;
    std::string path;
    ps3geom::texture_path_for(kSkyName, kLevelDirName, alias, path);

    CStreamReader* stream = FS.rs_open(alias.c_str(), path.c_str());
    if (stream == nullptr)
    {
        emit("[ps3] sky: %s is missing (tried %s)\n", kSkyName, path.c_str());
        return false;
    }

    std::uint8_t header_bytes[128];
    if (stream->length() < static_cast<int>(sizeof(header_bytes)))
    {
        emit("[ps3] sky: %s is shorter than a DDS header\n", path.c_str());
        FS.r_close(stream);
        return false;
    }
    stream->seek(0);
    stream->r(header_bytes, sizeof(header_bytes));

    ps3tex::Header header;
    const char* error = nullptr;
    if (!ps3tex::parse_header(header_bytes, sizeof(header_bytes), header, &error))
    {
        emit("[ps3] sky: unreadable (%s): %s\n", error, path.c_str());
        FS.r_close(stream);
        return false;
    }
    if (!header.cubemap || header.face_count != 6)
    {
        emit("[ps3] sky: %s is not a six-face cubemap (cube %d, faces %u)\n", path.c_str(),
            header.cubemap ? 1 : 0, (unsigned)header.face_count);
        FS.r_close(stream);
        return false;
    }
    if (header.format != ps3tex::format_dxt1)
    {
        emit("[ps3] sky: %s is %s, expected DXT1\n", path.c_str(), ps3tex::format_name(header.format));
        FS.r_close(stream);
        return false;
    }

    ps3tex::ChainLayout layout;
    const char* layout_error = nullptr;
    if (!ps3tex::chain_layout(header, layout, &layout_error) ||
        std::uint64_t(header.data_offset) + layout.dds_total > std::uint64_t(stream->length()) ||
        layout.total > kTextureImageBytes || layout.dds_total > kTextureStagingBytes)
    {
        emit("[ps3] sky: bad layout (%s): %s, file %ld bytes, needs %lu + %lu\n", path.c_str(),
            layout_error != nullptr ? layout_error : "file or buffer too small",
            (long)stream->length(), (unsigned long)header.data_offset, (unsigned long)layout.dds_total);
        FS.r_close(stream);
        return false;
    }

    void* staging = memalign(128, layout.dds_total);
    void* image = memalign(128, layout.total);
    if (staging == nullptr || image == nullptr)
    {
        emit("[ps3] sky: out of host memory for %lu + %lu bytes\n", (unsigned long)layout.dds_total,
            (unsigned long)layout.total);
        free(staging);
        free(image);
        FS.r_close(stream);
        return false;
    }

    stream->seek(static_cast<int>(header.data_offset));
    stream->r(staging, layout.dds_total);
    const bool repacked = ps3tex::repack_chain(layout, static_cast<const std::uint8_t*>(staging),
        layout.dds_total, static_cast<std::uint8_t*>(image), layout.total, &layout_error);
    if (!repacked)
    {
        emit("[ps3] sky: the cube does not repack (%s): %s\n", layout_error, path.c_str());
        free(staging);
        free(image);
        FS.r_close(stream);
        return false;
    }

    void* memory = gpu_alloc(layout.total, "sky cube");
    if (memory == nullptr)
    {
        free(staging);
        free(image);
        FS.r_close(stream);
        return false;
    }
    std::memcpy(memory, image, layout.total);
    free(staging);
    free(image);
    FS.r_close(stream);

    Texture sky;
    if (rsxAddressToOffset(memory, &sky.offset) != 0)
    {
        emit("[ps3] sky: rsxAddressToOffset failed for the cube\n");
        return false;
    }
    sky.pitch = layout.pitch;
    sky.format = GCM_TEXTURE_FORMAT_DXT1;
    sky.width = (u16)header.width;
    sky.height = (u16)header.height;
    sky.mip_count = (u16)layout.level_count;
    sky.max_lod = (u16)(layout.level_count - 1);
    sky.cubemap = true;
    sky.alias = alias;
    sky.path = path;
    g_sky_texture = sky;

    /* The full-screen triangle: clip-space corners, z/w already 1. Only the
     * .xy reach the shader; keep the stride at 16 bytes (F32x4). */
    static const float kSkyVertices[3][4] =
    {
        {-1.0f, -1.0f, 1.0f, 1.0f},
        {3.0f, -1.0f, 1.0f, 1.0f},
        {-1.0f, 3.0f, 1.0f, 1.0f},
    };
    void* vertices = gpu_alloc(sizeof(kSkyVertices), "sky vertices");
    if (vertices == nullptr)
        return false;
    std::memcpy(vertices, kSkyVertices, sizeof(kSkyVertices));
    if (rsxAddressToOffset(vertices, &g_sky_vertex_offset) != 0)
    {
        emit("[ps3] sky: rsxAddressToOffset failed for the sky triangle\n");
        return false;
    }

    g_sky_ready = true;
    rsxInvalidateTextureCache(g_context, GCM_INVALIDATE_TEXTURE);
    emit("[ps3] sky: %s %ux%u %s cube, %u faces x %lu bytes = %lu bytes (%lu KiB), pitch %lu, "
         "RSX offset %u, face align %u, DDS order +X -X +Y -Y +Z -Z, sky_color (%.3f %.3f %.3f) x2 "
         "(config %.3f %.3f %.3f, old-style x%.1f)\n",
        path.c_str(), (unsigned)header.width, (unsigned)header.height, ps3tex::format_name(header.format),
        (unsigned)header.face_count, (unsigned long)layout.face_size, (unsigned long)layout.total,
        (unsigned long)(layout.total / 1024), (unsigned long)layout.pitch, (unsigned)sky.offset,
        (unsigned)GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET, kSkyColour[0], kSkyColour[1], kSkyColour[2],
        kSkyConfigColour[0], kSkyConfigColour[1], kSkyConfigColour[2], kSkyOldStyleScale);
    return true;
}

/* PS3-DEMO: 24 - reads the engine's textures.ltx [association] table from
 * $game_textures$ through the same filesystem as the textures. The terrain
 * association is always seeded as a fallback so a missing textures.ltx leaves
 * the step-63/64 terrain detail working and disables the rest cleanly. */
bool load_detail_associations(std::map<std::string, ps3geom::DetailAssociation>& out)
{
    bool parsed = false;
    IReader* reader = FS.r_open("$game_textures$", "textures.ltx");
    if (reader == nullptr)
    {
        emit("[ps3] detail: $game_textures$/textures.ltx is missing; only the built-in terrain detail is used\n");
    }
    else
    {
        std::string error;
        parsed = ps3geom::parse_detail_associations(
            static_cast<const char*>(reader->pointer()), static_cast<std::size_t>(reader->length()), out, &error);
        FS.r_close(reader);
        if (parsed)
            emit("[ps3] detail: textures.ltx parsed, %lu diffuse associations\n", (unsigned long)out.size());
        else
            emit("[ps3] detail: textures.ltx parse failed (%s); only the built-in terrain detail is used\n",
                error.c_str());
    }

    const std::string terrain_key = ps3geom::normalize_texture_name(kTerrainDetailBase);
    if (out.find(terrain_key) == out.end())
    {
        ps3geom::DetailAssociation fallback;
        fallback.detail = ps3geom::normalize_texture_name(kTerrainDetailTexture);
        fallback.scale = kTerrainDetailScale;
        out[terrain_key] = fallback;
        emit("[ps3] detail: added the built-in terrain detail fallback\n");
    }
    return parsed;
}

/* Loads one detail DDS into g_detail_textures' style Texture record. The same
 * PSL1GHT-free DDS parser/chain layout as the level textures is used; a
 * missing or malformed map only skips that detail texture. */
bool load_detail_texture(const std::string& name, Texture& out, std::size_t& rsx_bytes)
{
    std::string alias;
    std::string path;
    ps3geom::texture_path_for(name, kLevelDirName, alias, path);
    CStreamReader* stream = FS.rs_open(alias.c_str(), path.c_str());
    if (stream == nullptr)
    {
        emit("[ps3] detail: %s is missing (tried %s)\n", name.c_str(), path.c_str());
        return false;
    }

    std::uint8_t header_bytes[128];
    if (stream->length() < static_cast<int>(sizeof(header_bytes)))
    {
        emit("[ps3] detail: %s is shorter than a DDS header\n", path.c_str());
        FS.r_close(stream);
        return false;
    }
    stream->seek(0);
    stream->r(header_bytes, sizeof(header_bytes));

    ps3tex::Header header;
    const char* error = nullptr;
    if (!ps3tex::parse_header(header_bytes, sizeof(header_bytes), header, &error))
    {
        emit("[ps3] detail: unreadable (%s): %s\n", error, path.c_str());
        FS.r_close(stream);
        return false;
    }
    if (header.cubemap)
    {
        emit("[ps3] detail: %s is a cubemap, expected a 2D detail texture\n", path.c_str());
        FS.r_close(stream);
        return false;
    }

    ps3tex::ChainLayout layout;
    const char* layout_error = nullptr;
    if (!ps3tex::chain_layout(header, layout, &layout_error) ||
        std::uint64_t(header.data_offset) + layout.dds_total > std::uint64_t(stream->length()) ||
        layout.total > kTextureImageBytes || layout.dds_total > kTextureStagingBytes)
    {
        emit("[ps3] detail: bad layout (%s): %s, file %ld bytes, needs %lu + %lu\n", path.c_str(),
            layout_error != nullptr ? layout_error : "file or buffer too small",
            (long)stream->length(), (unsigned long)header.data_offset, (unsigned long)layout.dds_total);
        FS.r_close(stream);
        return false;
    }

    const u8 gcm_format = gcm_texture_format(ps3tex::rsx_format(header.format));
    if (gcm_format == 0)
    {
        emit("[ps3] detail: %s has no RSX format (%s)\n", path.c_str(), ps3tex::format_name(header.format));
        FS.r_close(stream);
        return false;
    }

    void* staging = memalign(128, layout.dds_total);
    void* image = memalign(128, layout.total);
    if (staging == nullptr || image == nullptr)
    {
        emit("[ps3] detail: out of host memory for %lu + %lu bytes\n", (unsigned long)layout.dds_total,
            (unsigned long)layout.total);
        free(staging);
        free(image);
        FS.r_close(stream);
        return false;
    }

    stream->seek(static_cast<int>(header.data_offset));
    stream->r(staging, layout.dds_total);
    FS.r_close(stream);

    const u32 swap_unit = ps3tex::rsx_swap_unit(header.format);
    if (swap_unit != 0 && ps3tex::swap_payload(staging, layout.dds_total, swap_unit) != layout.dds_total)
    {
        emit("[ps3] detail: payload is not a whole number of %u-byte units: %s\n", (unsigned)swap_unit,
            path.c_str());
        free(staging);
        free(image);
        return false;
    }
    if (!ps3tex::repack_chain(layout, static_cast<const std::uint8_t*>(staging), layout.dds_total,
            static_cast<std::uint8_t*>(image), layout.total, &layout_error))
    {
        emit("[ps3] detail: chain does not repack (%s): %s\n",
            layout_error != nullptr ? layout_error : "unknown", path.c_str());
        free(staging);
        free(image);
        return false;
    }

    void* memory = gpu_alloc(layout.total, "detail texture");
    if (memory == nullptr)
    {
        free(staging);
        free(image);
        return false;
    }
    std::memcpy(memory, image, layout.total);
    free(staging);
    free(image);

    Texture detail;
    if (rsxAddressToOffset(memory, &detail.offset) != 0)
    {
        emit("[ps3] detail: rsxAddressToOffset failed\n");
        return false;
    }
    detail.pitch = layout.pitch;
    detail.format = gcm_format;
    detail.width = (u16)header.width;
    detail.height = (u16)header.height;
    detail.mip_count = (u16)layout.level_count;
    detail.max_lod = (u16)(layout.level_count - 1);
    detail.alias = alias;
    detail.path = path;
    out = detail;
    rsx_bytes = layout.total;
    emit("[ps3] detail: %s %ux%u %s, %u mips, %lu bytes (%lu stored), pitch %lu, RSX offset %u (%s)\n",
        path.c_str(), (unsigned)header.width, (unsigned)header.height, ps3tex::format_name(header.format),
        (unsigned)detail.mip_count, (unsigned long)layout.total, (unsigned long)layout.dds_total,
        (unsigned long)layout.pitch, (unsigned)detail.offset, alias.c_str());
    return true;
}

/* Uploads every detail map named by a diffuse association of a shader entry
 * the demo's level or tree pass uses (MT0/MT2 plus MT7/MT11 bark). */
bool upload_detail_textures(const ps3geom::Level& level,
    const std::map<std::string, ps3geom::DetailAssociation>& associations,
    std::vector<u32>& shader_detail, std::vector<float>& shader_detail_scale)
{
    shader_detail.assign(level.shaders.size(), kNoTexture);
    shader_detail_scale.assign(level.shaders.size(), 0.0f);
    g_detail_textures.clear();

    std::vector<bool> used(level.shaders.size(), false);
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (!visual.has_container || visual.shader_id >= used.size())
            continue;
        if (is_drawn_type(visual.type))
            used[visual.shader_id] = true;
    }

    std::vector<std::string> shader_detail_name(level.shaders.size());
    for (std::size_t shader = 0; shader < level.shaders.size(); ++shader)
    {
        if (!used[shader])
            continue;
        const std::string base =
            ps3geom::normalize_texture_name(ps3geom::base_texture_name(level.shaders[shader]));
        if (base.empty())
            continue;
        const auto found = associations.find(base);
        if (found == associations.end())
            continue;
        shader_detail_name[shader] = found->second.detail;
        shader_detail_scale[shader] = found->second.scale;
    }

    std::vector<std::string> detail_names;
    for (const std::string& name : shader_detail_name)
        if (!name.empty() && std::find(detail_names.begin(), detail_names.end(), name) == detail_names.end())
            detail_names.push_back(name);
    std::sort(detail_names.begin(), detail_names.end());

    std::map<std::string, u32> detail_slots;
    std::size_t total_bytes = 0;
    unsigned missing = 0;
    for (std::size_t i = 0; i < detail_names.size(); ++i)
    {
        Texture texture;
        std::size_t bytes = 0;
        if (!load_detail_texture(detail_names[i], texture, bytes))
        {
            ++missing;
            continue;
        }
        const u32 index = (u32)g_detail_textures.size();
        g_detail_textures.push_back(texture);
        detail_slots[detail_names[i]] = index;
        total_bytes += bytes;
    }
    if (!g_detail_textures.empty())
        rsxInvalidateTextureCache(g_context, GCM_INVALIDATE_TEXTURE);

    std::size_t detailed_shaders = 0;
    for (std::size_t shader = 0; shader < level.shaders.size(); ++shader)
    {
        if (shader_detail_name[shader].empty())
            continue;
        const auto slot = detail_slots.find(shader_detail_name[shader]);
        if (slot == detail_slots.end())
        {
            shader_detail_scale[shader] = 0.0f;
            continue;
        }
        shader_detail[shader] = slot->second;
        ++detailed_shaders;
    }

    emit("[ps3] detail: %lu/%lu detail textures uploaded for %lu of %lu level shader entries "
         "(%lu KiB RSX), %u missing\n",
        (unsigned long)g_detail_textures.size(), (unsigned long)detail_names.size(),
        (unsigned long)detailed_shaders, (unsigned long)level.shaders.size(),
        (unsigned long)(total_bytes / 1024), missing);
    return !g_detail_textures.empty();
}

/* Describes and binds one texture to a fragment program sampler unit. Split
 * from bind_texture() so the sky cube, which is not in g_textures, uses exactly
 * the same descriptor path (including the cubemap flag). */
void bind_texture_data(const Texture& texture, u8 unit, u8 wrap)
{
    gcmTexture description;
    std::memset(&description, 0, sizeof(description));
    description.format = (u8)(texture.format | GCM_TEXTURE_FORMAT_LIN);
    /* gcm_sys.h documents this field as a boolean, but librsx writes it into
     * NV40TCL_TEX_FORMAT_MIPMAP_COUNT (a count, nv40.h:4867) and every PSL1GHT
     * sample sets 1 for a single-level texture - so it is the number of levels
     * uploaded. A texture without mips must also use a non-mipmap min filter,
     * or the hardware samples levels that are not there. */
    description.mipmap = (u8)texture.mip_count;
    description.dimension = GCM_TEXTURE_DIMS_2D;
    description.cubemap = texture.cubemap ? GCM_TRUE : GCM_FALSE;
    description.remap = ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) |
                         (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) |
                         (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT));
    description.width = texture.width;
    description.height = texture.height;
    description.depth = 1;
    description.location = GCM_LOCATION_RSX;
    description.pitch = texture.pitch;
    description.offset = texture.offset;

    /* No cache invalidate here: the texture *data* never changes after the
     * upload, and invalidating per bind (716 a frame) is what pushed the frame
     * time over the vsync step (60 -> 30 fps). It runs once after the uploads. */
    rsxLoadTexture(g_context, unit, &description);
    rsxTextureControl(g_context, unit, GCM_TRUE, 0 << 8, texture.max_lod << 8, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(g_context, unit, 0,
        texture.mip_count > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_LINEAR : GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR,
        GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    /* Diffuse UVs span +-32 tiles, so those need REPEAT; a lightmap UV stays
     * inside one page and must not wrap into the neighbouring one. */
    rsxTextureWrapMode(g_context, unit, wrap, wrap, wrap, 0, GCM_TEXTURE_ZFUNC_LESS, 0);
}

/* Binds an index into the level's g_textures table. */
void bind_texture(u32 index, u8 unit, u8 wrap)
{
    if (index >= g_textures.size())
        return;
    bind_texture_data(g_textures[index], unit, wrap);
}

/* PS3-DEMO: 26 - spatial Morton key in the XZ plane for baked tree instances. */
std::uint32_t tree_morton_key(float x, float z, float min_x, float max_x, float min_z, float max_z)
{
    const auto quantize = [](float value, float lo, float hi) {
        if (!(hi > lo))
            return 0u;
        float t = (value - lo) / (hi - lo);
        if (!(t > 0.0f))
            t = 0.0f;
        if (t > 1.0f)
            t = 1.0f;
        return std::uint32_t(t * 1023.0f + 0.5f);
    };
    const std::uint32_t qx = quantize(x, min_x, max_x);
    const std::uint32_t qz = quantize(z, min_z, max_z);
    std::uint32_t key = 0;
    for (int bit = 0; bit < 10; ++bit)
    {
        key |= ((qx >> bit) & 1u) << (2 * bit);
        key |= ((qz >> bit) & 1u) << (2 * bit + 1);
    }
    return key;
}

/* Bakes one tree instance's compact model vertices to world space and bakes
 * the R1 flora lighting formula (tree.vcg) into vertex colour. The math is the
 * same as the instanced vertex program: world = p * xform (row vector, row 3
 * translation), normal = normalize(n * xform), L_final = L_unpack.rgb +
 * L_hemi + L_sun + ambient. tree.fcg then multiplies base * colour * 2. */
void bake_tree_instance(const ps3geom::TreeVertex* source, std::uint32_t count, const TreeDraw& tree,
    std::vector<BakedTreeVertex>& out)
{
    const float* const m = tree.xform;
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const ps3geom::TreeVertex& v = source[i];
        BakedTreeVertex baked = {};
        for (int axis = 0; axis < 3; ++axis)
        {
            baked.position[axis] = v.position[0] * m[0 + axis] + v.position[1] * m[4 + axis] +
                v.position[2] * m[8 + axis] + m[12 + axis];
        }
        baked.uv[0] = v.uv[0];
        baked.uv[1] = v.uv[1];

        float n[3];
        for (int axis = 0; axis < 3; ++axis)
            n[axis] = v.normal[0] * m[0 + axis] + v.normal[1] * m[4 + axis] + v.normal[2] * m[8 + axis];
        const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length > 1.0e-8f)
        {
            n[0] /= length;
            n[1] /= length;
            n[2] /= length;
        }

        const float l_base = v.hemi;
        const float unpack_w = tree.c_scale[3] * l_base + tree.c_bias[3];
        const float sun_dot = n[0] * -g_tree_sun_dir[0] + n[1] * -g_tree_sun_dir[1] + n[2] * -g_tree_sun_dir[2];
        const float sun_term = 0.25f + 0.75f * sun_dot;
        const float sun_scale = l_base * tree.c_sun[0] + tree.c_sun[1];
        for (int axis = 0; axis < 3; ++axis)
        {
            const float l_unpack = tree.c_scale[axis] * l_base + tree.c_bias[axis];
            const float l_hemi = kEnvHemi[axis] * unpack_w;
            const float l_sun = kEnvSun[axis] * sun_term * sun_scale;
            baked.color[axis] = l_unpack + l_hemi + l_sun + kEnvAmbient[axis];
        }
        out.push_back(baked);
    }
}

bool load_level(std::vector<Group>& groups, float bbox_min[3], float bbox_max[3],
    std::vector<ps3geom::SwiWindow>& windows, std::vector<TreeDraw>& trees,
    std::vector<BakedTreeGroup>& baked_trees)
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

    /* PS3-DEMO: 11 - the MT2 visuals' own LOD windows, out of their OGF_SWIDATA. */
    windows = std::move(level.swi_windows);
    emit("[ps3] MT2 LOD: %lu windows from OGF_SWIDATA\n", (unsigned long)windows.size());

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

    /* PS3-DEMO: 4 - plan the merged draws before the uploads, because the merged
     * index buffers are filled while each source index buffer is still in the
     * staging buffer. Key: (visual type, vertex buffer, shader). */
    std::vector<MergedDraw> merged;
    {
        std::map<std::uint64_t, std::size_t> by_key;
        for (const ps3geom::Visual& visual : level.visuals)
        {
            if (!visual.has_container || visual.i_count == 0)
                continue;
            bool drawable = false;
            for (std::uint8_t type : kDrawableTypes)
                drawable = drawable || visual.type == type;
            if (!drawable)
                continue;
            if (visual.vb_index >= geometry.vertex_buffers.size() || visual.ib_index >= geometry.index_buffers.size())
                continue;
            /* The merge copies these ranges verbatim, so they have to fit - and the
             * rebased index has to fit in u16. */
            const ps3geom::VertexBuffer& source_vb = geometry.vertex_buffers[visual.vb_index];
            const ps3geom::IndexBuffer& source_ib = geometry.index_buffers[visual.ib_index];
            if (std::uint64_t(visual.v_base) + visual.v_count > source_vb.vertex_count ||
                std::uint64_t(visual.i_base) + visual.i_count > source_ib.index_count ||
                std::uint64_t(visual.v_base) + visual.v_count > 65535)
            {
                emit("[ps3] merge: visual out of range, skipped (VB %u %u+%u of %u, IB %u %u+%u of %u)\n",
                    visual.vb_index, visual.v_base, visual.v_count, source_vb.vertex_count, visual.ib_index,
                    visual.i_base, visual.i_count, source_ib.index_count);
                continue;
            }

            const std::uint64_t key = (std::uint64_t(visual.type) << 48) | (std::uint64_t(visual.vb_index) << 24) |
                                      std::uint64_t(visual.shader_id);
            std::size_t index;
            const auto known = by_key.find(key);
            if (known == by_key.end())
            {
                index = merged.size();
                by_key[key] = index;
                MergedDraw fresh;
                fresh.type = visual.type;
                fresh.vb_index = visual.vb_index;
                fresh.shader_id = visual.shader_id;
                merged.push_back(fresh);
            }
            else
            {
                index = known->second;
            }

            MergeRange range;
            range.ib_index = visual.ib_index;
            range.i_base = visual.i_base;
            range.i_count = visual.i_count;
            range.v_base = visual.v_base;
            range.dst_index = merged[index].index_count;
            range.lod_first_window = visual.has_swi ? visual.swi_first_window : 0;
            range.lod_window_count = visual.has_swi ? visual.swi_window_count : 0;
            for (int axis = 0; axis < 3; ++axis)
                range.sphere_center[axis] = visual.bs_center[axis];
            range.sphere_radius = visual.bs_radius;
            merged[index].ranges.push_back(range);
            merged[index].index_count += visual.i_count;
        }
    }

    std::size_t merged_indices = 0;
    for (MergedDraw& draw : merged)
    {
        draw.cpu_offset = (std::uint32_t)(merged_indices * 2);
        merged_indices += draw.index_count;
    }
    std::uint8_t* merged_cpu = static_cast<std::uint8_t*>(memalign(128, merged_indices * 2));
    if (merged_cpu == nullptr)
    {
        emit("[ps3] out of memory for the %lu KiB merged index buffer\n",
            (unsigned long)(merged_indices * 2 / 1024));
        return false;
    }
    struct MergedGuard
    {
        void* pointer = nullptr;
        ~MergedGuard() { free(pointer); }
    } merged_guard{merged_cpu};

    emit("[ps3] merge: %lu draws for %lu visuals, %lu indices, %lu KiB\n", (unsigned long)merged.size(),
        (unsigned long)level.visuals.size(), (unsigned long)merged_indices,
        (unsigned long)(merged_indices * 2 / 1024));

    /* PS3-DEMO: 12 - the trees. Instances of a tree model share one container, so
     * the model's index range is built once and every instance draws it with its
     * own OGF_TREEDEF2 transform: 79 MT7 models and 97 MT11 models, 546,540
     * indices (1,067 KiB; MT11 draws only its coarsest window), rather than the
     * per-instance copies. MT11 draws
     * the *coarsest* window: the demo orbit is >= 1.5 km from every tree it keeps,
     * where the engine's LOD pick is the last window (level-verify measures 411 of
     * 411 at the coarsest for MT2 at this range). MT7 has no LOD data at all, so
     * its models are drawn whole.
     *
     * PS3-DEMO: 18/46 - the same model ranges are also repacked into a dedicated
     * 40-byte tree vertex buffer (docs/ps3/log/2026-10.md steps 37/46: 279,266 vertices in 176
     * models, 11.17 MB / 10.65 MiB; the 4th float is the parsed wind fraction,
     * unused until a camera close enough to show the wind exists). The indices
     * are already v_base-relative, so they address a
     * model's own first vertex; the model's new base is therefore applied to the
     * vertex attribute offset, not added to the u16 index (162 of the 176 models
     * start past 65,535 in the packed buffer - measured on l01_escape). */
    struct TreeModel
    {
        std::uint32_t vb_index;
        std::uint32_t ib_index;
        std::uint32_t i_base; // window start, absolute in the index buffer
        std::uint32_t index_count;
        std::uint32_t v_base; // source range for the tree repack
        std::uint32_t v_count;
        std::uint32_t compact_v; // PS3-DEMO: 26 - highest coarsest-window index + 1
        std::uint32_t dst_vertex; // first vertex in the tree staging buffer
        std::uint32_t dst_index; // first index in the tree staging buffer
        std::uint32_t rsx_offset; // bytes in the RSX tree index buffer, filled on upload
    };
    std::vector<TreeModel> tree_models;
    std::vector<TreeDraw> tree_plan;
    {
        std::map<std::uint64_t, std::size_t> by_tuple;
        std::uint32_t tree_indices = 0;
        std::uint32_t tree_vertices = 0;
        for (const ps3geom::Visual& visual : level.visuals)
        {
            if (visual.type != 7 && visual.type != 11)
                continue;
            if (!visual.has_container || !visual.has_treedef || visual.i_count == 0)
                continue;
            if (visual.vb_index >= geometry.vertex_buffers.size() ||
                visual.ib_index >= geometry.index_buffers.size())
                continue;
            if (std::uint64_t(visual.v_base) + visual.v_count > 65535)
                continue;

            std::uint32_t offset = 0;
            std::uint32_t count = visual.i_count;
            if (visual.type == 11)
            {
                if (!visual.has_swi_id || visual.swi_id >= geometry.swis.size())
                    continue;
                const ps3geom::SwiItem& item = geometry.swis[visual.swi_id];
                if (item.window_count == 0 ||
                    item.first_window + item.window_count > geometry.swi_windows.size())
                    continue;
                const ps3geom::SwiWindow& window =
                    geometry.swi_windows[item.first_window + item.window_count - 1];
                offset = window.offset;
                count = std::uint32_t(window.num_tris) * 3;
            }
            if (std::uint64_t(offset) + count > visual.i_count)
                continue;

            const std::uint64_t key = (std::uint64_t(visual.vb_index) << 48) |
                (std::uint64_t(visual.v_base) << 32) | (std::uint64_t(visual.ib_index) << 16) |
                std::uint64_t(visual.i_base);
            std::size_t model;
            const auto known = by_tuple.find(key);
            if (known == by_tuple.end())
            {
                model = tree_models.size();
                by_tuple[key] = model;
                TreeModel fresh = {};
                fresh.vb_index = visual.vb_index;
                fresh.ib_index = visual.ib_index;
                fresh.i_base = visual.i_base + offset;
                fresh.index_count = count;
                fresh.v_base = visual.v_base;
                fresh.v_count = visual.v_count;
                fresh.compact_v = 0;
                fresh.dst_vertex = tree_vertices;
                fresh.dst_index = tree_indices;
                fresh.rsx_offset = 0;
                tree_vertices += visual.v_count;
                tree_indices += count;
                tree_models.push_back(fresh);
            }
            else
            {
                model = known->second;
                if (tree_models[model].v_count != visual.v_count)
                {
                    emit("[ps3] trees: model key collision (v_count %u vs %u), instance skipped\n",
                        (unsigned)tree_models[model].v_count, (unsigned)visual.v_count);
                    continue;
                }
            }

            TreeDraw tree = {};
            tree.model_index = (std::uint32_t)model;
            tree.vertex_offset = tree_models[model].dst_vertex * kTreeVertexStride; // base added on upload
            tree.index_offset = tree_models[model].dst_index; // index offset until upload
            tree.index_count = tree_models[model].index_count;
            tree.shader_id = visual.shader_id;
            /* PS3-DEMO: 18 - the per-instance flora constants (docs/ps3/log/2026-10.md step 36). */
            tree_lighting_constants(visual.tree_scale, visual.tree_bias, tree.c_scale, tree.c_bias,
                tree.c_sun);
            for (int i = 0; i < 16; ++i)
                tree.xform[i] = visual.tree_xform[i];
            for (int axis = 0; axis < 3; ++axis)
                tree.sphere_center[axis] = visual.bs_center[axis];
            tree.sphere_radius = visual.bs_radius;
            tree_plan.push_back(tree);
        }
    }

    std::uint8_t* tree_cpu = nullptr;
    std::uint8_t* tree_vertex_cpu = nullptr;
    std::size_t tree_vertex_bytes = 0;
    if (!tree_models.empty())
    {
        std::uint32_t tree_indices = tree_models.back().dst_index + tree_models.back().index_count;
        tree_cpu = static_cast<std::uint8_t*>(memalign(128, std::size_t(tree_indices) * 2));
        if (tree_cpu == nullptr)
        {
            emit("[ps3] out of memory for the %lu KiB tree index buffer\n", (unsigned long)(tree_indices * 2 / 1024));
            return false;
        }
        const std::uint32_t tree_vertices = tree_models.back().dst_vertex + tree_models.back().v_count;
        tree_vertex_bytes = std::size_t(tree_vertices) * kTreeVertexStride;
        tree_vertex_cpu = static_cast<std::uint8_t*>(memalign(128, tree_vertex_bytes));
        if (tree_vertex_cpu == nullptr)
        {
            emit("[ps3] out of memory for the %lu KiB tree vertex buffer\n",
                (unsigned long)(tree_vertex_bytes / 1024));
            free(tree_cpu);
            return false;
        }
    }
    struct TreeGuard
    {
        void* indices = nullptr;
        void* vertices = nullptr;
        ~TreeGuard() { free(indices); free(vertices); }
    } tree_guard{tree_cpu, tree_vertex_cpu};

    emit("[ps3] trees: %lu instances, %lu models, %lu indices, %lu KiB; %lu vertices, %lu KiB\n",
        (unsigned long)tree_plan.size(), (unsigned long)tree_models.size(),
        tree_models.empty() ? 0ul : (unsigned long)(tree_models.back().dst_index + tree_models.back().index_count),
        tree_models.empty() ? 0ul
                            : (unsigned long)((tree_models.back().dst_index + tree_models.back().index_count) * 2 / 1024),
        tree_models.empty() ? 0ul : (unsigned long)(tree_models.back().dst_vertex + tree_models.back().v_count),
        (unsigned long)(tree_vertex_bytes / 1024));

    /* The RSX fetches vertex and index data big-endian (PSL1GHT's own samples
     * reorder bytes for it), and level.geom stores its payloads little-endian
     * like every other engine file, so nothing can be copied to RSX memory as
     * it comes out of the archive - see docs/ps3/log/2026-10.md, milestone 5 step 7. The swap
     * runs on a cached staging buffer: RSX memory is mapped uncached, so
     * reading it back to convert in place would be the slow way round. One
     * buffer, sized for the largest payload, serves all 29 of them.
     *
     * A second buffer holds the float vertices the repack produces (position +
     * diffuse UV, 20 bytes); the native payload and its conversion are alive at
     * the same time. */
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
    /* Every failure path below returns early; the sizes are stated as a budget
     * (2,048 KiB for l01_escape), so they are always released. */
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

    std::vector<ps3geom::FloatVertex> float_vertices;
    for (std::size_t i = 0; i < geometry.vertex_buffers.size(); ++i)
    {
        const ps3geom::VertexBuffer& source = geometry.vertex_buffers[i];
        GpuBuffer& target = vertex_buffers[i];

        const std::size_t converted_size = std::size_t(source.vertex_count) * kVertexStride;
        emit("[ps3] >> vertex buffer %lu/%lu: %lu vertices, %lu native -> %lu float bytes\n",
            (unsigned long)(i + 1), (unsigned long)geometry.vertex_buffers.size(),
            (unsigned long)source.vertex_count, (unsigned long)source.data_size, (unsigned long)converted_size);

        if (!geom_source.read(source.data_offset, staging, source.data_size))
        {
            emit("[ps3] reading vertex buffer %lu failed\n", (unsigned long)i);
            return false;
        }
        /* File byte order -> the order the RSX (and the PPU) reads. */
        if (!ps3geom::swap_vertex_payload(staging, source.vertex_count, source.stride, source.decl, 0))
        {
            emit("[ps3] vertex buffer %lu: declaration does not convert\n", (unsigned long)i);
            return false;
        }

        /* PS3-DEMO: 18/46 - repack this buffer's tree-model ranges into the
         * dedicated 40-byte tree buffer. The payload is shared, so this is the
         * one place that has the swapped bytes; each model is converted once. */
        for (const TreeModel& model : tree_models)
        {
            if (model.vb_index != i || tree_vertex_cpu == nullptr)
                continue;
            std::vector<ps3geom::TreeVertex> tree_vertices;
            std::string tree_error;
            if (!ps3geom::repack_tree_vertices(static_cast<const std::uint8_t*>(staging), source.data_size, source,
                    model.v_base, model.v_count, tree_vertices, tree_error))
            {
                emit("[ps3] tree model in vertex buffer %lu: %s\n", (unsigned long)i, tree_error.c_str());
                return false;
            }
            std::memcpy(tree_vertex_cpu + std::size_t(model.dst_vertex) * kTreeVertexStride, tree_vertices.data(),
                std::size_t(model.v_count) * kTreeVertexStride);
        }

        /* PS3-DEMO: 2a - position + the engine's 24-bit diffuse UV, as floats.
         * The RSX can only be given F32/U8 attributes through PSL1GHT, so the
         * packed s16 form is unpacked here (ps3/geom/vertex_repack.h). */
        std::string repack_error;
        if (!ps3geom::repack_vertices(static_cast<const std::uint8_t*>(staging), source.data_size, source,
                float_vertices, repack_error))
        {
            emit("[ps3] vertex buffer %lu: %s\n", (unsigned long)i, repack_error.c_str());
            return false;
        }

        /* The converted positions are read back on the PPU, which is
         * big-endian like the RSX: a byte order or layout mistake shows up here,
         * before the first frame, instead of as a triangle soup. */
        for (const ps3geom::FloatVertex& vertex : float_vertices)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                const float value = vertex.position[axis];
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

        target.size = converted_size;
        target.memory = gpu_alloc(converted_size, "vertex buffer");
        if (target.memory == nullptr)
            return false;
        std::memcpy(target.memory, float_vertices.data(), converted_size);
        if (rsxAddressToOffset(target.memory, &target.offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for vertex buffer %lu\n", (unsigned long)i);
            return false;
        }
        total_uploaded += converted_size;
    }

    for (std::size_t i = 0; i < geometry.index_buffers.size(); ++i)
    {
        const ps3geom::IndexBuffer& source = geometry.index_buffers[i];
        GpuBuffer& target = index_buffers[i];

        target.size = source.data_size;
        emit("[ps3] >> index buffer %lu/%lu: %lu bytes (merged, not uploaded)\n", (unsigned long)(i + 1),
            (unsigned long)geometry.index_buffers.size(), (unsigned long)source.data_size);
        if (!geom_source.read(source.data_offset, staging, source.data_size))
        {
            emit("[ps3] reading index buffer %lu failed\n", (unsigned long)i);
            return false;
        }
        ps3geom::swap_index_payload(staging, source.index_count);

        /* PS3-DEMO: 4 - append this buffer's ranges to their merged buffers,
         * rebasing every index by its visual's v_base. The staging buffer is in
         * the PPU's byte order, so the u16 reads and writes are direct. */
        const std::uint16_t* const source_indices = static_cast<const std::uint16_t*>(staging);
        for (const MergedDraw& draw : merged)
        {
            for (const MergeRange& range : draw.ranges)
            {
                if (range.ib_index != i)
                    continue;
                std::uint16_t* const destination =
                    reinterpret_cast<std::uint16_t*>(merged_cpu + draw.cpu_offset + range.dst_index * 2);
                for (std::uint32_t index = 0; index < range.i_count; ++index)
                    destination[index] = (std::uint16_t)(source_indices[range.i_base + index] + range.v_base);
            }
        }

        /* PS3-DEMO: 12/18 - the same for each tree model's range: one copy per
         * model, shared by every instance. The model's vertices are in the
         * dedicated tree buffer at dst_vertex, and the source indices are
         * already v_base-relative, i.e. 0..v_count-1 of that model. They stay
         * that way: the tree buffer holds 279,266 vertices, so adding the global
         * dst_vertex (up to 276,970) to a u16 index would overflow. The model
         * base goes into the vertex attribute offset instead, exactly like a
         * per-model v_base did in the shared buffer. */
        for (const TreeModel& model : tree_models)
        {
            if (model.ib_index != i || tree_cpu == nullptr)
                continue;
            std::uint16_t* const destination =
                reinterpret_cast<std::uint16_t*>(tree_cpu + std::size_t(model.dst_index) * 2);
            for (std::uint32_t index = 0; index < model.index_count; ++index)
                destination[index] = source_indices[model.i_base + index];
        }
    }

    FS.r_close(geom_stream);

    for (MergedDraw& draw : merged)
    {
        const std::size_t bytes = std::size_t(draw.index_count) * 2;
        void* memory = gpu_alloc(bytes, "merged index buffer");
        if (memory == nullptr)
            return false;
        std::memcpy(memory, merged_cpu + draw.cpu_offset, bytes);
        if (rsxAddressToOffset(memory, &draw.rsx_offset) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for a merged index buffer\n");
            return false;
        }
        total_uploaded += bytes;
    }

    /* PS3-DEMO: 12 - one RSX block for every tree model's indices. tree_cpu used
     * index offsets until here; the draws want byte offsets from the block. */
    std::uint32_t tree_rsx_base = 0;
    std::uint32_t tree_rsx_bytes = 0;
    if (tree_cpu != nullptr)
    {
        std::uint32_t tree_indices = tree_models.back().dst_index + tree_models.back().index_count;
        const std::size_t bytes = std::size_t(tree_indices) * 2;
        void* memory = gpu_alloc(bytes, "tree index buffer");
        if (memory == nullptr)
            return false;
        std::memcpy(memory, tree_cpu, bytes);
        std::uint32_t base = 0;
        if (rsxAddressToOffset(memory, &base) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for the tree index buffer\n");
            return false;
        }
        tree_rsx_base = base;
        tree_rsx_bytes = (std::uint32_t)bytes;
        for (TreeDraw& tree : tree_plan)
            tree.index_offset = base + tree.index_offset * 2;
        for (TreeModel& model : tree_models)
            model.rsx_offset = base + model.dst_index * 2;
        total_uploaded += bytes;
    }

    /* PS3-DEMO: 18/46 - the dedicated tree vertex buffer: 279,266 x 40 B = 11.17 MB (10.65 MiB).
     * tree_plan's vertex offsets were model-relative until here. */
    std::uint32_t tree_vertex_rsx_base = 0;
    std::uint32_t tree_vertex_rsx_bytes = 0;
    if (tree_vertex_cpu != nullptr)
    {
        void* memory = gpu_alloc(tree_vertex_bytes, "tree vertex buffer");
        if (memory == nullptr)
            return false;
        std::memcpy(memory, tree_vertex_cpu, tree_vertex_bytes);
        std::uint32_t base = 0;
        if (rsxAddressToOffset(memory, &base) != 0)
        {
            emit("[ps3] rsxAddressToOffset failed for the tree vertex buffer\n");
            return false;
        }
        tree_vertex_rsx_base = base;
        tree_vertex_rsx_bytes = (std::uint32_t)tree_vertex_bytes;
        for (TreeDraw& tree : tree_plan)
            tree.vertex_offset = base + tree.vertex_offset;
        total_uploaded += tree_vertex_bytes;
        emit("[ps3] trees: vertex buffer %lu KiB at RSX offset %u, %lu models\n",
            (unsigned long)(tree_vertex_bytes / 1024), (unsigned)tree_vertex_rsx_base,
            (unsigned long)tree_models.size());
    }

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

    /* --- textures ------------------------------------------------------- */

    trace("textures: uploading the level's diffuse set");
    std::vector<u32> shader_texture;
    std::vector<u32> shader_sun;
    std::vector<u32> shader_hemi;
    if (!upload_textures(level, shader_texture, shader_sun, shader_hemi))
        return false;
    report_memory("after textures");

    /* PS3-DEMO: 24 - texture associations and their detail maps (optional like
     * the sky: a missing map leaves the neutral page, whose 0.5 sample makes
     * the detail factor exactly 1, the non-detail lmap.ps result). */
    trace("detail: loading textures.ltx associations and uploading detail maps");
    std::map<std::string, ps3geom::DetailAssociation> detail_associations;
    load_detail_associations(detail_associations);
    std::vector<u32> shader_detail;
    std::vector<float> shader_detail_scale;
    if (!upload_detail_textures(level, detail_associations, shader_detail, shader_detail_scale))
        emit("[ps3] detail: no detail map uploaded, level keeps the non-detail pass\n");
    report_memory("after detail");

    /* PS3-DEMO: 22 - the sky is an addition, not a dependency: if the cube is
     * missing the level still draws and the old clear colour remains. */
    trace("sky: uploading the R1 sky cube");
    if (!upload_sky())
        emit("[ps3] sky: not drawn, the level keeps the dark clear colour\n");
    report_memory("after sky");

    /* --- build the draw lists ------------------------------------------- */

    groups.resize(kDrawableGroupCount);
    bool has_bbox = false;

    u32 progressive_draws = 0;
    unsigned long long progressive_windows = 0;
    for (u32 group = 0; group < kDrawableGroupCount; ++group)
    {
        groups[group].type = kDrawableTypes[group];
        const std::uint8_t type = kDrawableTypes[group];

        for (const MergedDraw& source : merged)
        {
            if (source.type != type || source.index_count == 0)
                continue;

            /* The merge already proved the ranges fit (it built them from the same
             * visuals), so the only thing to re-check is the vertex range. */
            const ps3geom::VertexBuffer& vb = geometry.vertex_buffers[source.vb_index];
            if (vb.vertex_count == 0)
                continue;

            const u32 texture_index =
                source.shader_id < shader_texture.size() ? shader_texture[source.shader_id] : kNoTexture;
            const u32 sun = source.shader_id < shader_sun.size() ? shader_sun[source.shader_id] : kNoTexture;
            const u32 hemi = source.shader_id < shader_hemi.size() ? shader_hemi[source.shader_id] : kNoTexture;

            /* PS3-DEMO: 11 - MT2 is drawn one visual at a time. Its LOD window is a
             * sub-range of that visual's own merged index range, and the rest of
             * that range sits between the window and the next visual's, so windows
             * cannot coalesce across visuals: this is 411 draws instead of 67
             * (docs/ps3/log/2026-10.md, MT2 LOD). MT0 has no LOD windows and stays one
             * draw per merged group. */
            if (type == kProgressiveType)
            {
                for (const MergeRange& range : source.ranges)
                {
                    Draw draw;
                    draw.vertex_offset = vertex_buffers[source.vb_index].offset;
                    draw.index_offset = source.rsx_offset + range.dst_index * 2;
                    draw.index_count = range.i_count;
                    draw.lod_first_window = range.lod_first_window;
                    draw.lod_window_count = range.lod_window_count;
                    for (int axis = 0; axis < 3; ++axis)
                        draw.sphere_center[axis] = range.sphere_center[axis];
                    draw.sphere_radius = range.sphere_radius;
                    draw.texture_index = texture_index;
                    draw.sun_index = sun != kNoTexture ? sun : g_neutral_lightmap;
                    draw.hemi_index = hemi != kNoTexture ? hemi : g_neutral_lightmap;
                    draw.first_range = 0;
                    draw.range_count = 0; // MT2 draws are one visual already
                    const BlendMode blend = source.shader_id < level.shaders.size() ?
                        material_blend(level.shaders[source.shader_id]) : BlendMode::opaque;
                    draw.blend = blend;
                    draw.alpha_test = blend == BlendMode::opaque && source.shader_id < level.shaders.size() &&
                        material_alpha_test(level.shaders[source.shader_id]);
                    draw.fog = source.shader_id < level.shaders.size() ?
                        material_fog(level.shaders[source.shader_id]) : true;
                    draw.strict_sort = source.shader_id < level.shaders.size() &&
                        material_strict_sort(level.shaders[source.shader_id]);
                    draw.detail_texture = source.shader_id < shader_detail.size() ?
                        shader_detail[source.shader_id] : kNoTexture;
                    draw.detail_scale = source.shader_id < shader_detail_scale.size() ?
                        shader_detail_scale[source.shader_id] : 0.0f;
                    groups[group].draws.push_back(draw);
                    /* At full detail; the frame's actual count is logged per frame. */
                    groups[group].triangle_count += range.i_count / 3;
                    ++progressive_draws;
                    progressive_windows += range.lod_window_count;
                }
                continue;
            }

            Draw draw;
            draw.vertex_offset = vertex_buffers[source.vb_index].offset;
            draw.index_offset = source.rsx_offset;
            draw.index_count = source.index_count;
            draw.lod_first_window = 0;
            draw.lod_window_count = 0;
            for (int axis = 0; axis < 3; ++axis)
                draw.sphere_center[axis] = 0.0f;
            draw.sphere_radius = 0.0f;
            draw.texture_index = texture_index;
            draw.sun_index = sun != kNoTexture ? sun : g_neutral_lightmap;
            draw.hemi_index = hemi != kNoTexture ? hemi : g_neutral_lightmap;
            const BlendMode blend = source.shader_id < level.shaders.size() ?
                material_blend(level.shaders[source.shader_id]) : BlendMode::opaque;
            draw.blend = blend;
            draw.alpha_test = blend == BlendMode::opaque && source.shader_id < level.shaders.size() &&
                material_alpha_test(level.shaders[source.shader_id]);
            draw.fog = source.shader_id < level.shaders.size() ?
                material_fog(level.shaders[source.shader_id]) : true;
            draw.strict_sort = source.shader_id < level.shaders.size() &&
                material_strict_sort(level.shaders[source.shader_id]);
            draw.detail_texture = source.shader_id < shader_detail.size() ?
                shader_detail[source.shader_id] : kNoTexture;
            draw.detail_scale = source.shader_id < shader_detail_scale.size() ?
                shader_detail_scale[source.shader_id] : 0.0f;
            /* PS3-DEMO: 14 - the group's ranges, for the per-visual SSA test. They
             * are appended in the order the merge built them (dst_index order), so
             * consecutive survivors coalesce into one draw. */
            draw.first_range = (std::uint32_t)groups[group].ranges.size();
            draw.range_count = (std::uint32_t)source.ranges.size();
            groups[group].ranges.insert(
                groups[group].ranges.end(), source.ranges.begin(), source.ranges.end());
            groups[group].draws.push_back(draw);
            groups[group].triangle_count += source.index_count / 3;
        }
    }

    emit("[ps3] MT2 LOD: %lu per-visual draws, %llu windows total\n", (unsigned long)progressive_draws,
        progressive_windows);

    /* The drawable bbox comes from the visuals, not the merged draws. */
    for (const ps3geom::Visual& visual : level.visuals)
    {
        if (!visual.has_container || !visual.has_header)
            continue;
        bool drawable = false;
        for (std::uint8_t type : kDrawableTypes)
            drawable = drawable || visual.type == type;
        if (!drawable)
            continue;
        if (!has_bbox)
        {
            for (int axis = 0; axis < 3; ++axis)
            {
                bbox_min[axis] = visual.bb_min[axis];
                bbox_max[axis] = visual.bb_max[axis];
            }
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
        }
    }

    /* PS3-DEMO: sort each group so the *lightmap* units change as rarely as
     * possible - lightmaps first, diffuse last. There are only 11 lightmap pages
     * against 254 diffuse maps, so this order changes the sun/hemi units a few
     * dozen times per frame instead of on every material change (720 binds and a
     * locked 30 fps with the diffuse-first order; 60 fps before lightmaps). */
    for (Group& group : groups)
    {
        std::sort(group.draws.begin(), group.draws.end(), [](const Draw& a, const Draw& b) {
            if (a.alpha_test != b.alpha_test)
                return a.alpha_test < b.alpha_test;
            if (a.sun_index != b.sun_index)
                return a.sun_index < b.sun_index;
            if (a.hemi_index != b.hemi_index)
                return a.hemi_index < b.hemi_index;
            return a.texture_index < b.texture_index;
        });
    }

    /* PS3-DEMO: 12 - tree materials, then sorted by texture/lightmap like the
     * merged groups so the binds change as rarely as possible. */
    u32 trees_by_name = 0;
    u32 trees_by_texture = 0;
    for (TreeDraw& tree : tree_plan)
    {
        /* PS3-DEMO: 18/46 - the tree vertices now live in the dedicated 40-byte
         * buffer, and tree.vertex_offset was made absolute when that block was
         * uploaded. The indices stay model-relative (0..v_count-1), so binding
         * the model's first vertex here is the whole offset (no v_base: that was
         * the step-28 double-offset bug). */
        tree.texture_index =
            tree.shader_id < shader_texture.size() ? shader_texture[tree.shader_id] : kNoTexture;
        const u32 sun = tree.shader_id < shader_sun.size() ? shader_sun[tree.shader_id] : kNoTexture;
        const u32 hemi = tree.shader_id < shader_hemi.size() ? shader_hemi[tree.shader_id] : kNoTexture;
        tree.sun_index = sun != kNoTexture ? sun : g_neutral_lightmap;
        tree.hemi_index = hemi != kNoTexture ? hemi : g_neutral_lightmap;
        /* PS3-DEMO: 15 - the name rule, plus the data: if the diffuse texture is
         * mostly a cut-out, the material needs the test whatever its shader is
         * called (this is what catches a card the name rule would miss). */
        const bool by_name = tree.shader_id < level.shaders.size() &&
            material_alpha_test(level.shaders[tree.shader_id]);
        const bool by_texture = tree.texture_index < g_textures.size() &&
            g_textures[tree.texture_index].alpha_cut > 0.02f;
        tree.alpha_test = by_name || by_texture;
        trees_by_name += by_name ? 1u : 0u;
        trees_by_texture += (by_texture && !by_name) ? 1u : 0u;
        /* PS3-DEMO: 25 - bark detail association of this tree material. */
        tree.detail_texture = tree.shader_id < shader_detail.size() ?
            shader_detail[tree.shader_id] : kNoTexture;
        tree.detail_scale = tree.shader_id < shader_detail_scale.size() ?
            shader_detail_scale[tree.shader_id] : 0.0f;
    }

    /* PS3-DEMO: 26 - static tree bake (step 69). Pick the models with the best
     * draw-savings-per-byte within kTreeBakeBudgetBytes, bake their instances in
     * Morton order with precomputed R1 lighting, and keep per-instance culling
     * + contiguous visible runs in the draw loop. Unbaked models stay on the
     * indexed per-instance path. */
    baked_trees.clear();
    if (tree_cpu != nullptr && tree_vertex_cpu != nullptr)
    {
        for (TreeModel& model : tree_models)
        {
            const std::uint16_t* const indices =
                reinterpret_cast<const std::uint16_t*>(tree_cpu + std::size_t(model.dst_index) * 2);
            std::uint32_t largest = 0;
            for (std::uint32_t i = 0; i < model.index_count; ++i)
                if (indices[i] > largest)
                    largest = indices[i];
            model.compact_v = largest + 1;
        }

        std::vector<std::vector<std::uint32_t>> model_instances(tree_models.size());
        for (std::uint32_t i = 0; i < tree_plan.size(); ++i)
            if (tree_plan[i].model_index < model_instances.size())
                model_instances[tree_plan[i].model_index].push_back(i);

        struct BakeCandidate
        {
            std::uint32_t model_index;
            double score;
            std::uint64_t vertex_bytes;
            std::uint64_t index_bytes;
        };
        std::vector<BakeCandidate> candidates;
        for (std::size_t m = 0; m < tree_models.size(); ++m)
        {
            const std::vector<std::uint32_t>& instances = model_instances[m];
            if (instances.size() < 2)
                continue;
            const TreeModel& model = tree_models[m];
            if (model.compact_v == 0 || model.compact_v > model.v_count)
                continue;
            const TreeDraw& reference = tree_plan[instances[0]];
            bool consistent = true;
            for (std::uint32_t index : instances)
            {
                const TreeDraw& tree = tree_plan[index];
                if (tree.shader_id != reference.shader_id || tree.texture_index != reference.texture_index ||
                    tree.sun_index != reference.sun_index || tree.hemi_index != reference.hemi_index ||
                    tree.alpha_test != reference.alpha_test || tree.detail_texture != reference.detail_texture ||
                    tree.detail_scale != reference.detail_scale)
                {
                    consistent = false;
                    break;
                }
            }
            if (!consistent)
                continue;
            const std::uint64_t vertex_bytes =
                std::uint64_t(instances.size()) * model.compact_v * kBakedTreeVertexStride;
            const std::uint64_t index_bytes =
                std::uint64_t(instances.size()) * model.index_count * 2;
            if (vertex_bytes > kTreeBakeBudgetBytes)
                continue;
            BakeCandidate candidate;
            candidate.model_index = (std::uint32_t)m;
            candidate.vertex_bytes = vertex_bytes;
            candidate.index_bytes = index_bytes;
            candidate.score = double(instances.size() - 1) / double(vertex_bytes + index_bytes);
            candidates.push_back(candidate);
        }
        std::sort(candidates.begin(), candidates.end(), [](const BakeCandidate& a, const BakeCandidate& b) {
            return a.score > b.score;
        });

        float tree_min_x = 1.0e30f;
        float tree_max_x = -1.0e30f;
        float tree_min_z = 1.0e30f;
        float tree_max_z = -1.0e30f;
        for (const TreeDraw& tree : tree_plan)
        {
            tree_min_x = std::min(tree_min_x, tree.sphere_center[0]);
            tree_max_x = std::max(tree_max_x, tree.sphere_center[0]);
            tree_min_z = std::min(tree_min_z, tree.sphere_center[2]);
            tree_max_z = std::max(tree_max_z, tree.sphere_center[2]);
        }

        std::vector<BakedTreeVertex> baked_vertices;
        std::vector<std::uint16_t> baked_indices;
        baked_vertices.reserve(kTreeBakeBudgetBytes / kBakedTreeVertexStride);
        std::vector<bool> baked_instance(tree_plan.size(), false);
        std::uint64_t used_vertex_bytes = 0;
        std::uint64_t used_index_bytes = 0;
        std::uint64_t baked_instance_count = 0;

        for (const BakeCandidate& candidate : candidates)
        {
            if (used_vertex_bytes + candidate.vertex_bytes > kTreeBakeBudgetBytes)
                continue;
            const TreeModel& model = tree_models[candidate.model_index];
            std::vector<std::uint32_t> instances = model_instances[candidate.model_index];
            std::sort(instances.begin(), instances.end(), [&](std::uint32_t a, std::uint32_t b) {
                const std::uint32_t ka = tree_morton_key(tree_plan[a].sphere_center[0],
                    tree_plan[a].sphere_center[2], tree_min_x, tree_max_x, tree_min_z, tree_max_z);
                const std::uint32_t kb = tree_morton_key(tree_plan[b].sphere_center[0],
                    tree_plan[b].sphere_center[2], tree_min_x, tree_max_x, tree_min_z, tree_max_z);
                return ka < kb || (ka == kb && a < b);
            });

            const ps3geom::TreeVertex* const model_vertices =
                reinterpret_cast<const ps3geom::TreeVertex*>(tree_vertex_cpu +
                    std::size_t(model.dst_vertex) * kTreeVertexStride);
            const std::uint16_t* const model_indices =
                reinterpret_cast<const std::uint16_t*>(tree_cpu + std::size_t(model.dst_index) * 2);
            const TreeDraw& reference = tree_plan[instances[0]];
            BakedTreeGroup group;
            group.texture_index = reference.texture_index;
            group.sun_index = reference.sun_index;
            group.hemi_index = reference.hemi_index;
            group.detail_texture = reference.detail_texture;
            group.detail_scale = reference.detail_scale;
            group.alpha_test = reference.alpha_test;

            const std::uint32_t chunk_capacity = std::max(1u, 65535u / model.compact_v);
            std::size_t chunk_start = 0;
            while (chunk_start < instances.size())
            {
                const std::uint32_t chunk_count =
                    (std::uint32_t)std::min<std::size_t>(chunk_capacity, instances.size() - chunk_start);
                const std::uint32_t chunk_vertex_base = (std::uint32_t)baked_vertices.size();
                for (std::uint32_t i = 0; i < chunk_count; ++i)
                {
                    const std::uint32_t tree_index = instances[chunk_start + i];
                    const TreeDraw& tree = tree_plan[tree_index];
                    const std::uint32_t local_vertex_base = i * model.compact_v;
                    bake_tree_instance(model_vertices, model.compact_v, tree, baked_vertices);

                    const std::size_t index_start = baked_indices.size();
                    for (std::uint32_t k = 0; k < model.index_count; ++k)
                        baked_indices.push_back((std::uint16_t)(model_indices[k] + local_vertex_base));

                    BakedTreeInstance baked = {};
                    for (int axis = 0; axis < 3; ++axis)
                        baked.sphere_center[axis] = tree.sphere_center[axis];
                    baked.sphere_radius = tree.sphere_radius;
                    baked.vertex_offset = (std::uint32_t)(chunk_vertex_base * kBakedTreeVertexStride);
                    baked.index_offset = (std::uint32_t)(index_start * 2);
                    baked.index_count = model.index_count;
                    group.instances.push_back(baked);
                    baked_instance[tree_index] = true;
                    ++baked_instance_count;
                }
                chunk_start += chunk_count;
            }
            used_vertex_bytes += candidate.vertex_bytes;
            used_index_bytes += candidate.index_bytes;
            baked_trees.push_back(std::move(group));
        }

        if (!baked_vertices.empty())
        {
            const std::size_t vertex_bytes = baked_vertices.size() * kBakedTreeVertexStride;
            const std::size_t index_bytes = baked_indices.size() * 2;
            void* vertex_memory = gpu_alloc(vertex_bytes, "baked tree vertices");
            if (vertex_memory == nullptr)
                return false;
            std::memcpy(vertex_memory, baked_vertices.data(), vertex_bytes);
            u32 vertex_base = 0;
            if (rsxAddressToOffset(vertex_memory, &vertex_base) != 0)
            {
                emit("[ps3] tree bake: rsxAddressToOffset failed for baked vertices\n");
                return false;
            }
            void* index_memory = gpu_alloc(index_bytes, "baked tree indices");
            if (index_memory == nullptr)
                return false;
            std::memcpy(index_memory, baked_indices.data(), index_bytes);
            u32 index_base = 0;
            if (rsxAddressToOffset(index_memory, &index_base) != 0)
            {
                emit("[ps3] tree bake: rsxAddressToOffset failed for baked indices\n");
                return false;
            }
            for (BakedTreeGroup& group : baked_trees)
            {
                for (BakedTreeInstance& instance : group.instances)
                {
                    instance.vertex_offset += vertex_base;
                    instance.index_offset += index_base;
                }
            }
            emit("[ps3] tree bake: %lu groups, %lu instances, %lu vertices (%lu KiB), %lu indices "
                 "(%lu KiB); %lu KiB vertex + %lu KiB index of %lu KiB budget\n",
                (unsigned long)baked_trees.size(), (unsigned long)baked_instance_count,
                (unsigned long)baked_vertices.size(), (unsigned long)(vertex_bytes / 1024),
                (unsigned long)baked_indices.size(), (unsigned long)(index_bytes / 1024),
                (unsigned long)(used_vertex_bytes / 1024), (unsigned long)(used_index_bytes / 1024),
                (unsigned long)(kTreeBakeBudgetBytes / 1024));
        }
        else
        {
            emit("[ps3] tree bake: no model baked (budget %lu KiB)\n",
                (unsigned long)(kTreeBakeBudgetBytes / 1024));
        }

        if (!baked_trees.empty())
        {
            std::vector<TreeDraw> remaining;
            remaining.reserve(tree_plan.size());
            for (std::size_t i = 0; i < tree_plan.size(); ++i)
                if (!baked_instance[i])
                    remaining.push_back(std::move(tree_plan[i]));
            tree_plan = std::move(remaining);
            std::sort(baked_trees.begin(), baked_trees.end(), [](const BakedTreeGroup& a,
                const BakedTreeGroup& b) {
                if (a.alpha_test != b.alpha_test)
                    return a.alpha_test < b.alpha_test;
                if (a.detail_texture != b.detail_texture)
                    return a.detail_texture < b.detail_texture;
                if (a.detail_scale != b.detail_scale)
                    return a.detail_scale < b.detail_scale;
                return a.texture_index < b.texture_index;
            });
        }
        emit("[ps3] trees: %lu unbaked instances, %lu baked instances in %lu groups\n",
            (unsigned long)tree_plan.size(), (unsigned long)baked_instance_count,
            (unsigned long)baked_trees.size());
    }

    std::sort(tree_plan.begin(), tree_plan.end(), [](const TreeDraw& a, const TreeDraw& b) {
        if (a.alpha_test != b.alpha_test)
            return a.alpha_test < b.alpha_test;
        if (a.sun_index != b.sun_index)
            return a.sun_index < b.sun_index;
        if (a.hemi_index != b.hemi_index)
            return a.hemi_index < b.hemi_index;
        return a.texture_index < b.texture_index;
    });
    trees = std::move(tree_plan);

    /* PS3-DEMO: 12 - a tree with no resolved diffuse samples texture 0, so count
     * them: this is the line that would have caught the turquoise trees. */
    u32 trees_without_texture = 0;
    for (const TreeDraw& tree : trees)
        if (tree.texture_index == kNoTexture)
            ++trees_without_texture;
    emit("[ps3] trees: %lu instances, %lu without a diffuse texture\n", (unsigned long)trees.size(),
        (unsigned long)trees_without_texture);

    /* PS3-DEMO: 25 - how many tree instances carry a bark detail association. */
    {
        u32 trees_with_detail = 0;
        for (const TreeDraw& tree : trees)
            if (tree.detail_texture != kNoTexture)
                ++trees_with_detail;
        emit("[ps3] trees: %lu of %lu instances carry a diffuse detail association\n",
            (unsigned long)trees_with_detail, (unsigned long)trees.size());
    }

    /* PS3-DEMO: 13 - how many draws the alpha test covers (foliage and the
     * level's alpha-reference materials). 0 here would mean the shader-name rule
     * matched nothing and the foliage is still opaque. */
    {
        u32 alpha_draws = 0;
        u32 all_draws = 0;
        for (const Group& group : groups)
            for (const Draw& draw : group.draws)
            {
                ++all_draws;
                alpha_draws += draw.alpha_test ? 1u : 0u;
            }
        u32 alpha_trees = 0;
        for (const TreeDraw& tree : trees)
            alpha_trees += tree.alpha_test ? 1u : 0u;
        emit("[ps3] alpha test: %lu of %lu draws, %lu of %lu tree instances (%lu by shader name, "
             "%lu more by texture cut-out)\n",
            (unsigned long)alpha_draws, (unsigned long)all_draws, (unsigned long)alpha_trees,
            (unsigned long)trees.size(), (unsigned long)trees_by_name, (unsigned long)trees_by_texture);
    }

    /* PS3-DEMO: 20 - what the transparent pass will see. Items are the pass's
     * actual draw units: one MT0 range or one MT2 visual. The counts are full
     * detail (MT2's selected window is smaller at run time); the names are the
     * classified shader entries, so a missing material is visible in the log. */
    {
        u32 alpha_items = 0, add_items = 0, multiply_items = 0, unfogged_items = 0;
        u32 strict_items = 0, non_strict_items = 0;
        unsigned long long alpha_tris = 0, add_tris = 0, multiply_tris = 0, unfogged_tris = 0;
        unsigned long long strict_tris = 0, non_strict_tris = 0;
        for (const Group& group : groups)
            for (const Draw& draw : group.draws)
            {
                if (draw.blend == BlendMode::opaque)
                    continue;
                u32 items = 0;
                unsigned long long tris = 0;
                if (draw.range_count != 0)
                {
                    const MergeRange* const ranges = &group.ranges[draw.first_range];
                    items = draw.range_count;
                    for (std::uint32_t r = 0; r < draw.range_count; ++r)
                        tris += ranges[r].i_count / 3;
                }
                else
                {
                    items = 1;
                    tris = draw.index_count / 3;
                }
                if (!draw.fog)
                {
                    unfogged_items += items;
                    unfogged_tris += tris;
                }
                if (draw.strict_sort)
                {
                    strict_items += items;
                    strict_tris += tris;
                }
                else
                {
                    non_strict_items += items;
                    non_strict_tris += tris;
                }
                switch (draw.blend)
                {
                case BlendMode::alpha:
                    alpha_items += items;
                    alpha_tris += tris;
                    break;
                case BlendMode::add:
                    add_items += items;
                    add_tris += tris;
                    break;
                case BlendMode::multiply:
                    multiply_items += items;
                    multiply_tris += tris;
                    break;
                case BlendMode::opaque: break;
                }
            }
        emit("[ps3] blend: %lu alpha items (%llu tris), %lu add items (%llu tris), "
             "%lu multiply items (%llu tris), %lu unfogged items (%llu tris), "
             "%lu non-strict items (%llu tris), %lu strict items (%llu tris)\n",
            (unsigned long)alpha_items, alpha_tris, (unsigned long)add_items, add_tris,
            (unsigned long)multiply_items, multiply_tris, (unsigned long)unfogged_items, unfogged_tris,
            (unsigned long)non_strict_items, non_strict_tris, (unsigned long)strict_items, strict_tris);
        for (const std::string& name : level.shaders)
        {
            const BlendMode mode = material_blend(name);
            if (mode != BlendMode::opaque)
                emit("[ps3] blend material: %s -> %s, %s%s\n", name.c_str(),
                    mode == BlendMode::alpha ? "alpha" : mode == BlendMode::add ? "add" : "multiply",
                    material_strict_sort(name) ? "strict" : "non-strict",
                    material_fog(name) ? "" : ", fog off");
        }
    }

    /* PS3-DEMO: 24 - how many level draws carry a diffuse detail association. */
    {
        u32 detail_draws = 0;
        u32 all_draws = 0;
        for (const Group& group : groups)
            for (const Draw& draw : group.draws)
            {
                ++all_draws;
                detail_draws += draw.detail_texture != kNoTexture ? 1u : 0u;
            }
        emit("[ps3] detail: %lu of %lu level draws carry a diffuse detail association\n",
            (unsigned long)detail_draws, (unsigned long)all_draws);
    }

    /* PS3-DEMO: 12 - before the first frame: every tree draw must point inside its
     * own buffers. A wrong offset would make the RSX fetch whatever follows, so the
     * arithmetic is checked once here the same way the merge checks its ranges. */
    u32 bad_trees = 0;
    for (const TreeDraw& tree : trees)
    {
        const std::uint64_t vertex_end = std::uint64_t(tree.vertex_offset) + kTreeVertexStride;
        const std::uint64_t index_end = std::uint64_t(tree.index_offset) + std::uint64_t(tree.index_count) * 2;
        if (tree.vertex_offset < tree_vertex_rsx_base ||
            vertex_end > std::uint64_t(tree_vertex_rsx_base) + tree_vertex_rsx_bytes ||
            tree.index_offset < tree_rsx_base || index_end > std::uint64_t(tree_rsx_base) + tree_rsx_bytes)
            ++bad_trees;
    }
    emit("[ps3] trees: %lu draws checked, %lu outside their buffers\n", (unsigned long)trees.size(),
        (unsigned long)bad_trees);

    u32 total_draws = 0;
    u32 total_triangles = 0;
    for (const Group& group : groups)
    {
        emit("[ps3] MT%u: %lu draws, %lu triangles at full detail\n", (unsigned)group.type,
            (unsigned long)group.draws.size(), (unsigned long)group.triangle_count);
        total_draws += (u32)group.draws.size();
        total_triangles += group.triangle_count;
    }
    emit("[ps3] frame geometry: %lu draws, %lu triangles at full detail (MT2 drawn through LOD)\n",
        (unsigned long)total_draws, (unsigned long)total_triangles);

    if (has_bbox)
    {
        emit("[ps3] drawable bbox: (%.1f %.1f %.1f) .. (%.1f %.1f %.1f)\n", bbox_min[0], bbox_min[1], bbox_min[2],
            bbox_max[0], bbox_max[1], bbox_max[2]);
    }
    return total_draws != 0;
}

/* PS3-DEMO: 22 - the sky pass, before the level. Depth test/write off and no
 * fog: it covers every pixel the level does not, and the level then draws over
 * it. `right` and `up` already carry tan(fov/2) and the aspect ratio. */
void draw_sky(const float forward[3], const float right[3], const float up[3])
{
    if (!g_sky_ready)
        return;

    rsxSetDepthTestEnable(g_context, GCM_FALSE);
    rsxSetDepthWriteEnable(g_context, 0);
    rsxSetBlendEnable(g_context, GCM_FALSE);
    rsxSetCullFaceEnable(g_context, GCM_FALSE);

    rsxLoadVertexProgram(g_context, g_sky_vpo, g_sky_vp_ucode);
    rsxSetVertexProgramParameter(g_context, g_sky_vpo, g_sky_forward_const, forward);
    rsxSetVertexProgramParameter(g_context, g_sky_vpo, g_sky_right_const, right);
    rsxSetVertexProgramParameter(g_context, g_sky_vpo, g_sky_up_const, up);

    rsxSetFragmentProgramParameter(g_context, g_sky_fpo, g_sky_colour_const, kSkyColour, g_sky_fp_offset,
        GCM_LOCATION_RSX);
    rsxLoadFragmentProgramLocation(g_context, g_sky_fpo, g_sky_fp_offset, GCM_LOCATION_RSX);

    bind_texture_data(g_sky_texture, g_sky_texture_unit, GCM_TEXTURE_CLAMP_TO_EDGE);
    rsxBindVertexArrayAttrib(g_context, (u8)g_sky_position_attrib, 0, g_sky_vertex_offset, 16, 4,
        GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxDrawVertexArray(g_context, GCM_TYPE_TRIANGLES, 0, 3);

    ++g_frame_binds;
    ++g_frame_draws;
    ++g_frame_triangles;

    /* Put the level pass's state back. */
    rsxSetDepthTestEnable(g_context, GCM_TRUE);
    rsxSetDepthWriteEnable(g_context, 1);
    rsxSetCullFaceEnable(g_context, GCM_FALSE);
    rsxSetCullFace(g_context, GCM_CULL_BACK);
}

void draw_frame(const std::vector<Group>& groups, const Mat4& view_projection, const float eye[3],
    const float fog_plane[4], float fog_far, const std::vector<ps3geom::SwiWindow>& windows,
    const std::vector<TreeDraw>& trees, const std::vector<BakedTreeGroup>& baked_trees,
    const float sky_forward[3], const float sky_right[3], const float sky_up[3])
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

    /* Same state as the PSL1GHT sample's setDrawEnv(). Culling stays off
     * (DEMO.md entry 1: the RSX culls the wrong face either way). */
    rsxSetColorMask(g_context, GCM_COLOR_MASK_B | GCM_COLOR_MASK_G | GCM_COLOR_MASK_R | GCM_COLOR_MASK_A);
    rsxSetShadeModel(g_context, GCM_SHADE_MODEL_SMOOTH);
    rsxSetFrontFace(g_context, GCM_FRONTFACE_CCW);
    rsxSetCullFaceEnable(g_context, GCM_FALSE);
    rsxSetCullFace(g_context, GCM_CULL_BACK);
    rsxSetZMinMaxControl(g_context, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetUserClipPlaneControl(g_context, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
        GCM_USER_CLIP_PLANE_DISABLE);

    rsxSetDepthTestEnable(g_context, GCM_TRUE);
    rsxSetDepthFunc(g_context, GCM_LESS);
    rsxSetDepthWriteEnable(g_context, 1);
    rsxSetBlendEnable(g_context, GCM_FALSE);
    rsxSetBlendEquation(g_context, GCM_FUNC_ADD, GCM_FUNC_ADD);


    rsxLoadVertexProgram(g_context, g_vpo, g_vp_ucode);
    rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, view_projection.m);
    rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const, fog_plane);
    const float fog_colour[4] = {kFogColour[0], kFogColour[1], kFogColour[2], 1.0f};
    /* PS3-DEMO: 24 - diffuse detail constants (entry 24). detail_params = scale,
     * scale, enabled, 1 / r__dtex_range; the vertex program computes the R1
     * calc_detail fade from eye_position and the world position. */
    const float eye_position[4] = {eye[0], eye[1], eye[2], 1.0f};
    rsxSetVertexProgramParameter(g_context, g_vpo, g_eye_position_const, eye_position);

    u32 bound_texture = kNoTexture;
    u32 bound_sun = kNoTexture;
    u32 bound_hemi = kNoTexture;
    u32 bound_detail = kNoTexture;
    g_frame_binds = 0;
    g_frame_draws = 0;
    g_frame_triangles = 0;
    g_frame_lod_coarsest = 0;
    g_frame_discarded = 0;
    g_frame_frustum_culled = 0;
    g_frame_fog_culled = 0;
    g_frame_cut = 0;

    int detail_state_texture = -2;
    float detail_state_scale = 0.0f;
    const auto set_detail_state = [&](rsxVertexProgram* vpo, rsxProgramConst* param_const, u32 texture,
                                      float scale, int& state_texture, float& state_scale) {
        if ((int)texture == state_texture && scale == state_scale)
            return;
        const bool enabled = texture != kNoTexture && texture < g_detail_textures.size();
        const float detail_scale = enabled ? scale : 1.0f;
        const float params[4] = {detail_scale, detail_scale, enabled ? 1.0f : 0.0f, g_detail_inv_range};
        rsxSetVertexProgramParameter(g_context, vpo, param_const, params);
        state_texture = (int)texture;
        state_scale = scale;
    };
    const auto bind_detail_map = [&](u32 texture, u32& bound, u8 unit) {
        if (texture == bound)
            return;
        if (texture < g_detail_textures.size())
            bind_texture_data(g_detail_textures[texture], unit, GCM_TEXTURE_REPEAT);
        else
            bind_texture(g_neutral_lightmap, unit, GCM_TEXTURE_REPEAT);
        bound = texture;
        ++g_frame_binds;
    };
    /* Bind the neutral page once at frame start: a non-detail draw or a missing
     * detail map evaluates to 1, and the first detailed draw switches the map. */
    bind_texture(g_neutral_lightmap, g_detail_unit, GCM_TEXTURE_REPEAT);
    ++g_frame_binds;

    /* PS3-DEMO: 22 - the sky is one draw before the level. It loads its own
     * vertex program, so the level's program and its per-frame constants are
     * restored right after it. */
    if (g_sky_ready)
    {
        draw_sky(sky_forward, sky_right, sky_up);
        rsxLoadVertexProgram(g_context, g_vpo, g_vp_ucode);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, view_projection.m);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const, fog_plane);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_eye_position_const, eye_position);
    }

    /* PS3-DEMO: 12 - g_fSCREEN for the engine's "too small to draw" rule, once per
     * frame (ps3geom::visual_too_small, r__ssa_discard 3.5). */
    const float ssa_screen = ps3geom::ssa_screen_size((float)g_display_width, (float)g_display_height, 60.0f, 0.75f);
    /* PS3-DEMO: 23 - the pad camera can zoom inside the level, so the same
     * per-draw bounding spheres are also tested against the six view-frustum
     * planes after the SSA rule. The shared plane/sphere math is ps3geom's
     * (tools/level-verify.cpp measures the budget with the same function); the
     * engine's sector/portal traversal and R_dsgraph view culling replace this. */
    const ps3geom::Frustum frustum = ps3geom::frustum_from_view_projection(view_projection.m);
    const auto outside_view = [&frustum](const float center[3], float radius) {
        return ps3geom::frustum_sphere_outside(frustum, center, radius);
    };
    /* PS3-DEMO: 74 - a bounding sphere entirely at or beyond fog_far in view
     * depth is fully fog-coloured, so it can be skipped without a visible pop. */
    const auto fully_fogged = [&eye, &sky_forward, fog_far](const float center[3], float radius) {
        const float depth = (center[0] - eye[0]) * sky_forward[0] +
            (center[1] - eye[1]) * sky_forward[1] + (center[2] - eye[2]) * sky_forward[2];
        return depth - radius >= fog_far;
    };
    for (u32 group = 0; group < groups.size(); ++group)
    {
        const float alpha_off[4] = {0.0f, 0.0f, 0.0f, 0.0f};

        rsxSetFragmentProgramParameter(g_context, g_fpo, g_alpha_test_const, alpha_off, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_fpo, g_fog_colour_const, fog_colour, g_fp_offset[group],
            GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[group], GCM_LOCATION_RSX);
        u32 alpha_state = 0;

        for (const Draw& draw : groups[group].draws)
        {
            /* PS3-DEMO: 20 - blended materials go to the transparent pass after
             * the trees; the opaque pass keeps only opaque draws. */
            if (draw.blend != BlendMode::opaque)
                continue;
            /* PS3-DEMO: 13 - switch the alpha test when the material needs it.
             * The draws are sorted by flag first, so this happens at most once
             * per group. The write is an inline transfer into the group's own
             * constant buffer followed by reloading the program at that offset. */
            if ((u32)draw.alpha_test != alpha_state)
            {
                const float alpha_on[4] = {kAlphaTestRef, 0.0f, 0.0f, 0.0f};
                rsxSetFragmentProgramParameter(g_context, g_fpo, g_alpha_test_const,
                    draw.alpha_test ? alpha_on : alpha_off, g_fp_offset[group], GCM_LOCATION_RSX);
                rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[group], GCM_LOCATION_RSX);
                alpha_state = (u32)draw.alpha_test;
            }
            /* PS3-DEMO: 12 - the engine's "too small to draw" rule, for a draw
             * that is one visual: MT2 (per visual LOD). MT0 is handled per range
             * below. */
            if (draw.lod_window_count != 0)
            {
                const float dx = eye[0] - draw.sphere_center[0];
                const float dy = eye[1] - draw.sphere_center[1];
                const float dz = eye[2] - draw.sphere_center[2];
                if (ps3geom::visual_too_small(
                        draw.sphere_radius, std::sqrt(dx * dx + dy * dy + dz * dz), ssa_screen, 3.5f))
                {
                    ++g_frame_discarded;
                    continue;
                }
                /* PS3-DEMO: 23 - off-screen MT2 visual. */
                if (outside_view(draw.sphere_center, draw.sphere_radius))
                {
                    ++g_frame_frustum_culled;
                    continue;
                }
                if (draw.fog && fully_fogged(draw.sphere_center, draw.sphere_radius))
                {
                    ++g_frame_fog_culled;
                    continue;
                }
            }
            /* PS3-DEMO: 24 - switch the material's detail map/scale. */
            set_detail_state(g_vpo, g_detail_params_const, draw.detail_texture, draw.detail_scale,
                detail_state_texture, detail_state_scale);
            bind_detail_map(draw.detail_texture, bound_detail, g_detail_unit);
            /* A shader entry with no resolved texture (DEMO.md 10) samples
             * texture 0 rather than leaving the unit disabled. */
            const u32 wanted = draw.texture_index == kNoTexture ? 0u : draw.texture_index;
            if (wanted != bound_texture)
            {
                bind_texture(wanted, g_texture_unit, GCM_TEXTURE_REPEAT);
                bound_texture = wanted;
                ++g_frame_binds;
            }
            if (draw.sun_index != bound_sun)
            {
                bind_texture(draw.sun_index, g_lightmap_unit, GCM_TEXTURE_CLAMP_TO_EDGE);
                bound_sun = draw.sun_index;
                ++g_frame_binds;
            }
            if (draw.hemi_index != bound_hemi)
            {
                bind_texture(draw.hemi_index, g_hemi_unit, GCM_TEXTURE_CLAMP_TO_EDGE);
                bound_hemi = draw.hemi_index;
                ++g_frame_binds;
            }
            /* PS3-DEMO: 11 - MT2: draw only the LOD window the camera distance
             * picks. The merged buffer holds the visual's whole index range, and
             * the window is a sub-range of it (SwiWindow ::= offset, num_tris), so
             * nothing new is uploaded. MT0 has no windows (count 0) and is drawn
             * whole. Shared with the transparent pass by apply_lod_window(). */
            std::uint32_t index_offset = draw.index_offset;
            std::uint32_t index_count = draw.index_count;
            bool coarsest = false;
            apply_lod_window(draw, eye, windows, index_offset, index_count, coarsest);
            if (coarsest)
                ++g_frame_lod_coarsest;

            rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, draw.vertex_offset, kVertexStride, 3,
                GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_context, (u8)g_texcoord_attrib->index, 0, draw.vertex_offset + 12,
                kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_context, (u8)g_lightmap_attrib->index, 0, draw.vertex_offset + 20,
                kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);

            if (draw.range_count != 0)
            {
                /* PS3-DEMO: 14 - MT0: one visual per range in this group's merged
                 * buffer, and the ranges are contiguous in dst_index order. Test
                 * each visual against the engine's SSA rule, then draw runs of
                 * consecutive survivors as one indexed draw. A discarded range
                 * breaks the run, because its indices sit between the neighbours. */
                const MergeRange* const ranges = &groups[group].ranges[draw.first_range];
                std::uint32_t run_start = 0;
                std::uint32_t run_end = 0;
                const auto flush_run = [&]() {
                    if (run_end == run_start)
                        return;
                    const std::uint32_t count = run_end - run_start;
                    rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, draw.index_offset + run_start * 2, count,
                        GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
                    ++g_frame_draws;
                    g_frame_triangles += count / 3;
                    run_start = 0;
                    run_end = 0;
                };
                for (std::uint32_t r = 0; r < draw.range_count; ++r)
                {
                    const MergeRange& range = ranges[r];
                    const float dx = eye[0] - range.sphere_center[0];
                    const float dy = eye[1] - range.sphere_center[1];
                    const float dz = eye[2] - range.sphere_center[2];
                    if (ps3geom::visual_too_small(range.sphere_radius, std::sqrt(dx * dx + dy * dy + dz * dz),
                            ssa_screen, 3.5f))
                    {
                        ++g_frame_discarded;
                        flush_run();
                        continue;
                    }
                    /* PS3-DEMO: 23 - an off-screen MT0 visual breaks the run like
                     * an SSA-discarded one, because its indices sit between the
                     * neighbours'. */
                    if (outside_view(range.sphere_center, range.sphere_radius))
                    {
                        ++g_frame_frustum_culled;
                        flush_run();
                        continue;
                    }
                    if (draw.fog && fully_fogged(range.sphere_center, range.sphere_radius))
                    {
                        ++g_frame_fog_culled;
                        flush_run();
                        continue;
                    }
                    if (run_end != run_start && range.dst_index != run_end)
                        flush_run();
                    if (run_end == run_start)
                        run_start = range.dst_index;
                    run_end = range.dst_index + range.i_count;
                }
                flush_run();
            }
            else
            {
                rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, index_offset, index_count, GCM_INDEX_TYPE_16B,
                    GCM_LOCATION_RSX);
                ++g_frame_draws;
                g_frame_triangles += index_count / 3;
            }
        }
    }

    /* PS3-DEMO: 12/18 - the trees, after the world-space geometry. One draw per
     * surviving instance: the model's vertices are shared and model space. The
     * pass switches to its own vertex/fragment programs (the level pair is left
     * untouched) and uploads the per-instance flora constants and the model
     * matrix, plus the environment constants once per frame.
     * rsxSetVertexProgramParameter emits FIFO-ordered VP_UPLOAD_CONST commands
     * (librsx commands_impl.h:759), so changing them between draws is safe. */
    const float alpha_off[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (!trees.empty() || !baked_trees.empty())
    {
        /* The tree fragment program (shared by instanced and baked trees) has
         * its own constant buffer: fog_color once per frame, alphaTest off
         * until a flora material asks for it. */
        rsxSetFragmentProgramParameter(g_context, g_tree_fpo, g_tree_fog_colour_const, fog_colour,
            g_tree_fp_offset, GCM_LOCATION_RSX);
        rsxSetFragmentProgramParameter(g_context, g_tree_fpo, g_tree_alpha_test_const, alpha_off,
            g_tree_fp_offset, GCM_LOCATION_RSX);
        rsxLoadFragmentProgramLocation(g_context, g_tree_fpo, g_tree_fp_offset, GCM_LOCATION_RSX);
    }
    if (!trees.empty())
    {
        rsxLoadVertexProgram(g_context, g_tree_vpo, g_tree_vp_ucode);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_ambient_const, kEnvAmbient);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_hemi_const, kEnvHemi);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_sun_colour_const, kEnvSun);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_sun_dir_const, g_tree_sun_dir);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_fog_plane_const, fog_plane);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_eye_position_const, eye_position);
    }
    u32 tree_bound_texture = g_tree_texture_unit == g_texture_unit ? bound_texture : kNoTexture;
    u32 tree_bound_detail = 0xfffffffeu;
    int tree_detail_state_texture = -2;
    float tree_detail_state_scale = 0.0f;
    u32 tree_alpha_state = 0;
    for (const TreeDraw& tree : trees)
    {
        const float dx = eye[0] - tree.sphere_center[0];
        const float dy = eye[1] - tree.sphere_center[1];
        const float dz = eye[2] - tree.sphere_center[2];
        const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (ps3geom::visual_too_small(tree.sphere_radius, distance, ssa_screen, 3.5f))
        {
            ++g_frame_discarded;
            continue;
        }
        if (distance > kTreeMaxDistance)
        {
            ++g_frame_cut;
            continue;
        }
        /* PS3-DEMO: 23 - off-screen tree instance. */
        if (outside_view(tree.sphere_center, tree.sphere_radius))
        {
            ++g_frame_frustum_culled;
            continue;
        }
        if (fully_fogged(tree.sphere_center, tree.sphere_radius))
        {
            ++g_frame_fog_culled;
            continue;
        }

        if ((u32)tree.alpha_test != tree_alpha_state)
        {
            const float alpha_on[4] = {kAlphaTestRef, 0.0f, 0.0f, 0.0f};
            rsxSetFragmentProgramParameter(g_context, g_tree_fpo, g_tree_alpha_test_const,
                tree.alpha_test ? alpha_on : alpha_off, g_tree_fp_offset, GCM_LOCATION_RSX);
            rsxLoadFragmentProgramLocation(g_context, g_tree_fpo, g_tree_fp_offset, GCM_LOCATION_RSX);
            tree_alpha_state = (u32)tree.alpha_test;
        }
        /* PS3-DEMO: 25 - bark detail map/scale for this instance. */
        set_detail_state(g_tree_vpo, g_tree_detail_params_const, tree.detail_texture, tree.detail_scale,
            tree_detail_state_texture, tree_detail_state_scale);
        bind_detail_map(tree.detail_texture, tree_bound_detail, g_tree_detail_unit);

        const u32 wanted = tree.texture_index == kNoTexture ? 0u : tree.texture_index;
        if (wanted != tree_bound_texture)
        {
            bind_texture(wanted, g_tree_texture_unit, GCM_TEXTURE_REPEAT);
            tree_bound_texture = wanted;
            ++g_frame_binds;
        }

        /* The OGF_TREEDEF2 matrix is row-major with the position in row 3 and is
         * applied as a row vector (p * M) - that is the convention level-verify
         * proves against the OGF_HEADER bbox. The vertex program does
         * mul(mvp, p) (column), so the model matrix is its transpose before it is
         * composed with the view-projection (ps3geom::tree_model_matrix). Using M
         * directly leaves the translation in the w row, w runs through zero
         * inside a triangle and the geometry stretches across the level - the
         * step-29 stripes. The same model matrix rotates the normal. */
        Mat4 model;
        ps3geom::tree_model_matrix(tree.xform, model.m);
        const Mat4 mvp = mat4_multiply(view_projection, model);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_mvp_const, mvp.m);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_model_const, model.m);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_c_scale_const, tree.c_scale);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_c_bias_const, tree.c_bias);
        rsxSetVertexProgramParameter(g_context, g_tree_vpo, g_tree_c_sun_const, tree.c_sun);

        rsxBindVertexArrayAttrib(g_context, (u8)g_tree_position_attrib, 0, tree.vertex_offset,
            kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_tree_texcoord_attrib->index, 0, tree.vertex_offset + 12,
            kTreeVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_tree_normal_attrib->index, 0, tree.vertex_offset + 20,
            kTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxBindVertexArrayAttrib(g_context, (u8)g_tree_hemi_attrib->index, 0, tree.vertex_offset + 32,
            kTreeVertexStride, 1, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, tree.index_offset, tree.index_count, GCM_INDEX_TYPE_16B,
            GCM_LOCATION_RSX);
        ++g_frame_draws;
        g_frame_triangles += tree.index_count / 3;
    }

    /* PS3-DEMO: 26 - statically baked tree groups. Each group is one
     * model/material in Morton order; per-instance SSA/frustum culling still
     * runs, and a maximal run of contiguous visible instances becomes one draw. */
    if (!baked_trees.empty())
    {
        rsxLoadVertexProgram(g_context, g_tree_baked_vpo, g_tree_baked_vp_ucode);
        rsxSetVertexProgramParameter(g_context, g_tree_baked_vpo, g_tree_baked_mvp_const,
            view_projection.m);
        rsxSetVertexProgramParameter(g_context, g_tree_baked_vpo, g_tree_baked_fog_plane_const, fog_plane);
        rsxSetVertexProgramParameter(g_context, g_tree_baked_vpo, g_tree_baked_eye_position_const,
            eye_position);

        u32 baked_bound_texture = 0xfffffffeu;
        u32 baked_bound_detail = 0xfffffffeu;
        int baked_detail_state_texture = -2;
        float baked_detail_state_scale = 0.0f;
        u32 baked_alpha_state = 0;

        for (const BakedTreeGroup& group : baked_trees)
        {
            bool group_state_set = false;
            const auto ensure_group_state = [&]() {
                if (group_state_set)
                    return;
                if ((u32)group.alpha_test != baked_alpha_state)
                {
                    const float alpha_on[4] = {kAlphaTestRef, 0.0f, 0.0f, 0.0f};
                    rsxSetFragmentProgramParameter(g_context, g_tree_fpo, g_tree_alpha_test_const,
                        group.alpha_test ? alpha_on : alpha_off, g_tree_fp_offset, GCM_LOCATION_RSX);
                    rsxLoadFragmentProgramLocation(g_context, g_tree_fpo, g_tree_fp_offset, GCM_LOCATION_RSX);
                    baked_alpha_state = (u32)group.alpha_test;
                }
                set_detail_state(g_tree_baked_vpo, g_tree_baked_detail_params_const, group.detail_texture,
                    group.detail_scale, baked_detail_state_texture, baked_detail_state_scale);
                bind_detail_map(group.detail_texture, baked_bound_detail, g_tree_detail_unit);
                const u32 wanted = group.texture_index == kNoTexture ? 0u : group.texture_index;
                if (wanted != baked_bound_texture)
                {
                    bind_texture(wanted, g_tree_texture_unit, GCM_TEXTURE_REPEAT);
                    baked_bound_texture = wanted;
                    ++g_frame_binds;
                }
                group_state_set = true;
            };

            bool in_run = false;
            std::uint32_t run_vertex_offset = 0;
            std::uint32_t run_index_offset = 0;
            std::uint32_t run_index_count = 0;
            const auto flush_run = [&]() {
                if (!in_run)
                    return;
                rsxBindVertexArrayAttrib(g_context, (u8)g_tree_baked_position_attrib, 0, run_vertex_offset,
                    kBakedTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
                rsxBindVertexArrayAttrib(g_context, (u8)g_tree_baked_texcoord_attrib->index, 0,
                    run_vertex_offset + 12, kBakedTreeVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32,
                    GCM_LOCATION_RSX);
                rsxBindVertexArrayAttrib(g_context, (u8)g_tree_baked_color_attrib->index, 0,
                    run_vertex_offset + 20, kBakedTreeVertexStride, 3, GCM_VERTEX_DATA_TYPE_F32,
                    GCM_LOCATION_RSX);
                rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, run_index_offset, run_index_count,
                    GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
                ++g_frame_draws;
                g_frame_triangles += run_index_count / 3;
                in_run = false;
                run_index_count = 0;
            };

            for (const BakedTreeInstance& instance : group.instances)
            {
                const float dx = eye[0] - instance.sphere_center[0];
                const float dy = eye[1] - instance.sphere_center[1];
                const float dz = eye[2] - instance.sphere_center[2];
                const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (ps3geom::visual_too_small(instance.sphere_radius, distance, ssa_screen, 3.5f))
                {
                    ++g_frame_discarded;
                    flush_run();
                    continue;
                }
                if (distance > kTreeMaxDistance)
                {
                    ++g_frame_cut;
                    flush_run();
                    continue;
                }
                if (outside_view(instance.sphere_center, instance.sphere_radius))
                {
                    ++g_frame_frustum_culled;
                    flush_run();
                    continue;
                }
                if (fully_fogged(instance.sphere_center, instance.sphere_radius))
                {
                    ++g_frame_fog_culled;
                    flush_run();
                    continue;
                }
                if (in_run && (instance.vertex_offset != run_vertex_offset ||
                                  instance.index_offset != run_index_offset + run_index_count))
                    flush_run();
                if (!in_run)
                {
                    ensure_group_state();
                    in_run = true;
                    run_vertex_offset = instance.vertex_offset;
                    run_index_offset = instance.index_offset;
                    run_index_count = instance.index_count;
                }
                else
                    run_index_count += instance.index_count;
            }
            flush_run();
        }
    }

    /* The transparent pass below uses the level vertex program. Reload it and
     * its fog_plane: the tree program's constants overlapped index 4..15. */
    if (!trees.empty() || !baked_trees.empty())
    {
        rsxLoadVertexProgram(g_context, g_vpo, g_vp_ucode);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const, fog_plane);
    }

    /* PS3-DEMO: 20 - the transparent pass, after every opaque draw (the level
     * groups and the trees). Items are one MT0 range or one MT2 visual, sorted
     * back to front so alpha blending composites in the right order. The engine's
     * blended materials write no depth (zb(true,false) in the R1 .s states).
     * Fog is applied by the same level fragment program, except lightplanes,
     * which passes a (0,0,0,1) plane to keep its SDK fog(false) clear. */
    std::vector<TransparentItem> transparent;
    transparent.reserve(256);
    for (std::uint32_t group = 0; group < groups.size(); ++group)
    {
        for (const Draw& draw : groups[group].draws)
        {
            if (draw.blend == BlendMode::opaque)
                continue;

            const auto push_item = [&](std::uint32_t index_offset, std::uint32_t index_count,
                                       const float center[3], float radius) {
                const float dx = eye[0] - center[0];
                const float dy = eye[1] - center[1];
                const float dz = eye[2] - center[2];
                const float distance_sq = dx * dx + dy * dy + dz * dz;
                if (ps3geom::visual_too_small(radius, std::sqrt(distance_sq), ssa_screen, 3.5f))
                {
                    ++g_frame_discarded;
                    return;
                }
                /* PS3-DEMO: 23 - the transparent pass uses the same frustum test. */
                if (outside_view(center, radius))
                {
                    ++g_frame_frustum_culled;
                    return;
                }
                if (draw.fog && fully_fogged(center, radius))
                {
                    ++g_frame_fog_culled;
                    return;
                }
                TransparentItem item = {};
                item.group = group;
                item.vertex_offset = draw.vertex_offset;
                item.index_offset = index_offset;
                item.index_count = index_count;
                item.texture_index = draw.texture_index;
                item.sun_index = draw.sun_index;
                item.hemi_index = draw.hemi_index;
                item.blend = draw.blend;
                item.fog = draw.fog;
                item.strict_sort = draw.strict_sort;
                item.detail_texture = draw.detail_texture;
                item.detail_scale = draw.detail_scale;
                item.distance_sq = distance_sq;
                item.ssa = radius / (distance_sq + 1.0e-6f);
                transparent.push_back(item);
            };

            if (draw.range_count != 0)
            {
                const MergeRange* const ranges = &groups[group].ranges[draw.first_range];
                for (std::uint32_t r = 0; r < draw.range_count; ++r)
                {
                    const MergeRange& range = ranges[r];
                    push_item(draw.index_offset + range.dst_index * 2, range.i_count, range.sphere_center,
                        range.sphere_radius);
                }
            }
            else
            {
                std::uint32_t index_offset = draw.index_offset;
                std::uint32_t index_count = draw.index_count;
                bool coarsest = false;
                apply_lod_window(draw, eye, windows, index_offset, index_count, coarsest);
                if (coarsest)
                    ++g_frame_lod_coarsest;
                push_item(index_offset, index_count, draw.sphere_center, draw.sphere_radius);
            }
        }
    }
    /* PS3-DEMO: 20/24 - R_dsgraph order: non-strict blended elements first
     * (priority group 1, front-to-back by SSA within the pass) and then the
     * strict B2F map, back-to-front by squared distance to the visual center. */
    std::sort(transparent.begin(), transparent.end(), [](const TransparentItem& a, const TransparentItem& b) {
        if (a.strict_sort != b.strict_sort)
            return !a.strict_sort;
        if (a.strict_sort)
            return a.distance_sq > b.distance_sq;
        return a.ssa > b.ssa;
    });

    if (!transparent.empty())
    {
        rsxLoadVertexProgram(g_context, g_vpo, g_vp_ucode);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_mvp_const, view_projection.m);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const, fog_plane);
        rsxSetVertexProgramParameter(g_context, g_vpo, g_eye_position_const, eye_position);
        rsxSetBlendEquation(g_context, GCM_FUNC_ADD, GCM_FUNC_ADD);
        set_blend_mode(BlendMode::opaque);
        rsxSetDepthWriteEnable(g_context, 0);

        bound_texture = kNoTexture;
        bound_sun = kNoTexture;
        bound_hemi = kNoTexture;
        /* The tree pass may have left any detail map bound; force the first
         * transparent item to bind its own unit-3 state. */
        bound_detail = 0xfffffffeu;
        detail_state_texture = -2;
        detail_state_scale = 0.0f;
        std::uint32_t loaded_group = 0xffffffffu;
        BlendMode current_blend = BlendMode::opaque;
        bool current_fog = true;
        const float no_fog_plane[4] = {0.0f, 0.0f, 0.0f, 1.0f};

        for (const TransparentItem& item : transparent)
        {
            /* PS3-DEMO: 24 - detail map/scale for the transparent item. */
            set_detail_state(g_vpo, g_detail_params_const, item.detail_texture, item.detail_scale,
                detail_state_texture, detail_state_scale);
            bind_detail_map(item.detail_texture, bound_detail, g_detail_unit);
            if (item.fog != current_fog)
            {
                rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const,
                    item.fog ? fog_plane : no_fog_plane);
                current_fog = item.fog;
            }
            if (item.group != loaded_group)
            {
                rsxSetFragmentProgramParameter(g_context, g_fpo, g_alpha_test_const, alpha_off,
                    g_fp_offset[item.group], GCM_LOCATION_RSX);
                rsxSetFragmentProgramParameter(g_context, g_fpo, g_fog_colour_const, fog_colour,
                    g_fp_offset[item.group], GCM_LOCATION_RSX);
                rsxLoadFragmentProgramLocation(g_context, g_fpo, g_fp_offset[item.group], GCM_LOCATION_RSX);
                loaded_group = item.group;
            }

            if (item.blend != current_blend)
            {
                set_blend_mode(item.blend);
                current_blend = item.blend;
            }

            const u32 wanted = item.texture_index == kNoTexture ? 0u : item.texture_index;
            if (wanted != bound_texture)
            {
                bind_texture(wanted, g_texture_unit, GCM_TEXTURE_REPEAT);
                bound_texture = wanted;
                ++g_frame_binds;
            }
            if (item.sun_index != bound_sun)
            {
                bind_texture(item.sun_index, g_lightmap_unit, GCM_TEXTURE_CLAMP_TO_EDGE);
                bound_sun = item.sun_index;
                ++g_frame_binds;
            }
            if (item.hemi_index != bound_hemi)
            {
                bind_texture(item.hemi_index, g_hemi_unit, GCM_TEXTURE_CLAMP_TO_EDGE);
                bound_hemi = item.hemi_index;
                ++g_frame_binds;
            }

            rsxBindVertexArrayAttrib(g_context, (u8)g_position_attrib, 0, item.vertex_offset, kVertexStride, 3,
                GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_context, (u8)g_texcoord_attrib->index, 0, item.vertex_offset + 12,
                kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_context, (u8)g_lightmap_attrib->index, 0, item.vertex_offset + 20,
                kVertexStride, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxDrawIndexArray(g_context, GCM_TYPE_TRIANGLES, item.index_offset, item.index_count,
                GCM_INDEX_TYPE_16B, GCM_LOCATION_RSX);
            ++g_frame_draws;
            g_frame_triangles += item.index_count / 3;
        }

        if (!current_fog)
            rsxSetVertexProgramParameter(g_context, g_vpo, g_fog_plane_const, fog_plane);
        set_blend_mode(BlendMode::opaque);
        rsxSetDepthWriteEnable(g_context, 1);
    }
}

/* PS3-DEMO: 71 - level audio. xrSound uses its dedicated libaudio feeder
 * thread and 64-block mix queue (SoundRender_CorePS3). l01_escape's positional
 * static sounds come from level.snd_static through ps3geom::parse_level_sounds();
 * the engine's CLevelSoundManager also mixes music tracks, which the demo does
 * not parse. ActiveTime is tested against the weather preset's 09:00;
 * pause/play windows are ignored (looped sounds keep playing) and logged. */
struct AmbientChannel
{
    std::vector<ref_sound> sounds;
    float min_distance = 10.0f;
    float max_distance = 200.0f;
    u32 first_min_ms = 5000;
    u32 first_max_ms = 10000;
    u32 next_min_ms = 5000;
    u32 next_max_ms = 10000;
    u32 next_time_ms = 0;
    u32 played = 0;
    bool initialized = false;
};

struct DemoAudio
{
    CSoundManager manager;
    ISoundScene* scene = nullptr;
    std::vector<ref_sound> sounds;
    std::vector<AmbientChannel> ambient_channels;
    bool initialized = false;
    u32 started = 0;
    u32 failed = 0;
    u32 random_state = 0x12345678u;
};

void shutdown_audio(DemoAudio& audio)
{
    if (!audio.initialized)
        return;
    if (audio.scene != nullptr)
        audio.scene->stop_emitters();
    audio.sounds.clear();
    audio.ambient_channels.clear();
    if (DefaultSoundScene == audio.scene)
        DefaultSoundScene = nullptr;
    if (audio.scene != nullptr && GEnv.Sound != nullptr)
        GEnv.Sound->destroy_scene(audio.scene);
    audio.scene = nullptr;
    if (GEnv.Sound != nullptr)
        audio.manager.Destroy();
    audio.initialized = false;
}

void init_audio(DemoAudio& audio)
{
    emit("[ps3] sound: CreateDevicesList\n");
    audio.manager.CreateDevicesList();
    emit("[ps3] sound: Create\n");
    audio.manager.Create();
    const bool enabled = audio.manager.IsSoundEnabled() && GEnv.Sound != nullptr;
    emit("[ps3] sound: enabled %d\n", enabled ? 1 : 0);
    if (!enabled)
    {
        audio.manager.Destroy();
        return;
    }
    audio.initialized = true;
    audio.scene = GEnv.Sound->create_scene();
    if (audio.scene == nullptr)
    {
        emit("[ps3] sound: no scene, audio disabled\n");
        audio.manager.Destroy();
        audio.initialized = false;
        return;
    }
    DefaultSoundScene = audio.scene;
    emit("[ps3] sound: scene %p\n", (void*)audio.scene);
}

/* PS3-DEMO: 74 - demo audio balance. The weather ambient channels are scaled
 * down slightly (-4.4 dB) because they were a little loud on hardware; the
 * Cordon safehouse flies loop sits ~13 m from the radio and its 1 m minDist
 * keeps it prominent, so halve its level-sound volume so the radio/music stays
 * audible. Everything else keeps the engine/Ogg-comment values. */
constexpr float kAmbientVolumeScale = 0.6f;
constexpr float kStaticFliesVolumeScale = 0.5f;

void load_static_level_sounds(DemoAudio& audio)
{
    if (!audio.initialized || audio.scene == nullptr)
        return;

    std::string filename;
    if (!find_level_file("level.snd_static", filename))
    {
        emit("[ps3] sound: level.snd_static not found under $game_levels$\n");
        return;
    }

    IReader* reader = FS.r_open("$game_levels$", filename.c_str());
    if (reader == nullptr)
    {
        emit("[ps3] sound: r_open(%s) failed\n", filename.c_str());
        return;
    }
    std::vector<ps3geom::StaticSound> descriptors;
    std::string error;
    const bool parsed = ps3geom::parse_level_sounds(reader->pointer(), reader->length(), descriptors, error);
    const std::size_t file_bytes = reader->length();
    FS.r_close(reader);
    if (!parsed)
    {
        emit("[ps3] sound: parse %s (%lu bytes) failed: %s\n", filename.c_str(),
            (unsigned long)file_bytes, error.c_str());
        return;
    }
    emit("[ps3] sound: %lu static sounds in %s (%lu bytes)\n", (unsigned long)descriptors.size(),
        filename.c_str(), (unsigned long)file_bytes);

    /* PS3-DEMO: 72 - the weather preset is 09:00; the engine's console game
     * clock is not ported, so evaluate ActiveTime at 9 h. */
    constexpr std::uint32_t kDemoGameTimeMs = 9u * 60u * 60u * 1000u;
    audio.sounds.reserve(descriptors.size());
    u32 skipped_active = 0;
    u32 ignored_windows = 0;
    for (const ps3geom::StaticSound& descriptor : descriptors)
    {
        if (descriptor.active_time[0] != 0 || descriptor.active_time[1] != 0)
        {
            if (!(kDemoGameTimeMs >= descriptor.active_time[0] &&
                    kDemoGameTimeMs < descriptor.active_time[1]))
            {
                ++skipped_active;
                continue;
            }
        }
        if (descriptor.pause_time[0] != 0 || descriptor.pause_time[1] != 0)
            ++ignored_windows;

        ref_sound sound;
        if (!sound.create(descriptor.name.c_str(), st_Effect, sg_SourceType))
        {
            ++audio.failed;
            emit("[ps3] sound: can't create source '%s'\n", descriptor.name.c_str());
            continue;
        }
        Fvector position;
        position.set(descriptor.position[0], descriptor.position[1], descriptor.position[2]);
        sound.play_at_pos(nullptr, position, sm_Looped);
        if (sound._feedback() == nullptr)
        {
            ++audio.failed;
            emit("[ps3] sound: play failed for '%s'\n", descriptor.name.c_str());
            continue;
        }
        float volume = descriptor.volume;
        if (descriptor.name.find("flies") != std::string::npos)
            volume *= kStaticFliesVolumeScale;
        sound.set_volume(volume);
        sound.set_frequency(descriptor.frequency);
        ++audio.started;
        if (audio.started <= 8)
        {
            emit("[ps3] sound: static '%s' at (%.1f %.1f %.1f), vol %.2f, freq %.2f, length %.2f s\n",
                descriptor.name.c_str(), descriptor.position[0], descriptor.position[1],
                descriptor.position[2], volume, descriptor.frequency,
                sound.get_length_sec());
        }
        audio.sounds.push_back(std::move(sound));
    }
    emit("[ps3] sound: static started %u, skipped by ActiveTime %u, failed %u, "
         "pause/play windows ignored %u\n",
        (unsigned)audio.started, (unsigned)skipped_active, (unsigned)audio.failed,
        (unsigned)ignored_windows);
    emit("[ps3] sound: level sounds are positional; default orbit is far away, "
         "Triangle switches to the free/player camera near the level\n");
}

u32 next_random_u32(DemoAudio& audio)
{
    audio.random_state = audio.random_state * 1664525u + 1013904223u;
    return audio.random_state;
}

u32 random_range(DemoAudio& audio, u32 lo, u32 hi)
{
    if (hi <= lo)
        return lo;
    return lo + next_random_u32(audio) % (hi - lo + 1u);
}

float random_unit(DemoAudio& audio)
{
    return (float)(next_random_u32(audio) & 0xffffu) / 65535.0f;
}

std::string lower_ascii(std::string text)
{
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return text;
}

std::vector<int> parse_ints(const char* text)
{
    std::vector<int> values;
    if (text == nullptr)
        return values;
    const char* p = text;
    while (*p != '\0' && values.size() < 4)
    {
        while (*p != '\0' && (*p < '0' || *p > '9') && *p != '-')
            ++p;
        if (*p == '\0')
            break;
        char* end = nullptr;
        const long value = std::strtol(p, &end, 10);
        if (end == p)
            break;
        values.push_back((int)value);
        p = end;
    }
    return values;
}

/* PS3-DEMO: 73 - weather ambient channels. The engine's 09:00 ShoC preset
 * names an env_ambient section in user.ltx/system.ltx; CEnvAmbient::SSndChannel
 * reads its sounds list, min/max distance and sound_period, and
 * GamePersistent::WeathersUpdate plays a random sound around the camera when the
 * period elapses. The demo does the same with CInifile. Falls back to the
 * plain [sounds_random] list if no weather ambient section can be found. */
void load_ambient_sounds(DemoAudio& audio)
{
    if (!audio.initialized || GEnv.Sound == nullptr)
        return;

    string_path config_path;
    FS.update_path(config_path, "$game_config$", "system.ltx");
    if (!FS.exist(config_path))
    {
        /* The Shadow of Chernobyl archives keep configs in config\ while the
         * OpenXRay fsgame alias points at configs\. */
        FS.update_path(config_path, "$game_data$", "config\\system.ltx");
    }
    if (!FS.exist(config_path))
    {
        emit("[ps3] sound: system.ltx not found in $game_config$ or "
             "$game_data$\\config\\system.ltx\n");
        return;
    }
    CInifile ini(config_path, true);

    std::string env_section;
    if (ini.section_exist("weathers"))
    {
        const CInifile::Sect& weathers = ini.r_section("weathers");
        std::string weather_section;
        for (const CInifile::Item& item : weathers.Data)
        {
            if (item.first.size() != 0 && xr_stricmp(item.first.c_str(), "default") == 0)
            {
                weather_section = lower_ascii(item.second.c_str() != nullptr ? item.second.c_str() : "");
                break;
            }
        }
        if (!weather_section.empty() && ini.section_exist(weather_section.c_str()))
        {
            const CInifile::Sect& weather = ini.r_section(weather_section.c_str());
            for (const CInifile::Item& item : weather.Data)
            {
                if (item.first.size() >= 5 && std::strncmp(item.first.c_str(), "09:00", 5) == 0)
                {
                    env_section = lower_ascii(item.second.c_str() != nullptr ? item.second.c_str() : "");
                    break;
                }
            }
        }
    }
    if (env_section.empty())
    {
        for (CInifile::Sect* section : ini.sections())
        {
            if (section == nullptr || section->Name.size() == 0)
                continue;
            const std::string name = lower_ascii(section->Name.c_str());
            if (name.find("09") != std::string::npos && name.find("weather") != std::string::npos)
            {
                env_section = name;
                break;
            }
        }
    }

    std::string ambient_section;
    if (!env_section.empty() && ini.line_exist(env_section.c_str(), "env_ambient"))
        ambient_section = lower_ascii(ini.r_string(env_section.c_str(), "env_ambient"));
    if (!ambient_section.empty() && ini.section_exist(ambient_section.c_str()))
    {
        AmbientChannel channel;
        if (ini.line_exist(ambient_section.c_str(), "sound_dist"))
        {
            const Fvector2 dist = ini.r_fvector2(ambient_section.c_str(), "sound_dist");
            channel.min_distance = dist.x;
            channel.max_distance = dist.y;
        }
        else
        {
            if (ini.line_exist(ambient_section.c_str(), "min_distance"))
                channel.min_distance = ini.r_float(ambient_section.c_str(), "min_distance");
            if (ini.line_exist(ambient_section.c_str(), "max_distance"))
                channel.max_distance = ini.r_float(ambient_section.c_str(), "max_distance");
        }
        if (channel.min_distance > channel.max_distance)
            std::swap(channel.min_distance, channel.max_distance);

        int period[4] = {};
        bool have_period = false;
        if (ini.line_exist(ambient_section.c_str(), "sound_period"))
        {
            const std::vector<int> values = parse_ints(ini.r_string(ambient_section.c_str(), "sound_period"));
            if (values.size() >= 2)
            {
                if (values.size() >= 4)
                {
                    period[0] = values[0]; period[1] = values[1];
                    period[2] = values[2]; period[3] = values[3];
                }
                else
                {
                    period[0] = period[2] = values[0];
                    period[1] = period[3] = values[1];
                }
                have_period = true;
            }
        }
        for (int i = 0; i < 4; ++i)
        {
            char line[16];
            std::snprintf(line, sizeof(line), "period%d", i);
            if (ini.line_exist(ambient_section.c_str(), line))
            {
                period[i] = ini.r_s32(ambient_section.c_str(), line);
                have_period = true;
            }
        }
        if (have_period)
        {
            if (period[0] < 0) period[0] = 0;
            if (period[1] < period[0]) period[1] = period[0];
            if (period[2] < 0) period[2] = 0;
            if (period[3] < period[2]) period[3] = period[2];
            channel.first_min_ms = (u32)period[0] * 1000u;
            channel.first_max_ms = (u32)period[1] * 1000u;
            channel.next_min_ms = (u32)period[2] * 1000u;
            channel.next_max_ms = (u32)period[3] * 1000u;
        }

        if (ini.line_exist(ambient_section.c_str(), "sounds"))
        {
            const char* sounds_list = ini.r_string(ambient_section.c_str(), "sounds");
            std::string text = sounds_list != nullptr ? sounds_list : "";
            std::size_t start = 0;
            u32 failed = 0;
            while (start <= text.size())
            {
                const std::size_t comma = text.find(',', start);
                std::string name = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                const std::size_t first = name.find_first_not_of(" \t\r\n");
                const std::size_t last = name.find_last_not_of(" \t\r\n");
                if (first != std::string::npos)
                    name = name.substr(first, last - first + 1);
                else
                    name.clear();
                if (!name.empty())
                {
                    ref_sound sound;
                    if (sound.create(name.c_str(), st_Effect, sg_SourceType))
                        channel.sounds.push_back(std::move(sound));
                    else
                    {
                        ++failed;
                        emit("[ps3] sound: ambient can't create '%s'\n", name.c_str());
                    }
                }
                if (comma == std::string::npos)
                    break;
                start = comma + 1;
            }
            emit("[ps3] sound: ambient %s -> %s: %lu sounds (%u failed), dist %.0f..%.0f, "
                 "first %.1f..%.1f s, gap %.1f..%.1f s\n",
                env_section.c_str(), ambient_section.c_str(), (unsigned long)channel.sounds.size(),
                (unsigned)failed, channel.min_distance, channel.max_distance,
                channel.first_min_ms / 1000.0, channel.first_max_ms / 1000.0,
                channel.next_min_ms / 1000.0, channel.next_max_ms / 1000.0);
        }
        if (!channel.sounds.empty())
        {
            audio.ambient_channels.push_back(std::move(channel));
            return;
        }
        emit("[ps3] sound: weather ambient section '%s' has no usable sounds\n", ambient_section.c_str());
    }
    else
    {
        emit("[ps3] sound: no 09:00 weather env_ambient section (env '%s', ambient '%s')\n",
            env_section.c_str(), ambient_section.c_str());
    }

    if (ini.section_exist("sounds_random"))
    {
        AmbientChannel channel;
        channel.first_min_ms = 1500;
        channel.first_max_ms = 2500;
        channel.next_min_ms = 8000;
        channel.next_max_ms = 15000;
        const CInifile::Sect& section = ini.r_section("sounds_random");
        u32 failed = 0;
        for (const CInifile::Item& item : section.Data)
        {
            if (item.first.size() == 0)
                continue;
            ref_sound sound;
            if (sound.create(item.first.c_str(), st_Effect, sg_SourceType))
                channel.sounds.push_back(std::move(sound));
            else
                ++failed;
        }
        emit("[ps3] sound: fallback [sounds_random]: %lu sounds (%u failed)\n",
            (unsigned long)channel.sounds.size(), (unsigned)failed);
        if (!channel.sounds.empty())
            audio.ambient_channels.push_back(std::move(channel));
    }
}

void update_audio(DemoAudio& audio, const float eye[3], const float forward[3], const float right[3],
    const float up[3], u32 now_ms)
{
    if (!audio.initialized || GEnv.Sound == nullptr)
        return;
    Fvector P, D, N, R;
    P.set(eye[0], eye[1], eye[2]);
    D.set(forward[0], forward[1], forward[2]);
    N.set(up[0], up[1], up[2]);
    R.set(right[0], right[1], right[2]);

    for (AmbientChannel& channel : audio.ambient_channels)
    {
        if (channel.sounds.empty())
            continue;
        if (!channel.initialized)
        {
            channel.next_time_ms = now_ms + random_range(audio, channel.first_min_ms, channel.first_max_ms);
            channel.initialized = true;
            continue;
        }
        if (now_ms < channel.next_time_ms)
            continue;

        const u32 index = channel.played % (u32)channel.sounds.size();
        ref_sound& sound = channel.sounds[index];
        const float angle = random_unit(audio) * 6.2831853f;
        const float distance = channel.min_distance +
            random_unit(audio) * (channel.max_distance - channel.min_distance);
        Fvector position;
        position.set(P.x + std::cos(angle) * distance, P.y + 10.0f, P.z + std::sin(angle) * distance);
        sound.play_at_pos(nullptr, position, 0);
        if (sound._feedback() != nullptr)
        {
            sound.set_volume(kAmbientVolumeScale);
            ++channel.played;
            if (channel.played <= 3)
            {
                const char* const name = sound._handle() != nullptr ? sound._handle()->file_name() : "?";
                emit("[ps3] sound: ambient play '%s' at (%.1f %.1f %.1f), dist %.0f m, vol %.2f, length %.2f s\n",
                    name != nullptr ? name : "?", position.x, position.y, position.z, distance,
                    kAmbientVolumeScale, sound.get_length_sec());
            }
        }
        const u32 length_ms = (u32)(sound.get_length_sec() * 1000.0f);
        channel.next_time_ms = now_ms + length_ms +
            random_range(audio, channel.next_min_ms, channel.next_max_ms);
    }

    GEnv.Sound->update(P, D, N, R);
    GEnv.Sound->render();
}

#ifdef XRAY_PS3_SCREENSHOTS
#ifndef XRAY_PS3_SCREENSHOT_TRIGGER
#define XRAY_PS3_SCREENSHOT_TRIGGER "frame:30"
#endif

/* PS3-DEBUG: optional demo screenshots (step 51). Built only with
 * -DXRAY_PS3_SCREENSHOTS=ON. The trigger string is a comma-separated list of
 * frame:N, time:seconds and degree:orbit-degrees entries, e.g.
 * "frame:30,degree:180". Each trigger fires once, before the frame is flipped,
 * and writes a PNG next to the chosen log file (the same /dev_hdd0/tmp,
 * USB or current directory that open_log picked). */
constexpr u32 kMaxScreenshotTriggers = ps3shot::kMaxTriggers;
ps3shot::Trigger g_screenshot_triggers[kMaxScreenshotTriggers];
u32 g_screenshot_trigger_count = 0;

void init_screenshot_triggers()
{
    const char* error = nullptr;
    g_screenshot_trigger_count = (u32)ps3shot::parse_triggers(XRAY_PS3_SCREENSHOT_TRIGGER,
        g_screenshot_triggers, kMaxScreenshotTriggers, &error);
    if (g_screenshot_trigger_count == 0)
    {
        emit("[ps3] screenshot: disabled, invalid trigger config \"%s\" (%s)\n",
            XRAY_PS3_SCREENSHOT_TRIGGER, error != nullptr ? error : "empty");
        return;
    }
    emit("[ps3] screenshot: enabled, %u trigger(s): %s\n", (unsigned)g_screenshot_trigger_count,
        XRAY_PS3_SCREENSHOT_TRIGGER);
}

std::string screenshot_path(const char* tag)
{
    std::string path = g_log_path.empty() ? std::string("ps3_demo.log") : g_log_path;
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        path.resize(dot);
    path += "_";
    path += tag;
    path += ".png";
    return path;
}

void maybe_take_screenshots(u64 frame, double seconds, double angle_degrees)
{
    if (g_screenshot_trigger_count == 0)
        return;

    bool fire[kMaxScreenshotTriggers] = {};
    bool any = false;
    for (u32 i = 0; i < g_screenshot_trigger_count; ++i)
    {
        if (ps3shot::check_trigger(g_screenshot_triggers[i], frame, seconds, angle_degrees))
        {
            fire[i] = true;
            any = true;
        }
    }
    if (!any)
        return;

    wait_rsx_idle();
    const std::uint32_t* const pixels = static_cast<const std::uint32_t*>(g_color_buffer[g_current_frame_buffer]);
    const u32 stride = g_color_pitch / 4;
    for (u32 i = 0; i < g_screenshot_trigger_count; ++i)
    {
        if (!fire[i])
            continue;
        const std::string path = screenshot_path(g_screenshot_triggers[i].tag);
        const char* error = nullptr;
        std::size_t bytes = 0;
        if (ps3shot::write_png(path.c_str(), pixels, g_display_width, g_display_height, stride, &bytes,
                &error))
        {
            emit("[ps3] screenshot: %s %ux%u %lu bytes (frame %lu, %.2f s, %.1f deg)\n", path.c_str(),
                (unsigned)g_display_width, (unsigned)g_display_height, (unsigned long)bytes,
                (unsigned long)frame, seconds, angle_degrees);
        }
        else
        {
            emit("[ps3] screenshot: failed to write %s (%s)\n", path.c_str(),
                error != nullptr ? error : "unknown");
        }
    }
}
#endif

/* PS3-DEMO: bring-up robustness. An early return used to leave the RSX context
 * and the engine threads up, and on the console that is indistinguishable from
 * a hang: no XMB, black screen. Every exit now says so in the log, waits for
 * the last flip, shuts the RSX down and closes the log, so a failed run still
 * returns to the XMB and leaves a readable file. */
int demo_exit(int code)
{
    emit("[ps3] demo exiting with %d\n", code);
    if (g_pad_initialized)
    {
        ioPadEnd();
        g_pad_initialized = false;
    }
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
#ifdef XRAY_PS3_SCREENSHOTS
    init_screenshot_triggers();
#endif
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
    init_pad();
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
    /* PS3-DEMO: 12 - the MT2 LOD windows and the tree instances, copied out of the
     * parsed level because the draw loop needs them every frame. 38,599 x 8 = 301
     * KiB of windows, ~4,510 x 112 B of tree placements. */
    std::vector<ps3geom::SwiWindow> windows;
    std::vector<TreeDraw> trees;
    std::vector<BakedTreeGroup> baked_trees;
    trace("level: load_level()");
    if (!load_level(groups, bbox_min, bbox_max, windows, trees, baked_trees))
    {
        emit("[ps3] demo: no geometry to draw\n");
        Core._destroy();
        return demo_exit(1);
    }

    emit("[ps3] demo: level ready\n");

    const float center[3] = {(bbox_min[0] + bbox_max[0]) * 0.5f, (bbox_min[1] + bbox_max[1]) * 0.5f,
        (bbox_min[2] + bbox_max[2]) * 0.5f};
    float extent = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
        extent = std::max(extent, bbox_max[axis] - bbox_min[axis]);
    const float initial_orbit_radius = extent * kOrbitFactor;

    const float detail_range = extent * kDetailRangeFactor;
    g_detail_inv_range = 1.0f / detail_range;
    emit("[ps3] camera: centre (%.1f %.1f %.1f), extent %.1f, orbit %.1f\n", center[0], center[1], center[2],
        extent, initial_orbit_radius);
    emit("[ps3] detail: demo fade range %.1f m (%.1f x extent; engine r__dtex_range %.0f m)\n",
        detail_range, kDetailRangeFactor, kDetailEngineRange);
    emit("[ps3] camera: mode orbit (default)\n");
    emit("[ps3] camera: pad controls: left stick/d-pad rotate+height, right stick Y zoom, "
         "L1/L2 zoom out, R1/R2 zoom in, Cross reset, Square auto-orbit, Start exit\n");
    emit("[ps3] camera: Triangle toggles free/player camera; spawn (%.1f %.1f %.1f), yaw %.1f deg; "
         "left stick/D-pad move, right stick look, R1/L1 up/down, R2 fast, L2 slow, Cross reset, Start exit\n",
        kFreeSpawnPosition[0], kFreeSpawnPosition[1], kFreeSpawnPosition[2],
        kFreeSpawnYaw * 180.0f / 3.14159265f);

    /* PS3-DEMO: 19/74 - the same weather_09 density/colour with the demo's view
     * distance (0.7 x the level extent); see the constants above for the probe. */
    const float fog_distance = kFogDistanceScale * extent;
    const float fog_near = (1.0f - kFogDensity) * 0.85f * fog_distance;
    const float fog_far = 0.99f * fog_distance;
    emit("[ps3] fog: weather_09 colour (%.3f %.3f %.3f) x1.1 -> (%.3f %.3f %.3f); density %.1f, "
         "demo distance %.0f m (%.1f x extent) -> near %.1f m, far %.1f m\n",
        kFogWeather[0], kFogWeather[1], kFogWeather[2], kFogColour[0], kFogColour[1], kFogColour[2],
        kFogDensity, fog_distance, kFogDistanceScale, fog_near, fog_far);

    DemoAudio audio;
    init_audio(audio);
    load_static_level_sounds(audio);
    load_ambient_sounds(audio);
    report_memory("after sound");

    const Mat4 projection = mat4_perspective(60.0f * 3.14159265f / 180.0f,
        (float)g_display_width / (float)g_display_height, 5.0f, extent * 3.0f);

    u32 frames = 0;
    u32 total_frames = 0;
    u32 last_report = SDL_GetTicks();
    const u32 start = SDL_GetTicks();

    u64 draw_us = 0;
    u64 flip_us = 0;
    u32 draw_frames = 0;
    CameraOrbit camera;
    FreeCamera free_camera;
    CameraMode camera_mode = CameraMode::orbit;
    u32 last_camera_tick = start;

    while (g_running)
    {
        sysUtilCheckCallback();
        poll_pad();

        const u32 frame_tick = SDL_GetTicks();
        const float seconds = (float)(frame_tick - start) / 1000.0f;
        if (!camera.interactive && seconds >= (float)kDemoSeconds)
            break;

        float dt = (float)(frame_tick - last_camera_tick) / 1000.0f;
        last_camera_tick = frame_tick;
        if (dt < 0.0f)
            dt = 0.0f;
        if (dt > 0.1f)
            dt = 0.1f;
        if (!update_camera(camera, free_camera, camera_mode, bbox_min, bbox_max, extent, dt, frame_tick))
            break;

        const float orbit_radius = extent * camera.radius_factor;
        const float angle = camera.angle;
        float eye[3];
        float target[3];
        float screenshot_angle_degrees;
        if (camera_mode == CameraMode::orbit)
        {
            eye[0] = center[0] + std::cos(angle) * orbit_radius;
            eye[1] = center[1] + orbit_radius * camera.height_factor;
            eye[2] = center[2] + std::sin(angle) * orbit_radius;
            for (int axis = 0; axis < 3; ++axis)
                target[axis] = center[axis];
            screenshot_angle_degrees = angle * 180.0f / 3.14159265358979323846f;
        }
        else
        {
            /* PS3-DEMO: 70 - free/player camera: eye position + yaw/pitch forward. */
            for (int axis = 0; axis < 3; ++axis)
                eye[axis] = free_camera.position[axis];
            const float cos_pitch = std::cos(free_camera.pitch);
            const float sin_pitch = std::sin(free_camera.pitch);
            const float sin_yaw = std::sin(free_camera.yaw);
            const float cos_yaw = std::cos(free_camera.yaw);
            const float forward[3] = {-sin_yaw * cos_pitch, sin_pitch, cos_yaw * cos_pitch};
            for (int axis = 0; axis < 3; ++axis)
                target[axis] = eye[axis] + forward[axis];
            screenshot_angle_degrees = free_camera.yaw * 180.0f / 3.14159265358979323846f;
        }
        const Mat4 view_projection = mat4_multiply(projection, mat4_look_at(eye, target));
        float fog_plane[4];
        fog_plane_from_camera(eye, target, fog_near, fog_far, fog_plane);

        /* PS3-DEMO: 22 - the world rays for the sky triangle. sky_right/up are
         * pre-scaled by tan(fov/2) and the aspect ratio, so the vertex program is
         * one multiply-add. The FOV is the 60 degrees mat4_perspective() uses. */
        float sky_forward[3];
        float sky_right[3];
        float sky_up[3];
        camera_basis(eye, target, sky_forward, sky_right, sky_up);
        update_audio(audio, eye, sky_forward, sky_right, sky_up, frame_tick);
        const float sky_tan_half = std::tan(60.0f * kDegToRad * 0.5f);
        const float sky_aspect = (float)g_display_width / (float)g_display_height;
        for (int axis = 0; axis < 3; ++axis)
        {
            sky_right[axis] *= sky_tan_half * sky_aspect;
            sky_up[axis] *= sky_tan_half;
        }

        if (total_frames == 0)
            trace("frame 0: clear and draw");
        clear_frame(kClearColour);

        const u64 draw_begin = now_us();
        draw_frame(groups, view_projection, eye, fog_plane, fog_far, windows, trees, baked_trees,
            sky_forward, sky_right, sky_up);
        draw_us += now_us() - draw_begin;
        ++draw_frames;

#ifdef XRAY_PS3_SCREENSHOTS
        maybe_take_screenshots(total_frames, (double)seconds, (double)screenshot_angle_degrees);
#endif

        if (total_frames == 0)
            trace("frame 0: flip");
        const u64 flip_begin = now_us();
        flip();
        flip_us += now_us() - flip_begin;
        if (total_frames == 0)
            emit("[ps3] frame 0: presented\n");

        ++frames;
        ++total_frames;
        const u32 now = SDL_GetTicks();
        if (now - last_report >= 5000)
        {
            const float elapsed = (float)(now - last_report) / 1000.0f;
            emit("[ps3] frame %lu: %.1f fps, %lu draws, %lu triangles, %lu MT2 at the coarsest LOD, "
                 "%lu too small, %lu off frustum, %lu past fog, %lu past the tree cap, %lu texture binds, "
                 "draw loop %.2f ms of %.1f ms\n",
                (unsigned long)frames, (float)frames / elapsed, (unsigned long)g_frame_draws,
                (unsigned long)g_frame_triangles, (unsigned long)g_frame_lod_coarsest,
                (unsigned long)g_frame_discarded, (unsigned long)g_frame_frustum_culled,
                (unsigned long)g_frame_fog_culled, (unsigned long)g_frame_cut,
                (unsigned long)g_frame_binds,
                draw_frames != 0 ? (float)draw_us / (float)draw_frames / 1000.0f : 0.0f,
                elapsed * 1000.0f / (float)frames);
            emit("[ps3] timing: draw %.2f ms, flip %.2f ms per frame\n",
                draw_frames != 0 ? (float)draw_us / (float)draw_frames / 1000.0f : 0.0f,
                draw_frames != 0 ? (float)flip_us / (float)draw_frames / 1000.0f : 0.0f);
            frames = 0;
            /* The timing averages are per report window too; resetting only
             * frames/last_report made these values drift to a cumulative
             * average after a varied-camera run (docs/ps3/log/2026-12.md step 62). */
            draw_us = 0;
            flip_us = 0;
            draw_frames = 0;
            last_report = now;
        }
    }

    emit("[ps3] demo finished after %lu frames\n", (unsigned long)total_frames);

    shutdown_audio(audio);
    emit("[ps3] Core._destroy()\n");
    Core._destroy();

    return demo_exit(0);
}
