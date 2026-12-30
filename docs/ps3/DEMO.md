# ps3-demo - shortcuts

`ps3-demo` is the time-boxed branch that puts real Shadow of Chernobyl level
geometry on the screen (see `docs/ps3/BRANCHES.md`). Everything here is a
deliberate shortcut: it is allowed on this branch only, it must be marked
`// PS3-DEMO:` in the code, and it must be listed below with what it fakes,
what it costs, and what replaces it.

Shared code that the demo needs is *not* a shortcut and lives on `master`
first: the level format reader (`ps3/geom`), the little-endian to RSX byte order
conversion of its payloads (`ps3/geom/endian_swap`), the RSX helpers taken from
the PSL1GHT samples, the paging-window change in `xrCore`, the host verifier
(`tools/level-verify.cpp`).

## 1. No culling - the RSX culls the wrong face either way

`ps3/demo/main.cpp`, `draw_frame()`: `rsxSetCullFaceEnable(GCM_FALSE)`. Both faces
are rasterised.

Tried and parked (STATUS step 17): with `GCM_CULL_BACK` the level disappeared
(coverage 6.6 % -> 0.4 %) and with `GCM_CULL_FRONT` it disappeared too (0.5 %), so
neither mode keeps the level's visible faces, and `rsxSetFrontFace(CCW/CW)` made no
difference either. The cull registers are being written (librsx writes
`NV40TCL_CULL_FACE_ENABLE` / `_CULL_FACE` / `_FRONT_FACE` directly), so the open
question is what the RSX actually classifies as front for this geometry - to be
answered with a known-winding test triangle, not with the level.

Cost: up to 2x the rasterisation. Measured on hardware: with culling the frame rate
rose 24 -> 43 fps and the flip wait fell 31.5 -> 23.1 ms, so fill is real and this
is the cheapest large win left once the winding question is settled.

Replaced by: `rsxSetCullFaceEnable(GCM_TRUE)` with whichever mode the test triangle
proves correct.

## 2. The level's diffuse texture times its two baked lightmaps, nothing else

`ps3/demo/main.cpp`, `draw_frame()` and `ps3/demo/shaders/demo.{vcg,fcg}`: each
draw samples three textures, exactly as X-Ray's R1 level pass does
(`blenders/BlenderDefault.cpp`, `SE_R1_NORMAL_HQ`: `s_base`, `s_lmap`, `s_hemi`):

| slot | texture | meaning |
|---|---|---|
| `diffuseMap` | texture 0 of the material | the diffuse map |
| `sunMap` | texture 1 (`lmap#N_1`) | direct/sun lightmap |
| `hemiMap` | texture 2 (`lmap#N_2`) | ambient ("hemi") lightmap |

and outputs `diffuse * (sun * 2) * (hemi * 2)`. Both lightmaps are stored at half
brightness and doubled, as the game's shaders do. A slot the material does not
fill is bound to a 16x16 128-grey page, so its factor is a no-op - which is why
one shader covers every case with no per-draw flags:

- 1,200 draws (vertex-lit props: `def_shaders\def_vertex`, `def_aref_v`,
  `def_trans_v`, `selflight`) have no lightmap at all and keep their diffuse
  colour;
- 674 draws (terrain: `levels\escape_grass` and friends) have one extra name,
  the combined `*_lm` map, which fills the sun slot;
- 1,398 draws (the `default` material) have both `lmap#N_1` and `lmap#N_2`.

No dynamic lighting on the level, no sun and no shadowing, and no shader of the
game's own. The trees are the exception: entry 18 gives them the engine's
per-vertex flora lighting, and entry 19 gives both the level and the trees the
weather fog. The level's alpha test is entry 13; its blended materials are entry
20.

Cost: the level looks like its baked lighting and nothing more, with one visible
consequence that is expected rather than a bug: **the playable area is dark with
long streaky shadows cast by trees that are not drawn**. Those shadows are baked
into the level's lightmaps by the level compiler, so they are real data - the
forested middle of the Cordon is shaded, the open ring around it is lit. They look
smeared because a lightmap page is 1024x1024 over a whole region of the level, so
a tree shadow covers only a few texels. Drawing MT7/MT11 (entry 3) is what
explains them to the eye. Also no view-dependent effects, and anything the game
draws with alpha (glass, foliage) is opaque unless entry 13's alpha test covers
them. Lightmaps add ~14 MiB of RSX memory
(11 pages, 1024x1024 DXT5, 1 MiB each).

Replaced by: the port's own RSX renderer with the level's real shader set
(needs shader conversion and the R2 lighting model).

## 2a. Vertex buffers are repacked to position + both UVs

`ps3/demo/main.cpp` (upload loop) and `ps3/geom/vertex_repack.h` (shared, on
master): every vertex buffer is converted to 28-byte float vertices (position,
diffuse UV, lightmap UV) instead of being uploaded in its native 32-byte form.

This is forced by the toolchain, not chosen: PSL1GHT exposes only
`GCM_VERTEX_DATA_TYPE_F32` and `_U8` (`rsx/gcm_sys.h`, and the same two values
in `NV40TCL_VTXFMT_TYPE_*`), and the level's texcoord is an s16 pair with the UV
fraction hidden in the alpha bytes of the tangent/binormal colours.

Cost: the normal, tangent, binormal and vertex colour are dropped (they cannot
be bound anyway), so dynamic lighting needs a new upload path. The repack costs
one pass over 37 MB; at 28 bytes per vertex it is 32.6 MB against 37.3 MB native
for l01_escape, and it was 23.3 MB before the lightmap UV was added.

Replaced by: binding the native declaration once the port has its own RSX layer
(the hardware supports it; only the PSL1GHT header does not name the types).

## 2b. Mip chains - closed, the chains are uploaded now

Was: only the top mip of every texture (`gcmTexture.mipmap = 1`), 34.3 MiB
instead of ~44 MiB, so the first textured frame had one less unknown in it.

Now: the whole chain, which is one read and one copy because a DDS stores its
levels back to back in the order the hardware expects. Two details that matter
and are easy to get wrong:

- `gcmTexture.mipmap` is a **count**, not a boolean. `gcm_sys.h` documents it as
  a boolean, but librsx writes it into `NV40TCL_TEX_FORMAT_MIPMAP_COUNT`
  (`nv40.h:4867`), and every PSL1GHT sample sets 1 for a single-level texture.
- A texture that has no mips must use a **non-mipmap min filter**, or the
  hardware samples levels that were never uploaded. 1,321 of the game's 5,305
  textures have no chain.

