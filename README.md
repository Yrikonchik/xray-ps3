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
PS3 with HEN/CFW and is measured step by step; the current state is summarized
in [`docs/ps3/CURRENT.md`](docs/ps3/CURRENT.md) and the full history is in
[`docs/ps3/log/`](docs/ps3/log/).

The `ps3-demo` finish line (milestone 6) is verified on retail PS3 hardware:
geometry/textures/lighting, sky, weather fog, trees, transparency, pad-driven
orbit and free/player cameras, and PS3 `xrSound` audio (positional
`level.snd_static` loops plus weather `env_ambient` channels). The PS3 fork has
also been synced with upstream OpenXRay `dev` through `2a8e51405` (see the
current state and monthly logs for measured details).

## Scope and finish line

The project has two related targets:

- **`ps3-demo` (default branch)** is the time-boxed demo. Its finish line is a
  controllable `l01_escape` presentation on retail PS3 hardware: rendering the
  level with its textures, lighting, sky and weather; pad-controlled orbit and
  free/player cameras; working audio; stable measured frame rate; and every
  shortcut documented in `docs/ps3/DEMO.md`. It is explicitly **not** a
  playable full game: physics, A-Life, scripting, quests and the complete
  `xrEngine` loop are outside this finish line.
- **`master`** is the proper port: shared parsers, platform code and upstream
  patches without demo shortcuts, aimed at the longer-term OpenXRay port. The
  demo branch merges `master`; `master` never merges demo shortcuts back.

## Status at a glance

| Milestone | State |
|---|---|
| 1. xrCore compiles and links with `ppu-g++` / PSL1GHT | Done |
| 2. Boots on a retail PS3 and logs to a file | Done |
| 3. Video + RSX init, clear, flip | Done |
| 4. Filesystem and `.db` archive reading (LZO1X) | Done |
| 5. One level's geometry parsed and drawn on RSX | Done (`l01_escape`, 60 fps at the demo camera) |
| 6. `ps3-demo` finish line / PS3 audio | Done on `ps3-demo`: textured/lit level, trees, fog, transparency, sky, pad-controlled orbit/free cameras and `xrSound` audio in the demo; full `xrEngine`/gameplay/archiver work continues on `master` |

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
- Plays positional `level.snd_static` loops and weather `env_ambient` channels
  through the PS3 `xrSound` backend (dedicated libaudio feeder thread,
  128-block RAM mix queue, little-endian Ogg comment metadata).
- Stubs: minimal SDL2, empty OpenAL interface target (`xrSound` uses the PS3
  backend; Ogg/Vorbis/Theora and the ImGui core are real builds, and LuaJIT is
  replaced by a PS3-STUB Lua C API that does not execute scripts yet), and the
  unported engine subsystems. The PS3 LZO implementation covers LZO1X-1/999
  compression and dictionary-safe decompression (the 999/dictionary compress
  APIs emit standard dictionary-independent LZO1X streams).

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
| Right stick | Look yaw/pitch (stick right turns right; pitch clamped to +/-85 deg) |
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

See [`docs/ps3/BRANCHES.md`](docs/ps3/BRANCHES.md), [`docs/ps3/DEMO.md`](docs/ps3/DEMO.md),
[`docs/ps3/CURRENT.md`](docs/ps3/CURRENT.md), [`docs/ps3/log/`](docs/ps3/log/)
and [`docs/ps3/IDEAS.md`](docs/ps3/IDEAS.md) for the design rules, demo
shortcuts, current state, measured history and idea list.

## Repository layout

| Path | Purpose |
|---|---|
| `openxray/` | OpenXRay source, pinned as a submodule to a fork's `ps3` branch |
| `ps3/` | PS3 platform layer, stubs, geometry/texture readers, demo, tests |
| `cmake/ps3-toolchain.cmake` | CMake cross-compilation toolchain for `ppu-g++` |
| `tools/` | Host-side self-tests, level verifier, shader rebuild and smoke scripts |
| `docs/ps3/` | Current state (`CURRENT.md`), monthly logs (`log/`), branch rules, demo shortcuts (`DEMO.md`), ideas (`IDEAS.md`) |
| `BUILDING.md` | Toolchain pin, build/test commands and debug helper setup |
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

## Building and testing

See [BUILDING.md](BUILDING.md) for the tested toolchain pin, host setup, CMake
configure/build commands, shader rebuild instructions, host self-tests, FTP
helpers, and optional debug screenshot/upload flags.

Quick build with the pinned toolchain (after setting `PS3DEV`/`PSL1GHT` and
`PATH` as described in BUILDING.md):

```sh
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build build/ps3-openxray5 --target ps3_demo -j"$(nproc)"
```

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
