# Contributing

Contributions are welcome, but this is an experimental hardware port with a
few hard rules.

## Before you start

- Read [README.md](README.md) and [BUILDING.md](BUILDING.md) for setup/build
  instructions, and [docs/ps3/BRANCHES.md](docs/ps3/BRANCHES.md) for the branch
  model.
- **Never commit game data, SDK files, firmware, encryption keys, saves,
  screenshots/logs containing private data, or other copyrighted assets.**
  Use a gitignored folder and your own legally owned copy of the game.
- Keep changes small and build after every change. For PS3 behaviour, describe
  the hardware test and the measured numbers in the current month's log
  (`docs/ps3/log/YYYY-MM.md`) and update `docs/ps3/CURRENT.md` if current state
  or next step changed.
- Do not invent PSL1GHT/RSX/GCM APIs: check the headers under `$PS3DEV` and
  cite them.
- The PS3 is big-endian and uses a 64-bit LP64 ABI (`sizeof(void*) == 8`;
  see `ps3/smoke/smoke_lib.h`), but has tiny physical memory pools (256 MB
  system + 256 MB video). Do not truncate pointers to 32-bit integers; call
  out endianness and memory budgets in changes that touch either.

## Issues and pull requests

- Open a GitHub issue for code problems — bugs, missing hardening, build/CI
  gaps, or risky code — with the affected file/behaviour, suggested fix, and
  how to verify it.
- Do not open issues for documentation-only changes; commit those directly.
- Reference the fixing issue in the commit message (e.g. `Fixes #N`) and note
  what was tested before closing it.

## Branches and submodules

- `master` is the proper port branch: shared parsers, platform code, and
  upstream patches that are correct for every platform.
- `ps3-demo` is the time-boxed demonstration branch. Demo shortcuts belong
  here, marked with `// PS3-DEMO:` and listed in `docs/ps3/DEMO.md`.
- `ps3-demo` merges `master` into itself; `master` is not merged from
  `ps3-demo`.
- `openxray/` is a submodule pinned to the `ps3` branch of the OpenXRay fork.
  Keep the submodule pointer identical on both branches. Changes inside it are
  committed on the fork's `ps3` branch first, then the updated pointer is
  committed in this repository.

## Building and testing

See [BUILDING.md](BUILDING.md) for configure/build commands and host
self-tests (including the ASan/UBSan mutation fuzz harnesses in
`BUILDING.md`). At minimum, run the host self-tests affected by your change:

```sh
g++ -std=c++17 -O2 -Wall -Wextra -I ps3/tex \
  tools/dds-selftest.cpp ps3/tex/dds.cpp ps3/tex/chain.cpp ps3/tex/rsx_texture.cpp \
  -o /tmp/dds-selftest && /tmp/dds-selftest
g++ -std=c++17 -O2 -Wall -Wextra \
  tools/geom-selftest.cpp ps3/geom/level_format.cpp ps3/geom/endian_swap.cpp \
  ps3/geom/level_textures.cpp ps3/geom/vertex_repack.cpp ps3/geom/level_sounds.cpp \
  -o /tmp/geom-selftest && /tmp/geom-selftest
```

PS3 hardware behaviour cannot be tested on a PC. Say what was tested on the
console and what was only built/host-checked.

## AI-assisted changes

AI assistance is allowed and this project uses it heavily (see the README
disclosure). If you use AI to produce code or documentation:

- review and understand the change before submitting;
- test it as far as you can;
- do not paste private data, credentials, or copyrighted game content into an
  AI tool;
- mention substantial AI assistance in the pull request description so the
  review and provenance stay honest.

## Code and asset rules

- **No emoji in code.** Never use emoji in source code, build scripts, or code
  comments. Emoji are allowed sparingly in prose documentation such as
  `README.md`, but keep their use minimal.
- **No AI-generated images or videos.** Never generate, add, or commit
  AI-generated images or videos in this project, including temporary,
  placeholder, or stub UI assets. All project imagery and video must be
  authored without generative AI; do not use image/video generation tools for
  this project.

## Licensing

By contributing, you agree that your original contributions are licensed under
the repository's MIT License (see [LICENSE](LICENSE)). Do not contribute code
you cannot license this way; identify third-party code and its license in
[CREDITS.md](CREDITS.md) and update `NOTICE`-style information as needed.

## Style

Match the surrounding code: C++17 for host tools, conservative C++ for the
PS3 target, comments that state the measured reason for a decision, and no
private local paths in committed files.