Cost: ~25 % more texture memory (~44 MiB for the level's base set).

Replaced by: nothing - this is the final form of the upload.

## 3. Only `l01_escape`, only MT0/MT2

`ps3/demo/main.cpp`, `kLevelDirName` and `kDrawableTypes`.

The level name defaults to the first level of the game (`l01_escape`) and
only the two visual types whose vertices are baked world space are drawn. A
diagnostic CMake override `XRAY_PS3_DEMO_LEVEL` (default `l01_escape`) can
build the demo for another level (e.g. `l08_yantar` to exercise an
A8R8G8B8 level texture); the free-camera spawn stays the l01_escape coordinate.
MT7/MT11 (trees, model space + per-instance transforms) and MT1/MT6 (nodes) are
skipped.

Cost: the demo is missing every tree in the level, which is most of the visual
density of the Cordon.

Replaced by: per-instance transforms from `OGF_TREEDEF2` for trees, then the
sector/portal traversal (`level`'s `fsL_SECTORS` roots) instead of a flat list
of every visual.

## 4. Everything is drawn every frame, no culling or sorting

`ps3/demo/main.cpp`, the draw loop: all 3,272 MT0/MT2 visuals are submitted
every frame, in file order, with no frustum or portal culling and no
front-to-back sort.

Cost, measured on hardware: **3,272 draws cost ~20 ms of GPU time** (~6 us per
draw call), which is what held the demo at 27 fps. With 1/10 of the draws the frame
locks to 59.9 fps at 16.7 ms, so the draw *count* is the limit, not the pixels - the
merged path below takes the level to 370 draws, 14 % of the ~2,700-per-frame ceiling
(`docs/ps3/log/2026-10.md`, "the draw-call budget").

Replaced by: a merged index buffer per (vertex buffer, material) - 370 draws for all
of `l01_escape` - then sector/portal traversal and frustum culling from the engine's
own `CLevel` logic once `xrEngine` is ported.

## 5. Controllable orbit camera (auto-orbit by default)

`ps3/demo/main.cpp`, `main()`: an untouched run keeps the old automatic orbit
around the level's bounding box: 0.25 rad/s, radius 0.45 x the extent
(`kOrbitFactor`), eye height 0.45 x the radius, and the program exits after
60 s. That keeps automated/screenshot runs unchanged.

The PS3 pad (`<io/pad.h>`, `-lio`) can take over (STATUS step 59):

| input | action |
|---|---|
| left stick / D-pad left-right | rotate orbit angle |
| left stick / D-pad up-down | raise/lower camera (height 0.05..1.50 x radius) |
| right stick Y | zoom in/out (radius 0.08..0.90 x extent) |
| L1/L2 / R1/R2 | zoom out / in |
| Square | toggle auto-orbit |
| Cross | reset to angle 0, radius 0.45 x extent, height 0.45 x radius, auto-orbit on |
| Start | exit the demo immediately |

The first manual camera input turns auto-orbit off and marks the run
interactive, which skips the 60 s auto-exit; Start still exits cleanly. With no
controller connected, the old auto-orbit behaviour is unchanged.

Cost: still an orbit camera around a fixed centre, not free flight, a player
camera, collision or a level start point. Before entry 23, at the closest zoom
the whole level and trees were submitted (about 4.7 k draws / 2.19 M
triangles, 13-20 fps measured) because there was no sector/portal traversal
and no view-frustum test; the default orbit is unaffected. Entry 23 adds the
per-draw view-frustum test (host budget: about half the close-zoom draws and
triangles removed).

Replaced by: the player camera through the ported input and `CLevel` code.

## 6. Shader blobs are precompiled and committed

`ps3/demo/shaders/demo_shaders.c` is generated by `tools/ps3-shaders.sh` from
`demo.vcg` / `demo.fcg` (the level pass) and `tree.vcg` / `tree.fcg` (the tree
pass), with `cgcomp` + raw2h, and committed.

`cgcomp` needs NVIDIA's Cg toolkit, which ps3dev does not ship (see
[`BUILDING.md`](../../BUILDING.md)). Building the demo must not depend on a file from the
user's Steam install, so the compiled microcode (2,560 bytes for the four
programs) is in the tree and the build needs no Cg at all.

Cost: the blobs must be regenerated by hand when a shader changes, and a stale
blob is not detected by the build. The pair now carries a `sampler2D`
(`diffuseMap`), whose *attrib* index is the texture unit the demo binds to
(`rsxLoadTexture`), the same shape as PSL1GHT's `rsxtest`.

Replaced by: a build-time shader step once the port has a shader pipeline of
its own (the Cg toolkit question has to be answered for the real renderer
anyway).

## 7. A magenta bring-up triangle - closed and deleted

`ps3/demo/main.cpp` used to draw three clip-space vertices last with `mvp` set
to the identity, so the positions were already clip coordinates (upper middle
of the screen, z = 0.5, in front of the level). The fragment program was told
to output a flat colour, so the marker was pure magenta. It let one screenshot
separate "nothing on screen" (no draw path / no level geometry / no camera) on
the expensive console iteration loop.

**Closed and deleted on 2026-12-23 (STATUS step 58).** The demo exits cleanly
and has real screenshots; the marker, its 4 KiB RSX block, its extra fragment
constant buffer and the `flatColour`/`tint` shader uniforms were removed. The
fragment program is now just `diffuse * sun * hemi` plus the weather fog.

Replaced by: nothing - it is deleted, not ported.

## 8. One-shot framebuffer readback - closed and deleted

`ps3/demo/main.cpp` used to have `report_framebuffer()`: on frame 30 it waited
for the RSX, read the colour buffer back through its PPU mapping, and logged
pixel coverage/corner/bounding box. It turned "the screen was dark" into a
number, at the cost of one ~100 ms hitch and one log line.

**Closed and deleted on 2026-12-23 (STATUS step 58)** together with its
frame-30 log block and the dead frustum-culling count that was only reported at
that frame. The per-frame frame-render/fps log lines remain, and the optional
debug screenshots (section 6) still read the current framebuffer when enabled.

## 9. The texture layout check quads - closed and deleted

Removed on 2026-10-24 once it had answered its question. It drew four synthetic
64x64 textures as 1:1 point-sampled quads (DXT1 unchanged, DXT1 with 32-bit
words reversed, A8R8G8B8 with the 4-byte swap, A8R8G8B8 unchanged) and compared
the frame-30 readback against a pattern computed on the PPU.

Result, on hardware: DXT1 unchanged **16 of 16** and A8R8G8B8 with the 4-byte
swap **16 of 16**, both with a worst channel error of 0; the two wrong variants
0 of 16 and 8 of 16. That is what `ps3/tex/rsx_texture.h` now implements, and it
is a measurement rather than a derivation. The numbers and the read pixels are
in `docs/ps3/log/2026-10.md` step 7; the code is in the history of this branch.

## 10. The texture set is loaded with `rs_open` only

`ps3/demo/main.cpp`, `upload_textures()`: a texture that `rs_open` cannot open
(compressed entry, or a name that does not resolve) is counted and skipped; the
draw then reuses whatever texture was bound last.

Measured on hardware: all 264 files of l01_escape stream, 0 fall back, 1 name
(`terrain\terrain_escape_lm.dds`) does not resolve at all. So this is a
diagnostic, not a behaviour anyone should rely on.

Cost: one wrong-looking surface per unresolved name instead of a failure.

Replaced by: a proper material/shader library lookup (the engine's own
`CResourceManager`), which resolves second maps and per-shader samplers.

