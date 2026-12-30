# PS3 port — current state

Last updated: 2026-12-30. This is the short session entry point and the only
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

## Verified state (as of 2026-12-30)

- Milestones 1–5 are closed: `xrCore` builds/links with `ppu-g++`/PSL1GHT,
  boots on retail PS3, RSX init/clear/flip works, `.db` archives/LZO read, and
  `l01_escape` geometry + textures render on the RSX.
- `ps3-demo` draws the level with diffuse/lightmap textures, tree lighting and
  detail, fog, alpha blending, the R1 sky cubemap with half-box UV projection,
  and pad-controlled orbit + free/player cameras. `ps3_demo` runs ~60 fps at
  the demo camera in measured runs; see the monthly logs for measurements.
- PS3 audio (milestone 6): Option B `xrSound` backend over libaudio is
  implemented. It uses synchronous PS3 Ogg prefill, mixes into a RAM scratch
  block, copies once into a 32-block (170.7 ms) libaudio ring, and starts the
  port only on the first active voice. `ps3_sound_test` plays the embedded
  1.5 s Ogg tone cleanly (~20/20 consecutive runs after a clean PS3 boot; see
  `log/2026-12.md` step 76f), and the final diagnostic-stripped build was
  re-run on hardware 2026-12-30 and logged `sound test passed` (91 frames,
  0 ring underruns). Audio is **not yet wired into `ps3_demo`**.
- Still unported/stubbed: full `xrEngine` gameplay, physics, A-Life, scripting,
  OpenAL compatibility (not needed for PS3 backend), LZO 999, and the rest of
  milestone 6's long-term scope.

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

Milestone 6: integrate `xrSound` into `ps3_demo` and/or add a dedicated audio
feeder thread for arbitrary game frame stalls (the current backend pumps from
the main 60 Hz render loop). Always update this file when current state or next
step changes, and append a dated entry to `log/YYYY-MM.md` for each completed
step.
