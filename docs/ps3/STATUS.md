# PS3 port - status log

Running log for the OpenXRay -> PlayStation 3 port. Newest entries at the bottom.
One entry per completed step: what works, what is stubbed, what is blocked.

## 2026-10-21 - Environment / repo verification

Checked, nothing built yet (milestone 1 still open).

Works:
- Toolchain: `PS3DEV`/`PSL1GHT` = `/usr/local/ps3dev`, on `PATH`.
  `ppu-gcc`/`ppu-g++`/`spu-gcc` are GCC 7.2.0.
- `$PS3DEV/ppu_rules` exists and pulls in `base_rules` + `data_rules`
  (`$PS3DEV/ppu/include`, `$PS3DEV/ppu/lib`); `librsx.a`, `libgcm_sys.a`,
  `libsysutil.a`, etc. present. `rsx.h` at `$PS3DEV/ppu/include/rsx/rsx.h`.
- PSL1GHT samples are installed at `/usr/local/ps3dev/build/PSL1GHT/samples`
  (`graphics`, `sys`, `input`, `spu`, ...) - reference for Makefiles.
- Host tools: `make` 4.4.1, `gcc`/`g++`, `python3`, `git`, `pkg-config`.
  Host is **Fedora 44 KDE (Plasma, Wayland)**; packages come from `dnf`.
- `cmake` 4.3.0 and `ninja` 1.13.2 are now installed (`/usr/bin`) and can be
  used for configuration.
- Smoke test: `ppu-g++ -std=c++17 -O2` compiles and statically links a
  `std::vector`/`std::string`/`std::make_unique` program to a valid
  big-endian PowerPC ELF (`ELF 64-bit MSB ... PowerPC`), so C++17 and the
  static libstdc++ are usable without extra flags.

Blocked / not available:
- Nothing at the moment.

Notes:
- `cmake_minimum_required(VERSION 3.23)` in `openxray/CMakeLists.txt` is fine
  under CMake 4.3 (CMake 4 dropped compatibility with < 3.5 only). Some
  `Externals/*` declare 3.5 or older, but they are not on the PS3 path.
- `opencode.json` had `model`, `small_model` and the `build` agent pointed at
  `opencode/deepseek-v4-flash-free`, which is not a valid model id; changed to
  `opencode/deepseek-v4.1-flash-free`. `opencode/nemotron-3-ultra-free` is valid.
- `docs/ps3/*.md` is in `opencode.json` `instructions`, so this file is
  loaded into every session.
- An empty root `STATUS.md` exists; left in place by decision (this file is
  the real log).
- Empty `ps3/`, `cmake/`, `tools/` are not tracked by git (git cannot store
  empty dirs); they will be tracked once they hold real files.
