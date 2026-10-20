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

## 2026-10-21 - CMake toolchain file + first configure attempt

Works:
- `cmake/ps3-toolchain.cmake` written: `ppu-gcc`/`ppu-g++`, `CMAKE_SYSTEM_NAME
  Generic`, processor `ppc64`, flags taken from `$PS3DEV/ppu_rules`
  (`-mcpu=cell -mhard-float -ffunction-sections -fdata-sections`,
  `-I$PSL1GHT/ppu/include{/simdmath}`, `-D_GLIBCXX11_USE_C99_STDIO`,
  `-L$PSL1GHT/ppu/lib`). Reads paths only from `$PS3DEV`/`$PSL1GHT`.
- `ps3/smoke/` proves the toolchain file: `cmake` 4.3 + Ninja configures,
  builds `libsmoke_lib.a` and `ps3_smoke`, result is
  `ELF 64-bit MSB ... PowerPC ... statically linked`. Static asserts in
  `ps3/smoke/smoke_lib.h` confirm big-endian, 64-bit pointers, LP64,
  4-byte `wchar_t`. C++17 (`-std=gnu++1z`) works.
- Note: `-DCMAKE_TOOLCHAIN_FILE` must be an absolute path; CMake resolves a
  relative one against the build dir and fails.

Blocked:
- Configuring `openxray/` stops immediately in
  `cmake/XRay.Compiler.GNULike.cmake:37`:
  `Building with a gcc version less than 8.0 is not supported.`
  (ppu-g++ is 7.2.0).
- Next wall behind it: the same module runs, for every non-Windows host,
  `find_package(SDL2 2.0.18 REQUIRED)`, `OpenAL`, `Ogg`, `Vorbis`, `Theora`
  and `LZO` as `REQUIRED` - globally, not per target. None of them exist for
  ppu (`$PS3DEV/portlibs` is empty), so no configure can succeed without a
  decision on stubs vs ports.
- `xrCore` itself uses SDL in 12 files (~40 distinct symbols: `SDL_GetTicks`,
  `SDL_Thread`/mutex/cond, clipboard, message boxes, `SDL_Log*`,
  `SDL_LoadObject`, `SDL_HasSSE*`, `SDL_GetPrefPath`), so SDL2 cannot simply
  be dropped.

Progress after the `XRAY_PS3` gate patch (pending approval):
- Patch: `cmake/XRay.Compiler.GNULike.cmake` - GCC version gate and the
  host-only `find_package(... REQUIRED)` block are now behind `if (XRAY_PS3)`;
  the PS3 branch includes `XRAY_PS3_PLATFORM_FILE`, which
  `cmake/ps3-toolchain.cmake` points at `ps3/ps3-platform.cmake`.
- Configure now runs to completion ("Configuring done"); it fails at the
  generate step because `ps3/ps3-platform.cmake` defines no targets yet:
  `SDL2::SDL2` (xrCore), `OpenAL::OpenAL` (xrEngine, xrSound).
- `BUILD_SHARED_LIBS` defaults to ON; a PS3 build almost certainly wants
  static libraries (`-DBUILD_SHARED_LIBS=OFF`), decision pending.


