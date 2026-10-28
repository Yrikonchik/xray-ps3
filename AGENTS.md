# AGENTS.md — OpenXRay (S.T.A.L.K.E.R.: Shadow of Chernobyl) → PS3

## Goal
Port the OpenXRay engine to PlayStation 3 homebrew, in small verified steps.
This is a long, experimental project. The first milestone is NOT "the game runs".
It is "a minimal OpenXRay core compiles and links with the PS3 toolchain".

Milestones, in order. Do not skip ahead:
1. Core libraries (xrCore and its dependencies) compile with `ppu-gcc` / `ppu-g++`.
2. A test ELF/SELF boots on the PS3 and logs to a file or TTY.
3. Stub renderer: window/RSX init, clear screen, present.
4. Filesystem + archive (.db) reading works on PS3.
5. Load one level's geometry with a basic renderer (no deferred lighting).
6. Everything else (A-Life, sound, input, performance, SPU offload).

## Toolchain (default ps3dev paths)
```
export PS3DEV=/usr/local/ps3dev
export PSL1GHT=$PS3DEV
export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
```
- The toolchain is installed outside the project (default `/usr/local/ps3dev`). **Never create, edit or delete files under `$PS3DEV`.** All project work happens in `<repo>/`. The project finds the toolchain only through `$PS3DEV`/`$PSL1GHT`.
- Compilers: `ppu-gcc`, `ppu-g++`, `spu-gcc`. Check `ppu-g++ --version` before assuming any C++ standard or library feature.
- If a build fails because `PS3DEV` is unset, tell me. Do not hardcode other paths.
- PSL1GHT headers/libs live under `$PS3DEV` (likely `$PS3DEV/ppu/include` and `$PS3DEV/ppu/lib`). Locate them with `find "$PS3DEV" -name rsx.h` rather than guessing.
- PSL1GHT projects use Makefiles that include `$(PSL1GHT)/ppu_rules`. Copy the structure of a real PSL1GHT sample Makefile; do not invent one from memory.
- OpenXRay itself uses CMake. For the PS3 build, create `cmake/ps3-toolchain.cmake` that points at `ppu-gcc`/`ppu-g++` (generic system, cross-compiling).

## Repository layout (create as needed)
Project root: `<repo>/`, a local-only git repo (see Git). Paths below are relative to it.
- `AGENTS.md`, `opencode.json`, `.gitignore` : project root files.
- `openxray/`  : upstream OpenXRay source, added as a git submodule. Treat as a vendor tree. Prefer `#ifdef PS3` patches kept small and isolated over rewriting upstream files.
- `ps3/`       : all PS3-specific code (platform layer, RSX renderer, input, file I/O).
- `cmake/`     : toolchain files.
- `tools/`     : host-side scripts (asset/shader conversion). These run on the PC, not the PS3.
- `docs/ps3/`  : notes. `docs/ps3/STATUS.md` is the running log (see Workflow).

## Reference data outside the repo (never commit it)
- `/usr/local/Xray_sdk_0.4/` - an installed X-Ray SDK 0.4. It is the reference
  for anything the vendor tree does not carry as source:
  - `gamedata/shaders/r1/*.vs|*.ps|*.s` and `gamedata/shaders/shared/common.h`:
    the R1 shader sources (the level pass, flora/tree lighting, fog, lightmaps),
  - `gamedata/shaders.xr`: the compiled shader definition database,
  - `gamedata/shaders_xrlc.xr`: the level compiler's material -> shader map,
  - `gamedata/config/weathers/*.ltx`: the environment presets (ambient,
    hemi_color, sun_color, sun_dir) the renderer feeds the shaders.
  Read from that path; record only **derived facts** (formulas, flags, constants)
  in `docs/ps3/`, and write our own shader code from them. Never copy SDK or game
  files into this repo, and never add game data anywhere tracked.


