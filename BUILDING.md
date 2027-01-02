# Building and testing xray-ps3

Build, test and debug instructions for the PS3 port. For the project overview,
current state, demo controls and legal notes, see [README.md](README.md),
[`docs/ps3/CURRENT.md`](docs/ps3/CURRENT.md), and the monthly history in
[`docs/ps3/log/`](docs/ps3/log/).

Current state (2026-12-30): the shared host checks and PS3 targets compile with
the pinned toolchain; `ps3_demo` is the demo target on `ps3-demo`, and
`ps3_sound_test` exercises the real `xrCore` + `xrSound` libaudio path.

## Environment setup

Tested on a Linux host (Fedora 44, KDE Plasma/Wayland) with CMake 4.3, Ninja
1.13, and GCC/ppu-gcc 7.2.0. A recent Linux host with CMake ≥ 3.23, Ninja, a
host C/C++ compiler, Python 3, and Git should work.

### 1. PS3 toolchain

The tested configuration is the **ps3dev release `nightly-2026-06-16`** with
`ppu-g++` **7.2.0**, **PSL1GHT `f649a08`**, and **ps3libraries `b2efde5`**.
That is the installation under `/usr/local/ps3dev` used for the builds and
hardware measurements recorded in [`docs/ps3/CURRENT.md`](docs/ps3/CURRENT.md)
and [`docs/ps3/log/`](docs/ps3/log/). The exact archive is hosted as a release
asset on this repository:

<https://github.com/Yrikonchik/xray-ps3/releases/download/ps3dev-nightly-2026-06-16/ps3dev-linux-X64.tar.gz>

with SHA-256
`76b1b3bc9ac260a4ece86da520225da7f2f4e334174e37b850093ff925eeb900`
(also published as `ps3dev-linux-X64.tar.gz.sha256` beside it). CI downloads
this archive, verifies the checksum before extracting, and therefore builds
with the same tested toolchain as the hardware runs.

Before configure, CI runs `tools/ps3-toolchain-info.sh`: it prints the release
marker, `ppu-g++` version and `$PS3DEV/build.txt` when present, compares the
PSL1GHT/ps3libraries commits with the pins above, and emits an advisory
`::warning::` on a mismatch or when `build.txt` is missing. The hosted
`nightly-2026-06-16` archive carries `build.txt` and matches both pins, so CI
reports matching pins without warnings. Run it on any toolchain with:

```sh
sh tools/ps3-toolchain-info.sh "$PS3DEV" f649a08 b2efde5
```

Toolchain upgrade status (checked 2026-12-22): upstream PSL1GHT is 75 commits
ahead at `57d5fc4`, and ps3libraries is at `f671e115`. Newer PSL1GHT replaces
`cgcomp`/NVIDIA Cg with `rsx-cgc` and changes `rsx_program.h`/librsx. This
project still uses `cgcomp` in `tools/ps3-shaders.sh`, and the committed shader
blobs are cgcomp output. The upgrade is therefore **not merged yet**: the
toolchain is an external installation that this repository never modifies, and
switching it is a separate compatibility task — install the new ps3dev/PSL1GHT,
port the shader rebuild to `rsx-cgc`, regenerate/revalidate the shader blobs,
and re-run the PS3 build and hardware checks. Until then, use the tested
versions above.

Install **ps3dev/PSL1GHT** and make sure these exist:

- `$PS3DEV/ppu/bin/ppu-gcc`, `ppu-g++`, `ppu-ar`, `ppu-ranlib`, `ppu-strip`
- `$PSL1GHT/ppu/include` and `$PSL1GHT/ppu/lib` (PSL1GHT headers, `librsx`,
  `libgcm_sys`, `libsysutil`, `liblv2`, ...)
- Packaging tools in `$PSL1GHT/bin`: `pkg`, `make_self_npdrm`, `sfo`,
  `package_finalize`, `sprxlinker`, `fself`
- `cgcomp` (only needed when regenerating shaders)

The project reads the toolchain only from the environment; nothing under
`$PS3DEV` is modified.

```sh
export PS3DEV=/usr/local/ps3dev
export PSL1GHT="$PS3DEV"
export PATH="$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PATH"
```