## 11. MT2 is drawn through its LOD windows, picked by distance

`ps3/geom/level_format.cpp` keeps every MT2 visual's `OGF_SWIDATA` windows
(`FSlideWindow`: an index offset, a triangle count and a vertex count), and
`ps3/demo/main.cpp` picks one per visual every frame from the engine's own
screen-space LOD curve (`ps3geom::visual_lod`, the `calcLOD`/`r__ssa_glod_*`
formula) and draws only that sub-range of the visual's merged index range.

This is the engine's policy, not an invention: `FProgressive::Render` picks the
same window from the same LOD. The shortcut is the input to that LOD: the demo
uses the camera distance and the bounding sphere only, and ignores the engine's
other per-visual factors (fog range, `lod_factor`, the shadow-map phase).

What it costs: MT2's 411 visuals are drawn one at a time instead of one draw per
merged group (411 draws instead of 67, ~0.3 ms at ~1 us per draw), because a
window is a *sub-range* of the visual's indices and the unselected part of the
range sits between one window and the next visual's. The shortcut saves ~700 k
triangles for the demo camera: 1,340,015 -> 642,224.

Replaced by: the engine's `CRender::LoadSWIs` / `R_dsgraph` LOD path once
`xrRender` is ported (per-visual `ssa`, `lod_factor`, per-phase LOD and the
dithering/LOD blending that goes with it).

## 12. Trees draw the coarsest LOD window, and a fixed metre cap

`ps3/demo/main.cpp`, `load_level()` and `draw_frame()`: MT7/MT11 instances are
model-space models shared by every instance of a container. The demo builds one
index range per *model* (79 MT7 full ranges, 97 MT11 windows: 1,067 KiB of u16
indices), and draws one instance per draw, with its `OGF_TREEDEF2` matrix as the
per-draw model uniform and the view-projection uploaded once per frame. The
engine's own SSA rule (`ps3geom::visual_too_small`, `r__ssa_discard 3.5`) decides
which instances are drawn.

Two shortcuts, both in the tree path only:

1. **MT11 always uses its coarsest window.** Step 46 measured this at the actual
   0.45 x orbit: at eight azimuths, with 154..375 kept MT11 instances, the
   engine's `glod_from_distance` + `swi_window_for_lod` pick was the last window
   **100 % of the time**, and the triangle cost was byte-for-byte the fixed
   coarsest (`tri(pick) - tri(coarse) = 0`). The step was therefore deferred: a
   per-frame window needs every model's full window list uploaded (46 MiB for
   MT11, measured) and cannot change the picture at this camera.
2. **A fixed `kTreeMaxDistance = 2000` m cap** on top of the SSA rule. It is a
   frame-budget guard, not engine behaviour: at the 0.45 x orbit SSA already
   removes everything past it, so the cap removes nothing today and only bounds
   a future camera.

Cost: MT11 loses near-field detail, and the cap would clip trees abruptly if a
future camera moved the cut into the visible range.

Replaced by: the engine's `FTreeVisual_PM` path with per-visual `LOD` and
`FTreeVisual_ST` for MT7, once `xrRender` is ported. The `c_scale` / `c_bias`
lighting terms are implemented (entry 18) and the wind fraction is parsed, but
the displacement is deferred after the step-48 A/B (entry 21); only the
per-visual MT11 window pick is still frozen.

Note: the tree/prop shader entries are disjoint from MT0/MT2's, so they are
included in the texture upload (`is_drawn_type()`) - missing them made every tree
sample texture 0, a blue glow sprite. They carry no `lmap#` entries (they are
vertex-lit in the engine), so they bind the neutral lightmap. See STATUS step 30.

## 13. An alpha test for foliage, by shader name

`ps3/demo/shaders/demo.fcg` + `ps3/demo/main.cpp`: the fragment program gets
`uniform float4 alphaTest`; when `alphaTest.x > 0` a texel whose **diffuse** alpha
is below it is discarded. `material_alpha_test()` turns it on for the level's
shader names that the engine gives an alpha reference: `flora\*` (leaf and trunk
cards) and anything containing `aref` (`def_shaders\def_aref`, `def_aref_v`).
Everything else keeps `alphaTest = 0` and stays opaque. The threshold is 0.5.

The draws are sorted by the flag first, so each pass flips the constant at most
once; the instanced pass has its own fragment-constant buffer for that.

Cost: the engine decides this from the shader/blender and its own threshold, and
this is a name rule with one fixed threshold. It does **not** cover blended
materials (`def_trans*`, `wallmarkblend`, `lightplanes`, glass): those are drawn
by the transparent pass in entry 20, not alpha-tested.

Replaced by: `CBlender`/shader flags from `xrRender`, with per-material
`bALPHATEST`/threshold and blending where the shader asks for it.

## 14. MT0 is culled per visual, with runs coalesced

