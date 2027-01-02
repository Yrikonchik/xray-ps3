# PS3 port — current state

Last updated: 2027-01-02 (milestone 6 / `ps3-demo` finish line complete; next is long-term `master` port work). This is the short session entry point and the only
`docs/ps3` file auto-loaded by agents. The historical step-by-step log is split
by month under [`log/`](log/) and should be searched on demand.

## Branches and layout

- `master` — proper port: shared parsers, platform code and upstream patches
  without demo shortcuts.
- `ps3-demo` — default/demo branch; merges `master` into itself, never the
  reverse. Demo shortcuts are marked `// PS3-DEMO:` and listed in
  [`DEMO.md`](DEMO.md).
- `openxray/` — submodule pinned to the `ps3` branch of the OpenXRay fork; its
  pointer must stay identical on both branches, with changes committed on the
  fork first.
- [`BRANCHES.md`](BRANCHES.md) has the full branch rules; [`IDEAS.md`](IDEAS.md)
  is the optional idea parking lot (not scheduled work).

## Finish line

- **`ps3-demo`** is done when it presents a controllable `l01_escape` on
  retail PS3 hardware: level geometry/textures/lighting, sky, weather/fog,
  transparent materials, trees, pad-controlled orbit and free/player cameras,
  working audio, stable measured frame rate, and documented shortcuts. It is
  not a playable full game; physics, A-Life, scripting, quests and the complete
  `xrEngine` loop are outside this finish line.
- **`master`** is the long-term proper port target: shared code, no demo
  shortcuts, upstream-platform-correct changes.

## Verified state (as of 2026-12-31)

- Milestones 1–5 are closed: `xrCore` builds/links with `ppu-g++`/PSL1GHT,
  boots on retail PS3, RSX init/clear/flip works, `.db` archives/LZO read, and
  `l01_escape` geometry + textures render on the RSX.
- Milestone 6 / the `ps3-demo` finish line is complete and hardware-verified:
  controllable `l01_escape` rendering with textures/lightmaps/terrain detail,
  trees, alpha/transparent pass, sky/weather/fog, orbit and free/player pad
  cameras, positional static + weather ambient PS3 audio, and all shortcuts
  documented in `docs/ps3/DEMO.md`. The latest clean default-OFF package is
  `ps3_demo.gnpdrm.pkg` **1,002,160 B** (EBOOT 986,544 B); a hardware
  default-orbit l01_escape run succeeded (snapshot `20261230-220947`, 2,690
  frames, exit 0, 304 textures / 102,557 KiB, 0 missing/unreadable/too big,
  9 alpha cut-outs, ambient 30/30, feeder `max queue 128, ring underruns 19`).
- `ps3-demo` draws the level with diffuse/lightmap textures, tree lighting and
  detail, fog, alpha blending, the R1 sky cubemap with half-box UV projection,
  and pad-controlled orbit + free/player cameras. `ps3_demo` runs ~60 fps at
  the demo camera in measured runs; see the monthly logs for measurements.
