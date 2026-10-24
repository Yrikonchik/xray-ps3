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

## 1. No culling

`ps3/demo/main.cpp`, `draw_frame()`: `rsxSetCullFaceEnable(GCM_FALSE)`.

The winding of the level's triangles has not been established on hardware yet.
Culling the wrong way would make the entire level invisible, and a blank screen
costs a console round trip to diagnose. Both faces are rasterised instead.

Cost: up to 2x the rasterisation work, plus a wrong-facing surface can hide the
correct one. Measured effect: fps in the demo log.

Replaced by: enable `GCM_FRONT_FACE_CCW` (or `CW`) once the winding is known
from a screenshot, and re-measure.

## 2. The level's diffuse texture and nothing else

`ps3/demo/main.cpp`, `draw_frame()` and `ps3/demo/shaders/demo.fcg`: each draw
samples the diffuse texture its shader entry names (`shader/texture_list`, first
name, `lmap#` entries are the lightmaps and are not bound) and multiplies it by
a white tint. No lighting, no lightmaps, no sun, no shadowing, no fog, no
alpha blending, and no shader of the game's own: one fragment program for the
whole level.

Cost: the level looks flat and evenly lit, and anything the game draws with
alpha (glass, foliage) is opaque here.

Replaced by: the port's own RSX renderer with the level's real shader set
(needs shader conversion, lightmaps, and the R2 lighting model).

## 2a. Vertex buffers are repacked to position + diffuse UV

`ps3/demo/main.cpp` (upload loop) and `ps3/geom/vertex_repack.h` (shared, on
master): every vertex buffer is converted to 20-byte float vertices (position,
diffuse UV) instead of being uploaded in its native 32-byte form.

This is forced by the toolchain, not chosen: PSL1GHT exposes only
`GCM_VERTEX_DATA_TYPE_F32` and `_U8` (`rsx/gcm_sys.h`, and the same two values
in `NV40TCL_VTXFMT_TYPE_*`), and the level's texcoord is an s16 pair with the UV
fraction hidden in the alpha bytes of the tangent/binormal colours.

Cost: the normal, tangent, binormal, vertex colour and lightmap UV are dropped
(they cannot be bound anyway), so lighting needs a new upload path. The repack
costs one pass over 37 MB and *saves* 14 MB of RSX memory (23.3 MB instead of
37.3 MB for l01_escape).

Replaced by: binding the native declaration once the port has its own RSX layer
(the hardware supports it; only the PSL1GHT header does not name the types).

## 2b. Level 0 of every texture, no mip chains

`ps3/demo/main.cpp`, `upload_textures()`: only the top mip of each texture is
uploaded (`gcmTexture.mipmap = 1`, which is what every PSL1GHT sample uses for a
single-level texture - `gcm_sys.h` calls the field a boolean but librsx writes it
into `NV40TCL_TEX_FORMAT_MIPMAP_COUNT`), and only the 255 base textures -
the level's 26 MiB of lightmaps are not uploaded because nothing binds them
yet. That is ~18 MiB instead of the 55 MiB of the full set with mip chains.

Cost: visible aliasing on distant surfaces, and textures shimmer while the
camera moves.

Replaced by: uploading the full chain (`mipmap` = the level count, min filter
`..._MIPMAP_LINEAR`) once the level-0 path is confirmed.

## 3. Only `l01_escape`, only MT0/MT2

`ps3/demo/main.cpp`, `kLevelDirName` and `kDrawableTypes`.

The level name is hardcoded to the first level of the game, and only the two
visual types whose vertices are baked world space are drawn. MT7/MT11 (trees,
model space + per-instance transforms) and MT1/MT6 (nodes) are skipped.

Cost: the demo is missing every tree in the level, which is most of the visual
density of the Cordon.

Replaced by: per-instance transforms from `OGF_TREEDEF2` for trees, then the
sector/portal traversal (`level`'s `fsL_SECTORS` roots) instead of a flat list
of every visual.

## 4. Everything is drawn every frame, no culling or sorting

`ps3/demo/main.cpp`, the draw loop: all 3,272 MT0/MT2 visuals are submitted
every frame, in file order, with no frustum or portal culling and no
front-to-back sort.

Cost: 3,272 draw calls and 4.02 M indices per frame. This is the first
performance number the demo exists to measure.

Replaced by: sector/portal traversal and frustum culling (the engine's own
`CLevel` logic once `xrEngine` is ported), and a merged index buffer per
vertex buffer if draw-call overhead dominates.

## 5. Fixed camera orbit

`ps3/demo/main.cpp`, `main()`: the camera orbits the level's bounding box on a
fixed path for 60 s and the program exits by itself.

There is no input, no player, no collision, no level start point.

Cost: it is a fixed shot, not a game.

Replaced by: the player camera through the ported input and `CLevel` code.

## 6. Shader blobs are precompiled and committed

`ps3/demo/shaders/demo_shaders.c` is generated by `tools/ps3-shaders.sh` from
`demo.vcg` / `demo.fcg` with `cgcomp` + raw2h, and committed.

`cgcomp` needs NVIDIA's Cg toolkit, which ps3dev does not ship (see
`docs/ps3/STATUS.md`). Building the demo must not depend on a file from the
user's Steam install, so the compiled microcode (704 bytes for the pair) is in the tree and
the build needs no Cg at all.

