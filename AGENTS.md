# AGENTS.md — OpenXRay (S.T.A.L.K.E.R.) on PlayStation 3

Notes for AI/code agents and contributors working on this repository. See
`README.md` for the project overview, AI disclosure, and license; `BUILDING.md`
for build/test instructions; `docs/ps3/CURRENT.md` for the current state and
next step; and `docs/ps3/log/YYYY-MM.md` for the historical engineering log
(read on demand, not auto-loaded).

## Goal

Port OpenXRay to PlayStation 3 homebrew in small, verified steps. The first
milestone is not "the game runs" but "a minimal OpenXRay core compiles and links
with the PS3 toolchain", followed by booting, a stub renderer, filesystem/archive
reading, and one level's geometry on the RSX.

Milestones, in order:

1. Core libraries (`xrCore` and its dependencies) compile with `ppu-gcc` /
   `ppu-g++`.
2. A test ELF/SELF boots on the PS3 and logs to a file or TTY.
3. Stub renderer: window/RSX init, clear screen, present.
4. Filesystem + archive (`.db`) reading works on PS3.
5. Load one level's geometry with a basic renderer (no deferred lighting).
6. Milestone 6 / `ps3-demo` finish line: a controllable `l01_escape`
   presentation with level rendering, sky/weather, trees, pad-driven camera
   modes, working audio, stable measured frame rate, and documented demo
   shortcuts. Full gameplay (A-Life, physics, scripting, complete `xrEngine`)
   is outside the demo finish line and belongs to the long-term `master` port.

Milestones 1–5 and the milestone 6 `ps3-demo` finish line are closed and
hardware-verified; the long-term proper-port work (full `xrEngine`/gameplay,
archiver LZO 999, etc.) continues on `master`.

## Toolchain and build

The toolchain is external and is read only from the environment:

```sh
export PS3DEV=/usr/local/ps3dev
export PSL1GHT="$PS3DEV"
export PATH="$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PATH"
```

- Compilers: `ppu-gcc`, `ppu-g++`, `spu-gcc` (GCC 7.2.0 on the tested setup).
  Do not assume modern C++ standard-library features without checking.
- Tested toolchain: ps3dev `nightly-2026-06-16`, PSL1GHT `f649a08`,
  ps3libraries `b2efde5`. Upstream PSL1GHT is newer but replaces `cgcomp` with
  `rsx-cgc`; see `BUILDING.md` for the deferred upgrade plan and do not modify
  the external `$PS3DEV` installation.
- Never create, edit, or delete files under `$PS3DEV`/`$PSL1GHT`.
- PSL1GHT headers/libs live under `$PSL1GHT/ppu/include` and
  `$PSL1GHT/ppu/lib`. Locate headers with `find "$PS3DEV" -name ...` rather
  than guessing.
- CMake configuration and target commands are in `BUILDING.md`. `ps3_demo` and
  the test targets are the current build targets; the full game is not expected
  to link yet.

## Repository layout

- `AGENTS.md`, `opencode.json`, `.gitignore`, `.gitattributes` — repo metadata.
- `openxray/` — OpenXRay source as a git submodule, pinned to the `ps3` branch
  of the OpenXRay fork. Treat it as a vendor tree: prefer small `#ifdef PS3`
  patches over rewriting upstream files.
- `ps3/` — all PS3-specific code: platform layer, stubs, RSX helpers, geometry
  and texture readers, demo, tests.
- `cmake/` — cross-compilation toolchain files.
- `tools/` — host-side scripts, self-tests, verifiers, shader rebuild script.
- `docs/ps3/` — engineering notes. `CURRENT.md` is the current-state entry
  point, `log/YYYY-MM.md` holds the monthly history (search on demand; do not
  auto-load it), `DEMO.md` lists demo shortcuts, `BRANCHES.md` defines the
  branch rules.

## Reference data outside the repo (never commit it)

The port is developed against a locally installed X-Ray SDK 0.4 and the game
data from a legally owned copy of *S.T.A.L.K.E.R.: Shadow of Chernobyl*:

- `gamedata/shaders/r1/*.vs|*.ps|*.s` and
  `gamedata/shaders/shared/common.h` — R1 shader sources;
- `gamedata/shaders.xr` — compiled shader definition database;
- `gamedata/shaders_xrlc.xr` — level compiler material-to-shader map;
- `gamedata/config/weathers/*.ltx` — weather presets.

Read them locally, record only **derived facts** (formulas, flags, constants) in
`docs/ps3/`, and write original shader/code. Never copy SDK or game files into
this repository, and never commit game data anywhere.

## Hard platform facts

- **Big-endian.** The PS3 PPU is big-endian; OpenXRay and game files assume
  little-endian. Any binary read/write, network, or file-format code needs an
  explicit endianness decision.
- **64-bit LP64 pointers.** The PPU ABI has 64-bit pointers (`sizeof(void*) == 8`,
  `sizeof(long) == 8`, confirmed by `ps3/smoke/smoke_lib.h`). Do not assume
  32-bit pointers or truncate pointers to 32-bit integers.
- **Tiny memory:** 256 MB system RAM and 256 MB video RAM in separate pools,
  despite the 64-bit address space. Every large allocation needs a stated
  budget.
- **Old toolchain.** Do not assume modern C++ features; compile a small test
  before relying on one.