- PS3 audio (milestone 6): Option B `xrSound` backend over libaudio is
  implemented. It uses RAM scratch mixing, a dedicated libaudio feeder thread,
  and little-endian Ogg comment metadata (`minDist`/`maxDist`/`baseVolume`/
  `gameType`/`maxAIDist`). `ps3_sound_test` plays the embedded 1.5 s Ogg tone
  cleanly. `ps3_demo` loads `level.snd_static` positional sounds plus weather
  `env_ambient` channels (30/30 sounds loaded, 30..60 m, 5..10 s periods) and
  pumps listener/update/render from the main loop.
  Hardware run 2026-12-30 (snapshot `20261230-190844`, 23,163 frames, exit 0):
  no `Invalid ogg-comment version` warnings, ambient plays around the camera
  (boar1/bird1/bird2 logged), static flies/fan/radio all work; user confirmed
  ambient is a little loud and flies still a bit loud vs the radio/music, and
  the visuals are good (world-UV `/255` fix verified; only a few non-critical
  z-fighting spots). Feeder stats were `renders 23163, mixed blocks 115947,
  feeder blocks 118274, feeder timeouts 0, max queue 64, ring underruns 2416`
  (up from 1022; user heard no audible gaps). Follow-up build:
  - `xrSound` submodule `f99ecc678`: mix queue 64 -> 128 blocks (682.7 ms,
    256 KiB), PS3 prefill keeps a one-block (100 ms) lookahead and decodes on
    demand in `obtain_block()` (issue #13);
  - `ps3-demo` commit `d31bfd7`: ambient volume x0.6, flies volume x0.5, fog
    distance 2.0 -> 0.7 x extent (1.69 km) with fully-fogged bounding-sphere
    culling and a `past fog` log counter, plus DEMO.md entries 19/28/29.
  Hardware run 2026-12-30 (snapshot `20261230-200025`, 19,397 frames, exit 0)
  verified the follow-up build: ambient plays logged `vol 0.60` and flies
  `vol 0.15` (user liked the balance), the `0.7 x extent` fog logged
  `near 143.8 m, far 1675.3 m` with `past fog` counters of 0-183 per report
  and no popping, and the feeder reported `renders 19397, mixed blocks 93572,
  feeder blocks 93698, feeder timeouts 0, max queue 128, ring underruns 282`
  (down from 2416, 88 % lower; no audible gaps). User noted the volume values
  are a personal preference; runtime per-category volume controls (slider or
  pad combos) are parked in `IDEAS.md` for later.
  Right-stick yaw inversion in the free/player camera (issue #14) is fixed in
  `ps3-demo` commit `6ccda56` and hardware-verified in a later run (snapshot
  `20261230-201615`, remote mtime `20261230180837`, 2,296 frames, exit 0,
  `max queue 128`, `ring underruns 19`; user confirmed stick-left/right now
  turns naturally). That build was **998,512 B** (EBOOT 982,896 B); after the
  later xrEngine/level-override/LZO merge the default package was rebuilt as
  **1,002,160 B** and is on `/dev_hdd0/packages`. User also asked to park runtime fog/draw/culling
  distance controls (performance vs render-distance option) alongside the
  volume controls in `IDEAS.md` for a future pass.
- Demo visual fixes verified on hardware: left-handed X-Ray camera basis (map
  is no longer mirrored), model/tree/prop UVs (`mu_model_vert` `misc.xy / 2048`,
  no T/B alpha), world UVs normalized D3DCOLOR alpha fraction bytes by 255
  (signs, railway road, wagons and wall corners confirmed good).
- Second-scene console check (2026-12-30, snapshot `20261230-214015`): the
  diagnostic `l08_yantar` package (998,448 B, `XRAY_PS3_DEMO_LEVEL=l08_yantar`)
  loaded and rendered the level for **1,743 frames**, exit **0**. The
  uncompressed texture path worked on hardware: `texture 51: A8R8G8B8 128x128,
  8 mips, pitch 512, det\det_gayka.dds` uploaded, and the summary was **278
  uploaded for 394 shader entries, 92,579 KiB, 0 missing, 0 unmapped, 0
  unreadable, 0 too big, 8 alpha cut-out** in 7,311 ms. l08_yantar has no
  `level.snd_static` (logged as not found); weather ambient loaded 30/30 and
  played around the camera; feeder `max queue 128, ring underruns 19`,
  `renders 1743, mix 10031, feeder 9897`, 0 target failures. Fog `0.7 x
  extent` for l08 (near 43.9 m, far 511.8 m) culled 33-367 draws/report.
- Long-term `master` port progress: `xrEngine` now compiles **and links** on
  PS3 (`xrEngine.a` 5,441,184 B + `xrScriptEngine.a` 1,607,152 B, 2026-12-30).
  The SDL2 stub gained the `xrEngine` event/video/input/surface types and
  prototypes (no-op PS3-STUB implementations), `CameraBase.h` avoids GCC 7
  bitfield default initializers, and the bundled LuaJIT/luabind headers are
  exposed. The PS3 Externals block now compiles `xrLuabind` (510,640 B),
  `xrLuaFix` (139,978 B; `lstat` falls back to `stat`) and the ImGui core
  (`xrImGui` 2,886,778 B, OpenGL3 backend skipped), and links
  `Theora::Theora` against the real ps3libraries portlib. LuaJIT has no PPC64
  backend, so `ps3/lua/lua_ps3_stub.c` supplies a small PS3-STUB Lua C API
  (`xrLuaJIT` 55,108 B): state/stack calls are safe, chunk loading fails with
  `LUA_ERRSYNTAX`, and **no Lua script executes yet**. `ps3/platform` now has
  `lstat()`->`stat()`, failing `readlink`/`execvp`/`waitpid` stubs and a
  `sys/stat.h` compat header. Whole-archive link smoke target
  `ps3_engine_link_test` builds/packages and is **hardware-verified**:
  uploaded `ps3_engine_link_test.gnpdrm.pkg` 2,365,488 B to
  `/dev_hdd0/packages`, console run snapshot `20261230-225615` (remote mtime
  `20261230205530`) logged `perlin 1D=-0.1162 2D=0.0882 3D=-0.3012 -> ok`,
  `Engine.OnFrame() ok`, `lua stub -> ok`, `engine link test finished: PASS`.
  Added to PS3 CI target list.
- PS3 SDL2 event queue + pad backend (`ps3/sdl/src/sdl_ps3_events.c`,
  `sdl_ps3_input.c`): fixed-capacity pthread-locked event FIFO with
  `SDL_PeepEvents`/`PushEvent`/`FlushEvent(s)` semantics, `ioPad` scanning for
  seven ports, hotplug `CONTROLLERDEVICEADDED/REMOVED`, PS3 pad to
  `SDL_GameController` axis/button events (Cross->A, Circle->B, Square->X,
  Triangle->Y, sticks/triggers, D-pad/L1/R1/L2/R2/L3/R3/Select/Start),
  controller open/axis/rumble and sensor-mode calls. Pad scanning now uses
  `ioPadGetInfo2().port_status` (bit 0 connected) instead of the older
  `padInfo.status` snapshot that reported a spurious slot at init. Hardware
  snapshot `20261231-011728`: `SDL_NumJoysticks()=7`, all 0..6 reported
  `gamecontroller=0` at init, first pump added only `index=0`,
  `controllers=1`, 521 events (468 axis / 52 button / 1 device), no spurious
  slot 6. Keyboard backend:
  `SDL_Init` calls `ioKbInit(MAX_KB_PORT_NUM)`; connected `ioKb` ports are set
  to raw HID code type + input-char mode, and `SDL_PumpEvents()` diffs the
  `KbData` raw-key snapshot (codes are USB HID == SDL scancodes) plus
  `KbMkey` modifiers into `SDL_KEYDOWN/UP` events and `SDL_GetModState()`.
  Keyboard backend is **hardware-verified** (snapshot `20261231-005223`):
  26 key presses + 26 releases reached xrEngine `CInput` through `ioKb`.
  Mouse backend: `SDL_Init` calls `ioMouseInit(7)`; `SDL_PumpEvents()` reads
  `ioMouseGetDataList` deltas (buttons bits 0..4 left/right/middle/X1/X2,
  relative x/y, tilt/wheel) and pushes SDL mouse motion/button/wheel events,
  maps PS3 buttons to SDL button numbers/masks, and tracks cursor position,
  `SDL_GetMouseState`/`WarpMouse*`/relative mode/show-cursor state. Mouse
  backend is **hardware-verified** (snapshot `20261231-010145`): 99 mouse
  callbacks (press/release of left/right/middle, 6 move deltas, 33 wheel
  events) reached xrEngine `CInput`. Text input: `SDL_StartTextInput`/
  `StopTextInput` state is tracked; newly pressed `ioKb` keys are converted
  with `ioKbCnvRawCode` (layout mapping from `ioKbGetConfiguration`) into
  `SDL_TEXTINPUT` events. Text conversion is **hardware-verified** (snapshot
  `20261231-010821`): 9 `IR_OnTextInput` events `'2','3','5','6','7','8','9',
  ' ',' '`. Still PS3-STUB: no gyro/sensor event forwarding, no trigger rumble.
  Portable mapper/queue is covered by `tools/sdl-events-selftest.cpp`
  (71 checks, host + CI). `ps3_sdl_test` (92,976 B then) is **hardware-verified**
  (snapshot `20261230-231520`): `SDL_Init(GAMECONTROLLER)=0`,
  `SDL_NumJoysticks()=7`, controller opened, **491 events** (413 axis, 77
  button, 1 device added) with stick extrema -32768/32767, L2/R2 32767/0, and
  A/B/X/Y, D-pad, L1/R1, L2/R2, L3/R3, Select/Start all seen. Observed slots 6
  at init and 0 added on the first pump (`controllers=2`), with all events on
  slot 0's instance 2 — revisit pad-slot enumeration if duplicate handles
  matter.
- PS3 SDL2 display-mode/window state (`ps3/sdl/src/sdl_ps3_video.c`):
  `SDL_GetNumVideoDisplays()` reports display 0; modes come from PSL1PHT
  `videoGetResolutionAvailability`/`videoGetResolution` (480/576/720/1080 and
  1600/1440/1280/960x1080 candidates, sorted smallest-first, 720p fallback);
  current mode/bounds/usable bounds/closest-mode and DPI failure are
  implemented. `SDL_Window` objects now carry id/flags/size/position/min-size/
  title/display mode/opacity/hit-test state, push SHOWN/HIDDEN/FOCUS_GAINED/
  FOCUS_LOST/MINIMIZED window events, and support show/hide/raise/minimize/
  fullscreen/resize/move/title/display-mode calls. No RSX surface or GL context
  is created (future renderer module); `SDL_GetWindowSurface`/`WMInfo` still
  fail. `ps3_sdl_test` (100,848 B) is **hardware-verified** (snapshot
  `20261230-233904`): displays=1, 8 modes (720x480, 720x576, 1280x720,
  960x1080, 1280x1080, 1440x1080, 1600x1080, 1920x1080 @60Hz), current
  1920x1080@60, bounds 1920x1080+0+0, closest 1024x768@60 -> 1280x720@60;
  window 640x480 centered at pos 640,300 flags `0x624` (shown/focus/
  resizable), resize 800x600, min clamp 320x240, move 10,20, 6 window events
  (`shown/focus_gained/focus_lost/hidden/shown/focus_gained`), `video test ok`;
  pad again 368 events (311 axis, 56 button, 1 device) with the same slot 6/0
  observation.
- Sector/portal traversal core on `master` (`ps3/geom/portal_graph.{h,cpp}`):
  builds a validated portal graph from the parsed level (portal plane normal/
  plane_d matching `CPortal::setup`, bbox sphere, sector adjacency from portal
  records, incident-reference warnings, connected components) and a
  conservative traversal with portal plane facing, bounding-sphere frustum
  rejection, SSA discard, portal polygon clipping and child frustums narrowed
  through the clipped portal (use `frustum_from_view_projection`). Optional
  `params.view_projection` computes per-sector portal scissor rectangles in
  [0,1] screen space (x right, y down), intersected with the parent scissor and
  recorded in `PortalTraversalResult::scissors` (engine `VQ_SCISSOR`
  equivalent). Host `tools/portal-selftest.cpp` covers graph setup, malformed
  portals, partial clipping, narrowed-frustum culling, SSA, facing and
  scissors: **51 checks pass**; `tools/geom-fuzz.cpp` and
  `tools/geom-fuzzer.cpp` also fuzz graph build/traversal with a perspective
  matrix (Clang ASan/UBSan 20,000 iterations clean). `ps3_geom_test` builds the
  graph and runs an open-frustum traversal on real data; **hardware-verified**
  (snapshot `20261231-003611`): on `l01_escape`, **69/69 portals valid, 24
  sectors, 1 component, 0 warnings**; open-frustum traversal from sector 16
  reached **4 sectors, 8 portals, entry back reached**. No renderer integration
  yet (no HOM/dual-render-portal handling).
- Headless renderer-module stub for xrEngine bring-up
  (`ps3/render/headless_renderer.{h,cpp}`): implements `RendererModule`
  (`ObtainSupportedModes` -> `renderer_ps3_headless`, `CheckGameRequirements`,
  `SetupEnv`/`ClearEnv` setting `GEnv.Render`/`GEnv.RenderFactory`) plus no-op
  `IRender`/`IRenderFactory`/`IImGuiRender` stubs (shared header-only
  `ps3/render/ps3_render_base.h`). `ps3_renderer_test` (previously package
  **2,214,064 B**, app id `RENDTST01`) exercises
  `CEngineAPI::CreateRendererList`, SetupEnv, window flags, device
  `Create/Reset/Begin/Clear/End`, resource/ImGui factory calls and ClearEnv;
  added to PS3 CI target list. **Hardware-verified** (snapshot
  `20261231-013008`): mode `renderer_ps3_headless`, CEngineAPI renderer list
  created, SetupEnv/GEnv wired, generation 1, window created flags `0x28`,
  `Render::Create -> 640x480 half=320,240`, device frame calls + ImGui factory
  lifecycle + ClearEnv all ok, `renderer test finished: PASS`. The rebuilt
  package **2,215,536 B** (asserting `BackendAPI::PS3`, `backend=4`) also
  logged `backend is PS3: ok` and `PASS` on hardware; final package
  **2,215,280 B** with the `Event` fix below was re-verified `PASS` and exits
  cleanly to XMB.
- Real RSX renderer module bring-up (`ps3/render/rsx_renderer.{h,cpp}`, mode
  `renderer_ps3_rsx`, app id `RSXREND01`): `IRender::BackendAPI::PS3` was added
  to the submodule `Render.h` (both PS3 modules now report it instead of the
  D3D9 placeholder). The module brings up a real PSL1GHT video mode (720p /
  480p / 576p preference), `rsxInit` with a 1 MiB command buffer + 4 MiB host
  buffer, two X8R8G8B8 display buffers and a Z24S8 depth buffer in RSX memory,
  VSync double-buffered flips in `IRender::End`, depth+colour clear in
  `IRender::Clear`, `Reset` re-arm (video-mode switching still a stub), and
  `Destroy` waits for the last flip and runs `rsxFinish` (the 1 MiB-aligned
  4 MiB GCM host/IO buffer is kept for process lifetime like `ps3_demo`).
  `ps3_rsx_renderer_test` (final package **2,244,272 B**) drives it through
  `CEngineAPI`: 120 `Begin/Clear/End` frames cycling clear colours, a `Reset`
  halfway, ImGui factory lifecycle, teardown and `ClearEnv`; logs to
  `/dev_hdd0/tmp/ps3_rsx_renderer_test.log`. **Hardware-verified**
  (2026-12-31): `Render::Create -> 1280x720 half=640.0,360.0 ready=1`,
  pitch/depth pitch 5120, colour+depth buffers 3,686,400 B each, host 4096 KiB
  / cmd 1024 KiB, `Reset -> 1280x720`, **120 frames in 2006 ms (59.8 fps)**,
  `Destroy -> ready=0`, ClearEnv ok, `PASS`, and the process now exits cleanly
  back to XMB. The earlier return-to-XMB stall was root-caused to
  `Event::~Event()` destroying an uninitialized POSIX mutex/cond in
  `Device.PresentationFinished` (`Event(nullptr)`); fixed in the submodule
  `xrCore/Threading/Event.cpp` by initializing `m_id` in all POSIX
  constructors. No full `CRenderDevice` loop yet.
- Shared RSX geometry/shader pipeline slice (`ps3/render/rsx_pipeline.{h,cpp}`,
  original shader pair `ps3/render/shaders/basic.{vcg,fcg}` -> generated
  `basic_shaders.c`, rebuild script `tools/ps3-render-shaders.sh`): resolves the
  basic program, uploads RSX-local 20-byte float3 position + float2 texcoord
  meshes and single-level A8R8G8B8 textures (PS3 byte order through
  `ps3tex::swap_payload`), sets viewport/depth/blend state and draws indexed
  triangles. `ps3/render/rsx_renderer` gained `ps3RsxGetContext()`,
  `ps3RsxWaitIdle()` and `ps3RsxReadPixel()` (last-presented-buffer tracking).
  `ps3_rsx_geom_test` (app id `RSXGEOM1`, final package **2,247,920 B**) draws
  a 16x16 four-quadrant textured quad for 120 frames through the RSX renderer
  module and checks five readback pixels. **Hardware-verified** (2026-12-31,
  snapshot `20261231-223013`): position attr 0, texcoord attr 8, texture unit
  0, mesh 4 vertices/6 indices, 16x16 A8R8G8B8 pitch 64, **120 frames in
  1997 ms (60.1 fps)**, `wait idle: ok`, exact readback of red/green/blue/
  yellow quadrants and clear colour outside the quad, `Destroy -> ready=0`,
  ClearEnv ok, `PASS`, clean exit to XMB. No level geometry or full
  `CRenderDevice` loop yet.
- Shared RSX DDS texture upload (`ps3/render/rsx_texture2d.{h,cpp}`): parses
  an in-memory `.dds` with `ps3tex`, maps the format to GCM, applies the
  linear mip-chain layout (`chain_layout`/`repack_chain`), falls back to
  level 0 for truncated chains, byte-swaps the payload and uploads into
  RSX-local memory; `rsx_pipeline` now binds `Texture2D` descriptors with
  GCM format/mip metadata (cubemaps were rejected in that slice; see the
  sky-cubemap bullet below). `ps3_rsx_dds_test`
  (app id `RSXDDS001`, package **2,254,192 B**) uploads a synthetic 32x32
  two-level DXT1 texture plus a truncated chain, draws 120 frames with the
  basic quad and checks five readback pixels. **Hardware-verified**
  (2026-12-31, snapshot `20261231-232430`): `32x32 DXT1 mips=2 max_lod=1
  pitch=64 gcm_format=6`, truncated fallback `mips=1 pitch=64 ok`, **120
  frames in 2002 ms (59.9 fps)**, exact quadrant/clear readback, `PASS`,
  clean exit to XMB. The refactored `ps3_rsx_geom_test` also re-passed
  hardware (`120 frames in 2002 ms (59.9 fps)`, all five pixels ok).
- Shared RSX level-geometry rendering (`ps3/render/rsx_level.{h,cpp}`):
  uploads all `level.geom` vertex/index buffers (vertex payloads swapped,
  repacked to 28-byte `FloatVertex`, indices swapped to big-endian u16) and
  batches MT0/MT2 visuals by `(vertex buffer, shader)` into merged index
  buffers with `v_base`-rebased indices (validated; 10 source IBs -> 370 merged
  IBs/draws for `l01_escape`); `rsx_pipeline` meshes now take a vertex stride
  (20-byte basic or 28-byte level). `ps3_rsx_level_test` (app id `RSXLEVEL1`,
  final package **2,308,592 B**) loads `l01_escape` through xrCore, uploads
  19 VBs / 10 source IBs (1,165,444 vertices, 4,020,045 drawn indices,
  1,340,015 triangles, 370 draws from 3,272 visuals) and 340 of 396 shader
  entries' diffuse DDS textures (0 missing), then renders 60 frames with the
  basic pipeline and checks a 16x9 readback grid. **Hardware-verified**
  (2026-12-31, snapshot `20261231-234745`): geometry upload 2,058 ms, textures
  5,856 ms, **60 frames in 1,016 ms (59.1 fps), 370 draws/frame** (was 33.3 fps
  at 3,272 draws before batching), readback 75/144 differ from clear and 144
  non-black, `PASS`, clean exit to XMB. Still no LOD windows, culling,
  lighting, fog/sky, trees, transparency, portal visibility or full
  `CRenderDevice` loop.
- Portal/sector visibility groundwork (`ps3/geom/level_format`, `portal_graph`):
  the level parser now reads `OGF_CHILDREN_L` hierarchy nodes and keeps
  visuals in file order; `SectorScene`/`build_sector_scene()` maps each
  sector's root visual tree to leaf geometry visuals with per-sector bounds,
  shared-leaf counts and cycle/out-of-range detection. Host `portal-selftest`
  has **62 passing checks**; `geom-selftest` covers children parse/rejection;
  `geom-fuzz` runs 2,000 iterations clean. `ps3_rsx_level_test` builds the
  graph + scene and runs real-camera portal traversal with scissors.
  **Hardware-verified** (2027-01-01, snapshot `20270101-030507`): portal graph
  69/69 portals, 24 sectors, 1 component, 0 warnings; sector scene 7,782 leaf
  entries / 7,782 unique visuals, 0 cycles, 0 bad children, 6 ms; camera eye
  nearest sector 23 at 511.6 m, traversal **41 portals, 19/24 visible
  sectors, 42 scissors, 0 invalid**.
- Portal-sector draw culling + scissors (`rsx_level` groups by vertex
  buffer/shader/sector; `rsx_pipeline::set_scissor`): `ps3_rsx_level_test`
  (package **2,332,272 B**) filters draws by visible sectors, merges per-sector
  scissors into pixel rects and applies the RSX scissor, plus bounding-sphere
  frustum culling on merged groups. **Hardware-verified** (2027-01-01, snapshot
  `20270101-031303`): 10 source IBs -> 612 merged IBs/draws (0 skipped, 0
  unmapped), 19 scissor rects, **502/612 draws/frame** submitted (sector culled
  110, scissor culled 0, frustum culled 0, 19 scissor changes), **60 frames in
  1,004 ms (59.8 fps)**, readback unchanged 75/144 differ from clear / 144
  non-black, `PASS`, clean exit to XMB. Merged-group bboxes are too coarse for
  frustum culling to remove draws yet; finer culling is a later slice.
- Proper-port R1 level shading + fog (`ps3/render/shaders/level.{vcg,fcg}` ->
  `level_shaders.c`, `ps3/render/rsx_level_pipeline.{h,cpp}`): original level
  program with diffuse + sun/hemi lightmaps (luminance in alpha, decoded x2)
  and linear per-vertex weather fog; the test resolves diffuse/sun/hemi DDS
  textures from the level shader entries (cached, neutral fallback) and keeps
  the portal-culled/scissored draw loop. **Hardware-verified** (2027-01-01,
  snapshot `20270101-032159`): attrs 0/8/9, units 0/1/2; 265 unique DDS
  uploaded (diffuse 340 ok / 0 missing, sun 263 ok / 0 missing, hemi 259 ok /
  0 missing, 158 neutral lightmap slots, 6,573 ms); fog near 604.4 m / far
  2,900.9 m; **60 frames in 1,010 ms (59.4 fps)**, 502/612 draws/frame,
  readback 75/144 differ from clear / 144 non-black, `PASS`, clean exit to
  XMB. Still no sky, trees, detail maps, LOD windows, dynamic
  lighting/shadows or full `CRenderDevice` loop.
- Proper-port level transparency/alpha-test pass (`ps3/render/level_material.
  {h,cpp}`, `LevelPipeline::set_blend_mode/set_depth_write`): classifies R1
  shader names into opaque/alpha/add/multiply plus alpha-test/fog/strict-sort;
  opaque draws go first, transparent draws are sorted back-to-front by camera
  distance with depth writes off, and portal scissor rects remain active across
  both passes. **Hardware-verified** (2027-01-01, snapshot `20270101-033012`):
  **465 opaque, 33 alpha, 4 add, 0 multiply draws; 8 alpha-tested; 37
  transparent sorted back-to-front**; 502/612 draws/frame submitted (29
  scissor changes), **60 frames in 1,015 ms (59.1 fps)**, readback 75/144
  differ from clear / 144 non-black, `PASS`, clean exit to XMB.
- Proper-port diffuse detail maps (`level.{vcg,fcg}` detail UV/fade + 4th
  sampler, `LevelPipeline::set_detail`, `textures.ltx` associations): loads
  `$game_textures$/textures.ltx` (970 diffuse associations) and resolves
  per-shader detail DDS maps into the shared cache with neutral fallback.
  **Hardware-verified** (2027-01-01, snapshot `20270101-033642`): units 0/1/2/3;
  292 unique DDS uploaded; detail **254 ok / 0 missing of 254 associated
  entries**, 254 entries enabled, fade range 1,933.9 m (0.8 x extent);
  geometry/portal/material stats unchanged (502/612 draws/frame); **60 frames
  in 1,955 ms (30.7 fps)** — fourth-sampler/detail path costs about half the
  frame rate vs 59.1 fps before; readback 75/144 differ from clear / 144
  non-black, `PASS`, clean exit to XMB.
- Proper-port detail-path performance tuning + two-variant level programs:
  `level.{vcg,fcg}` uses squared-distance fade (no `sqrt` per vertex), one fade
  interpolant and a leaner branchless detail blend; new `level_base.{vcg,fcg}`
  is the 3-sampler no-detail program (both compiled into `level_shaders.c`).
  `LevelPipeline` now owns both programs (`use_detail_program(bool)`), caches
  per-unit texture descriptors, and uses bilinear+nearest-mip filtering for
  sun/hemi/detail (diffuse stays trilinear). `LevelDraw` carries each merged
  group's axis-aligned bounds; `ps3_rsx_level_test` picks the detail program
  only for groups within the engine `r__dtex_range` (50 m), sorts opaque draws
  nearest-sector/front-to-back, runs an untimed detail-preflight frame, and
  times 60 presented frames. **Hardware-verified** (2027-01-01, snapshot
  `20270101-161515`, remote mtime `20270101141442`, package **2,355,824 B**):
  detail range 50.0 m (engine); **60 frames in 1,015 ms (59.1 fps)**, 502/612
  draws/frame (detail draws 0 at the high orbit camera, scissor changes 30),
  **detail preflight 375/502 draws through the 4-sampler detail program**,
  readback 75/144 differ from clear / 144 non-black (from the preflight frame),
  `PASS`, clean exit to XMB. Diagnostics confirmed the 4-sampler shader was
  just past the 60 Hz vsync interval: a 3-sampler diagnostic with detail maps
  loaded/bound ran 59.0 fps (1,017 ms); display refresh was confirmed 60 Hz by
  `ps3_rsx_renderer_test` (59.7 fps).
- Proper-port cubemap DDS upload + R1 sky cube pass (`rsx_texture2d.cpp`
  cubemap support with 128-byte face-alignment check, `shaders/sky.{vcg,fcg}`
  -> `sky_shaders.c`, `ps3/render/rsx_sky.{h,cpp}` `SkyPipeline`): uploads a
  six-face DXT1 cubemap in DDS face order, draws the full-screen sky triangle
  with the R1 sky2 rule and half-box UV projection (depth test/write off,
  clamp wrap), and restores level state after the pass. New target
  `ps3_rsx_sky_test` (app id `RSXSKY001`). **Hardware-verified** (2027-01-01,
  snapshot `20270101-162740`, remote mtime `20270101142707`, package
  **2,253,360 B**): sky pipeline position attr 0, sky unit 0; cubemap 32x32
  DXT1 mips=1 pitch=64 gcm_format=6 cubemap=1; all six face-centre readbacks
  exact (`+X` red, `-X` green, `+Y` blue, `-Y` yellow, `+Z` magenta, `-Z`
  cyan); **120 frames in 1,985 ms (60.5 fps)**; wait idle ok, final `-Z` pixel
  ok, `PASS`, clean exit to XMB. Not yet integrated into the level pass or
  weather presets (sky colour/rotation/cloud blending).
- Proper-port weather sky wired into the level pass (`ps3/rsxleveltest/main.cpp`):
  resolves the ShoC 09:00 weather preset through `CInifile`/FS from
  `system.ltx` (`[weathers] default` -> `default_weather_09` -> `sky_texture`
  `sky\sky_19_cube`, `sky_color` halved old-style, optional `sky_rotation`),
  uploads the 512x512 DXT1 six-face sky cubemap, computes the 60-degree camera
  rays, and draws the sky first each frame (both timed and detail-preflight)
  before the level. `SkyPipeline::draw()` accepts `sky_rotation` and transforms
  the camera basis by the inverse of the engine's `Fmatrix::rotateY` (0 in the
  test preset). **Hardware-verified** (2027-01-01, snapshot `20270101-165326`,
  remote mtime `20270101145305`, package **2,360,560 B**): weather log shows
  `config\system.ltx section default_weather_09, sky_texture sky\sky_19_cube,
  sky_color (0.500 0.500 0.500), sky_rotation 0.0 deg`; sky cube `512x512 DXT1
  mips=1 pitch=1024 gcm_format=6 cubemap=1`; readback **144/144 differ from
  clear / 144 non-black** (sky fills the background; was 75/144 without sky);
  **60 frames in 1,968 ms (30.5 fps)** — adding the full-screen sky to the
  near-cliff level pass crosses the 60 Hz vsync interval. Attempts to recover it
  in-slice (depth-occluded sky between opaque/transparent, nearest-mip diffuse)
  stayed ~30.5 fps and were reverted; finer culling/LOD windows are the next
  performance step. `PASS`, clean exit to XMB.
- Proper-port per-visual MT2 LOD windows (`rsx_level.{h,cpp}` +
  `rsxleveltest/main.cpp`): MT2 progressive visuals are now one draw each
  (`has_lod_windows`, `swi_first_window`, `swi_window_count`; `LevelMesh`
  carries the 38,599 `OGF_SWIDATA` windows) instead of merged groups; each frame
  picks `swi_window_for_lod(visual_lod(radius, distance, 1280, 720, 60, 0.75))`
  and draws only that index sub-range (invalid window falls back/counts 0 here).
  Level geometry upload is now 967 merged IBs/draws (411 MT2 per-visual draws).
  **Hardware-verified** (2027-01-01, snapshot `20270101-170244`, remote mtime
  `20270101150139`, package **2,361,520 B**): `MT2 LOD: 411 per-visual draws,
  38599 windows from OGF_SWIDATA`; **60 frames in 984 ms (61.0 fps)**, 823/967
  draws/frame, **606,949 tris/frame** (down from full-detail 1,340,015), MT2 LOD
  draws 363, invalid 0, sector culled 114, frustum culled 30, scissor changes
  30; detail preflight 563/823 detail draws (same 606,949 tris); readback
  144/144 differ from clear / 138 non-black, `PASS`, clean exit to XMB. This
  restores 60 fps headroom with the weather sky pass; still no per-visual MT0
  SSA/LOD or trees.
- Proper-port instanced MT7/MT11 trees (`ps3/render/rsx_trees.{h,cpp}`,
  `shaders/tree.{vcg,fcg}` -> `tree_shaders.c`): uploads unique tree models
  (176 models / 279,266 vertices / 546,540 indices from 4,510 instances; MT11
  coarsest OGF_SWICONTAINER window) into shared 40-byte `TreeVertex` RSX
  buffers, emits one draw per instance with its OGF_TREEDEF2 matrix and flora
  lighting blocks; `TreePipeline` runs the R1 flora lighting, weather fog and
  alpha cut-out program. The test parses the weather env (ambient/hemi/sun/
  sun_dir), resolves tree diffuse textures (51 ok / 0 missing), and culls tree
  instances by visible sector, frustum and engine SSA (`r__ssa_discard 3.5`).
  **Hardware-verified** (2027-01-01, snapshot `20270101-171946`, remote mtime
  `20270101151924`, package **2,374,000 B**): tree pipeline attrs pos 0/uv 8/
  normal 2/hemi 9/unit 0; `trees: 4510 instances, 176 models, 279266 vertices,
  546540 indices, 1714269 tris, skipped 0`; tree culling **488/4510 instances
  drawn (328,554 tris; sector culled 0, SSA culled 4022, frustum culled 0)**;
  readback 144/144 differ from clear / 138 non-black; **60 frames in 1,973 ms
  (30.4 fps)** — the added 488 tree draws/328k tris push the frame past the
  vsync interval again (next performance slice: tree bake/run coalescing or
  MT0 spatial culling); `PASS`, clean exit to XMB. Wind and bark detail maps
  remain deferred.
- Proper-port per-visual MT0 range culling + run coalescing (`rsx_level.{h,cpp}`
  `LevelRange`, `rsxleveltest/main.cpp`): every MT0 visual keeps its
  index sub-range and bounding sphere inside its merged group; each frame tests
  ranges with engine SSA discard (`r__ssa_discard 3.5`, 16:9/60-degree screen
  LOD factor 0.75) and frustum-sphere clipping, coalesces consecutive surviving
  ranges into one indexed draw, and logs SSA/frustum culled range counts.
  **Hardware-verified** (2027-01-01, snapshot `20270101-173157`, remote mtime
  `20270101153127`, package **2,377,072 B**): **60 frames in 1,015 ms
  (59.1 fps)**, 582/967 draws/frame, **335,555 level tris/frame** (MT0 ranges
  culled SSA 1043, frustum 175; MT2 LOD draws 363, invalid 0, scissor changes
  30), plus the 488 tree instances / 328,554 tree tris; detail preflight
  563/582 detail draws with the same 335,555 level tris; readback 144/144
  differ from clear / 138 non-black, `PASS`, clean exit to XMB. This restores
  60 fps headroom with sky+trees+level.
- Proper-port tree bark detail (`shaders/tree_dt.{vcg,fcg}` ->
  `tree_shaders.c`, `TreePipeline` base/detail program split,
  `rsxleveltest/main.cpp` `textures.ltx` tree associations): the detail
  program adds the R1 world-space squared-distance detail fade (one interpolant)
  and a second `detailMap` sampler; tree diffuse resolution also resolves bark
  detail maps (trees_det1/trees_det2) and the renderer chooses detail only for
  instances within the engine `r__dtex_range` (50 m); preflight forces it.
  **Hardware-verified** (2027-01-01, snapshot `20270101-174540`, remote mtime
  `20270101154516`, package **2,379,248 B**): `tree pipeline ready ... unit 0,
  detail unit 1`; `tree textures: diffuse 51 ok / 0 missing across 4510
  instances; detail 38 ok / 0 missing of 38 associated entries`; 331 unique
  level DDS; timed **60 frames in 1,014 ms (59.2 fps)**, 582/967 draws/frame,
  335,555 level tris, tree detail draws 0 at the high orbit camera; detail
  preflight 563/582 level detail draws plus **tree detail draws 267**, same
  readback 144/144 differ from clear / 138 non-black, `PASS`, clean exit to
  XMB. Tree wind displacement remains deferred.
- Proper-port flora wind (`shaders/tree_wind.vcg`/`tree_dt_wind.vcg` into
  `tree_shaders.c`, `TreePipeline` 4-program base/detail × static/wind split,
  `use_programs(detail, wind)`/`set_wind`): implements the R1 cyclic wave in
  world space (`calc_cyclic`, height above instance base, per-vertex fraction
  at offset 36, wind/wave/consts uniforms), displacing before `view_projection`
  and fog. The test parses optional weather tree wind keys (defaults amplitude
  0.005, speed 1, rotation 10, wave 0.10/0.01/0.11) and selects wind when the
  conservative screen-space motion bound reaches 0.5 px; the detail preflight
  forces wind on. **Hardware-verified** (2027-01-01, snapshot
  `20270101-180254`, remote mtime `20270101160219`, package **2,382,128 B**):
  `tree wind: amplitude 0.0050, speed 1.00, rotation 10.0, wave (0.10 0.01
  0.11)`; timed **60 frames in 1,002 ms (59.9 fps)** with tree wind draws 0;
  detail preflight **tree wind draws 488** (and tree detail draws 267); readback
  144/144 differ from clear / 138 non-black, `PASS`, clean exit to XMB.
- Opt-in debug screenshots for proper-port render tests
  (`ps3/debug/screenshot.{h,cpp}` shared PNG writer/trigger parser,
  `rsx_renderer.cpp` `ps3RsxReadPixels`, `ps3_rsx_level_test` support under
  `XRAY_PS3_SCREENSHOTS` default OFF, `tools/ps3-fetch.py` now fetches
  `ps3_*.png`). **Hardware-verified debug build** (screenshot ON trigger
  `frame:30,frame:60`, package **2,390,640 B**, snapshot `20270101-232822`,
  remote mtime `20270101212007`): log wrote both `1280x720 2765798`-byte PNGs;
  `ps3_demo` debug build (triggers `frame:30,degree:90,180,270`, package
  **1,019,504 B**, remote mtime `20270101212114`) wrote all four PNGs and was
  visually correct; default OFF builds unchanged. Enabling screenshots adds a
  wait-idle/PNG-write hitch (level test screenshot build measured 31.2 fps);
  keep public builds OFF.
- Proper-port weather fog in the level test (`rsxleveltest/main.cpp`): parses
  `fog_color`/`fog_density`/`fog_distance` from the same 09:00 weather section,
  uses R1 fog colour x1.1 and near/far `(1-density)*0.85*distance` /
  `0.99*distance` with the documented 0.7 x extent orbit scale (effective
  near 143.8 m / far 1675.3 m, weather file 350 m). **Hardware-verified**
  (2027-01-01, snapshot `20270101-233824`, remote mtime `20270101213759`,
  package **2,391,088 B**): log shows
  `fog: weather (0.478 0.506 0.545) x1.1 -> (0.526 0.557 0.600); density 0.90,
  distance 1692.2 m (0.7 x extent, weather 350 m) -> near 143.8 m, far 1675.3 m`;
  screenshots fetched; exact-black pixels fell from 31,085 to 0 and min
  luminance rose to 31, but the dark rectangular terrain chunks were still
  visibly present at that point (the fog change only masked pure black; fixed
  by the texture-cache invalidation below). Readback 144/144 differ from clear
  / **144 non-black**; `PASS`, clean exit to XMB. The screenshot build measured
  30.5 fps because the frame-30 trigger waits idle and writes a 2.7 MB PNG
  (debug-only cost).
- Proper-port level renderer texture-cache fix (dark terrain blocks resolved):
  `LevelPipeline::begin_frame()` now invalidates its cached RSX texture-unit
  bindings every frame. The sky and tree passes run before the level pass and
  share/bind the same texture units, so the cached state from the previous
  frame could skip rebinding the neutral lightmap on the first MT2 ground
  batch (`def_shaders\def_vertex/grnd\grnd_zemlya_iov`), leaving a stale
  lightmap/tree texture on the unit and rendering those nearest draws black
  (then fogged). Binds still coalesce within a frame. **Hardware-verified**
  (2027-01-02, snapshot `20270102-004351`, remote mtime `20270101224241`,
  package **2,391,088 B**, debug screenshots `frame:30,frame:60`): both PNGs
  fetched; the user confirmed the bug is gone; lower-half dark pixels
  (< lum 50) dropped from 7,828/89,600 to **0/89,600**; log draw loop
  **60 frames in 1,923 ms (31.2 fps)**, 582/967 draws/frame, 335,555 level tris
  + 488 trees / 328,554 tris, MT2 LOD draws 363 / invalid 0, MT0 ranges culled
  SSA 1043 / frustum 175, detail preflight 563/582 draws + 267 tree detail /
  488 tree wind, readback 144/144 differ / 144 non-black, `PASS`, clean exit
  to XMB. (Screenshots ON costs the frame-30/60 wait-idle + 2.7 MB PNG hitch;
  default OFF builds unchanged and CMake defaults remain OFF.)
- Proper-port static tree bake + visible-run coalescing (`ps3/render/rsx_trees.
  {h,cpp}`, `ps3/render/shaders/tree_baked.vcg` -> `tree_shaders.c`,
  `ps3_rsx_level_test`): `TreeBakeSettings` + an optional bake pass in
  `upload_tree_geometry` selects repeated small models by draw-savings/byte
  within the same 16 MiB vertex budget as the demo, pre-transforms model
  vertices to world space with the matching R1 flora lighting colour
  (`32`-byte `BakedTreeVertex`), Morton-orders instances, chunks them so u16
  indices stay local, and uploads baked vertex/index buffers; `TreePipeline`
  gained `begin_baked_pass()`/`draw_baked_run()` using the baked vertex program
  with the existing base/detail fragment programs, and the level test culls
  baked groups/instances by sector/frustum/SSA and coalesces contiguous
  visible runs. Unbaked models keep the instanced wind/detail path. Host
  prediction from the real dump matched the previous demo selection exactly
  (79 groups, 3,022 instances, 18,009 compact model vertices → 523,147 baked
  vertices / 16,348 KiB + 1,068,276 indices / 2,086 KiB). **Hardware-verified**
  (2027-01-02, snapshot `20270102-010549`, remote mtime `20270101230525`,
  package **2,414,576 B**, debug screenshots `frame:30,frame:60`): log shows
  `trees: 1488 unbaked instances, 176 models, 279266 vertices, 546540 indices,
  1358177 tris, skipped 0`; `tree bake: 79 groups, 3022 instances, 523147
  vertices (16348 KiB), 1068276 indices (2086 KiB), 356092 tris, budget 16384
  KiB (16348 KiB vertices used)`; `tree textures: diffuse 51 ok / 0 missing
  across 4510 instances; detail 38 ok / 0 missing`; unbaked culling `381/1488`
  drawn (`319931` tris, SSA 1107); baked draw `107/3022` visible instances as
  **107 coalesced draws** (`8623` tris, SSA 2915; the orbit-visible baked
  subset is sparse so runs do not lengthen at this camera); timed draw loop
  **60 frames in 1,983 ms (30.3 fps)** with the screenshot hitch, 582/967
  level draws/frame, 335,555 level tris, tree detail 0 / wind 0; detail
  preflight 563/582 draws, tree detail 267, tree wind **381** (baked visible
  instances are static, so no wind); readback 144/144 differ / 144 non-black,
  `PASS`, clean exit to XMB. Fetched PNGs visually match the previous fixed
  render (frame-30 diff only a tiny 81x9 bbox); default OFF/screenshot
  defaults unchanged.
- Proper-port weather cloud pass (`ps3/render/rsx_sky.{h,cpp}`
  `CloudPipeline`, `shaders/clouds.{vcg,fcg}` -> `sky_shaders.c`,
  `ps3_rsx_level_test`): parses `clouds_texture`, `clouds_color` (the engine
  `0.5 * multiplier` RGB scaling) and `clouds_rotation` (default
  `sky_rotation`) from the same 09:00 weather section; uploads `sky\sky_oblaka`
  as a 2D DDS; draws the `xrHemisphere` quality-2 cloud dome (91 verts / 160
  tris) scaled/rotated/translated around the camera, sampling the cloud
  texture with two scrolling tiled layers, alpha faded by `pow(local_y, 25)`
  and alpha-blended over the sky cube before the level. **Hardware-verified
  pipeline** (2027-01-02, snapshot `20270102-012020`, remote mtime
  `20270101231934`, package **2,418,416 B**, debug screenshots `frame:30,
  frame:60`): `cloud pipeline ready: position attr 0, clouds unit 0`; weather
  clouds `sky\sky_oblaka, colour (0.574 0.574 0.527 0.500), rotation 0.0
  deg`; `clouds: 1024x1024 mips=11 pitch=4096 gcm_format=8`; timed loop
  **60 frames in 1,998 ms (30.0 fps)** with screenshot hitch, 582/967 draws,
  335,555 level tris, tree bake/draw stats unchanged; preflight 563/582 draws,
  tree detail 267, tree wind 381; readback 144/144 differ / 144 non-black,
  `PASS`, clean exit to XMB. Fetched PNGs show the cloud pass changes only a
  **thin horizon band** (frame-30 diff bbox `(460,35)-(820,40)`, 360x5 px):
  the engine dome scale `10 x 0.4 x 10` sits inside the level test's 5 m near
  plane, so the upper dome is near-clipped and only its rim survives. Fixed by
  the dome-scale parameter below.
- Proper-port weather cloud dome near-plane fix (`CloudPipeline::draw()` in
  `ps3/render/rsx_sky.{h,cpp}` gained a `dome_scale` parameter, default 1.0;
  `ps3_rsx_level_test` passes 20x so the engine `(10, 0.4, 10)` dome becomes
  `(200, 8, 200)` with its top 8 m above the eye, past the test's 5 m near
  plane). The angular shape and UV/alpha math are unchanged.
  **Hardware-verified** (2027-01-02, snapshot `20270102-012955`, remote mtime
  `20270101232930`, package **2,418,480 B**, debug screenshots `frame:30,
  frame:60`): cloud pipeline/texture upload unchanged; timed loop **60 frames
  in 1,926 ms (31.2 fps)** with the screenshot hitch, 582/967 draws/frame,
  335,555 level tris, tree bake 79 groups/3022 instances, preflight 563/582
  draws, tree detail 267, tree wind 381, readback 144/144 differ / 144
  non-black, `PASS`, clean exit to XMB. Fetched PNG diff vs the clipped build
  changed **31,983 pixels across `(0,0)-(1280,40)`** (full width, 39 rows)
  instead of the old `360x5` band; the cloud layer now overlays the upper
  visible sky and fades toward the horizon per the engine `pow(localY, 25)`
  alpha (alpha exceeds 1/255 only above ~3.3 deg elevation, row ~36 on this
  downward-looking orbit camera), confirming the entire visible dome survives
  near clipping.
- Proper-port two-cube sky / weather blending (`ps3/render/shaders/sky_blend.fcg`
  -> `sky_blend_fpo`, `SkyPipeline::draw_blended()`, `ps3_rsx_sky_test` and
  `ps3_rsx_level_test`): the R1 `sky2` rule now lerps two cube samples by the
  environment blend weight before `sky_color * 2`; the level test parses the
  `[weathers] default` cycle's timed descriptors, blends the 09:00 and next
  (`10:00`) presets at weight 0.5 (mid-interval 09:30 stand-in) across
  sky/fog/ambient/hemi/sun/clouds colours, rotations, wind and normalized sun
  direction vectors, uploads both sky cubes and draws them blended.
  **Hardware-verified** (2027-01-02): `ps3_rsx_sky_test` package **2,258,416 B**
  (remote mtime `20270101234503`) checked all six blended faces at weight 0.5
  (`0xff808000`, `0xff808080`, `0xff8080ff`) plus weight 0 and 1 endpoints,
  **120 frames in 1,986 ms (60.4 fps)**, `PASS`; `ps3_rsx_level_test` package
  **2,431,088 B** (snapshot `20270102-014531`, remote mtime `20270101234414`,
  debug screenshots ON) logs `09:00:00=default_weather_09 +
  10:00:00=default_weather_10, weight 0.50; sky cubes sky\sky_19_cube /
  sky\sky_21_cube (distinct)`, uploads both cubes, draws blended sky in timed
  and preflight frames, blended fog `(0.392 0.404 0.410)` x1.1 -> `(0.431 0.444 0.451)`, timed loop
  **60 frames in 1,949 ms (30.8 fps)** with screenshot hitch, 582/967
  draws/frame, 335,555 level tris, preflight 563/582, tree detail 267, tree
  wind 381, readback 144/144 differ / 144 non-black, `PASS`, clean exit to XMB.
  Cloud textures were identical (`sky\sky_oblaka`) for both presets.
- Proper-port per-visual MT11 LOD windows (`ps3/render/rsx_trees.{h,cpp}`,
  `ps3_rsx_level_test`): MT11 models upload their full index ranges
  (5,645,397 indices vs coarsest-only 546,540) and copy the 45,910 `fsL_SWIS`
  windows; each visible unbaked MT11 instance selects a window per frame via
  `visual_lod()`/`swi_window_for_lod()`, validates it inside the model range,
  and the untimed detail preflight forces the finest window. The static bake
  still uses the coarsest window so its selection/stats are unchanged.
  **Hardware-verified** (2027-01-02, snapshot `20270102-015505`, remote mtime
  `20270101235433`, package **2,433,456 B**, debug screenshots ON): `tree LOD:
  97 MT11 models, 45910 windows from fsL_SWIS`; `tree culling: 381/1488
  unbaked instances drawn (319931 tris; LOD draws 153, coarsest 153, invalid 0;
  finest preflight 225673 tris; ...)` (at the orbit camera every visible MT11
  picks the coarsest window per the host curve, all valid); preflight exercises
  the finest windows (225,673 tris) plus tree detail 267 / wind 381; timed loop
  **60 frames in 1,937 ms (31.0 fps)** with screenshot hitch, 582/967
  draws/frame, 335,555 level tris, tree bake unchanged, readback 144/144 differ
  / 144 non-black, `PASS`, clean exit to XMB. Frame-30 PNG visually unchanged.
- Proper-port two-texture cloud blending (`ps3/render/shaders/clouds_blend.fcg`
  -> `clouds_blend_fpo`, `CloudPipeline::draw_blended()`): the R1 `clouds.ps`
  two-texture rule samples both cloud textures at both scrolling layers and
  blends the sums by the weather weight. The level test uploads both preset
  cloud textures (or reuses the shared `sky\sky_oblaka` handle) and draws
  through the blend program; `ps3_rsx_sky_test` now also exercises the cloud
  pipeline with two synthetic 32x32 A8R8G8B8 textures. **Hardware-verified**
  (2027-01-02): `ps3_rsx_sky_test` package **2,259,952 B** (remote mtime
  `20270102002526`) logs cloud blend weights 0/0.5/1 as `0xff800000` /
  `0xff404000` / `0xff008000` with expected midpoint ok, **120 frames in 1,985
  ms (60.5 fps)**, `PASS`; `ps3_rsx_level_test` package **2,434,608 B**
  (remote mtime `20270102001658`, debug screenshots ON) logs `clouds blend:
  sky\sky_oblaka + sky\sky_oblaka (same texture), weight 0.50`, timed loop
  **60 frames in 1,921 ms (31.2 fps)** with screenshot hitch, 582/967
  draws/frame, 335,555 level tris, preflight 563/582, tree detail 267, tree
  wind 381, readback 144/144 differ / 144 non-black, `PASS`, clean exit to XMB.
- Proper-port first dynamic lighting slice: one point light on the instanced
  tree path (`TreePipeline::set_dynamic_light()` in `ps3/render/rsx_trees.
  {h,cpp}`) with smooth squared-range attenuation folded on the CPU into the
  existing per-instance lighting bias (no shader growth; no per-vertex normal
  term yet; baked static trees remain precomputed). `ps3_rsx_level_test` puts
  a warm light above the level centre (range 180 m) and logs 73 visible unbaked
  instances in range. **Hardware-verified** (2027-01-02, screenshots OFF in the
  local master build cache; source defaults unchanged, package **2,428,528 B**,
  remote mtime `20270102173305`): timed loop **60 frames in 1,010 ms (59.4
  fps)**, 582/967 draws/frame, 335,555 level tris, tree bake/draw unchanged,
  preflight 563/582 draws, tree detail 267, tree wind 381, readback 144/144
  differ / 144 non-black, `PASS`, clean exit to XMB. An A/B per-vertex `rsqrt`
  dynamic-light shader ran 30.5 fps without screenshots and was rejected in
  favor of the CPU per-instance path.
- `xrEngine` CInput runtime smoke target `ps3_input_test`: links the real
  `xrEngine` `CInput`/`IInputReceiver` path with the PS3 SDL pad/event backend,
  builds a tiny `fsltx` test tree, pumps `CInput::OnFrame()` for 8 s and logs
  every controller/keyboard/mouse callback to `/dev_hdd0/tmp/ps3_input_test.log`.
  Package `ps3_input_test.gnpdrm.pkg` **2,206,576 B** was hardware-verified
  (snapshot `20261231-002510`): `CInput constructed: joysticks=7
  controller_available=1`, receiver activate, 30 controller presses / 29
  releases / 267 holds, input type switched to `controller`, `input test
  finished: PASS`, receiver deactivate; 0 keyboard/mouse events then. Rebuilt
  package **2,207,728 B** with the keyboard backend is **hardware-verified**
  (snapshot `20261231-005223`): controller 17 presses / 17 releases / 36 holds
  plus **26 keyboard presses / 26 releases**, input type ended
  `keyboard_mouse`, 0 mouse events, `PASS` + receiver deactivate. New package
  **2,209,072 B** with the `ioMouse` backend is **hardware-verified** (snapshot
  `20261231-010145`): controller 3 presses / 3 releases / 18 holds plus 99
  mouse callbacks (buttons 513/514/515, moves, 33 wheel events), `PASS` +
  receiver deactivate. Package **2,209,584 B** with keyboard text-input
  conversion is **hardware-verified** (snapshot `20261231-010821`): keyboard
  33/33, text 9 (`2 3 5 6 7 8 9 SPACE SPACE`), mouse 48, type `keyboard_mouse`;
  controller 0 because the pad was not used that run, so the old
  controller-only pass condition printed `NO CONTROLLER EVENTS`/exit 1; the
  test now passes when any input path delivers callbacks.
- LZO on `master`: `ps3/lzo` now implements LZO1X-1 and LZO1X-999 compression,
  the `_dict` compression entry points (emitting standard dictionary-
  independent LZO1X streams) and `lzo1x_decompress_dict_safe()` for reading
  dictionary streams; `rtc9_compress` allocates its work memory lazily on PS3
  (submodule `990fcfd49`). Host `tools/lzo-selftest.c` passes 662 round trips
  against real `liblzo2`, including dictionary and 999 paths, clean under
  Clang ASan/UBSan.
- Still unported/stubbed on the long-term `master` port: `xrEngine` runtime
  (real PPC64 big-endian Lua interpreter, real SDL window surface/RSX context,
  full `CRenderDevice`/gameplay loop, GameModule), broader dynamic
  lighting/shadows (per-vertex normals on level/baked trees, lightmap
  attenuation, shadow maps) and further dynamic LOD refinements on top of the
  shaded/transparent/detail level+sky+MT2-LOD+trees+
  bark-detail+wind+MT0-culling slice, full gameplay loop, physics, A-Life,
  scripting, and the rest of the full-game subsystems.

## Build and test quick reference

Full instructions, toolchain pin, self-tests and debug helpers are in
[`BUILDING.md`](../../BUILDING.md).

```sh
export PS3DEV=/usr/local/ps3dev
export PSL1GHT="$PS3DEV"
export PATH="$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PATH"

cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build build/ps3-openxray5 --target ps3_demo -j"$(nproc)"
cmake --build build/ps3-openxray5 --target ps3_sound_test -j"$(nproc)"
```

- Keep public CMake defaults OFF (`XRAY_PS3_SCREENSHOTS`,
  `XRAY_PS3_PKG_UPLOAD`); local debug builds may opt in.
- Host self-tests are listed in `BUILDING.md` and run by
  `.github/workflows/host-selftests.yml`.
- Hardware results must be measured on the console and recorded in the current
  month's log; do not claim unrun PS3 results.

## Review follow-ups completed (2026-12-29)

All code issues from the 2026-12-24 repository review are addressed:

- #2 — Level/geometry parser counts are bounded before `reserve`/size
  arithmetic; huge-count regressions added; `tools/geom-fuzz.cpp` mutation
  harness runs under ASan/UBSan in CI.
- #3 — `ps3-build.yml` downloads/caches the published ps3dev
  `nightly-2026-06-17` Linux X64 release, configures with the PS3 toolchain and
  builds the PS3 test targets (plus `ps3_demo` on this branch).
- #4 — Verbatim GSC SDK shader lines removed from `ps3/demo/shaders` comments
  and replaced with own-words derivations; no shader/microcode behavior change.
- #5 — FTP helpers require `--host`/`PS3_FTP_HOST`; `XRAY_PS3_PKG_UPLOAD=ON`
  requires an explicit `XRAY_PS3_PKG_UPLOAD_HOST` (personal default removed).
- Follow-up review (2026-12-29): GitHub issue workflow documented in
  `AGENTS.md`/`CONTRIBUTING.md`; #7 stale status paths in code comments updated
  to `docs/ps3/log/YYYY-MM.md`.
- 2026-12-30 — #8 closed: DDS/chain/level_textures/vertex_repack hardening and
  bounds guards, `tools/tex-fuzz.cpp` added and `tools/geom-fuzz.cpp` extended
  to detail/repack parsing, both under ASan/UBSan in CI. #9 closed:
  `alpha_coverage()` now handles uncompressed formats instead of rejecting them.
  #6 closed: both fuzz harnesses use fresh logged seeds by default
  (`--seed N` to replay, `--dump-corpus DIR` for corpus export), and the
  optional clang/libFuzzer target `tools/geom-fuzzer.cpp` is documented in
  `BUILDING.md`.
- 2026-12-30 follow-up review (Claude) CI items — #10 closed:
  `tools/ps3-toolchain-info.sh` + a `ps3-build.yml` step report the toolchain
  release/`build.txt` and warn when PSL1GHT/ps3libraries pins differ or cannot
  be verified; #11 closed: `.github/workflows/host-libfuzzer.yml` runs the
  libFuzzer target weekly and on manual dispatch, uploading crash artifacts.
  Both manual hardware checks from the review were completed on 2026-12-30:
  the texture-hardened clean `ps3_demo` package uploaded the same 304 textures /
  102557 KiB with 0 missing/unreadable/too-big and 9 alpha cut-outs (identical
  to the pre-hardening snapshot) and exited 0; the final diagnostic-stripped
  `ps3_sound_test` logged `sound test passed` with 0 ring underruns.

## Next step

The `ps3-demo` finish line is complete and verified; no demo code bug is
pending. Continue on the long-term proper port (`master`) as small slices.
The RSX renderer clear/flip/Reset/teardown contract is now hardware-verified
end to end (120 frames at ~60 fps, PASS, clean exit to XMB); the return-to-XMB
stall was fixed by initializing POSIX `Event` primitives in the submodule.
Candidate next slices (pick one, split if large):
1. Continue `xrEngine` proper-port bring-up: it compiles and links,
   `ps3_engine_link_test`, `ps3_sdl_test` and `ps3_input_test` all pass on
   hardware (CInput callbacks work end to end with the PS3 pad, ioKb keyboard,
   ioMouse mouse and text-input paths), and the headless, real RSX
   renderer-module, RSX geometry/shader, DDS texture-upload, level-geometry
   portal/sector-scene, portal-culled, R1 lightmap/fog, transparency, detail-map,
  detail-performance, sky-cube, weather-sky-level, MT2-LOD, instanced-tree,
  tree-bark-detail, tree-wind and MT0-range-culling tests all pass on hardware
  (full sky+trees+level at 59.9 fps). Next slices are broader dynamic
  lighting/shadows (level/baked-tree normals, attenuation textures, shadow
  maps),
  full `CRenderDevice` bring-up, or
  a real PPC64 big-endian Lua interpreter/replacement. The dark terrain-block
  bug in `ps3_rsx_level_test` is fixed and hardware-verified (per-frame
  texture-cache invalidation in `LevelPipeline::begin_frame()`), and the static
  tree bake/run coalescing slice is hardware-verified above. Debug
  screenshots are enabled in local build dirs (`build/ps3-master-fresh`,
  `build/ps3-clean`, triggers set); CMake defaults remain OFF.
2. Continue shared demo-independent engine work: the sector/portal graph and
   traversal core (including portal scissors) is implemented, host-tested and
   hardware-verified on `l01_escape` by `ps3_geom_test`; next steps are
   renderer/draw integration or HOM/dual-render portal extensions.
3. Optional demo polish from `IDEAS.md` only if wanted; memory-budget changes
   such as raising the tree bake budget need an explicit maintainer decision.
4. Toolchain hosting and the second-scene uncompressed-texture check are now
   complete (hosted `ps3dev-nightly-2026-06-16` release asset; l08_yantar
   A8R8G8B8 upload verified).
Runtime per-category volume controls and runtime fog/draw/culling distance
controls remain parked in `IDEAS.md` for a future pass by user request. Record
measured results in `docs/ps3/log/2026-12.md` and update this file when state
or next step changes. Always append a dated entry for each completed step.