Useful upstream links: [ps3dev](https://github.com/ps3dev/ps3dev) and
[PSL1GHT](https://github.com/ps3dev/PSL1GHT). Toolchain/firmware files are not
included in this repository.

### 2. Clone

```sh
git clone --recurse-submodules https://github.com/Yrikonchik/xray-ps3.git
cd xray-ps3
```

If you cloned without submodules:

```sh
git submodule update --init --recursive
```

### 3. Configure and build

`-DCMAKE_TOOLCHAIN_FILE` must be an absolute path.

```sh
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF

cmake --build build/ps3-openxray5 --target ps3_demo -j"$(nproc)"
```

Output (paths are relative to the repository root):

```text
openxray/bin/ppc64/Release/ps3_demo            (ELF)
openxray/bin/ppc64/Release/ps3_demo.self       (CEX-style self)
openxray/bin/ppc64/Release/ps3_demo.fake.self  (HEN/CFW)
openxray/bin/ppc64/Release/ps3_demo.pkg        (unfinalised package)
openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg (installable package)
```

`pkg` can exit 0 even when packaging silently failed. Verify the EBOOT is
present:

```sh
pkg -l openxray/bin/ppc64/Release/ps3_demo.pkg | grep EBOOT
```

Other targets built by the same configuration:
`ps3_xrcore_link_test`, `ps3_engine_link_test`, `ps3_input_test`,
`ps3_renderer_test`, `ps3_rsx_renderer_test`, `ps3_rsx_geom_test`,
`ps3_rsx_dds_test`, `ps3_rsx_sky_test`, `ps3_rsx_level_test`, `ps3_sdl_test`,
`ps3_rsx_clear_test`, `ps3_fs_test`, `ps3_geom_test`,
`ps3_tex_test`, `ps3_audio_test`, `ps3_audio_mix_test`, `ps3_sound_test`.
`ps3_input_test` links the real xrEngine `CInput` object path with the PS3 SDL
backend, creates its own `/dev_hdd0/tmp/xrtest/inputtest.ltx` tree, runs an
8 s input loop and logs `IR_OnController*`/keyboard/mouse callbacks to
`/dev_hdd0/tmp/ps3_input_test.log`.
`ps3_renderer_test` exercises the headless `RendererModule`/`IRender`/
`IRenderFactory` stub through `CEngineAPI::CreateRendererList`, SetupEnv,
window flags and device create/frame/destroy calls (log:
`/dev_hdd0/tmp/ps3_renderer_test.log`); no RSX rendering yet.
`ps3_rsx_renderer_test` exercises the real PS3 RSX renderer module
(`ps3/render/rsx_renderer.cpp`, mode `renderer_ps3_rsx`, `BackendAPI::PS3`):
PSL1GHT video mode + RSX context, two display buffers + depth buffer, 120
`Begin/Clear/End` frames with VSync flips and a `Reset`, then RSX teardown
(log: `/dev_hdd0/tmp/ps3_rsx_renderer_test.log`).
`ps3_rsx_geom_test` exercises the shared RSX pipeline
(`ps3/render/rsx_pipeline.cpp` + original `ps3/render/shaders/basic.*`):
uploads a 20-byte float3/float2 quad and a 16x16 A8R8G8B8 texture, draws 120
frames through the RSX renderer module, then checks five framebuffer readback
pixels (log: `/dev_hdd0/tmp/ps3_rsx_geom_test.log`).
`ps3_rsx_dds_test` exercises `ps3/render/rsx_texture2d.cpp`: uploads a
synthetic two-level DXT1 DDS (plus a truncated-chain level-0 fallback), draws
the basic quad for 120 frames and checks five readback pixels (log:
`/dev_hdd0/tmp/ps3_rsx_dds_test.log`).
`ps3_rsx_sky_test` exercises cubemap DDS upload and the proper-port R1 sky
pass (`rsx_texture2d.cpp`, `rsx_sky.cpp`, `shaders/sky.*`,
`shaders/sky_blend.*`): uploads two synthetic 32x32 DXT1 six-face cubemaps,
checks the centre pixel for each of the six world axes, checks two-cube
`lerp` blending at weight 0.5 on all six faces plus weight 0/1 endpoints,
also initializes `CloudPipeline` with two synthetic 2D cloud textures and
checks the `clouds.blend` two-texture midpoint, then renders 120 frames at
1280x720 (log: `/dev_hdd0/tmp/ps3_rsx_sky_test.log`).
`ps3_rsx_level_test` loads `l01_escape` `level`/`level.geom` through xrCore,
uploads all buffers with `ps3/render/rsx_level.cpp`, uploads diffuse + sun/hemi
lightmap DDS textures, portal-culls/scissors the MT0/MT2 visuals and draws them
with the R1-style level+fog programs (`rsx_level_pipeline.cpp`), applying
material blend/alpha-test rules, diffuse detail maps from `textures.ltx` and a
back-to-front transparent pass. MT2 progressive visuals are one draw each and
the renderer picks their per-visual OGF_SWIDATA LOD window every frame with the
engine `visual_lod`/`swi_window_for_lod` curve; MT0 visuals stay batched by
vertex buffer/shader/sector, but each visual keeps its index sub-range in the
merged buffer so per-visual SSA discard and frustum culling can coalesce the
surviving ranges into draws. It also resolves the ShoC `[weathers] default`
cycle in `system.ltx` (09:00 preset plus the next timed preset, blended at
weight 0.5 with old-style `sky_color` halving) and draws the two blended
six-face sky cubemaps first each frame through `rsx_sky.cpp`; level/tree fog
uses the blended `fog_color` x1.1 with the density/distance relation at a
0.7 x extent orbit scale (near 143.8 m / far 1675.3 m on l01_escape). The
optional cloud pass (`CloudPipeline` in `rsx_sky.cpp`, shaders
`clouds.*`/`clouds_blend.*` -> `sky_shaders.c`) parses `clouds_texture` /
`clouds_color` / `clouds_rotation` from the same weather section, uploads the
preset cloud texture(s), and draws the R1 hemisphere cloud dome with two
scrolling tiled layers, two-texture weather blending and alpha blending after
the sky cube; the level test scales the engine `(10, 0.4, 10)` dome 20x
(`dome_scale`) so its 8 m top clears the test's 5 m near plane (see
`CURRENT.md`). MT7/MT11
instanced tree/prop visuals are loaded by `rsx_trees.cpp` (unique model repack
with `repack_tree_vertices`, full shared model indices with per-instance MT11
`fsL_SWIS` LOD-window selection, per-instance OGF_TREEDEF2 transform, flora
lighting constants and an optional per-instance dynamic point light folded into
the lighting bias) and drawn through `shaders/tree.*` with R1 flora lighting,
weather fog and alpha cut-out; per-instance sector, frustum and engine SSA
(`r__ssa_discard 3.5`) culling is applied. A static bake
(`TreeBakeSettings`, 16 MiB vertex budget) pre-transforms repeated small tree
models into world-space 32-byte `BakedTreeVertex` chunks with precomputed R1
flora lighting and Morton-ordered instances, drawn through `tree_baked.vcg` by
coalescing contiguous visible instance runs; unbaked models keep the instanced
path (baked instances are static and do not use the wind variants). Tree bark
detail uses a separate `tree_dt` program pair with `textures.ltx` detail maps,
selected per instance within the engine `r__dtex_range` (50 m); the untimed
detail preflight also exercises it. Flora wind uses `tree_wind`/`tree_dt_wind`
vertex-program variants (R1 cyclic wave with the tree vertex fraction) selected
when the screen-space motion bound reaches 0.5 px, with the detail preflight
forcing wind on; the timed far-orbit pass uses the static programs. The level
pipeline has a 4-sampler detail program and a 3-sampler base program; draw
groups whose bounds lie beyond the engine `r__dtex_range` (50 m) use the base
program, and an untimed detail-preflight frame exercises the detail program on
the same scene. The timed 60-frame loop is followed by a 16x9 readback grid
check (log: `/dev_hdd0/tmp/ps3_rsx_level_test.log`).
`ps3_sdl_test` exercises the PS3 SDL event queue/gamecontroller, keyboard and
mouse backend over `ioPad`/`ioKb`/`ioMouse`, display-mode queries and window
state events for 10 s (logs to `/dev_hdd0/tmp/ps3_sdl_test.log`); the SDL stub
still has no RSX/GL context or graphics surface.
`xrEngine` now compiles and links on PS3 (`xrEngine.a` + `xrScriptEngine.a`):
the PS3 Externals build includes `xrLuaFix`, `xrLuabind`, the ImGui core and
the real Theora portlib, with a PS3-STUB Lua C API (`ps3/lua/lua_ps3_stub.c`)
standing in for the unavailable PPC64 LuaJIT. `ps3_engine_link_test` links
both engine archives whole-archive and logs to
`/dev_hdd0/tmp/ps3_engine_link_test.log` (perlin noise, empty event queue and
the Lua stub; no device/gameplay bring-up, and no Lua script runs yet). Running
the real engine still needs a PPC64 big-endian Lua interpreter, a real SDL
window/input/event backend, and `CRenderDevice`/renderer-module bring-up.
`ps3_audio_test` is a standalone PSL1GHT libaudio bring-up program (440 Hz
stereo sine, logs to `/dev_hdd0/tmp/ps3_audio_test.log`); `ps3_audio_mix_test`
resamples a 24 kHz mono PCM16 source through `PcmVoice`/`PcmRing` into the
48 kHz stereo sink and logs to `/dev_hdd0/tmp/ps3_audio_mix_test.log`.
`ps3_sound_test` links the real `xrCore` + `xrSound` with the PS3 libaudio
backend and plays an embedded synthetic Ogg Vorbis tone (log:
`/dev_hdd0/tmp/ps3_sound_test.log`).

On PS3, `xrSound` now builds with its own libaudio backend (`ps3audio`) and the
installed Ogg/Vorbis portlibs. Building the entire OpenXRay game target is not
expected to succeed yet: the full game still depends on unported subsystems
(scripting interpreter, ODE physics, GameSpy, real SDL/renderer device path).

### 4. Rebuilding shaders (optional)

The compiled shader microcode is committed in
`ps3/demo/shaders/demo_shaders.c`, so a normal build does not need the Cg
toolkit. To regenerate it after editing `*.vcg` / `*.fcg`:

```sh
CG_LIB=/path/to/dir/with/libCg.so tools/ps3-shaders.sh
```

`cgcomp` comes from ps3dev; NVIDIA's `libCg.so` is not shipped with ps3dev.
The script sets `LD_PRELOAD` to `$CG_LIB/libCg.so` and writes `.vpo`/`.fpo`
intermediate files (ignored by Git) beside the sources. The raw Cg microcode is
generated output and is marked as such in `.gitattributes`.

### 5. Host self-tests (no PS3 hardware needed)

```sh
# DDS / cubemap / RSX layout parser
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/tex \
  tools/dds-selftest.cpp ps3/tex/dds.cpp ps3/tex/chain.cpp ps3/tex/rsx_texture.cpp \
  -o /tmp/dds-selftest && /tmp/dds-selftest

# Level / geometry parser
g++ -std=c++17 -O2 -Wall -Wextra \
  tools/geom-selftest.cpp ps3/geom/level_format.cpp ps3/geom/endian_swap.cpp \
  ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp ps3/geom/level_sounds.cpp \
  -o /tmp/geom-selftest && /tmp/geom-selftest

# Sector/portal graph + visibility traversal
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/geom \
  tools/portal-selftest.cpp ps3/geom/portal_graph.cpp ps3/geom/level_format.cpp \
  -o /tmp/portal-selftest && /tmp/portal-selftest

# Optional screenshot trigger parser + PNG encoder
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/demo \
  tools/screenshot-selftest.cpp ps3/demo/screenshot.cpp \
  -o /tmp/screenshot-selftest && /tmp/screenshot-selftest

# Audio PCM block layout / ring writer / voice mixer contract
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/audio \
  tools/audio-selftest.cpp ps3/audio/ps3_pcm.cpp ps3/audio/ps3_mix.cpp \
  -o /tmp/audio-selftest && /tmp/audio-selftest

# SDL event queue / PS3 pad -> SDL_GameController mapping
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/sdl/include/SDL2 -I ps3/sdl/src \
  tools/sdl-events-selftest.cpp ps3/sdl/src/sdl_ps3_events.c -pthread \
  -o /tmp/sdl-events-selftest && /tmp/sdl-events-selftest
```

`tools/portal-selftest.cpp` covers the shared portal graph and traversal
(`ps3/geom/portal_graph.cpp`: portal planes/spheres, sector adjacency,
components, frustum clipping/narrowing, SSA, facing, scissors, and sector
scene visual-tree mapping/cycles/bad child ids).

CI also runs bounded mutation fuzz harnesses under ASan/UBSan:

- `tools/geom-fuzz.cpp` covers `parse_level`/`parse_level_geometry` (compiled
  with `ps3/geom/level_format.cpp`, `ps3/geom/level_textures.cpp`,
  `ps3/geom/vertex_repack.cpp`, `ps3/geom/level_sounds.cpp` and
  `ps3/geom/portal_graph.cpp`) plus `parse_detail_associations`,
  `parse_level_sounds`, `build_portal_graph`/`traverse_portal_graph`,
  `repack_vertices` and `repack_tree_vertices`;
- `tools/tex-fuzz.cpp` covers DDS `parse_header`/`alpha_coverage`,
  `chain_layout`/`repack_chain` and `swap_payload` (include `-I ps3/tex`, build
  with `ps3/tex/dds.cpp`, `ps3/tex/chain.cpp` and `ps3/tex/rsx_texture.cpp`).

Both are built with `-fsanitize=address,undefined -fno-sanitize-recover=all` and
run with `--iterations 20000` in `.github/workflows/host-selftests.yml`. Each
run picks a fresh 64-bit seed by default (mixing `std::random_device`, clock/time
and CI run identifiers) and prints it at startup and completion:

```text
geom fuzz: seed 12345, 20000 iterations
geom fuzz: seed 12345, 20000 iterations completed
```

Replay any seed deterministically with `--seed 12345` (decimal or `0x` hex), or
ask for a new one explicitly with `--seed=random`. `--dump-corpus DIR` writes the
valid synthetic seeds (`geometry.bin`, `level.bin`, `detail.ltx`, `sounds.bin`
for geom; four `.dds` files for tex) for fuzzer use.

Optional coverage-guided libFuzzer target (clang/LLVM, host only; the g++
mutation steps above stay the always-on CI check):

```sh
clang++ -std=c++17 -g -O1 -fsanitize=fuzzer,address,undefined \
  -fno-sanitize-recover=all -I ps3/geom \
  tools/geom-fuzzer.cpp ps3/geom/level_format.cpp \
  ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp \
  ps3/geom/level_sounds.cpp ps3/geom/portal_graph.cpp -o /tmp/geom-fuzzer

g++ -std=c++17 -O2 -Wall -Wextra \
  tools/geom-fuzz.cpp ps3/geom/level_format.cpp ps3/geom/level_textures.cpp \
  ps3/geom/vertex_repack.cpp ps3/geom/level_sounds.cpp \
  ps3/geom/portal_graph.cpp -o /tmp/geom-fuzz
/tmp/geom-fuzz --dump-corpus /tmp/geom-corpus
/tmp/geom-fuzzer /tmp/geom-corpus -max_total_time=60
```

`LLVMFuzzerTestOneInput` feeds inputs to `parse_level_geometry()`,
`parse_level()`, `parse_detail_associations()`, `parse_level_sounds()`,
`repack_vertices()` and `repack_tree_vertices()`; the corpus is synthetic and
contains no game data.
`.github/workflows/host-libfuzzer.yml` runs this target weekly for 600 s
(manual dispatch defaults to 300 s) and uploads crash artifacts on failure.
The `/tmp/geom-corpus` directory is cached with an `actions/cache` prefix
(`geom-fuzzer-corpus-*`) and seeded each run by `--dump-corpus`, so
libFuzzer-added corpus units survive between runs while still starting from
the synthetic seeds:

```sh
gh workflow run host-libfuzzer.yml -f max_total_time=300
```

`tools/lzo-selftest.c` checks the LZO1X compressor/decompressor against the
host `liblzo2.so.2`; build instructions are in the file header.
`tools/level-verify.cpp` verifies a level against `level` / `level.geom` dumps
from a user-owned game installation; the dumps are not included.

### 6. Optional debug screenshots (`ps3-demo` / render tests)

`ps3_demo` and `ps3_rsx_level_test` can save their current framebuffer as an
uncompressed RGB PNG next to their log file on the PS3 (`<log>_<tag>.png`,
e.g. `/dev_hdd0/tmp/ps3_rsx_level_test_frame_30.png`). This is **off by
default**; enable it only for a build whose visual result you want to inspect:

```sh
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DXRAY_PS3_SCREENSHOTS=ON \
  -DXRAY_PS3_SCREENSHOT_TRIGGER="frame:30"
cmake --build build/ps3-openxray5 --target ps3_demo -j"$(nproc)"
```

`XRAY_PS3_SCREENSHOT_TRIGGER` is a comma-separated list; each trigger fires
once per run and writes one PNG (the render tests support `frame:N` and
`time:S`; `ps3_demo` also supports orbit `degree:D`). To enable the same debug
screenshots in the proper-port level test, configure with the same flags and
build target `ps3_rsx_level_test`; it writes `ps3_rsx_level_test_<tag>.png`
beside `/dev_hdd0/tmp/ps3_rsx_level_test.log`.

- `frame:N` — frame number counted from 0.
- `time:S` — seconds since the demo loop started.
- `degree:D` — camera orbit angle in degrees (`0` = start, `360` = one full
  orbit, about 25.13 s at the demo's 0.25 rad/s).

Examples: `frame:30`, `time:5.5`, `degree:180`, or
`frame:30,degree:180,time:12.5`. The PNG is written beside the chosen log
path, e.g. `/dev_hdd0/tmp/ps3_demo_frame_30.png` (or next to the USB/current
directory log fallback). A 1280x720 PNG is about 2.8 MB; taking a screenshot
stalls that frame briefly, so leave the option off for normal runs. The log
prints `[ps3] screenshot: enabled, ...` and `[ps3] screenshot: <path> ...`.

### 7. Fetching logs and screenshots over FTP (debug helper)

`tools/ps3-fetch.py` is an optional **host-side** helper that pulls the console
logs and screenshot PNGs from the PS3's FTP server (webMANftpd or any anonymous
FTP server; the same connection FileZilla uses). It is not compiled into the
game and has no effect on normal/public builds. It needs only Python's standard
library:

```sh
# Set PS3_FTP_HOST or pass --host (port 21, anonymous login by default);
# output defaults to <XDG download dir>/xray-ps3-logs
PS3_FTP_HOST=<your-ps3-ip> tools/ps3-fetch.py

# List what would be fetched without writing anything
PS3_FTP_HOST=<your-ps3-ip> tools/ps3-fetch.py --dry-run

# Override the PS3 address / output folder explicitly
tools/ps3-fetch.py --host <your-ps3-ip> --out ~/some-folder

# Custom scan: any remote directory and filename globs
tools/ps3-fetch.py --host <your-ps3-ip> \
  --remote /dev_hdd0/tmp --match '*.log' --match 'ps3_demo_*.png'
```

By default it fetches `ps3_*.log` and `ps3_*.png` from
`/dev_hdd0/tmp` (plus the `/dev_usb000` and `/dev_usb001` log/screenshot
fallbacks) and `*.log` from `/dev_hdd0/tmp/xrtest/_appdata_/logs`. Each run is
saved as `out/history/<timestamp>/` with a `manifest.json` (remote paths, sizes,
SHA-256, remote mtimes), and only the newest `--keep` snapshots are retained
(default **3**). The newest logs are also copied to the output root and PNGs to
`out/screenshots/` for convenient working paths; a state file ensures stale
files placed by the script are replaced without touching manual files.

Host self-test (no console needed): `python3 tools/ps3-fetch.py --self-test`.
Options `--port`, `--user`, `--password`, `--active`, `--timeout`, `--keep` and
environment variables `PS3_FTP_HOST`, `PS3_FTP_PORT`, `PS3_FTP_USER`,
`PS3_FTP_PASSWORD` and `PS3_FETCH_OUT` cover non-default setups. Do not commit
fetched logs, screenshots or credentials.

### 8. Automatic package upload after build (`ps3-demo` debug feature)

`tools/ps3-upload-pkg.py <package>` uploads one local `.pkg` over the same FTP
connection and overwrites the remote file (default destination
`/dev_hdd0/packages/<local basename>`). It uses `STOR`, then verifies the remote
size; `--dry-run`, `--remote-dir`, `--remote-name` and `--self-test` are
available, and the host/port/user/password options match section 7.

```sh
tools/ps3-upload-pkg.py openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg
python3 tools/ps3-upload-pkg.py --self-test
```

To upload the finalized package automatically after a successful `ps3_demo`
build, configure the build with the opt-in CMake option:

```sh
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DXRAY_PS3_PKG_UPLOAD=ON
```

Set the target with `XRAY_PS3_PKG_UPLOAD_HOST` (required when
`XRAY_PS3_PKG_UPLOAD=ON`; configuration fails with a clear error if it is
unset). Port `21` and remote directory `/dev_hdd0/packages` can also be
overridden with `XRAY_PS3_PKG_UPLOAD_PORT` and `XRAY_PS3_PKG_UPLOAD_DIR`. The upload runs after
`package_finalize`, only when `ps3_demo` is actually rebuilt/packaged, and a
failed FTP connection/upload fails the build; turn the option OFF for offline
or public builds. The default is **OFF**, so normal builds are unchanged. For
public builds, leave both `XRAY_PS3_SCREENSHOTS` and `XRAY_PS3_PKG_UPLOAD`
OFF and build separately after testing.