## Hard platform facts. Check every change against these
- **Big-endian.** The PS3 PPU is big-endian; OpenXRay and its data files assume little-endian. Any binary read/write, network, or file-format code needs an endianness decision. Flag it; do not silently ignore it.
- **32-bit pointers** in the PSL1GHT ABI. Do not assume `sizeof(void*) == 8`, and do not cast pointers to 64-bit ints casually.
- **Memory is tiny:** 256 MB system RAM and 256 MB video RAM, in separate pools. Every new large allocation needs a stated budget.
- **Old toolchain.** Do not assume modern C++ standard or library support. Compile a small test before relying on a feature.
- **Cell architecture:** one PPU core runs the main thread; SPUs need separate SPU programs. Do not try SPU work before milestone 6.
- **Graphics:** RSX via PSL1GHT's rsx library. DirectX/OpenGL-specific code in OpenXRay cannot be reused; a new renderer is required, and shaders need conversion to RSX-compatible programs. Learn the real API from PSL1GHT headers and samples.

## Workflow rules
1. **Never invent APIs.** For any PSL1GHT, RSX/GCM, SPU or libc function, grep the headers (or a PSL1GHT sample) first and cite the file. If you cannot find it, say so.
2. **Small steps.** One subsystem or one failing target per change. Build after every change, and report the exact compiler/linker error if it fails.
3. **Stub first.** Replace Win32/DirectX/OpenAL dependencies with minimal stubs that compile, then fill them in later. Mark stubs with `// PS3-STUB:` so they are greppable.
4. **Isolate platform code.** Use `#ifdef PS3` (or a dedicated `ps3/` file) so the tree still builds on PC.
5. **Keep the log.** After finishing a step, append a short dated entry to `docs/ps3/STATUS.md`: what works, what is stubbed, what is blocked.
6. **Ask before** adding dependencies, changing the build system, deleting files, or making design decisions with a memory or architecture impact. Offer the options and a recommendation.
7. **Plan vs build.** Use the `plan` agent for architecture, memory budgets and design questions. Use `build` for implementation. Use `ps3-reviewer` before declaring a milestone done.
8. If a task is too big for one pass, say so and propose a split. Do not produce a huge speculative patch.
9. **Context budget: the model declares 1M tokens** (DeepSeek V4.1 Flash,
   `deepseek-v4.1-flash`, `limit.context = 1000000`, output 384K), so the old
   200K wall is gone - but OpenXRay is larger than 1M too, and a long session
   costs money and gets less precise as it fills. Keep the habits: search first
   (grep/glob), then read only the line ranges you need; do not open huge files
   in full. Work one subsystem per session, and write findings to
   `docs/ps3/STATUS.md` so a fresh session can pick up from them. If a task would
   need several sessions, say so and split it instead of filling the window.

## Git (local only)
- This is a local repo with **no remote**, and it stays that way unless I say otherwise. Never add a remote and never push.
- At the start of a session, run `git status`. If there are uncommitted changes, tell me before starting new work so I can commit a known-good state.
- Do not commit on your own. When a step builds cleanly, propose a commit message and ask. Keep commits small: one step per commit.
- `openxray/` is a submodule. Edits inside it are committed inside the submodule, on a local branch named `ps3`. Then the updated submodule pointer is committed in the main repo. Ask before running any `git submodule` command.
- Keep `.gitignore` current. At minimum it must ignore: `build/`, `*.o`, `*.elf`, `*.self`, `*.pkg`, and any folder holding game data.
- Never run `git reset --hard`, `git clean`, or anything that can discard my uncommitted work. If something needs undoing, tell me what to run.

## Legal and safety
- Never add game assets, copyrighted data, or encryption keys/firmware to the repo, even though it is private. Keep test game data outside the repo, or in a gitignored folder if it must be inside. The port must work from a user's own legitimately owned copy of the game.
- Do not run `git push`, `git reset --hard`, `git clean`, `sudo`, or destructive deletes. These are blocked in `opencode.json` and must be done by me.
- Free models may train on prompts. Don't paste private data or personal tokens.

## Communication
- Be concise. Lead with what changed and whether it built.
- State uncertainty plainly. "I don't know, here's how to check" beats a confident guess.