Cost: the blobs must be regenerated by hand when a shader changes, and a stale
blob is not detected by the build. The pair now carries a `sampler2D`
(`diffuseMap`), whose *attrib* index is the texture unit the demo binds to
(`rsxLoadTexture`), the same shape as PSL1GHT's `rsxtest`.

Replaced by: a build-time shader step once the port has a shader pipeline of
its own (the Cg toolkit question has to be answered for the real renderer
anyway).

## 7. A magenta bring-up triangle in clip space

`ps3/demo/main.cpp`, `init_marker()` and the end of `draw_frame()`: three
vertices are drawn last, with `mvp` set to the identity, so their positions are
already clip coordinates (upper middle of the screen, z = 0.5, in front of the
level). The fragment program is told to saturate its height ramp, so the marker
is pure magenta.

It exists because "nothing on screen" has three very different causes (no draw
path, no level geometry, no camera) and the console is expensive to iterate on.
The marker needs only the vertex program, the viewport and the draw path, so
one screenshot separates them: marker and level = fixed, marker only = the
level data or the camera, nothing at all = the pipeline itself.

Its vertices and indices live in one 4 KiB RSX block (vertices at 0, indices at
byte 128) and `g_marker_ready` guards the draw: if the allocation fails the
level is still drawn, the marker is simply absent.

The block is created at frame 120, not at startup: the marker is an aid, and it
writes into RSX memory, which is the one operation in this program that has
killed the console. By frame 120 the level has been on screen for two seconds
and the frame-30 readback has already been logged, so a fault in the marker can
no longer hide the thing being measured. The three vertices and three indices
are built in main-RAM stack buffers and copied into the block with `std::memcpy`
- the only write class proven on hardware (the 56 MB geometry upload uses it) -
and then read back through the PPU mapping and logged (`block holds <word0>
<word1>, first index N`), so the run itself says whether the bytes landed.

Cost: one extra draw call and 12 constant bytes per frame; it covers a small
part of the screen. Removed once the level is confirmed on hardware.

Replaced by: nothing - it is deleted, not ported.

## 8. One-shot framebuffer readback

`ps3/demo/main.cpp`, `report_framebuffer()`: on frame 30 the program waits for
the RSX to finish the frame, reads the colour buffer back through its PPU
mapping, and logs how many pixels differ from the clear colour plus their
bounding box and a sample value.

This is what turns "the screen was dark" into a number. It reads 3.7 MB of
uncached RSX memory, which costs ~100 ms and stalls one frame.

Cost: one hitch and one log line; nothing per-frame.

Replaced by: nothing - deleted with the rest of the bring-up aids, or kept as
an assertion helper if the port ends up wanting a frame check.

**Status:** verified on hardware (2026-10-23). The level renders at a locked
59.9 fps with the marker visible, and the program exits to the XMB by itself.
The marker's block was allocated at `ca96f7c0` - the address that killed the
console in step 11 - and read back byte-exact, which is why
`docs/ps3/STATUS.md` records the step-11 fault as *unexplained*, not inherited:
two things changed between the failing and the working run (creation frame and
the write method), so neither is proven to be the cause.

## 9. The texture layout check quads

`ps3/demo/main.cpp`, `init_texture_check()` / `report_texture_check()`, drawn
along the top edge: four 16x16 pixel quads, each showing 4x4 texels at 1:1 with
`GCM_TEXTURE_NEAREST`, from textures this program builds itself (64x64, so the
pitch is a multiple of 64):

| quad | texture | upload |
|---|---|---|
| 0 | DXT1, every block the same known pattern | unchanged |
| 1 | the same block | every 32-bit word reversed |
| 2 | A8R8G8B8, four colours in a diagonal pattern | 4-byte swap |
| 3 | the same pixels | unchanged |

On frame 30 all four are read back and compared against the pattern computed on
the PPU, and the log prints all 16 pixels of each quad.

Why it exists: the first textured run (STATUS, milestone 6 step 6) came out as
coloured static, and "what does the RSX expect in texture memory" cannot be
answered from archive bytes when the interpretation of those bytes is the thing
in doubt. Quads 2 and 3 separate the sampler/format/pitch setup from the block
layout: if they match and the DXT ones do not, only the block layout is wrong.

Cost: 4 draw calls, ~18 KiB of RSX memory and four lines of log per frame-30
readback.

Replaced by: nothing - deleted once the layout is recorded in STATUS.md. The
rule the code now implements is "DXT unchanged, colour formats reversed", which
this check is meant to confirm (quad 0 and 2 should match 16 of 16, quad 1 and 3
should not).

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