`ps3/demo/main.cpp`: the merged groups keep their per-visual ranges
(`Group::ranges`, in `dst_index` order) and `draw_frame()` tests each range with
the engine's SSA rule before drawing. A run of consecutive *surviving* ranges is
one indexed draw, because their indices are contiguous in the merged buffer; a
discarded range breaks the run (its indices sit between the neighbours').

Cost: the draw list is no longer a fixed 340 draws for MT0 - at the 0.45 x orbit
it is ~200 coalesced runs for ~299 k triangles, and `g_frame_draws` reports what
the frame really issues. Nothing new is uploaded; the ranges are the ones the
merge already built.

Replaced by: the engine's sector/portal traversal and `R_dsgraph` view culling,
which also handles the hierrarhy levels the demo ignores. Entry 23 adds a
per-draw bounding-sphere view-frustum test on top of this SSA test.

## 15. Alpha test by name *and* by measured cut-out

`ps3/tex/dds.cpp` + `ps3/demo/main.cpp`: `ps3tex::alpha_coverage()` counts how
much of a DXT/A surface's alpha is below 0.5 (DXT1's 3-colour mode, DXT3's
nibbles, DXT5's interpolated alpha, A8R8G8B8, A1R5G5B5). The upload measures it
for the instanced materials' diffuse textures, logs `alpha cut N%` per texture
and `N with an alpha cut-out`, and a tree/prop material is alpha-tested when its
shader name says so **or** when its texture is more than 2 % cut-out.

Cost: one level-0 scan per instanced diffuse texture (45 of them), a few MB of
PPU reads at load; the number is logged so a wrong decision is visible without a
screenshot.

Replaced by: the engine's `CBlender` alpha flags (`bALPHATEST`, alpha-ref), which
also tell blending apart from cut-out.

## 16. Cut-out textures clamp the sampler's max LOD

`ps3/demo/main.cpp`: a DXT1 block only carries 1-bit alpha while it stays in the
3-colour + transparent mode; a mip level that recompresses it as 4-colour is
opaque, and a leaf card then goes solid at distance. For each of the 9 textures
measured as cut-outs (entry 15), the upload walks the mip chain with
`ps3tex::alpha_coverage()` and records the last level that still keeps the
cut-out; `bind_texture()` sets the sampler's max LOD to it.

Cost: if the cut-out dies by mip 1 the clamp would be level 0, i.e. no filtering
at all (shimmer), so that case is only logged and the sampler is left alone.
Regenerating alpha-preserving mips is the real fix and is not done.

Replaced by: the engine's texture pipeline, which builds mips with the alpha
mode the material asks for.

## 17. The culling probe - closed and deleted

`ps3/demo/main.cpp` used to have a four-phase probe (frozen camera, frozen
stride, only the cull state changing) behind `kCullProbeStart`; it was already
off (0) since step 38 answered the question: the winding is CCW-front,
`GCM_CULL_BACK` + `GCM_FRONTFACE_CCW` removes one pixel, and the draw time is
identical in every phase, so culling buys nothing here. The probe code, its
stride/cull/front-face globals and its dead readback call were deleted on
2026-12-23 (STATUS step 58); culling stays off and the front face stays CCW.

Replaced by: nothing - it is a measurement, and the measurement is done.

## 18. Tree lighting: the engine formula, one fixed weather preset

`ps3/demo/shaders/tree.{vcg,fcg}` + `ps3/demo/main.cpp`: the tree pass now uses
the R1 flora lighting formula from STATUS step 36 (`tree_wave.vs` + `vert.ps`),
not the raw diffuse. Each tree instance gets `c_scale` / `c_bias` / `c_sun` built
on the PPU from its `OGF_TREEDEF2` `_5color` blocks exactly as
`FTreeVisual::Load`/`Render` do (halve both blocks, multiply by
`ps_r__Tree_SBC = 1.5`, add `env.ambient` to the R1 bias), and the vertex program
computes

    L_base   = the packed normal's alpha
    L_unpack = c_scale * L_base + c_bias
    L_hemi   = L_hemi_color * L_unpack.w        (R1's v_hemi_wrap is flat)
    L_sun    = L_sun_color * (.25 + .75*dot(N, -L_sun_dir_w))
                          * (L_base*c_sun.x + c_sun.y)
    L_final  = L_unpack.rgb + L_hemi + L_sun + L_ambient

The fragment program is `vert.ps`: `tex2D * COLOR0 * 2`, alpha passed through
for the existing cut-out test. The model's vertices are repacked once into a
dedicated tree buffer (279,266 vertices in 176 models; 36 bytes / 10.05 MB /
9.59 MiB when this step landed, 40 bytes / 11.17 MB / 10.65 MiB after the wind
fraction was added in entry 21) instead of sharing the level's 28-byte vertices,
which carry no normal.

The environment is **one documented preset**: `[default_weather_09]` (09:00) of
the SDK's `weathers/weather_default.ltx`, because l01_escape names the `default`
weather set but the demo has no clock. Ambient, hemi, sun and sun_dir are the
literal ltx values; the direction vector is built with the engine's
`sun_dir.setHP(altitude, heading)` rule.

One measured deviation from the step-37 handoff: it said to re-rebase the tree
indices by `+model_base`. That cannot work with u16 in one 279k-vertex buffer -
162 of the 176 models start past 65,535 (max base 276,970, measured on
l01_escape). The source indices are already `v_base`-relative, so they stay
model-relative and `model_base` goes into the vertex attribute offset instead,
exactly as `v_base` did in the shared buffer. The index buffer stays 1,067 KiB of
u16 instead of 2,134 KiB of u32.

Cost: the lighting is correct for one moment of one weather set, not the game's
time-of-day/weather interpolation; fog is entry 19, the wind is entry 21, and it
has no per-visual sun shadowing (the engine's tree shaders have all three). The
before/after on the real tree data, host-only: raw diffuse is a flat factor 1.0;
the formula with this preset gives mean factors 0.862 / 0.780 / 0.801 (RGB),
82.6 % of vertices darker, 17.4 % brighter, no negative components.

Replaced by: `CEnvironment::CurrentEnv` per frame (ambient/hemi/sun/sun_dir and
the weather blend). Fog is entry 19; wind is entry 21.

## 19. Weather fog over the level and the trees, at the demo's view distance

`ps3/demo/shaders/demo.{vcg,fcg}` + `tree.{vcg,fcg}` + `ps3/demo/main.cpp`: both
vertex programs compute the per-vertex fog factor from the world position and a
per-frame `fog_plane`, and both fragment programs lerp the result toward
`fog_color` after the alpha test. This is the R1 fixed-function fog the engine
uses: `o.fog = calc_fogging(w_pos) = dot(w_pos, fog_plane)`, with the colour
multiplied by `ps_r1_fog_luminance = 1.1` as the DX9 fog stage does.

Constants from the same `[default_weather_09]` as the tree lighting:
`fog_color = 0.478, 0.506, 0.545`, `fog_density = 0.9`, `fog_distance = 350`.
The engine turns those into `fog_near = (1-density)*0.85*distance` and
`fog_far = 0.99*distance` (`Environment_misc.cpp:509-510`).

The weather `fog_color` is a **sky/horizon** colour. The demo has no skybox, so
against its dark clear colour (`0x101820`) the pure weather colour read as a
bright cyan band (STATUS step 42). The demo therefore mixes the weather colour
50/50 with the clear colour - the only sky it has - and then applies R1's
`ps_r1_fog_luminance = 1.1`:

    weather (0.478, 0.506, 0.545) + clear (0.063, 0.094, 0.125)
      -> 50/50 (0.270, 0.300, 0.335)
      -> luminance 0.295 * 1.1 = (0.325, 0.325, 0.325)

That is a neutral dark grey that fades into the background instead of glowing.
The density and distance are still the engine's; only the colour is a demo
blend.

The one deliberate number is the distance. The weather's 350 m is the game's
playable view distance; the demo orbit is 1.19 km from the centre and the level
is 2.42 km across. A host probe over all 7,782 drawable visuals and tree
instances, triangle-weighted over 32 orbit angles, gives:

| fog distance | mean fog factor | fully fogged |
|---|---|---|
| weather 350 m | 0.1 % | 99.7 % |
| 1 x extent (2.42 km) | 54.8 % | 0.0 % |
| 2 x extent (4.83 km) | 82.1 % | 0.0 % |

2 x extent was the original scale: the near half stayed clear and the far edge
reached ~47 % fog. PS3-DEMO 74 (entry 29) pulled the distance in to **0.7 x
extent** (1.69 km, near 144 m, far 1.68 km) and culls geometry wholly beyond
the fog far plane. The distance is a demo scale of the engine's density/range;
the colour is the demo blend above. The clear colour itself is still unchanged,
so fog remains the only variable in this step.

The bring-up marker's fog skip (the old `flatColour.a` branchless lerp) went
with the marker in STATUS step 58; the fragment shader now has one plain fog
lerp.

Cost: the fog is linear in view depth (the engine derives its plane from
`mFullTransform`; the demo uses the same factor directly, which differs only by
the projection's near offset, ~2.5 m at N = 5). It is one fixed range and a
demo-blended colour - no indoor/outdoor switch, no weather blend, no
per-material `bFog` flag, and no skybox for the fog to meet at the horizon.

Replaced by: `calc_fogging`/`fog_plane` from `CEnvironment::CurrentEnv`, the R1
skybox (which justifies the weather's sky-blue colour), and per-material fog
flags from `CBlender`.

## 20. Real alpha blending for the level's transparent materials

`ps3/demo/shaders/demo.fcg` + `ps3/demo/main.cpp`: the level fragment program now
outputs the diffuse alpha (`float4(colour, base.a)`, exactly like R1's `lmap.ps`)
and `material_blend()` classifies the shader names. The modes come from the SDK:

| material | mode | source |
|---|---|---|
| `def_shaders\def_trans`, `def_trans_v` | alpha: SRC_ALPHA / INV_SRC_ALPHA | `shaders.xr` record says "Alpha-Blend"; depth write off |
| `def_shaders\def_refl_trans` | alpha (not in l01_escape) | same family |
| `effects\wallmarkblend` | alpha: SRC_ALPHA / INV_SRC_ALPHA | `effects_wallmarkblend.s`: `blend(srcalpha,invsrcalpha)`, `zb(true,false)` |
| `effects\lightplanes` | add: SRC_ALPHA / ONE | `effects_lightplanes.s`: `blend(srcalpha,one)`, `zb(true,false)`, `fog(false)` |
| `effects\wallmarkmult` | multiply: ZERO / SRC_COLOR (not in l01_escape) | `effects_wallmarkmult.s` |

Everything else stays opaque and keeps its old path. The level's glass is
`def_trans/glas\glas_dirt`, so it follows `def_trans`.

The blended items are collected after the opaque pass **and after the trees**
and drawn with depth test on, depth write off. Their order follows the engine's
`sorting(priority, strict)` flags rather than a flat distance sort (STATUS step
56):

- **strict B2F** (`def_trans`, `def_trans_v`, `def_refl_trans`: compiled
  `shaders.xr` records carry Priority 2, Strict sorting 1) go to
  `R_dsgraph::mapSorted` and are drawn back-to-front by squared distance to the
  visual center, after the non-strict group;
- **non-strict** (`effects\wallmarkblend`, `effects\lightplanes`,
  `effects\wallmarkmult`: the r1 `.s` scripts have `sorting(2, false)`) stay in
  priority group 1 and are drawn first, front-to-back by SSA
  (`radius / distSQ`). The demo sorts these non-strict items globally by SSA;
  the engine additionally groups them by pass, which is close for this level's
  wallmark/glow cards.

An MT0 merged draw is split into its per-visual ranges for this pass; MT2 uses
its selected LOD window. The level fragment program applies fog to them as
usual, except `effects\lightplanes`: the transparent pass switches its fog
plane to `(0,0,0,1)` (vertex fog factor 1) for those glow cards, which honors
the SDK's `fog(false)` (STATUS step 55).

Measured on l01_escape at full detail: **163 alpha items / 30,776 triangles**
and **5 add items / 857 triangles**; no multiply and no `wallmarkset` material
is present. (The host probe used MT2's coarsest window and reported
24,137 / 384; the load log uses the whole ranges.) The net cost is +71 draws
(1,166 -> 1,210-1,237) and +0.12-0.19 ms of draw loop (3.92 -> 4.04-4.11 ms),
still inside 16.7 ms.

Cost: each blended MT0 range is its own draw instead of a coalesced run; the
strict/non-strict split and distances are reproduced, but non-strict items are
not grouped by engine `SPass`; the per-material fog flag is only the
`effects\lightplanes` case (the rest keep fog); there is no refraction/
distortion pass, although l01_escape has no distortion materials to exercise
one (all 396 level shader entries checked on the host, STATUS step 57; its only
glass is `def_trans/glas\glas_dirt`, strict alpha). There is no per-material
depth-write/blend flag from a shader library. `wallmarkset`/`wallmarkmult` are
not exercised by this level.

Replaced by: `CBlender`/shader state from `xrRender` (per-material blend,
depth-write, alpha-ref and fog flags) and the engine's R_dsgraph transparent
sorting.

## 21. Flora wind: parsed and measured, displacement deferred

`ps3/geom/vertex_repack.h` carries the engine's per-vertex wind fraction
(`TEXCOORD0.z`, the third short of the SHORT4; the fourth is 0) in a 40-byte
`TreeVertex` (position, UV, normal, `L_base`, frac). The R1 `tree_wave.vs`
formula was implemented and run on hardware, then deferred because it costs the
frame more than the motion it produces at this orbit:

    dp     = calc_cyclic(wave.w + dot(world, wave.xyz))
    H      = world.y - model translation y
    frac   = vertexFrac * consts.x
    shift  = wind.xz * H * dp * frac
    world += (shift.x, 0, shift.y)

The data gap was measured on the host over all 176 models / 279,266 vertices:
TEXCOORD0 is SHORT4 at offset 24 on every model, z is 5..3398 with 2,896
distinct values and varies in all 176 models; it correlates with local height in
171/176 (mean Pearson r 0.91), so it is the rigidity/fraction channel, not the UV
fraction byte. The engine does not clamp it and l01_escape goes above 1.0
(max 1.66), so a future shader must not clamp either.

`weather_default_09` has no tree keys, so the defaults apply:
`m_fTreeAmplitude .005`, `m_fTreeSpeed 1`, `m_fTreeRotation 10`,
`m_fTreeWave (.1,.01,.11)`, `FTreeVisual_quant = 2048`. The measured worst
displacement over all 4,510 instances is **0.425 m** (H up to 84.9 m, frac 1.66),
but at the 0.45 x orbit the kept trees are 577-905 m away and the largest shift
is **0.334 px** at 720p/60-degree FOV (0 of 5,368 kept instances reach 1 px).

The one-variable hardware A/B (STATUS steps 47/48) is why it is deferred. Same
scene and draw/triangle counts, same 40-byte buffer candidate:

| | step 45 (no wind) | step 46 (wind VP) |
|---|---|---|
| frames / 60 s | 2,939 (49.0 avg) | 2,129 (35.5 avg) |
| best reports | **59.9 fps** | none; best 45.2 |
| flip | **12.7-17.6 ms** | **19.9-26.5 ms** |
| draw loop | 3.98-4.10 ms | 3.88-4.02 ms |

The CPU draw loop improved, the GPU/flip side regressed, and the only new
per-vertex work was the wind path. Paying that for 0.334 px is not defensible.

Current state (step 48): the demo uses the step-45 tree vertex program (`mvp` +
`model`, four attributes) again, with the 40-byte buffer so the parsed fraction
is still uploaded but **unused**. Memory is 279,266 x 40 B = **11.17 MB /
10.65 MiB** (was 10.05 MB / 9.59 MiB with 36 bytes). The package should be back
to the step-45 fps/flip with a 10,908 KiB tree buffer and no `frac` attribute in
the log. The displacement code and the measured formula stay in STATUS step 46
for a future camera step.

Replaced by: `FTreeVisual_setup::calculate()` and the current
`CEnvDescriptor`/`Environment()` tree keys once `xrRender` and the game clock are
ported; the displacement then comes back when the camera is close enough to see
it (or the engine's own LOD/GPU budget allows it).

## 22. One R1 sky cube, pinned to `default_weather_09`

`weather_default_09` names `sky\sky_19_cube` (512x512 DXT1, six faces, no mips,
768 KiB; `sky_rotation = 0`). The demo uploads it as an RSX linear cubemap and
draws it first, as one full-screen triangle whose vertex program reconstructs
the world ray from the camera basis and the projection's 60-degree vertical FOV.
The fragment program is the R1 `sky2` rule for one cube, with the engine's
half-box sky projection:

    sky = sky_color * texCUBE(s_sky0, skyDirection) * 2

The file's `sky_color` is `1,1,1`, but `weather_default.ltx` is ShoC-style and
`CEnvDescriptor::load()` halves it (`Environment_misc.cpp:297-299`), so the
engine shader sees `0.5,0.5,0.5`; the `*2` then cancels and the sky is exactly
one cube texture. `skyDirection` is **not** the raw world ray: OpenXRay's sky
box (`dxEnvironmentRender.cpp`, `hbox_verts`) is a half box with side-wall
geometry y `-0.01..+1` carrying cube UV y `-1..+1` and the lower wall y
`-1..-0.01` carrying UV y `-1.01..-1` (upstream commits `b166e1714` "Sky box
stretch fix" and `ad6544bca`). The fragment shader intersects the world ray
with that unit half box and applies the same piecewise-linear UV remap, because
a plain cube lookup stretches the sky vertically by about 2x. Depth test/write
are off and the sky is not fogged; the level then draws over it. Because a sky
now exists, the step-42 fog workaround (weather colour mixed 50/50 with the
dark clear colour and reduced to grey) is gone: the level and trees use the
weather's real `fog_color * 1.1` again.

Cost: 768 KiB of RSX memory, one draw and one triangle more than step 49, and
one cube sample plus the half-box remap per pixel not covered by the level
(the fragment shader grew from 7 to 23 instructions, 112 to 368 bytes of
microcode). The cube is an identity upload of the DDS faces
(`+X,-X,+Y,-Y,+Z,-Z`), now confirmed by the hardware corner/region matches.

Faked: one cube and one fixed preset (no second sky texture, no cloud layer,
no sun/flare, no sky rotation, no HDR/tonemap). The level still uses the demo's
`0.7 x extent` fog distance rather than the preset's 350 m (DEMO.md 19/29).

Replaced by: `dxEnvironmentRender::RenderSky()` / `CBlender_skybox`, the
per-time `CEnvDescriptor` pair with its blend weight, the clouds pass and the
engine's own fog/tonemap once `xrRender` is ported.

## 23. Per-draw bounding-sphere view-frustum culling

`ps3/demo/main.cpp`, `draw_frame()`: the view-projection's six clip planes are
extracted once per frame with the shared
`ps3geom::frustum_from_view_projection()` and every MT0 merged range, MT2
visual, tree instance and transparent item is tested with
`ps3geom::frustum_sphere_outside()` after the engine's SSA rule. The pad camera
added in step 59 can zoom to `0.08 x extent`, inside the level, where the
step 23-24 measurement ("the whole level fits inside the frustum") no longer
holds. The clip-plane and sphere math lives in `ps3/geom/level_format.{h,cpp}`,
is unit-checked by `tools/geom-selftest.cpp` and is used by
`tools/level-verify.cpp` for the host close-zoom budget model.

Cost: one bounding-sphere-vs-six-planes test per surviving visual/range/
instance (no new uploads or memory). A frustum-culled MT0 range breaks its
opaque run just like an SSA-discarded one, so the coalesced MT0 draw count can
rise slightly while total draws fall. The host model at close zoom
(`0.08 x extent`, azimuth -18.5, height 0.38) predicts 4,670 -> 2,469 draws
and 2.185 M -> 1.157 M triangles; at the default 0.45 orbit it is
1,068 -> 1,053 draws and 656 k -> 639 k triangles, and at 1.10 x it culls
nothing (matching the step-24 result). A bbox test was measured to save at
most a handful of visuals over the sphere test at this zoom, so the sphere is
used everywhere. On hardware the close-zoom view dropped from ~4.7 k draws /
2.19 M triangles at 13-20 fps to ~1.5-3.4 k draws / 0.78-1.67 M triangles at
23-30 fps with 2.3-4.6 k visuals culled by the frustum per frame; screenshots
show no missing geometry and the user reports the framerate feels solid.

Replaced by: the engine's `CLevel` sector/portal traversal and `R_dsgraph`
view culling (`CFrustum`) once `xrEngine`/`xrRender` are ported.

## 24. Diffuse detail from textures.ltx (MT0/MT2 only, demo fade range)

`ps3/demo/shaders/demo.{vcg,fcg}` + `ps3/demo/main.cpp`: the level pass does
the R1 `lmap_dt` detail step. The material association is read at load from
`$game_textures$/textures.ltx` `[association]` through the shared
`ps3geom::parse_detail_associations()` parser (step 65; the same data as the
SDK `.thm` files):

    dt_params = (scale, scale, scale, 1 / r__dtex_range), r__dtex_range = 50
    d      = distance(world, eye) * dt_params.w
    dtl    = min(d * d, 1)
    dt_mul = 1 - dtl
    dt_add = 0.5 * dtl
    detail = tex2D(s_detail, tc * dt_params.xy) * dt_mul + dt_add
    final  = (light * base * 2) * detail * 2

The vertex program computes `dt_mul`/`dt_add` per vertex from the world
position and `eye_position`, like `lmap_dt.vs`; the fragment program samples
`detailMap` (texture unit 3) and multiplies by `detail * 2`. Materials without
detail receive `dt_mul = 0, dt_add = 0.5`, so `detail * 2 = 1` (the `lmap.ps`
result) and the shader skips the detail fetch.

On `l01_escape` 254 of the 396 level shader entries have a diffuse association
in `textures.ltx` (494 of 751 frame draws); the MT0/MT2 pass uploads 27 detail
maps (22.16 MiB RSX linear layout, scales 1-144; 26 maps are the level's own
and `trees_det1` comes from a prop texture association). The tree pass uses
its own shader pair and does not sample detail yet, so the remaining tree
association (`trees_det2`) stays unloaded. The maps
are loaded through `$game_textures$` like the sky cube and kept outside
`g_textures` so the level texture budget line stays comparable. `Draw` and
`TransparentItem` carry a `detail_texture` index and `detail_scale`; the draw
loop switches both the unit-3 map and the vertex-program `detail_params` when
the material changes. A missing map or `textures.ltx` falls back to the
neutral grey page and the built-in `terrain\terrain_escape` association
(`detail\detail_grnd_grass`, scale 144), which makes the detail factor 1.

The detail fade range is **demo-scaled**: the engine's `r__dtex_range` is 50 m
for a player-height eye, but the orbit camera's closest eye is ~10-35 m above
the terrain and visible ground is mostly 60-1000 m away (host probe: at close
zoom only 10-104 of 20-28 k visible terrain vertices are within 50 m). The
demo uses `0.2 x the level extent` (~484 m for `l01_escape`), like the fog
distance in entry 19; the default 0.45 orbit's nearest terrain is ~863 m, so
it stays neutral there. This is a demo scale of the engine formula.

Cost: 22.16 MiB RSX memory for the 27 MT0/MT2 detail maps (net +18.2 MiB over
the old single terrain map; entry 25 adds the last tree map for a 22.66 MiB
total), one extra sampler unit, two vertex interpolants (`TEXCOORD3` UV and
`TEXCOORD4` fade), shader blob growth (vpo 448 -> 736 B, fpo 640 -> 848 B) and
extra detail-map binds when the material changes. Hardware run (snapshot
17:27:37) loaded 27/27 maps with 0 missing and no OOM, marked 494 of 751 draws
with detail, and ran clean at close zoom: 17.7-33.9 fps (avg 29.1), 668-748
texture binds per frame, screenshots intact. A clean 60 s untouched default
orbit run (snapshot 17:32:06) completed 2,156 frames (35.9 avg), 1,084-1,414
draws / 0.65-0.98 M triangles, 624-660 texture binds (376-418 with terrain
detail only), draw loop 4.68-5.15 ms (3.42-4.17 ms before), exit 0. The FPS
reports remained in the pre-existing flip/vsync pattern (19.5-51.9 fps,
flip 13.34-28.39 ms); the CPU draw loop stayed well inside 16.7 ms.

Replaced by: the engine's `.thm`/`texture_detail` association table,
`CBlender_Compile`'s `bDetail` path and the full R1 shader set once
`xrRender` is ported.


## 25. Tree bark detail (R1 tree_wave_dt + vert_dt)

`ps3/demo/shaders/tree.{vcg,fcg}` + `ps3/demo/main.cpp`: the instanced tree
pass now applies the R1 detail step (`r1/tree_wave_dt.vs` + `r1/vert_dt.ps`)
for the bark materials that `textures.ltx` associates with
`trees\trees_det1` / `trees\trees_det2` (scale 2.0; 6 bark textures, all on
the level's `flora\trunk_wave` entries; the leaf textures have no diffuse
detail association).

    dt_distance = length(world - eye_position) * detail_params.w
    dtl = min(dt_distance^2, 1)
    dt_mul = (1 - dtl) * enable; dt_add = 0.5 * (1 + enable * (dtl - 1))
    detailCoord = baseUV * detail_params.xy
    final.rgb = (base.rgb * COLOR0.rgb * 2) * (tex2D(detailMap, detailCoord) * dt_mul + dt_add) * 2

The world position comes from the tree model matrix (wind displacement is
still deferred), and the same per-frame `eye_position` and per-draw
`detail_params` uniforms / demo fade range (0.2 x extent) are used. The tree
fragment program has its own `detailMap` sampler: the compiler assigns it a
separate unit (logged; distinct from the level pass's unit 3), bound alongside
the tree diffuse texture and reset before the transparent level pass. Tree
history: the 40-byte vertex layout, bark lighting constants and alpha test are
unchanged; no new vertex data is needed because the detail UV is derived from
the existing diffuse UV.

Cost: the detail map set grows from 27 to **28 maps** (`trees_det2` is 0.5 MiB
RSX; total 22.66 MiB / 23,201 KiB), tree shader blobs grow from vpo 1,184 B /
fpo 528 B to **vpo 1,552 B / fpo 720 B**, and the draw loop does one extra
detail-map state/bind when the bark material changes. Non-detail trees and
leaf cards still evaluate to factor 1 and skip the fetch. Default-orbit
hardware run (snapshot 17:43:11): 28/28 maps uploaded (23,200 KiB RSX), 2,416
of 4,510 tree instances detailed; 1,892 frames / 60 s, draw loop 4.55-5.04 ms
(unchanged from step 66), flip/vsync FPS pattern, exit 0. Close-up orbit run
(snapshot 17:51:57): 4,363 frames, exit 0, 12.8-29.2 fps (avg 21.8), 683-766
texture binds, close-up tree screenshots intact; the bark detail is active in
the tree pass.

## 26. Static tree bake (16 MiB budget) with per-instance culling and run coalescing

`ps3/demo/main.cpp`, `ps3/demo/shaders/tree_baked.vcg`: tree instances were
one draw each (up to ~2,000 visible at close zoom). With a **16 MiB** RSX
vertex budget (chosen over 32 MiB to keep ~55 MiB RSX headroom), the models
with the best draw-savings-per-byte are baked at load into world-space
vertices carrying precomputed R1 flora lighting:

    BakedTreeVertex: position float3 (12) + diffuse UV float2 (8)
                   + prelit colour float3 (12) = 32 bytes

The normal/hemi per-vertex data and the per-instance `OGF_TREEDEF2` matrix
and `c_scale`/`c_bias`/`c_sun` are consumed on the PPU with the same
`tree_wave.vs` formula; the baked vertex program `tree_baked.vcg` only applies
the view-projection, fog and the same bark detail fade as `tree.vcg`, and
outputs the same varyings so the existing `tree.fcg` (alpha test, bark
detail, fog, `base * color * 2`) is reused unchanged.

Instances of a model are Morton-ordered in XZ and packed into chunks of at
most 65,535 vertices (u16 local indices). The draw loop still runs the same
per-instance SSA and sphere-frustum culling (so visible triangle counts are
unchanged) and issues one indexed draw per maximal contiguous run of visible
instances in a chunk; material texture/detail/alpha state is bound once per
selected model group. Unbaked instances keep the old per-instance path.

Host prediction (step 68, Morton order): default-orbit tree draws 488 -> 399,
close zoom ~2,000 -> 643-940 tree draws at the 16 MiB budget, with tree
triangle counts unchanged (0.33 M default / 0.56-0.93 M close). The budget
covers vertices; per-instance u16 baked indices add a few MiB (the 16 MiB
selection: 79 groups / 3,022 instances / 16,348 KiB vertices + 2,086 KiB
indices = ~18 MiB total, leaving ~53 MiB RSX free). Shader blobs: new
`tree_baked_vpo` 752 B, `demo_shaders.c` regenerated; existing demo/tree/sky
blobs unchanged. Default-orbit hardware run (snapshot 18:29:51): 79 groups /
3,022 baked + 1,488 unbaked instances, 1,923 frames / 60 s, draw loop
4.21-4.69 ms (4.55-5.04 ms before), 634-663 binds, unchanged vblank/flip
pattern, exit 0, screenshots intact. Close-up orbit run (snapshot 18:41:50):
2,186 frames, exit 0, 13.6-28.1 fps (avg 21.8), 2,012-2,872 draws, 692-778
binds, **draw loop 4.97-14.44 ms** (down from 12.76-43.04 ms without the
bake), screenshots intact.

Replaced by: the engine's real instance/batch/LOD renderer once `xrRender` is
ported; the static bake is a `ps3-demo` shortcut for the small MT7/MT11
models (176 models, 4,510 instances).

## 27. Toggleable free/player camera (no collision)

`ps3/demo/main.cpp`: `CameraMode`, `FreeCamera` and `update_camera()` add a
second pad-driven camera mode. The default orbit, its input map, the 60 s
auto-exit, the debug screenshot triggers, `Cross` reset in orbit and `Start`
exit are unchanged. `Triangle` toggles between the orbit camera and a
near-ground free/player camera:

| input | free/player action |
|---|---|
| left stick / D-pad | move forward/back/strafe (horizontal, yaw-relative) |
| right stick | look yaw/pitch (stick right turns right in the left-handed world; pitch clamped to +/-85 deg; PS3-DEMO 75) |
| R1 / L1 | ascend / descend |
| R2 / L2 | fast (x8) / slow (x0.25) movement |
| Cross | reset to spawn position/yaw/pitch |
| Triangle | return to the orbit camera |
| Start | exit |

The spawn is a host-measured `l01_escape` terrain vertex near the level centre
(`-55.8 -3.2 88.9`, eye 1.7 m above it, facing +X toward the centre, yaw
-90 deg). Free movement is clamped to the drawable level bbox plus a 5 % XZ
margin and the `bbox_min.y + 0.5` floor (`bbox_max.y + 0.5 x extent` ceiling).
The mode, spawn, and 1 Hz free-camera state (position, yaw, pitch, inputs,
fast/slow) are logged; the first manual input in either mode marks the run
interactive and disables the 60 s auto-exit.

Cost: no collision, gravity, terrain-height query or eye-height sample - the
camera can pass through props/trees/terrain and the spawn is a fixed coordinate
for `l01_escape`. The free pass still uses the existing level/tree draw paths
with the same SSA, cap and frustum culling. It uses no new RSX memory (only
camera state on the PPU). The pad edge mask uses its own unique button bits
(`PadButtonBit`, step 70a): PSL1GHT's `PAD_CTRL_*` values are per-byte masks, so
`PAD_CTRL_START` and `PAD_CTRL_R1` (and the other digital1/digital2 pairs)
cannot be ORed into one mask.

Replaced by: the ported engine player/camera controller, input bindings,
terrain/actor eye height and collision (`CLevel`/`CCameraManager`) once those
subsystems are ported.

## 28. Demo audio, camera handedness and model/world UV corrections

- **Audio (`xrSound` in the demo)**: `ps3_demo` links the real `xrSound`
  backend and pumps it from the render loop. `level.snd_static` positional
  sounds start looped (ActiveTime evaluated at the weather preset's 09:00;
  pause/play windows are ignored and logged). Weather `env_ambient` channels
  are loaded from `config\system.ltx` (fallback `[sounds_random]` if present)
  and played around the camera with the engine's min/max distance and
  `sound_period`/`period0..3` schedule; level music tracks and ambient particle
  effects are not ported. The backend has a dedicated libaudio feeder thread
  with a 128-block RAM mix queue, and parses the game's binary little-endian
  Ogg comment metadata for per-sound distance/volume.
- **Camera handedness**: X-Ray's world is DirectX left-handed. `mat4_look_at`,
  `camera_basis` and free-camera strafe use `right = cross(up, forward)` and
  the matching up/strafe basis; previously the opposite cross product mirrored
  the whole level left/right.
- **UV rules**: world-space `r1v_lmap`/`r1v_vert` vertices decode tangent and
  binormal D3DCOLOR alpha as a normalized `0..1` fraction
  (`(tc + alpha/255) * 32/32768`); instanced model vertices
  (`mu_model_vert`, TEXCOORD0 SHORT4) use `misc.xy / 2048` with no
  tangent/binormal alpha fraction, matching the engine's `tree.vs` consts.

Cost: positional static sounds only exist at their level spots; weather
ambient channels are the only always-around-the-player audio. Feeder ring
underruns were observed in long runs (1022 and 2416 blocks). The PS3 `xrSound`
backend now raises the RAM mix queue from 64 to 128 blocks (256 KiB, 682.7 ms)
and keeps only a one-block (100 ms) Ogg prefill lookahead, decoding on demand
in `obtain_block()`; the per-sound demo balance scales are in entry 29.
Hardware run (2026-12-30, 19,397 frames) confirmed `max queue 128` and
`ring underruns 282`, down from 2416.

Replaced by: the engine's sound scene/level sound manager and music/ambient
systems once `xrGame`/`xrEngine` are ported.


## 29. Closer fog/draw distance, fully-fogged culling and audio balance

`ps3/demo/main.cpp`: after the 2026-12-30 hardware run (weather ambient loaded
30/30 sounds, no Ogg-comment warnings, visuals confirmed, feeder stats
`ring underruns 2416`), three demo tuning changes were made:

- **Closer fog/draw distance**: `kFogDistanceScale` is `0.7` instead of `2.0`
  (extent 2,417 m -> demo distance 1,692 m, near 144 m, far 1,675 m). Anything
  whose bounding sphere is wholly at or beyond `fog_far` in view depth is now
  skipped in the opaque MT0/MT2 passes, instanced and baked trees, and the
  transparent pass (except `fog(false)` lightplanes). The fog shader outputs
  pure `fog_color` at factor 0, so the cut cannot pop. A host probe at the
  default 0.45 x orbit/azimuth 0 predicts 215 of 3,272 MT0/MT2 visuals and
  32,970 of 1,340,015 triangles (2.5 %) culled; the frame log gains a
  `N past fog` counter. This is a demo-scale distance, not the engine's 350 m
  weather range; the cull is the demo's replacement for portal/occlusion
  culling.
- **Weather ambient volume**: every ambient play is scaled by
  `kAmbientVolumeScale = 0.6` (-4.4 dB) after `play_at_pos`, because ambient
  was a little loud on hardware. The log prints `vol 0.60` on ambient play.
- **Static flies balance**: any `level.snd_static` sound whose name contains
  `flies` is scaled by `kStaticFliesVolumeScale = 0.5` (`nature\new_flies1`
  drops from 0.30 to 0.15), because the safehouse flies sit close to the
  listener while the radio/`magnitofon_2` is ~13 m away. All other static
  volumes/frequencies and the little-endian Ogg comment `minDist`/`maxDist`/
  `baseVolume` stay unchanged.

Hardware run (2026-12-30, 19,397 frames, exit 0): user liked the quieter
ambient (logged `vol 0.60`) and flies (`vol 0.15`), and saw no popping from
the 0.7 x extent fog/culler (`past fog` counter was 0-183 per report); the
volume values are a personal preference, so runtime per-category volume
controls are parked in `IDEAS.md`. The same run reported `max queue 128` and
`ring underruns 282` (down from 2416).

Cost: a foggier level view, and a name-based volume exception for the flies
loop. Replaced by: the engine's real weather-range/fog plane, music/ambient
volume settings and level-sound manager once `xrEngine`/`xrGame` are ported.