- **Cell architecture:** one PPU core runs the main thread; SPUs need separate
  SPU programs. Do not start SPU work before milestone 6.
- **Graphics:** RSX via PSL1GHT's `rsx` library. DirectX/OpenGL code in
  OpenXRay cannot be reused; a new renderer and RSX-compatible shaders are
  required.

## Workflow rules

1. **Never invent APIs.** Before using a PSL1GHT, RSX/GCM, SPU, or libc
   function, grep the installed headers or a PSL1GHT sample and cite the file.
   If you cannot find it, say so.
2. **Small steps.** One subsystem or one failing target per change. Build after
   every change and report exact errors.
3. **Stub first.** Replace Win32/DirectX/OpenAL dependencies with minimal
   stubs that compile, then fill them in. Mark stubs with `// PS3-STUB:`.
4. **Isolate platform code.** Use `#ifdef PS3` or a dedicated `ps3/` file so the
   upstream tree remains buildable on PC.
5. **Keep the log and current state.** After a step, append a short dated entry
   to the current month's `docs/ps3/log/YYYY-MM.md` (what works, what is
   stubbed, what is blocked), and update `docs/ps3/CURRENT.md` if the current
   state or next step changed.
6. **Ask before** adding dependencies, changing the build system, deleting
   files, or making design decisions with a memory or architecture impact.
7. **Verify before claiming.** Hardware behaviour is measured on the console;
   host checks go in `tools/` where possible. Do not claim a console result you
   did not run.
8. **Debug screenshots are opt-in.** A default `ps3_demo` build has no
   screenshot code. For visual changes or glitch hunts, configure with
   `-DXRAY_PS3_SCREENSHOTS=ON -DXRAY_PS3_SCREENSHOT_TRIGGER="frame:30"` (or
   `time:S`, `degree:D`; comma-separated) to save PNGs beside the PS3 log.
   Leave it off otherwise; do not commit screenshots or game images.
   To pull logs/PNGs to the PC, run `tools/ps3-fetch.py` (set the PS3 host via
   `--host`/`PS3_FTP_HOST`; keeps the last 3 snapshots under the XDG download
   dir; host-only debug helper, not compiled into the game). To auto-upload the
   finalized `ps3_demo.gnpdrm.pkg` to `/dev_hdd0/packages` after a successful
   build, configure with `-DXRAY_PS3_PKG_UPLOAD=ON` (default OFF; helper
   `tools/ps3-upload-pkg.py`). Keep public builds without the debug screenshot
   or package-upload options.
9. If a task is too large for one pass, propose a split instead of a large
   speculative patch.
10. **Context hygiene.** Search first (grep/glob), then read only the needed
    ranges. Keep current findings/next step in `docs/ps3/CURRENT.md` and put
    history in the current month's `docs/ps3/log/YYYY-MM.md` for the next
    session; do not inline the monthly logs into always-loaded context.
11. **Warn before console interaction.** Before doing anything interactive on
    the PS3 console (launching/installing packages, webMAN/XMB navigation or
    commands, pad/remote input, or anything that can disturb the user's
    session), tell the user first and wait if appropriate. Routine read-only
    FTP fetches and package uploads (`tools/ps3-fetch.py`,
    `tools/ps3-upload-pkg.py`) do not need a warning.
12. **No emoji in code.** Never use emoji in source code, build scripts, or
    code comments. Emoji are allowed sparingly in prose documentation such as
    `README.md`, but keep their use minimal.
13. **No AI-generated images or videos.** Never generate, add, or commit
    AI-generated images or videos in this project, including temporary or
    placeholder/stub UI assets. All project imagery and video must be authored
    without generative AI; do not use image/video generation tools for this
    project.

## GitHub issues

- Open an issue (`gh issue create`) for each code problem: bugs, missing
  hardening, build/CI gaps, risky code. Describe the affected file/behaviour,
  the suggested fix, and acceptance criteria.
- Do not open issues for documentation-only changes; commit those directly.
- Mention the issue in the fixing commit (e.g. `Fixes #N`) and close it with a
  short note about what was changed and tested once fixed.

## Branches and submodule

- `master` — the proper port: shared parsers, platform code, and upstream
  patches correct for every platform.
- `ps3-demo` — the time-boxed demo branch. Shortcuts are allowed here only,
  marked `// PS3-DEMO:` and listed in `docs/ps3/DEMO.md`.
- `ps3-demo` merges `master` into itself, never the other way around.
- `openxray/` is a submodule pinned to the `ps3` branch of the OpenXRay fork.
  Keep the submodule pointer identical on both branches. Changes inside it are
  committed on the fork's `ps3` branch first, then the updated pointer is
  committed here.

## Legal, safety, and AI

- Never add game assets, copyrighted data, SDK files, encryption keys,
  firmware, or savegames to the repo. The port must work from a user's own
  legally owned copy of the game.
- Do not paste private data, credentials, local paths, or personal information
  into committed files or AI prompts.
- Do not commit build artifacts, logs, shader `.vpo`/`.fpo` intermediates, or
  anything listed in `.gitignore`.
- AI-assisted development is central to this project (see README's AI use
  disclosure). Review AI output, test it, and be honest about what was verified.
- Do not run destructive git operations (`git reset --hard`, `git clean`, or
  history rewrites) on someone else's checkout without explicit permission.
