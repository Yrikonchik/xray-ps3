# OpenXRay on PlayStation 3

<h2 align="center">⚠️ AI USE DISCLOSURE</h2>

> **This repository was built with substantial AI assistance.** Most of the
> code, build files, documentation, and measurements in this project were
> written or edited by AI coding agents (OpenCode, primarily DeepSeek V4.1
> Flash), working under a human maintainer who set the goals, ran the hardware
> tests, and is responsible for the published result. AI-generated content can
> be wrong; review and test it before relying on it. See
> [CREDITS.md](CREDITS.md) for the tools and third-party projects involved.

An experimental, incremental port of [OpenXRay](https://github.com/OpenXRay/xray-16)
(the S.T.A.L.K.E.R. engine) to PlayStation 3 homebrew. The project is a
research/demo effort, **not a playable game** and **not affiliated with GSC Game
World**.

On the `ps3-demo` branch, the current demo parses a real `l01_escape` level
from a user-owned copy of *S.T.A.L.K.E.R.: Shadow of Chernobyl*, uploads its
geometry and textures to the RSX, and draws it with baked lightmaps, instanced
trees, alpha blending, weather fog, and the R1 sky cubemap. It runs on a retail
PS3 with HEN/CFW and is measured step by step; the full running log is in
[`docs/ps3/STATUS.md`](docs/ps3/STATUS.md).

The step-50a sky-brightness fix has been verified on hardware: the fixed
package's frame corner is `0xff6d83aa`, matching the host-predicted
`0xff6d82aa`. The PS3 fork has also been synced with upstream OpenXRay `dev`
through `2a8e51405` (see the newest `STATUS.md` entries for measured details).

## Status at a glance

| Milestone | State |
|---|---|
| 1. xrCore compiles and links with `ppu-g++` / PSL1GHT | Done |
| 2. Boots on a retail PS3 and logs to a file | Done |
| 3. Video + RSX init, clear, flip | Done |
| 4. Filesystem and `.db` archive reading (LZO1X) | Done |
| 5. One level's geometry parsed and drawn on RSX | Done (`l01_escape`, 60 fps at the demo camera) |
| 6. Everything else | In progress: textured/lit demo, trees, fog, transparency, sky, pad-controlled orbit/free cameras, PS3 audio backend (`xrSound` compiles); no audio in the demo, physics, AI, or full gameplay yet |

What the demo does today:

- Parses `level` / `level.geom` with the shared `ps3/geom` reader, including
  endianness conversion for the RSX.
- Uploads the level's diffuse, sun and hemi lightmaps as DXT textures with
  their mip chains, using the RSX linear layout.
- Draws MT0/MT2 level visuals and MT7/MT11 trees with the R1 lighting/fog
  formulas derived from the X-Ray SDK, plus alpha-tested foliage and a separate
  transparent pass.
- Draws the real R1 `sky_19_cube` cubemap with the `sky2` rule and the engine's
  half-box sky UV projection, and uses the weather's real fog colour.
- Stubs: minimal SDL2, LZO1X-1 compressor/decompressor (LZO 999 is a stub),
  empty OpenAL/Ogg/Vorbis/Theora targets, and the unported engine subsystems.

## Demo controls (PS3 pad)

`ps3_demo` starts in the automatic orbit camera. If no controller input arrives,
it exits after 60 seconds (untouched/automated runs stay unchanged). The first
manual input stops auto-orbit and keeps the demo running until **Start**.

### Orbit camera (default)

| Input | Action |
|---|---|
| Left stick / D-pad left-right | Rotate orbit angle |
| Left stick / D-pad up-down | Raise/lower camera |
| Right stick Y | Zoom in/out |
| L1/L2 | Zoom out |
| R1/R2 | Zoom in |
| Square | Toggle auto-orbit |
| Cross | Reset to start angle/radius/height, auto-orbit on |
| Start | Exit |

### Free/player camera

Press **Triangle** to toggle between orbit and a near-ground free/player camera
(`l01_escape` spawn near the level centre; no collision or gravity).

| Input | Action |
|---|---|
| Left stick / D-pad | Move forward/back/strafe (horizontal, yaw-relative) |
| Right stick | Look yaw/pitch (pitch clamped to +/-85 deg) |
| R1 / L1 | Ascend / descend |
| R2 / L2 | Fast (x8) / slow (x0.25) movement |
| Cross | Reset to spawn position/yaw/pitch |
| Triangle | Return to the orbit camera |
| Start | Exit |

Both camera modes are implemented in `ps3/demo/main.cpp`; the demo shortcut
entries are in [`docs/ps3/DEMO.md`](docs/ps3/DEMO.md) (entries 5 and 27).

Branch note: `master` is the proper port branch (shared work), while the latest
demo work is on `ps3-demo`. Both branches use the same `openxray` submodule
commit. If your clone is not already on `ps3-demo`:

```sh
git checkout ps3-demo
git submodule update --init --recursive
```

See [`docs/ps3/BRANCHES.md`](docs/ps3/BRANCHES.md), [`docs/ps3/DEMO.md`](docs/ps3/DEMO.md)
and [`docs/ps3/STATUS.md`](docs/ps3/STATUS.md) for the design rules, demo
shortcuts, and measured history.

## Repository layout

| Path | Purpose |
|---|---|
| `openxray/` | OpenXRay source, pinned as a submodule to a fork's `ps3` branch |
| `ps3/` | PS3 platform layer, stubs, geometry/texture readers, demo, tests |
| `cmake/ps3-toolchain.cmake` | CMake cross-compilation toolchain for `ppu-g++` |
| `tools/` | Host-side self-tests, level verifier, shader rebuild and smoke scripts |
| `docs/ps3/` | Running status log, branch rules, demo shortcut list, ideas portfolio (`IDEAS.md`) |
| `build/` | Local build output (ignored, not in the repository) |

### The `openxray` submodule

`openxray/` is not stock upstream OpenXRay: it is a fork with a `ps3` branch
containing the PS3 platform header, libc/threading shims, big-endian `.db`
reader changes, and the LZO memory/stream fixes. The submodule URL is relative
(`../xray-16.git`), so the intended GitHub layout is:

```text
https://github.com/Yrikonchik/xray-ps3   <- this repository
https://github.com/Yrikonchik/xray-16    <- fork of OpenXRay with branch `ps3`
```

If you fork/rename either repository, update `.gitmodules` to point at your
OpenXRay fork and keep the submodule commit on the `ps3` branch.

## Environment setup

Tested on a Linux host (Fedora 44, KDE Plasma/Wayland) with CMake 4.3, Ninja
1.13, and GCC/ppu-gcc 7.2.0. A recent Linux host with CMake ≥ 3.23, Ninja, a
host C/C++ compiler, Python 3, and Git should work.

### 1. PS3 toolchain

The tested configuration is the **ps3dev release `nightly-2026-06-16`** with
`ppu-g++` **7.2.0**, **PSL1GHT `f649a08`**, and **ps3libraries `b2efde5`**.
That is the installation under `/usr/local/ps3dev` used for the builds and
hardware measurements in `docs/ps3/STATUS.md`.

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
`ps3_xrcore_link_test`, `ps3_rsx_clear_test`, `ps3_fs_test`, `ps3_geom_test`,
`ps3_tex_test`, `ps3_audio_test`, `ps3_audio_mix_test`, `ps3_sound_test`.
`ps3_audio_test` is a standalone PSL1GHT libaudio bring-up program (440 Hz
stereo sine, logs to `/dev_hdd0/tmp/ps3_audio_test.log`); `ps3_audio_mix_test`
resamples a 24 kHz mono PCM16 source through `PcmVoice`/`PcmRing` into the
48 kHz stereo sink and logs to `/dev_hdd0/tmp/ps3_audio_mix_test.log`.
`ps3_sound_test` links the real `xrCore` + `xrSound` with the PS3 libaudio
backend and plays an embedded synthetic Ogg Vorbis tone (log:
`/dev_hdd0/tmp/ps3_sound_test.log`).

On PS3, `xrSound` now builds with its own libaudio backend (`ps3audio`) and the
installed Ogg/Vorbis portlibs. Building the entire OpenXRay game target is not
expected to succeed yet: `xrEngine` still depends on unported libraries and is
not part of the current milestone.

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
  ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp \
  -o /tmp/geom-selftest && /tmp/geom-selftest

# Optional screenshot trigger parser + PNG encoder
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/demo \
  tools/screenshot-selftest.cpp ps3/demo/screenshot.cpp \
  -o /tmp/screenshot-selftest && /tmp/screenshot-selftest

# Audio PCM block layout / ring writer / voice mixer contract
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/audio \
  tools/audio-selftest.cpp ps3/audio/ps3_pcm.cpp ps3/audio/ps3_mix.cpp \
  -o /tmp/audio-selftest && /tmp/audio-selftest
```

`tools/lzo-selftest.c` checks the LZO1X compressor/decompressor against the
host `liblzo2.so.2`; build instructions are in the file header.
`tools/level-verify.cpp` verifies a level against `level` / `level.geom` dumps
from a user-owned game installation; the dumps are not included.

### 6. Optional debug screenshots (`ps3-demo`)

`ps3_demo` can save its current framebuffer as an uncompressed RGB PNG next to
its log file on the PS3. This is **off by default**; enable it only for a
build whose visual result you want to inspect:

```sh
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DXRAY_PS3_SCREENSHOTS=ON \
  -DXRAY_PS3_SCREENSHOT_TRIGGER="frame:30"
cmake --build build/ps3-openxray5 --target ps3_demo -j"$(nproc)"
```

`XRAY_PS3_SCREENSHOT_TRIGGER` is a comma-separated list; each trigger fires
once, just before that frame is flipped, and writes one PNG:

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
# Defaults: host 192.168.0.103, port 21, anonymous login,
# output <XDG download dir>/xray-ps3-logs
tools/ps3-fetch.py

# List what would be fetched without writing anything
tools/ps3-fetch.py --dry-run

# Override the PS3 address / output folder
tools/ps3-fetch.py --host 192.168.0.103 --out ~/some-folder

# Custom scan: any remote directory and filename globs
tools/ps3-fetch.py --remote /dev_hdd0/tmp --match '*.log' --match 'ps3_demo_*.png'
```

By default it fetches `ps3_*.log` and `ps3_demo_*.png` from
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

It defaults to host `192.168.0.103`, port `21` and remote directory
`/dev_hdd0/packages`; override with `XRAY_PS3_PKG_UPLOAD_HOST`,
`XRAY_PS3_PKG_UPLOAD_PORT` and `XRAY_PS3_PKG_UPLOAD_DIR`. The upload runs after
`package_finalize`, only when `ps3_demo` is actually rebuilt/packaged, and a
failed FTP connection/upload fails the build; turn the option OFF for offline
or public builds. The default is **OFF**, so normal builds are unchanged. For
public builds, leave both `XRAY_PS3_SCREENSHOTS` and `XRAY_PS3_PKG_UPLOAD`
OFF and build separately after testing.

## Running on a PS3

The demo and test programs use these paths on the console:

- `/dev_hdd0/tmp/xrtest/fsgame.ltx` - an X-Ray `fsgame.ltx` describing your
  archive layout (`openxray/res/fsgame.ltx` is the upstream template; the
  minimal self-test copy is in `ps3/fstest/main.cpp`).
- `/dev_hdd0/tmp/xrtest/gamedata.db*` - the archives from your own legally
  owned copy of the game. `ps3_geom_test` and `ps3_demo` read `l01_escape` and
  its textures from these archives.
- Logs are written to `/dev_hdd0/tmp/ps3_demo.log` (with `/dev_usb000` /
  `/dev_usb001` / current-directory fallbacks).
- The packaged `.gnpdrm.pkg` is an unsigned NPDRM package for a console with
  HEN/CFW; install it through the XMB package manager or copy it to the usual
  package folder. It is not signed and is not intended for stock OFW.

**No game data is included or downloadable from this project.** You need your
own legally purchased copy of *S.T.A.L.K.E.R.: Shadow of Chernobyl*. The
`ps3_demo` hardcodes `l01_escape` and the `default_weather_09` preset and runs
for 60 seconds untouched, then exits cleanly; see
[Demo controls](#demo-controls-ps3-pad) above for the pad controls and free
camera.

`tools/ps3-smoke.sh` can run a test ELF under RPCS3 (a headless smoke check for
the link test). It requires an RPCS3 installation with official PS3 firmware
installed locally; firmware and game data are not part of this repository.

## Legal, credits and licensing

- **License:** Original code and documentation in this repository are released
  under the [MIT License](LICENSE). The `openxray/` submodule keeps its own
  [OpenXRay license](https://github.com/Yrikonchik/xray-16/blob/52056ded3303ef34c5ed4b7aa760a5c41d3ae822/License.txt) and upstream third-party notices;
  it is not relicensed by this repository.
- **OpenXRay:** Copyright © 2014-2025 OpenXRay and contributors; MIT License.
  OpenXRay is a fan-created derivative of the original X-Ray Engine.
- **GSC Game World:** *S.T.A.L.K.E.R.* and the X-Ray Engine are the work of
  GSC Game World. This project is **not affiliated with or endorsed by GSC Game
  World**. If you use or redistribute anything from a S.T.A.L.K.E.R. game, follow
  GSC's [EULA](https://www.gsc-game.com/eula/) and
  [Fan Content Creation Guidelines](https://www.gsc-game.com/guidelines/).
- **No game assets:** No S.T.A.L.K.E.R. levels, textures, models, sounds, game
  archives, X-Ray SDK 0.4 files, encryption keys, firmware, or savegames are
  included. (The `openxray/` submodule contains upstream OpenXRay sources and
  its own bundled third-party/SDK folders under its own license.)
- **Third-party notices:** SDL2, LZO, PSL1GHT/ps3dev, RPCS3, NVIDIA Cg/cgcomp,
  and the AI tooling used are credited in [CREDITS.md](CREDITS.md).

Contributions are welcome; please read [CONTRIBUTING.md](CONTRIBUTING.md)
before opening a pull request. In particular, do not commit game data, SDK
files, firmware, keys, or private/local paths.
