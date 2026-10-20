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

## 2026-10-21 - Platform stubs; first real compile errors

Works:
- `openxray/` now *configures and generates* for PS3:
  `cmake -S openxray -B build/ps3-openxray4 -G Ninja
   -DCMAKE_TOOLCHAIN_FILE=<repo>/cmake/ps3-toolchain.cmake
   -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF`
- `ps3/ps3-platform.cmake` supplies the targets the host `find_package()`
  block used to provide:
  - `SDL2::SDL2` -> `ps3/sdl` (real implementations for the ~40 SDL symbols
    xrCore uses: time via `sysGetCurrentTime()`, paths via `SYS_APP_HOME` /
    `SYS_DEV_HDD0`, CPU feature query, log, assert; clipboard, message boxes,
    `SDL_PumpEvents` and `SDL_LoadObject` are no-op/failing stubs)
  - `LZO::LZO` -> `ps3/lzo` (all entry points fail with
    `LZO_E_NOT_YET_IMPLEMENTED`)
  - `OpenAL::OpenAL`, `Ogg::Ogg`, `Vorbis::Vorbis(VorbisFile)`,
    `Theora::Theora` -> empty INTERFACE stubs, so CMake can generate
- Prototypes were taken from the real headers (SDL2 2.32.74, LZO 2.10), not
  invented: `dnf download SDL2-devel lzo-devel` + `rpm2cpio` into
  `/tmp/opencode`, nothing installed.
- `cmake/ps3-toolchain.cmake` sets `CMAKE_SYSTEM_PROCESSOR ppc`. Upstream only
  matches `ppc`/`ppc64le` as PowerPC, so `ppc64` got `-msse3 -mfpmath=sse`
  and ppu-gcc rejected it.

Blocked (first real compile errors, from the xrCore PCH):
- `src/Common/Platform.hpp:42`: `#error Unsupported platform` - no PS3 branch.
  ppu-gcc predefines `__PPU__`, `__lv2ppu__`, `__powerpc64__`, so arch
  detection already lands on `XR_ARCHITECTURE_PPC64`.
- `Platform.hpp:91`: no `PlatformPS3.inl`.
- `xrCore/FS.h:433`: `CVirtualFileRW` has no PS3 branch (POSIX branch uses
  mmap, and `sys/mman.h` does not exist in the ppu newlib).
- `xrCore/fastdelegate.h:54`: `#include <memory.h>` - newlib has no memory.h
  (string.h only).
- `xrCore/xr_types.h:64` is fine as-is: PATH_MAX = 4096 in the ppu limits.h.

Facts gathered for the next step:
- ppu newlib has `pthread.h`, `sched.h`, `utime.h`, `dirent.h`, `sys/param.h`,
  `alloca.h`, `unistd.h`; `sys/mman.h` is missing, so `PlatformLinux.inl`
  cannot be reused verbatim.

## 2026-10-21 - PS3 platform header, libc shims; threading is the wall

Done:
- Upstream patch: `CMAKE_SYSTEM_PROCESSOR` now recognises `ppc64` as PowerPC
  (`cmake/XRay.Compiler.GNULike.cmake`), so the toolchain file declares
  `ppc64` honestly again instead of pretending to be 32-bit `ppc`.
- Upstream patch: `src/Common/Platform.hpp` gained the PS3 platform branch
  (`__PPU__ && __lv2ppu__` -> `XR_PLATFORM_PS3` + `XR_PLATFORM_POSIX`) and
  includes the new `src/Common/PlatformPS3.inl`, which is `PlatformLinux.inl`
  minus `_LINUX`, minus the Haiku conditionals, with a provenance note.
- Upstream patch: `src/xrCore/xr_types.h` - `max_path` is 4096 for PS3 instead
  of relying on `PATH_MAX` being included by luck.
- `ps3/platform/include/memory.h` (newlib has no `memory.h`, fastdelegate.h
  includes it) and `ps3/platform/include/sys/mman.h` +
  `ps3/platform/src/mman_ps3_stub.c`: `mmap`/`munmap` emulated as
  malloc + read + write-back, refusing windows above 32 MiB (PS3-STUB).
- `ps3/sdl/include/SDL2/SDL_stdinc.h` + helpers (`SDL_itoa`, `SDL_strupr`,
  `SDL_strlwr`, `SDL_strrev`): `PlatformPS3.inl` maps `itoa`/`strupr` onto
  them when `<SDL_stdinc.h>` exists.
- `SDL2::SDL2` is now an INTERFACE target that carries `ps3sdl`, `ps3compat`
  and the compat include dir, so xrCore gets the libc shims by linking its
  platform dependency (no extra upstream patch).
- `xrMiscMath` compiles for the PS3; xrCore fails with exactly one remaining
  error in its precompiled header.

Blocked - no `std::thread`/`std::mutex` in the ps3dev libstdc++:
- `xrCore/Threading/ThreadUtil.h:37: 'thread' in namespace 'std' does not
  name a type`. `<thread>` exists, but the class is compiled out because the
  ps3dev libstdc++ has no gthreads support.
- Scope in the tree: `std::thread` in 8 files, `std::mutex` in 4,
  `std::condition_variable` in 0. In xrCore: `ThreadUtil.h`,
  `Threading/TaskManager.{hpp,cpp}`, `Threading/ParallelFor.hpp`, `_math.cpp`.
- `std::atomic` (int, u64, atomic_flag) *does* work on the ppu - verified.
- PSL1GHT pthreads work: a program using `pthread_create`, `pthread_join` and
  `pthread_mutex_t` compiles and links against `$PS3DEV/ppu/lib/libpthread.a`.
- So the threading primitives must be rebuilt on pthreads; how to do that is
  the open decision (see the session notes / the user's choice).




