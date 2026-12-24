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
  Host is a Linux desktop (Fedora 44, KDE Plasma/Wayland tested); packages come from `dnf`.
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

## 2026-10-21 - **xrCore builds for the PS3** (milestone 1 for the core lib)

Decision taken: pthread-backed `<thread>`/`<mutex>` shims in our tree, no
upstream threading patches.

Works:
- `xrCore.a` builds clean for the PS3: 68 objects, `ELF 64-bit MSB PowerPC`,
  3.3 MB static archive (`build/ps3-openxray5/src/xrCore/xrCore.a`), together
  with `libxrMiscMath.a`. Full clean rebuild, no warnings filtered out.
- `ps3/platform/include/thread` + `.../mutex`: `std::thread`
  (start/join/detach/joinable/get_id/hardware_concurrency), `std::thread::id`,
  `std::hash<thread::id>`, `std::this_thread::get_id/yield/sleep_for/
  sleep_until`, `std::mutex`, `std::recursive_mutex`, `std::lock_guard`, all on
  PSL1GHT pthreads. Proven end to end: a test program using them compiles,
  links against `libpthread.a` and produces a valid PS3 ELF.
  Caveat documented in the header: adding members to `namespace std` is
  formally UB; safe here only because this libstdc++ declares none of them.
- `ps3/platform/include/pthread.h`: **PSL1GHT's pthread.h has no `extern "C"`
  block** while `libpthread.a` exports plain C symbols, so any C++ caller got
  `undefined reference to 'pthread_join(pte_handle_t, void**)'`. The shim
  re-includes the real header inside `extern "C"` (`include_next`); C files are
  unaffected. Keep this in mind for every other PSL1GHT C library.
- PSL1GHT `pthread_t` is `pte_handle_t {void* p; unsigned x;}` - compare
  identities through `.p`, never cast the struct.
- `ps3/ps3-platform.cmake` now defines `_POSIX_TIMERS` and
  `_POSIX_MONOTONIC_CLOCK` project-wide: the ppu newlib declares
  `clock_gettime`/`CLOCK_MONOTONIC` only when the application asks for them
  (`sys/features.h` has no non-Cygwin default), and `Threading/Event.cpp` needs
  them. Verified compiling and linking.
- `ps3/lzo` header rewritten to match real LZO 2.10 semantics: `lzo_bytep`,
  `lzo_voidp`, `lzo_uintp` are *macros*, not typedefs, which is what makes
  `const lzo_bytep` mean `const unsigned char*` and keeps xrCore's
  `(const lzo_byte*)` casts valid (`lzo_align_t`, `LZO1X_*_MEM_COMPRESS`
  included; `LZO1X_1_MEM_COMPRESS` is 128 KiB on the 64-bit PPU).
- `ps3/sdl` gained `SDL_stdinc.h` (`SDL_itoa`, `SDL_strupr`, `SDL_strlwr`,
  `SDL_strrev`), which is what `PlatformPS3.inl` maps `itoa`/`strupr` onto.

Upstream patches in this step (all `XR_PLATFORM_PS3`-gated or additive):
- `Platform.hpp` PS3 branch (`__PPU__ && __lv2ppu__`) + new
  `src/Common/PlatformPS3.inl` (from `PlatformLinux.inl`), which also carries
  PS3 stubs for `lstat` (== `stat`, no symlinks), `locale_t` (newlib has none)
  and `gethostname` (newlib declares it only for Cygwin/RTEMS).
- `xr_types.h`: `max_path = 4096` for PS3 (`PATH_MAX` is only in newlib's
  `limits.h`, not guaranteed to be included first).
- `Threading/TaskManager.cpp`: no `<xmmintrin.h>` on PS3 (the PPC64 branch was
  for other PowerPC targets; this file uses no SIMD intrinsics).
- `Threading/ThreadUtil.cpp`: PS3 skips the `pthread_setname_np` branch (not in
  the ppu newlib; PSL1GHT only has `sysThreadRename` for a `sysThreadGetId`
  value its pthread wrapper does not expose) - thread names are dropped.
- `LocatorAPI.cpp`: PS3 uses `st_mtime`/`st_atime`/`st_ctime`, the ppu newlib
  `struct stat` has no POSIX.1-2008 `st_mtim`-style fields (those are
  `__rtems__`-only).

Blocked / next:
- No PS3 executable exists yet: the only exe in the project is `xr_3da` (the
  game). Linking a tiny `xrCore.a` test ELF is the next validation step.
- `Externals/` still configures LuaJIT/ODE/imgui/GameSpy for the PS3 build and
  prints `TESTARCH_ERROR=lj_arch.h:320: #error "No support for PPC64"` during
  configure (non-fatal, nothing on the xrCore path builds them yet). Gate the
  `Externals` subdirectories behind `XRAY_PS3` before building anything that
  needs them.

## 2026-10-21 - xrCore links into a PS3 executable (milestone 1 closed)

Works:
- `cmake --build build/ps3-openxray5 --target ps3_xrcore_link_test` produces a
  **statically linked PS3 executable**:
  `openxray/bin/ppc64/Release/ps3_xrcore_link_test`, 1.8 MB,
  `ELF 64-bit MSB PowerPC, EXEC, entry 0x10000000`.
  The program builds an `xr_string` and calls `CPU::GetTicks()` (which goes
  through `SDL_GetTicks()` in our SDL stub), so the xrCore archive and the
  platform stubs resolve together.
- New target lives in `ps3/xrlink/main.cpp` and is registered with
  `cmake_language(DEFER CALL ...)` from `ps3/ps3-platform.cmake`, because
  `xrCore` does not exist yet when that file is processed. No upstream CMake
  patch needed.
- `ps3/platform/src/posix_ps3_stub.c` - the ppu newlib *declares* these but
  does not implement them (checked with `ppu-nm` over every library in
  `$PS3DEV/ppu/lib`), which the link test exposed:
  - `clock_gettime`: `CLOCK_MONOTONIC` from the PowerPC timebase
    (`__builtin_ppc_get_timebase()` / `sysGetTimebaseFrequency()`),
    `CLOCK_REALTIME` from `sysGetCurrentTime()`.
  - `sysconf`: real page size (4096) and PPU hardware thread count (2).
  - `symlink`: always fails with `EPERM` - the PS3 filesystem has none. Note:
    `CLocatorAPI::setup_fs_path()` builds its resource tree out of symlinks, so
    the whole pref-path layout needs a PS3-specific plan (milestone 4/5).
  - `geteuid`/`getpwuid`: one fixed user ("ps3"), there are no accounts.
- `add_library(dl INTERFACE)` in `ps3/ps3-platform.cmake`: xrCore links `dl` on
  every non-Windows host and the PS3 has no libdl, so CMake was emitting
  `-ldl` and failing.
- `PlatformPS3.inl` no longer redefines `strcmpi` (the ppu newlib's `<string.h>`
  already maps it to `strcasecmp`; this was the last warning in the build).

Facts worth remembering:
- `_POSIX_TIMERS` only makes the prototype visible; `clock_gettime` still has
  to be implemented for the PS3 (done above).
- `ppu-nm --defined-only <lib> | grep -w <sym>` is the quick way to check
  whether a POSIX function actually exists on this target.

Next:
- Gate `Externals/` behind `XRAY_PS3` (LuaJIT prints
  `TESTARCH_ERROR=lj_arch.h:320: #error "No support for PPC64"` on every
  configure and would fail if built).
- Milestone 2: packaging (`make_fself`/`.self`) and a boot test on hardware,
  which needs the user's PS3 - the link test above is a candidate for it.
- The xrCore threading shim is not exercised at runtime yet, only linked.

## 2026-10-21 - Externals gated out of the PS3 build

Works:
- `Externals/CMakeLists.txt` now returns early when `XRAY_PS3` is set, so
  LuaJIT, luabind, xrLuaFix, OPCODE, ode, GameSpy and imgui are not configured
  or built. Configure prints one line instead of the LuaJIT failure:
  `-- Externals: skipped for the PS3 build (LuaJIT, luabind, ...)`.
- Verified safe: nothing on the `xrCore` path references those targets, and
  configure/generate/build of `xrCore` plus `ps3_xrcore_link_test` still
  succeed. The `Externals/*` directories are only used as *include* paths
  (`tracy/public`, `imgui`, `ode/include`, `GameSpy/src`, `gli`), which still
  work because the files are untouched.
- Consequence to remember: `xrCDB` links `xrOPCODE`, `xrEngine` links
  `xrImGui`, `xrGame` links `xrLuabind`/`xrODE`/`xrGameSpy`. Those become
  plain `-l<name>` and will fail at link time until each library is ported and
  re-enabled - which is the intended order of work.

Next:
- Package the link test as `.self` (`sprxlinker` -> `make_self` -> `fself`,
  all present in `$PS3DEV/bin`) and boot it on hardware: milestone 2.
- Then re-enable the externals one at a time as their consumers are ported.

## 2026-10-21 - `.self` packaging for the link test

Works:
- `ps3_xrcore_link_test` now packages itself after linking, using the same
  sequence PSL1GHT's `ppu_rules` uses:
  `sprxlinker` (ELF) -> `make_self` (CEX) -> `fself` (CFW-friendly).
  Outputs in `openxray/bin/ppc64/Release/`:
  - `ps3_xrcore_link_test` - 1.8 MB ELF (already stripped by `-s`)
  - `ps3_xrcore_link_test.self` - 607 KB CEX self
  - `ps3_xrcore_link_test.fake.self` - 1.8 MB fake self
  Tool paths come from `find_program(... HINTS ${PSL1GHT}/bin)`, so a machine
  without the packaging tools still configures (one status line, no packaging).
- CMake quirk hit on the way: `BYPRODUCTS` may not use
  `$<TARGET_FILE_DIR:ps3_xrcore_link_test>` for the target the command is
  attached to ("No target ..." at generate time). The POST_BUILD command works
  without BYPRODUCTS, so they are simply omitted.

Blocked - no hardware access yet:
- The target console is a SuperSlim, currently without HEN/CFW, so the `.self`
  cannot be booted. Milestone 2 is therefore pending, not failed.
- Interim runtime plan: RPCS3 (it runs PSL1GHT ELFs and logs `printf` output).
  It needs the official PS3 firmware (PS3UPDAT.PUP from Sony) installed into
  RPCS3 - nothing of that goes into the repo.

## 2026-10-21 - Smoke runner, runtime thread test, hardware route

Hardware situation (confirmed by the user):
- Target console: **SuperSlim 4000 (eMMC) on 4.93 HFW with RusHEN**. So the
  console *can* run homebrew; milestone 2 is possible, it just needs the right
  delivery route (see below).

Works:
- `tools/ps3-smoke.sh` - runs a test executable under RPCS3 headless and checks
  its output. Auto-detects a native `rpcs3` or the Flatpak
  `net.rpcs3.RPCS3`, refuses to run without installed firmware
  (`<config>/dev_flash`), deletes the old `RPCS3.log` so a marker can never
  come from an earlier run, and greps for `[ps3] link test finished`.
  `PS3_SMOKE_TIMEOUT` overrides the 90 s timeout. Not run yet: RPCS3 is not
  installed on the dev machine.
- `ps3/xrlink/main.cpp` now does two more things:
  - it starts a `std::thread`, takes a `std::mutex` inside it, joins and prints
    the result - the pthread-backed shims are exercised at runtime, which is
    exactly what a wrong `pthread_t`/`extern "C"` would break;
  - it writes every line to the first writable of
    `/dev_hdd0/tmp/ps3_xrcore_link_test.log`, `/dev_usb000/...`,
    `/dev_usb001/...`, `./...`, because reading the TTY of a retail console
    running HEN is awkward - with a file manager the log can just be copied.
- Rebuilt and repackaged: `ps3_xrcore_link_test`, `.self`, `.fake.self` all
  regenerate (thread code links against `libpthread.a` with no extra flags).

Delivery routes for the console (all tools present in `$PS3DEV/bin`):
1. file manager (webMAN/multiMAN/ManagunZ): copy
   `ps3_xrcore_link_test.fake.self` to `/dev_hdd0/tmp/` and launch it, then read
   `/dev_hdd0/tmp/ps3_xrcore_link_test.log`. Fastest loop, no packaging.
2. `.pkg`: `make_self_npdrm` (NPDRM, output name matters) -> `sfo` ->
   `package_finalize` -> install through HEN's package manager. Proper XMB
   entry, slower to iterate.
3. `ps3load`: `$PS3DEV/bin/ps3load` with `PS3LOAD=tcp:<ps3-ip>` - needs the
   ps3load listener running on the console.

Next:
- Get one of the three routes working, then boot the test: that closes
  milestone 2 and proves the threading shim on real hardware.

## 2026-10-21 - First hardware attempt (failed, route problem), .pkg target

Hardware result (SuperSlim, 4.93 HFW + RusHEN):
- `ps3_xrcore_link_test.fake.self`, launched from webMAN's file manager,
  sat on "Wait" for minutes and then raised **80710723**, and no
  `/dev_hdd0/tmp/ps3_xrcore_link_test.log` was created. So the program never
  started: this is the launch route failing, not a crash inside the binary.
- 80710723 is a PS3 **network** error code (port/connection). webMAN's file
  manager is a page served by its own web server, so a failed launch request
  surfaces as a network error in the browser. webMAN's README lists the
  supported ways to start a bare SELF as the "PKG/ROM Launcher" or the
  `★ app_home/PS3_GAME` icon - not a generic "run this .self" in the file
  manager.
- Control test prepared: PSL1GHT's own `threadtest` sample built for the PS3
  (`build/ps3-openxray5/threadtest.fake.self`). If it also fails the same way,
  the route is at fault; if it runs, our binary is.

Works - `.pkg` is now a build output:
- `ps3/ps3-platform.cmake` runs the PSL1GHT `%.pkg` sequence after linking:
  `make_self_npdrm` (ELF -> `USRDIR/EBOOT.BIN`) -> `sfo` (PARAM.SFO) ->
  `pkg` -> `package_finalize`. Staging dir is `${CMAKE_BINARY_DIR}/ps3_pkg`,
  wiped before each run so a stale file can never end up in the package.
- Outputs next to the ELF:
  - `ps3_xrcore_link_test.pkg` - 624 KB, contents verified with `pkg -l`:
    `ICON0.PNG`, `PARAM.SFO`, `USRDIR/EBOOT.BIN` (609 KB NPDRM self)
  - `ps3_xrcore_link_test.gnpdrm.pkg` - same size, finalized copy (the one to
    install; `pkg -l` cannot read it any more, which is expected)
- Title id `XRCORE001`, content id `UP0001-XRCORE001_00-0000000000000000`,
  title "xrCore link test". Nothing is signed against them.
- Gotcha: `pkg` happily builds a 15 KB package containing only ICON0/PARAM.SFO
  when `make_self_npdrm` fails, and it exits 0. Check that
  `ps3_pkg/USRDIR/EBOOT.BIN` exists (the first manual attempt was empty because
  the source ELF had been deleted by /tmp cleanup and the error was masked by a
  pipe).

Observation for later (memory budget):
- The ELF's TLS segment is 0xa87d0 (~690 KB), because `rt_compressor.cpp` and
  `rt_compressor9.cpp` declare `thread_local` LZO work-memory arrays
  (`LZO1X_1_MEM_COMPRESS` 128 KB + `LZO1X_999_MEM_COMPRESS` 448 KB). Every
  thread therefore gets ~690 KB of TLS. Not a problem for one thread, but it
  must become lazily allocated before milestone 5.

Next:
- Install `ps3_xrcore_link_test.gnpdrm.pkg` through HEN's Package Manager
  (USB root or `/dev_hdd0/packages`, HEN enabled) and launch the XMB icon.
- If that fails too, run the `threadtest` control the same way to separate
  "our binary" from "the launch route".

## 2026-10-21 - **Milestone 2 closed**: the link test runs on real hardware

Works:
- `ps3_xrcore_link_test.gnpdrm.pkg` installed through HEN's Package Manager on
  the SuperSlim (4.93 HFW + RusHEN) and launched from the XMB. It ran and wrote
  `/dev_hdd0/tmp/ps3_xrcore_link_test.log` (copied off the console):

      [ps3] log file: /dev_hdd0/tmp/ps3_xrcore_link_test.log
      [ps3] xrCore on PS3 (link test)
      [ps3] SDL_GetTicks() through xrCore: 1564715451 ms
      [ps3] std::thread ran, counter=42, join took 2 ms
      [ps3] thread id (hash): zu
      [ps3] link test finished

  On hardware this means: static initialisers ran, `xr_string` works, the SDL
  time stub answers, and the pthread-backed `std::thread`/`std::mutex` shim
  really creates a thread, takes the lock, writes, and joins. Milestone 2 done.
- The `.pkg` route is the working one. The bare `.fake.self` route is not: an
  unmodified PSL1GHT `msgdialog` sample launched the same way from webMAN's
  file manager also sat on "Wait" and raised 80710723. That proves the earlier
  failure was the launch route, not our binary. Do not spend more time on
  launching bare selfs; package them.

Findings from the log:
- **`%zu` is not supported by the ppu newlib printf** - the line printed the
  literal `zu` instead of the number. `xrCore` uses `%zu` in five log messages
  (`Animation/SkeletonMotions.cpp`, `LocatorAPI.cpp`, `xrDebug.cpp` twice,
  `xrMemory.cpp`); cosmetic today, but it needs a PS3-gated fix before the
  engine logs are worth reading. The link test now prints `%lu` (size_t is
  `unsigned long` under LP64 here).
- `SDL_GetTicks()` returns the lv2 system clock in ms (`sysGetCurrentTime`,
  syscall 145). It read 1,564,715,451 ms, i.e. ~18 days of standby uptime, so
  it counts from boot/standby rather than being a wall clock, and it is
  truncated to u32 exactly like SDL2's own. Good enough for the timer users in
  xrCore; the renderer should still use a PPU timebase read for frame timing.

Next:
- Milestone 3: a stub renderer - RSX init, clear the screen to a colour, flip -
  as its own small test program packaged the same way.

## 2026-10-21 - Milestone 3, step 1: RSX clear-screen test (built, not yet run)

Works (host side only so far):
- `ps3/rstest/main.cpp`, target `ps3_rsx_clear_test`, packaged as `.self` and
  `.pkg` like the link test. The packaging sequence now lives in one place:
  `ps3_package_executable(target title app_id)` in `ps3/ps3-platform.cmake`,
  used by both executables.
- No Cg toolkit needed: the test does video configuration, RSX context setup,
  surface setup and clears only, so the shader-dependent samples were not a
  prerequisite.
- Every call was taken from the PSL1GHT graphics sample flow and checked
  against the headers first: `videoGetResolutionAvailability`,
  `videoGetResolution`, `videoConfigure`, `videoGetState`
  (`sysutil/video.h`); `rsxInit`, `rsxMemalign`, `rsxAddressToOffset`,
  `rsxSetSurface`, `rsxSetClearColor`, `rsxSetClearDepthStencil`,
  `rsxClearSurface`, `rsxFlushBuffer`, `rsxFinish`, `rsxSetWriteBackendLabel`,
  `rsxSetWaitLabel` (`rsx/rsx.h`, `rsx/commands_inc.h`); `gcmSetDisplayBuffer`,
  `gcmSetFlipMode`, `gcmSetFlip`, `gcmSetWaitFlip`, `gcmGetFlipStatus`,
  `gcmResetFlipStatus`, `gcmGetLabelAddress` (`rsx/gcm_sys.h`);
  `SYS_PROCESS_PARAM` (`sys/process.h`).
- Video: prefers 720p, falls back to 480p then 576p, and logs the availability
  result of each so a failure says which mode the console refused.
- Memory (720p): 2 x 3.5 MiB colour + 3.5 MiB depth = 10.5 MiB of RSX memory,
  plus a 4 MiB host command buffer in main RAM. The ELF's TLS is 0x780, i.e.
  the LZO `thread_local` arrays are not linked into this program.
- Build is clean with `-Wall`, no warnings. ELF 333,944 bytes; package
  108,912 bytes, TITLE "xrCore RSX test", TITLE_ID RSXTEST01, CATEGORY HG,
  `USRDIR/EBOOT.BIN` 93,296 bytes.
- Behaviour: clears red, green, blue, white for 2 s each, then exits to the
  XMB. Log at `/dev_hdd0/tmp/ps3_rstest.log`.

Next:
- Install `ps3_rsx_clear_test.gnpdrm.pkg` on the console and check the screen
  and the log. If `rsxInit` fails, the log says so and the host buffer size is
  the first suspect (PSL1GHT's sample uses 128 MiB; this uses 4 MiB).

## 2026-10-21 - **Milestone 3 closed**: RSX clear-screen test runs on hardware

Works:
- `ps3_rsx_clear_test.gnpdrm.pkg` installed and launched on the SuperSlim. The
  screen went red -> green -> blue -> white and the console returned to the
  XMB. Log (`/dev_hdd0/tmp/ps3_rstest.log`, copied to the user's
  `<logs>/` folder):

      [ps3] log file: /dev_hdd0/tmp/ps3_rstest.log
      [ps3] host buffer: 4 MiB at 0x50100000
      [ps3] video: resolution id 2 availability 1
      [ps3] video: 1280x720 16:9, pitch 5120
      [ps3] rsx: colour 3686400 bytes each, depth 3686400 bytes, pitch 5120
      [ps3] cleared red (0x00ff0000)
      [ps3] cleared green (0x0000ff00)
      [ps3] cleared blue (0x000000ff)
      [ps3] cleared white (0x00ffffff)
      [ps3] rsx test finished

- The numbers confirm 1280x720 XRGB: pitch 5120 = 1280*4, colour buffer
  3,686,400 = 1280*720*4. A 4 MiB host buffer was enough for `rsxInit`, so the
  PSL1GHT sample's 128 MiB is just generous, not a requirement.
- Milestone 3 therefore covers, on real hardware: video mode switch, RSX
  context creation, RSX memory allocation, `rsxSetSurface`, `rsxClearSurface`,
  vsync flip and a clean `rsxFinish` on exit.

Logs: the user now collects every console log into `<logs>/` outside the
repository, which is where the log excerpts above come from.

Next:
- Milestone 4 (filesystem + `.db` archives). The bring-up path is
  `xrCore::Initialize(name, cmdline, init_fs=true, ...)` ->
  `CLocatorAPI::_initialize` -> `setup_fs_ltx` -> `setup_fs_path`. The last one
  is the blocker: on POSIX it calls `realpath()` and, with no `-fs`, falls back
  to `SDL_GetPrefPath()` plus a symlink farm pointing at
  `CMAKE_INSTALL_FULL_DATAROOTDIR` - none of which exists on a PS3.
  `realpath`, `opendir`/`readdir`, `chdir`, `mkdir`, `stat` and `unlink` all do
  resolve for ppu (checked with ppu-nm and by linking a test program), so the
  file API itself is available.
  Proposed split: 4a = bring up `xrCore::Initialize` + locator against a test
  directory on `/dev_hdd0` (write a minimal `fsgame.ltx`, list, read, write);
  4b = open a real game `.db` archive from the user's own copy.

## 2026-10-21 - Milestone 4a: PS3 filesystem bring-up (built, not yet run)

Decisions taken (user: "do everything as you wish"):
- `$fs_root$` on the PS3 is the directory of the `fsgame.ltx` that
  `xrCore::Initialize(..., fs_fname)` was given (the game passes `-fsltx
  <path>`, see `xrEngine/x_ray.cpp:248`), or `XR_PS3_APP_HOME` (`/app_home`)
  when none is given. No `realpath`, no symlinks, no install tree.
- In the default case the working directory is moved to `$fs_root$` so that
  relative lookups (`fsgame.ltx` itself, first of all) resolve inside the
  application directory, as they do on Windows.

Works (host side only so far):
- Upstream patch `xrCore/LocatorAPI.cpp::setup_fs_path()`: a new
  `#if defined(XR_PLATFORM_PS3)` branch placed before the Windows/POSIX ones.
  The POSIX branch it replaces calls `realpath()`, then `SDL_GetPrefPath()`
  plus a `symlink()` farm into `CMAKE_INSTALL_FULL_DATAROOTDIR` - none of that
  exists on a PS3 (`symlink` is stubbed to EPERM).
- Upstream patch `src/Common/PlatformPS3.inl`: includes PSL1GHT's
  `<sys/paths.h>` and defines `XR_PS3_APP_HOME` from its `SYS_APP_HOME`, so the
  value is taken from the toolchain, not invented here.
- New test `ps3/fstest/main.cpp`, target `ps3_fs_test`, packaged like the
  others: `.self`, `.fake.self`, `.pkg`, `.gnpdrm.pkg` (TITLE "xrCore FS
  test", TITLE_ID `FSTEST001`, content id `UP0001-FSTEST001_00-...`). ELF
  1.84 MB; `pkg -l` shows `USRDIR/EBOOT.BIN` 609,008 bytes.
- The test probes the console before touching xrCore: `getcwd`,
  `SDL_GetBasePath()`, `stat` of `/app_home`, `/dev_hdd0`, `/dev_bdvd`, write
  access to `/dev_hdd0`, and short `opendir` listings. That output decides the
  permanent layout, because `/app_home` is what the real game will use.
- It then builds its own tree under `/dev_hdd0/tmp/xrtest/`
  (`fsgame.ltx` = verbatim copy of `openxray/res/fsgame.ltx`,
  `gamedata/hello.txt`, `_appdata_/logs/`) - nothing has to be copied to the
  console - and runs the full engine bring-up:
  `Core.Initialize("xrFS test", "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx",
  true, <same path>, false)`. That exercises the memory manager, the task
  scheduler threads, the LZO thread-locals and `CLocatorAPI::_initialize`
  (fsgame.ltx parse, `Recurse`/`glob`, `CreateLog`).
- Checks after init: `$fs_root$` value, `r_open("$game_data$", "hello.txt")`
  content, `w_open`/`w_close`/re-read under `$app_data_root$`,
  `file_list_open("$game_data$")`, the engine's own log file, then
  `Core._destroy()`.
- Builds clean with no warnings; all three PS3 executables still link.
- Facts gathered: `glob()` (what `Recurse` uses on POSIX) resolves for ppu
  from `libsysbase.a`, together with `opendir`/`readdir`. A full
  `cmake --build` still fails in `xrEngine`/`xrScriptEngine` - expected, they
  need the unported externals (LuaJIT/luabind) and the rest of the SDL2 input
  surface.

Blocked / next:
- Install `ps3_fs_test.gnpdrm.pkg` and read `/dev_hdd0/tmp/ps3_fstest.log`.
- Milestone 4b (`.db` archives) has a known wall: the archive format is
  little-endian and `open_chunk()` / `archive_file_header` read it with
  `IReader::r_u16/r_u32`, which are raw `memcpy`-style reads (`FS.h:221-232`).
  On the big-endian PPU every chunk size and file header comes out
  byte-swapped, so 4b needs an endianness decision first (swap inside
  `IReader`/`IWriter` for PS3 - every on-disk format in this engine is LE - or
  add explicit LE readers and use them only in the archive code).
- `file_from_archive` maps entries with `mmap`; the PS3 stub copies into RAM
  and refuses windows above 32 MiB, which is fine for small entries and needs
  a plan before loading large ones.




## 2026-10-21 - Milestone 4a on hardware: engine comes up, scan found nothing (fixed)

Ran `ps3_fs_test.gnpdrm.pkg` on the console. Logs in the user's
`<logs>/` folder.

Works on hardware:
- `Core.Initialize("xrFS test", "-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx", ...)`
  returns: memory manager, task scheduler (2 PPU threads), LZO thread-locals and
  `CLocatorAPI::_initialize` all come up. `Init FileSystem 0.003389 sec`.
- `$fs_root$ = /dev_hdd0/tmp/xrtest/` - the PS3 `setup_fs_path()` branch works
  (the engine log prints it with forward slashes, the test with the internal
  backslashes, both correct).
- `w_open`/`w_close` + re-read through the locator: 23 bytes, content matches.
- The engine's own log file is created at
  `_appdata_/logs/xrfs test_playstation 3 user.log`.
- `Core._destroy()` returns cleanly.

Failure, and its cause:
- `r_open($game_data$, hello.txt)` failed and `file_list_open($game_data$)`
  returned 0 entries.
- Cause: **`glob()` is a stub on this toolchain**. `libsysbase.a`'s `glob.o` is
  100 bytes of code: it calls `errfunc(NULL, 88)` (ENOSYS) when an errfunc is
  given and then returns 0 *without touching `glob_t`*. `Recurse()` therefore
  saw "success", read an untouched `gl_pathc` and registered only the directory
  itself. (`ppu-objdump` on the extracted object; `libc.a` has no glob at all.)
- Fix: PS3 now uses the `opendir`/`readdir` path that already existed for
  Android in `CLocatorAPI::Recurse()` (all three branches: listing, per-entry
  stat, cleanup), with the PS3 `st_atime`/`st_ctime`/`st_mtime` fields. Full
  paths are built by hand, so nested recursion works. Not yet re-run on
  hardware.

Also fixed in the same step:
- `%zu` in logs: the ppu newlib prints the literal "zu" (seen last step).
  New `XR_FMT_SIZE_T` in `xrCore/xr_types.h` (`"%lu"` on PS3, `"%zu"`
  elsewhere), used in the five xrCore sites (LocatorAPI, xrDebug twice,
  xrMemory, SkeletonMotions). No casts, so nothing truncates.
- `vminfo()` had no PS3 branch and left its out-params uninitialized
  (`-Wuninitialized` in `log_vminfo`). PS3-STUB: reports zeros - PSL1GHT has no
  `sysMemoryInfo` wrapper in `<sys/memory.h>`.
- `ProcessOne()`: PS3-STUB guard so a `.db`/`.xdb` found by the scan is logged
  and registered but not parsed. Without it the first run that actually sees
  the user's archives would parse little-endian headers as big-endian and
  crash. Removed when 4b lands.

Hardware finding that changes a decision:
- `/app_home` on this console (SuperSlim, HEN) is **not** the application's
  USRDIR: it lists the three `.gnpdrm.pkg` files. So the `/app_home` default
  for `$fs_root$` is only a last resort; the real game must be started with
  `-fsltx <path>` (which it does). The test now probes
  `/app_home/USRDIR/EBOOT.BIN`, `/dev_hdd0/game` and `/dev_hdd0/packages` to
  pin down what the loader mounts.

Next:
- Re-run `ps3_fs_test.gnpdrm.pkg`. Expected: `r_open($game_data$, hello.txt)`
  matches, `file_list_open($game_data$)` non-zero, and `$fs_root$` listing
  shows the user's `gamedata.db*` files (which the PS3-STUB guard will log as
  found but not parsed).
- Then 4b: endianness. The archive format is little-endian and `IReader` reads
  raw; the plan is to byte-swap inside `IReader`/`IWriter` under
  `XR_PLATFORM_PS3` (every on-disk format in this engine is LE), which is a
  decision to confirm before touching those headers.

## 2026-10-21 - Milestone 4b: archive container + LZO1X decompression (built, not yet run)

Decision taken (user): container-only byte swaps now, and our own LZO1X
decompressor rather than vendoring LZO 2.10.

Endianness (upstream, `XR_PLATFORM_PS3`-gated):
- `open_chunk()` (POSIX branch) swaps the chunk type and size after the raw
  `_read()`. This is the only place the .db container is read raw.
- `archive_file_header(IReader&)` swaps `size`, `size_real`, `size_compr`,
  `crc` and `ptr`. The rest of the container is either text (the INI header
  chunk, id 666) or opaque file bytes, so nothing else needs a swap.
- Helper `le_to_host()` (u16/u32, `__builtin_bswap*`) sits at the top of
  `LocatorAPI.cpp`; other on-disk formats get their own treatment when they are
  ported.
- The PS3-STUB guard in `ProcessOne()` is gone, so archives are parsed again.

LZO (`ps3/lzo`):
- `lzo1x_decompress()` implemented from the LZO1X stream format in
  `ps3/lzo/src/lzo1x_decompress.c` - no third-party code, every read and write
  bounds-checked. Needed because archive entries can be LZO-compressed
  (`file_from_archive` -> `rtc_decompress`, which hard-`VERIFY`s success), and
  savegames use the same path.
- Compression (`lzo1x_1_compress`, `lzo1x_999_compress`, the dict variants)
  stays a stub: only the PC archiver compresses.
- Verified on the host, not just compiled: `tools/lzo-selftest.c` compresses
  zeros/random/repeat/text/mixed buffers (1 byte .. 1 MiB) with the real
  liblzo2 through both `lzo1x_1_compress` and `lzo1x_999_compress`, decompresses
  them with our file and compares - **251 round trips, 0 failures**, also clean
  under ASan+UBSan, and truncated streams / too-small output buffers are
  rejected instead of overflowing. Build line is in the file header.
- Compiles clean for the PPU (`ppu-gcc -O2 -Wall -Wextra`), 1,656 bytes of text.

Test (`ps3/fstest`):
- Now lists `$fs_root$` as well (the archive files must show up there) and
  reads one file back out of the archive: it picks the first `.ltx` from
  `$game_data$` (small, and the mmap stub refuses windows above 32 MiB), opens
  it through `FS.r_open()` and logs its length and first 32 bytes. That single
  line exercises the container, the LZO/LzHuf decompression and the PS3 mmap
  stub together.
- Probes added for the `/app_home` question: `stat(/app_home/USRDIR/EBOOT.BIN)`,
  `/dev_hdd0/game`, `/dev_hdd0/packages`, and a listing of the test root before
  anything is written (so the log shows which game archives the user copied).

Not yet run on hardware. Expected on the next run:
- `file_list_open($game_data$)` non-zero and full of archive paths
  (`configs\...`, `scripts\...`), `$fs_root$` listing shows the `.db*` files,
  and `archive read($game_data$, <something>.ltx): N bytes, first bytes: ...`
  prints readable text.

## 2026-10-21 - **Milestone 4 closed**: `.db` archives read on hardware

Ran `ps3_fs_test.gnpdrm.pkg` (log: `<logs>/ps3_fstest.log`,
`xrfs test_playstation 3 user.log`).

Works on hardware:
- All 15 archives (`gamedata.db0..db9`, `dba..dbd`, `dbu`) are found, logged
  as `Assuming that [...] is encrypted ShoC archive`, decrypted, LzHuf-
  decompressed and parsed. `FS: 33747 files cached 15 archives`, no asserts.
- `Init FileSystem 3.291498 sec` for 15 archives (~4.4 GB of `.db`) -
  acceptable; it is dominated by decrypt + LzHuf of the file tables, not I/O.
- `file_list_open($game_data$)`: 29,879 entries
  (`ai\alife\anomalydetectprobability.efd`, ...).
- `file_list_open($fs_root$)`: 29,882 entries (the same plus `fsgame.ltx`,
  `gamedata\hello.txt`, `_appdata_\logs\...bkp`).
- **A real file out of an archive**:
  `archive read($game_data$, config\_prefetch.ltx): 8420 bytes,
  first bytes:[prefetch_visuals_single]\x0d\x0a;<ogf`.
  That one line proves container parse + endianness swap + LZO/LzHuf
  decompression + the PS3 mmap stub + the locator lookup all work together.
- `r_open($game_data$, hello.txt)` = 29 bytes, content matches; `w_open`/
  `r_open` round trip through `$app_data_root$` = 23 bytes, content matches;
  `Core._destroy()` returns cleanly.

Numbers explained (open question: 33,747 cached vs 29,882 listed):
- `m_files` holds **files and folders**; `file_list_open(..., FS_ListFiles)`
  returns files only (it skips names ending in the delimiter). 29,882 files +
  3,865 folders = 33,747 exactly. The folders are the archive directory tree,
  registered by `Register()`'s parent-folder loop (with a trailing delimiter,
  so `exist()` finds them and never double-inserts). No bug, and no entries
  outside `$fs_root$`.
- `0Kb memory used` is still cosmetic: the `Memory.mem_usage()` delta across
  `_initialize` is 0 on the PS3. Not investigated.

Hardware finding that changes a plan:
- **`/app_home` on this console is `/dev_hdd0/packages`**, not the app's
  USRDIR: the two `opendir` listings are identical, including the three
  `.gnpdrm.pkg` files, and `/app_home/USRDIR`, `/app_home/USRDIR/EBOOT.BIN`,
  `/app_home/EBOOT.BIN` all return ENOENT. HEN launches the package in place
  from `/dev_hdd0/packages`; it does not install it into
  `/dev_hdd0/game/<TITLE_ID>/` (that folder holds only other apps).
  Creating `USRDIR`/`EBOOT.BIN` under `/app_home` is therefore pointless - it
  would only put junk next to the packages. `/app_home` must not be relied on
  for game data; the `-fsltx <absolute path>` route is the working one.
- Consequence to decide before packaging the real game: a package launched
  from the XMB cannot be given a command line. Either the PS3 build defaults
  `$fs_root$` to a fixed data directory (e.g.
  `/dev_hdd0/game/<TITLE_ID>/USRDIR/`), or it reads a small config file next
  to the EBOOT. Design decision, not made yet.
- `/dev_hdd0/tmp/xrtest/` (current test data) works but is a temp folder; the
  real game wants a persistent path.

Next:
- Milestone 5 (one level's geometry + a basic renderer). It needs a decision
  on how much of `xrRender`/`xrEngine` to bring up versus a purpose-built
  geometry loader + RSX path, because `xrEngine` still links the unported
  externals (LuaJIT/luabind) and the whole D3D-era renderer abstraction.


## 2026-10-21 - Consolidation 1: per-thread memory and real memory numbers

Before milestone 5 (user's choice): shrink the fixed per-thread cost and make
the memory counters real, so the level-geometry budget can be measured.

Per-thread TLS: 0xa87d0 (690,128 B) -> 0x227d0 (141,264 B)
(`readelf -l` on `ps3_fs_test` and `ps3_xrcore_link_test`; the RSX test never
linked xrCore's threading and stays at 0x780):
- `xrCore/Compression/rt_compressor.cpp` + `rt_compressor9.cpp`: the
  `thread_local` LZO work-memory arrays (128 KiB and 448 KiB) are gated out on
  PS3 and become `nullptr`. Compression is still a stub on this target and
  `lzo1x_decompress()` ignores the work-memory pointer, so they were pure cost.
  They must come back as lazily allocated buffers if savegame writing lands.
- `xrCore/Threading/TaskManager.cpp`: `TASK_STORAGE_SIZE` 4096 -> 1024 on PS3.
  `Task` is 128 bytes, so the per-thread `TaskAllocator` was 512 KiB and the
  `TaskQueue` 32 KiB; now 128 KiB + 8 KiB. The engine never has more than a few
  dozen tasks in flight (`ParallelFor` splits a range into ~worker-count
  pieces, so ~4 tasks on a 2-thread console), which leaves a >100x margin.
  This matters because `VERIFY2` is compiled out in release: the margin, not
  the check, is what protects the ring buffer.
  Net effect with the 3 threads the fs test creates: ~2.0 MB -> ~0.4 MB.

Memory reporting (was `0Kb memory used` / all-zero `vminfo`):
- New `ps3/platform/src/memory_info_ps3.c` + `ps3/platform/include/
  ps3_memory_info.h`: `ps3GetUserMemorySize()` calls LV2 syscall 352
  (`SYSCALL_MEMORY_GET_USER_MEMORY_SIZE`, see
  `$PS3DEV/ppu/include/lv2/syscalls.h`) exactly the way PSL1GHT's own `sys`
  wrappers do it (`lv2syscall1` + `return_to_user_prog` from `ppu-lv2.h`).
  PSL1GHT has no wrapper and no output struct for it, so the struct (two u32,
  LV2 ABI order) is ours - the fs test now prints total/available/used so the
  layout is checked on hardware before anything depends on it (total must be
  ~200 MiB, not 0 and not garbage).
- `xrMemory::mem_usage()` = total - available user memory (was `return 0`).
  `vminfo()` = free=available, reserved=0, committed=used (was all zeros).
  That makes `FS: ... Kb memory used`, `* phase cmem: N K` and
  `* MEMORY USAGE: N K` meaningful, and gives milestone 5 a budget meter.
- `ps3/fstest` prints `user memory (before init)` and `(after init)`, so one
  run shows both the syscall result and what xrCore init costs.

Build: all three executables rebuild clean (`ps3compat` gained the new C file,
`-Wall` clean). Packages: fs test 629,680 B (`USRDIR/EBOOT.BIN` 614,064),
link test 627,568 B, RSX test 108,912 B.

Not yet run on hardware - the smaller task storage and the memory numbers are
unverified on the console.

Next on the consolidation list: init time (3.29 s for 15 archives), then the
remaining smaller gaps (.xdb, savegame compression).

## 2026-10-21 - Consolidation 2: init time measured and attacked, LZO1X-1 compressor

Hardware measurement (per-archive timings added to `LoadArchive`, per-alias
`Recurse` timings and `setup_fs_ltx` timing added to `_initialize`, all
`XR_PLATFORM_PS3`-gated):

    Init FileSystem 3.292252 sec, 33,747 entries in 15 archives
    decode (read + decrypt + LzHuf of the file table): 0.375 s   11 %
    Register() per entry:                              2.018 s   61 %
    rest (setup_fs_ltx + the other Recurse calls):     ~0.9 s    27 %

- The assumption that LzHuf decoding dominated was **wrong**. Decoding 15 file
  tables costs less than 0.4 s; `Register()` costs ~60 µs per entry, and the
  slowest archive is simply the biggest one (`db4`, 14,934 entries, 0.999 s).
- Where the 60 µs goes: `Register()` walks the whole parent-folder chain and
  calls `exist()` (a `std::set` descent with string compares) for every path
  component. Files in an archive are registered in sorted order, so ~87 % of
  those descents hit the same folder the previous entry just ensured.
- Fix (upstream, PS3-gated): `CLocatorAPI` remembers the last ensured folder
  (`m_register_last_folder`) and `Register()` skips the chain when the new
  entry's parent is the same one. Only active while `flReady` is false, i.e.
  during `_initialize`, when nothing is removed; `rescan_path()` invalidates it.

**Verified on hardware: `Init FileSystem 3.292252 -> 2.036941 sec` (-38 %).**
- `Register()`: 2.018 s -> 0.808 s across the 15 archives (-60 %). The effect
  is biggest where it should be: `db4` (14,934 entries) 0.999 -> 0.301 s,
  `dbu` 0.313 -> 0.123 s. Small archives are now dominated by their own file
  opens, not by registration (`db1..db3`, `db6`, `dbc`, `dbd` are ~2-5 ms).
- The per-alias timing finally explains the rest of the old 3.29 s: the
  archives are scanned under `$arch_dir$` (**1.856 s**), everything else is
  noise (`$app_data_root$` 0.039 s, `$game_arch_mp$` 0.016 s, `$game_data$`
  0.012 s, 20 other aliases 0.000 s each), and `setup_fs_ltx` is 0.001 s.
- Remaining ~0.85 s = `$arch_dir$` (1.856) minus decode+register (1.183 s).
  It is **not** logging: the old run had ~35 fewer log lines and the same
  0.90 s, and `Msg()` through `OutputDebugString` was the first suspect. It is
  the per-archive `open()`/`stat()` on `/dev_hdd0` (~57 ms each); `stat` on a
  ~300 MB file appears to be what costs (the PS3 filesystem is encrypted and
  the file is fragmented). Not worth chasing - the real game touches the same
  15 files. If it ever matters, `archive::open()` could reuse the size and
  mtime that `Recurse()` already got from its own `stat`.

LZO1X-1 compression (`ps3/lzo/src/lzo1x_compress.c`, new):
- Written from the LZO1X stream format like the decompressor: initial literal
  run (`17+len`, extended above 238 - checked against real liblzo2, which
  encodes 600 random bytes as `00 00 00 48 ...`), post-match runs through the
  low two bits of the match's second byte, M3 (3..8 bytes, 11-bit offset) and
  M4 (3..33, extended longer, 14-bit offset), `11 00 00` end marker.
- Single-slot 3-byte hash over 16384 entries (64 KiB of the caller's work
  memory), greedy, 16 KiB window (the largest the plain M4 form can express).
  Null work memory falls back to a literals-only stream, which is valid and
  still fits the `rtc_csize()` bound.
- The first lookup bug was a hash hit used as a match without comparing the
  bytes; the host selftest caught it on random data.
- `tools/lzo-selftest.c` now runs both directions: liblzo2 -> ours and
  ours -> `lzo1x_decompress_safe`, plus ours -> ours, with and without work
  memory. **519 round trips, 0 failures**; a canary after the output buffer
  catches overwrites (ASan cannot be used here: the libasan/libubsan runtime
  packages are not installed on this host, and installing them needs root).
- `rt_compressor.cpp` (PS3): the work memory is no longer null - it is a
  `thread_local` pointer allocated on first `rtc_compress()`, so threads that
  never write a savegame still pay only 4 bytes of TLS instead of 128 KiB.
- The fs test runs a `rtc_compress()`/`rtc_decompress()` round trip on the
  console. **On hardware: `lzo round trip: 4096 -> 32 bytes (capacity 4179),
  matches`** - the 4 KiB of repeating savegame-like text collapses to one
  8-byte literal run plus a single long match, which is the expected shape,
  and the whole path (lazily allocated work memory, hash, M4 extended length,
  decompression) works on the big-endian PPU.

Level-size probe: the first version returned 0 files because `file_list()`
matches the mask against the whole relative path (`l01_escape\level.geom`),
not the file name - fixed to `*level.geom` / `*level`. The corrected numbers
are the milestone-5 memory budget, and they are big:

    level.geom : 30 files, 1,197,985,466 bytes total, biggest 109,722,202
                 l01_escape 56,995,500  l02_garbage 45,446,506
                 l03_agroprom 43,253,290  l07_military 83,360,112
                 l11_pripyat 77,565,754  l12_stancia_2 109,722,202
    level      : 30 files,    55,573,447 bytes total, biggest   4,439,619
                 l01_escape 4,094,604   l11_pripyat 4,439,619

- A single level's visual geometry is 54 MB (l01_escape) and the level header
  4 MB. That is 27 % of the console's RAM for geometry alone, so milestone 5
  must stream it, not load it whole - and the second number says the *header*
  (sectors, portals, object table) is 4 MB on its own.
- The mmap stub's 32 MiB limit is *not* hit the way it first looked:
  `file_from_archive` maps the **compressed** span (`desc.size_compressed`,
  page-aligned), not `size_real`, and only then decompresses into an
  `xr_alloc(size_real)` buffer. So the binding cost is the 54 MB allocation
  plus the loader's own vertex/index copies, and only the largest levels
  (`l12_stancia_2` is 110 MB raw) are likely to push a compressed span over
  32 MiB. Neither number is measured - the fs test logs `size_real` only - so
  the first milestone-5 probe is to print `size_compressed` for one
  `level.geom` before designing around a limit that may not bite.

LZO sign-off for the rest of the plan: `.xdb` is a code path that already
exists (`ProcessOne` accepts it, `LoadArchive` skips decryption for it) but
there is no CS/CoP data on this console to verify it against, so it stays
"unverified" rather than "done".

Consolidation is therefore finished: memory numbers are real, init is 2.04 s,
TLS is 141 KB, and the engine can compress as well as decompress on the PPU.
Next is milestone 5, and its first decision is already forced by the level
numbers above: how `file_from_archive` should deliver a 54 MB entry that the
32 MiB `mmap` stub refuses. The branch for demo work (`ps3-demo`, see
`docs/ps3/BRANCHES.md`) starts there.

## 2026-10-21 - Milestone 5, step 1: level format parser + probe (built, not yet run)

Direction (user): the demo shows **untextured level geometry**, starting with
**l01_escape**. Per `docs/ps3/BRANCHES.md` the format reader is master work, so
it is built here; the demo branch only adds presentation later.

Format facts, confirmed against the readers (not guessed):
- `level.geom` holds the static geometry: `fsL_VB` (9), `fsL_IB` (10),
  `fsL_SWIS` (11). `level` holds `fsL_SHADERS` (2), `fsL_VISUALS` (3),
  `fsL_PORTALS` (4), `fsL_LIGHT_DYNAMIC` (6), `fsL_GLOWS` (7), `fsL_SECTORS`
  (8), and the VB/IB chunks are *not* used from it
  (`Layers/xrRender_R2/r2_loader.cpp:62-90`).
- VB per buffer: a D3D9 declaration terminated by `Stream == 0xFF`
  (`GetDeclLength() + 1` elements are stored, `MAXD3DDECLLENGTH + 1` are
  peeked), then `u32 vCount`, then `vCount * GetDeclVertexSize(decl, 0)` bytes.
- IB per buffer: `u32 iCount`, then `iCount * u16` little-endian indices.
- SWIS per item: `u32 reserved[4]`, `u32 count`, then `FSlideWindow`
  (`u32 offset; u16 num_tris; u16 num_verts;`) x count.
- `level` sectors: sequential sub-chunks, each with `fsP_Portals` (u16 ids) and
  `fsP_Root` (u32 visual id). Portals are one raw 80-byte record each:
  `u16 front, u16 back, Fvector[6], u32 count` (`svector` is a plain array plus
  a count, so there is no pointer in the file - the record is portable apart
  from endianness).
- Visuals are OGF chunk streams; `OGF_HEADER` (1) is 44 bytes and gives the
  type, shader id, bbox and bounding sphere.
- Every one of those fields is little-endian, and `IReader::r_u32()` is a raw
  read, so **nothing in these files can be read through `IReader` on the PPU
  without a swap**. The parser therefore walks the raw buffer itself instead of
  using `IReader`'s chunk API, which also keeps the change local to `ps3/geom`.

Works:
- `ps3/geom/level_format.{h,cpp}` - self-contained parsers for `level` and
  `level.geom` (no xrCore dependency, zero copies: they return offsets into the
  caller's buffer). Bounds-checked on every read.
- `tools/geom-selftest.cpp` - builds synthetic `level` / `level.geom` images
  with the layouts above, parses them back and checks every field, then feeds
  every mid-chunk truncation and two malformed files to prove the errors are
  caught. **All checks pass**, and the module also compiles clean for the PPU
  (`ppu-g++ -std=c++17 -O2 -Wall -Wextra`).
- `ps3/geomtest` (target `ps3_geom_test`, package `ps3_geom_test.gnpdrm.pkg`,
  TITLE_ID `GEOMTEST1`) - opens `l01_escape`'s `level` and `level.geom`
  through the real locator and reports: chunk tables, per-buffer declaration /
  stride / counts / byte offsets, SWI items and windows, sectors, portals,
  visuals and their type histogram, the union bbox, the first world coordinates
  of the first buffer, and index-vs-vertex pairing for every VB/IB pair. It
  also prints user memory before/after each `r_open` and the time each open and
  parse took, which is the first real measurement of what a 54 MB level costs
  on the console.
- The probe asks the locator for the file names instead of hardcoding them, so
  it does not depend on which separator the PS3 registers archive entries with.

Build gotcha worth remembering: the ps3dev libstdc++ has neither
`std::to_string` nor `std::snprintf`/`snprintf` (newlib declares the latter only
under a C99/POSIX visibility the C++ headers do not request here), so
`ps3/geom` uses plain strings and no formatted output.

Next:
- Install and run the package; the expected output is ~30 vertex buffers and
  index buffers for l01_escape, geometry totals near 1.2 M vertices and 2.3 M
  indices (to be confirmed), the SWI count, and the level bbox. The probe also
  answers the open question from the consolidation log: whether the compressed
  span of `level.geom` fits the 32 MiB `mmap` stub.

## 2026-10-21 - Milestone 5, step 2: the crash explained, level.geom now pages

The step-1 probe ran on hardware and stopped right after
`user memory (with level.geom open)`. It was not a hang: the process died inside
`parse_level_geometry()` and nothing was left to write a line.

Cause, from the log itself:
- `r_open(level.geom): ok, 0 ms` and `used 14 MiB` before and after the open.
  A compressed 57 MB entry would have allocated 57 MB and taken hundreds of ms,
  so **level.geom is stored uncompressed** in this copy of the archives and
  `file_from_archive()` took the `CPackReader` path.
- That path needs `mmap()` of the whole ~57 MB entry. The PS3 stub refuses
  anything above 32 MiB (`PS3_MMAN_STUB_MAX_BYTES`) and returned `MAP_FAILED`,
  but the guard was `VERIFY3(...)`, which is `do {} while (false)` in release
  (`xrDebug_macros.h:198-200`). The reader was built on address `-1 + offset`,
  `begin()` returned it, and the first byte the parser read faulted. Hence no
  "FATAL" text anywhere.

Decision (user): **page big entries, do not materialize them.** The engine
already ships that reader - `CStreamReader`, used by the engine's own loader
(`r2_loader.cpp` opens `level.geom` with `FS.rs_open`, not `r_open`), 1 MiB
windows via `BIG_FILE_READER_WINDOW_SIZE`. A second pager would have duplicated
tested code. What was missing was a parser that can read *through* it.

Works:
- `ps3/geom/level_format.{h,cpp}` now parses through a `Reader` interface
  (`uint64 size()`, `bool read(offset, dst, count)`) instead of a raw buffer,
  with `MemoryReader` for tests and materialized files. The old pointer
  signatures remain as inline overloads, so `tools/geom-selftest.cpp` compiles
  unchanged. Offsets reported are still absolute file offsets; no vertex or
  index byte is ever read by the parser itself (payloads are skipped by offset).
  Host selftest: all checks pass. Standalone PPU compile of the module with
  `-Wall -Wextra`: clean.
- `ps3/fstest`-style probe (`ps3/geomtest`) now opens `level.geom` with
  `FS.rs_open` and adapts `CStreamReader` to `ps3geom::Reader` (seek + read),
  so the 57 MB file is never in RAM; `level` (4 MB) still goes through
  `r_open`, exactly like the engine. The index scan and the "first vertices"
  read now go through the same interface (index scan in 64 KiB chunks).
- Upstream, `XR_PLATFORM_PS3`-gated: `file_from_archive(IReader*&)` checks the
  `mmap` result explicitly and returns `nullptr` with a log line instead of
  building a reader over `MAP_FAILED`; `file_from_archive(CStreamReader*&)`
  reports a compressed entry and returns `nullptr` instead of raising the
  release-mode `R_ASSERT2` dialog (on a console that dialog is
  indistinguishable from a hang). Callers already handle a null reader.
- Why `rs_open` and not a paging `IReader`: `IReader`'s contract is a
  contiguous buffer (`pointer()`, `begin()`, and `open_chunk()` which builds a
  view into it), so it cannot page without upstream surgery. `CStreamReader` is
  the engine's answer to that and is what the renderer's loader uses.
- Rebuilt: `ps3_geom_test` ELF 1,908,768 B;
  `ps3_geom_test.gnpdrm.pkg` 648,624 B with `USRDIR/EBOOT.BIN` 633,008 B;
  `ps3_fs_test` and `ps3_xrcore_link_test` still build clean after the xrCore
  change.

Not yet run on hardware. Expected log this time:
`level.geom: 56995500 bytes, streamed in 1 MiB windows, N ms`, then the chunk
table, ~30 VB/IB pairs, the SWI count, first vertices as metres inside the
level, and `index/vertex pairing: ok`. Memory should stay at 14 MiB used while
the geometry is parsed. If `rs_open` returns null the log says so and falls
back to `r_open`, which now fails cleanly instead of crashing.

Next:
- Read the hardware log, then move to the presentation step on `ps3-demo`
  (`docs/ps3/BRANCHES.md`): VB/IB into RSX memory, one MVP, flat shading.

## 2026-10-21 - Milestone 5, step 3: level.geom pages on hardware; `level` parses

Hardware run of the step-2 package (logs in `<logs>/`, 18:11). The
paging path works and the `level` file is fully understood:

    rs_open(level.geom) ... streamed in 1 MiB windows, 128 ms
    user memory (with level.geom open): used 15 MiB     (+1 MiB = one window)
    parse level.geom: FAILED, 866 ms
    level.geom error: vertex and index buffer counts differ

- `level.geom` is no longer materialized: 57 MB opened in 128 ms for 1 MiB of
  RAM (the window), and a 57 MB re-read for the dump/parse later.
- `level` (4 MB, `r_open`, 90 ms) parses completely and plausibly:
  7 chunks `1(4) 4(5520) 6(4428) 7(396) 3(4065388) 2(17864) 8(948)`,
  396 shaders, 11,538 visuals, 69 portals (all with >= 3 vertices), 24 sectors,
  visual types MT0=2861 MT1=1917 MT2=411 MT6=1839 MT7=2822 MT11=1688,
  bbox (-706.30 -96.88 -1132.78) .. (791.92 115.44 1284.65).
  Sectors look sane (root visuals 9621..9665, last one with 56 portals).
  Portal and sector layouts are therefore confirmed on real data.
- Memory: 14 MiB used after init, 15 MiB while a window was mapped, back to
  14 MiB after close. The whole geometry pass costs one 1 MiB window.

The only failure is the equality check I added myself:
`CRender::LoadBuffers` reads a `u32` count before the VB list and another
before the IB list and never compares them (`nVB`/`nIB` are separate vectors,
`getVB(id)`/`getIB(id)` are independent), so differing counts are legal. It is
now a warning, and the probe reports the counts and chunk table even when a
parse fails, so a failed run is diagnosable from one log.

Next iteration (built, not yet run):
- Probe also dumps the exact bytes it parsed to
  `/dev_hdd0/tmp/xrtest/dump/level.geom` and `.../dump/level` (1 MiB steps),
  so the PC can inspect the same file and this stops costing console runs.
- Host has the game install at
  `<S.T.A.L.K.E.R. installation>/`
  (`gamedata.db0..db9`), but no loose `level.geom`: the `.db` container would
  have to be unpacked on the PC (trivial_encryptor + LzHuf) before the dumps
  are available, so the console dump is the cheap route for now.
- `ps3/geom` is xrCore-free, so once `level.geom` is on the PC a one-file
  `MemoryReader` tool reproduces every future format question on the host.

## 2026-10-21 - Milestone 5, step 4: level.geom format confirmed on hardware

Second hardware run (18:28) of the same probe:

    dump -> .../dump/level.geom: ok, 10413 ms
    parse level.geom: ok
    level.geom warning: vertex and index buffer counts differ
    geom: 4 chunks: 1(4) 9(37295312) 10(19330928) 11(369224)
    geom: 19 vertex buffers, 1165444 vertices, 37294208 bytes
    geom: 10 index buffers, 9665442 indices (3221814 triangles), 19330884 bytes
    geom: 97 SWI items, 45910 windows
    index/vertex pairing: ok

- Every size reconciles: VB chunk 37,295,312 = 37,294,208 of vertex data + 19
  declarations/counts; IB chunk 19,330,928 = 19,330,884 + 40 + 4.
- Every VB is 32 bytes/vertex and packs ~65,532 vertices (D3D9 16-bit index
  limit); every IB packs ~1,048,575 indices (2 MB). Declarations are
  `position0:float3@0 normal0:d3dcolor@12 tangent0:d3dcolor@16
  binormal0:d3dcolor@20` plus either `color0:d3dcolor@24 texcoord0:short2@28`
  or `texcoord0:short2@24 texcoord1:short2@28`.
- 19 VBs vs 10 IBs is legal and index pairing is *not* the real mapping:
  visuals reference these as shared containers (`OGF_GCONTAINER` in an OGF
  gives `ID, vBase, vCount` for the VB and `ID, iBase, iCount` for the IB -
  `FVisual.cpp:36-54`). So the demo must read the per-visual container
  references from `level`'s `fsL_VISUALS`, not pair VB[i] with IB[i]. That the
  first 10 pairs happened to validate is a bonus, not the model.
- Cost: 57 MB streamed in 1 MiB windows took 10.4 s (~5.5 MB/s effective,
  ~2x read amplification from `CStreamReader::r` remapping once more at the end
  of a full-window read) and the header-only parse is ~1 s. The demo upload
  will need a wider window before it feels acceptable.
- The dump is on the console at `/dev_hdd0/tmp/xrtest/dump/{level,level.geom}`
  so the PC can work on the same bytes; the 4 MB `level` is the one that
  matters for the visual->buffer mapping.

## 2026-10-21 - Milestone 5, step 5: visual -> container mapping settled (host, on the dumps)

Work done on the two dumps the user copied to `<logs>/dump/`
(`level` 4,094,604 B, `level.geom` 56,995,500 B). No console run.

Shared code (`ps3/geom`, master):
- `Visual` now carries the `OGF_GCONTAINER` reference (`vb_index`, `v_base`,
  `v_count`, `ib_index`, `i_base`, `i_count`) plus `has_fastpath`;
  `parse_visuals()` walks every OGF chunk of a visual instead of stopping at
  `OGF_HEADER`, and rejects a container that is not 24 bytes.
- New `tools/level-verify.cpp` re-checks a dump end to end on the PC.
  l01_escape: **5 checks, 0 failures**.
- Self-test covers the new fields and the short-container error; `ps3_geom_test`
  still builds clean for the PPU; the probe logs the same summary now.

What the files actually contain (this is the demo's model):
- 11,538 visuals = 7,782 with a container + 3,756 nodes: MT1 hierrarhy 1,917
  (`OGF_CHILDREN_L`) and MT6 LOD 1,839 (`OGF_LODDEF2`) have no container, and
  every *leaf* visual has one.
- Types: MT0 2,861, MT1 1,917, MT2 411, MT6 1,839, MT7 2,822, MT11 1,688.
- Container ranges lie inside their buffers, `i_count` is always a multiple of
  3, and **every index is below its own visual's `v_count`** - indices are
  `v_base`-relative. That is the pairing proof: the buffers are 19 VBs and 10
  IBs, so buffer i is not paired with buffer i.
- **MT0/MT2 are baked world space**: the bbox of the referenced vertex range
  equals the visual's `OGF_HEADER` bbox for all 3,272 of them (worst error
  0.001 m). No transform needed to draw them.
- **MT7/MT11 are trees in model space**: 2,822 MT7 visuals share 79 container
  tuples, 1,688 MT11 visuals share 97, and their header bbox is the *instance*
  position (e.g. data +-1.6 m vs header at z 661..667). They need per-instance
  transforms (`OGF_TREEDEF2`) and are not drawable from a container alone.

Demo consequence: draw the 3,272 MT0/MT2 visuals with an identity transform -
4,019,745 indices = 1,339,915 triangles in 3,272 draws, from 19 VBs (36 MiB)
and 10 IBs (18 MiB). Trees are a later step. 3,272 draws per frame is the first
number to measure on RSX; if it is too slow, the merge (copy each visual's
vertices into RSX-sized batches and rebase indices) is the known fix.

Next: `ps3-demo` - merge master, then the RSX presentation (upload the buffers,
one MVP, flat shading via `cgcomp`-compiled shaders, no lighting).

## 2026-10-21 - Milestone 5, step 6: RSX demo of l01_escape (built, not yet run)

Branch `ps3-demo` (see `docs/ps3/BRANCHES.md`), `master` merged in first. All
shortcuts are listed in `docs/ps3/DEMO.md`.

Master work in this step - PS3 paging window (`xrCore`):
- `BIG_FILE_READER_WINDOW_SIZE` is 8 MiB on PS3 (1 MiB elsewhere). The step-4
  measurement (57 MB in 10.4 s, ~2x read amplification) was dominated by 1 MiB
  `CStreamReader` windows; the demo has to read the whole file before its first
  frame.
- `CStreamReader::construct()` (POSIX) clamps the window to the entry size on
  PS3. `map()` can only clamp to the whole archive, so without this every
  `rs_open()` of a small entry would map and read 8 MiB.
- Cost: up to +7 MiB per open stream (198 MiB free at that point in the demo),
  measured effect: the `uploaded ... to RSX in N ms` line of the demo log.

Shaders (`ps3/demo/shaders`, branch `ps3-demo`):
- `demo.vcg` (one `float4x4 mvp` uniform, position in, clip position + world
  position out) and `demo.fcg` (height ramp from a `float3 baseColour` and a
  `float4 heightRange`). 320 B vertex program, 448 B fragment program.
- `cgcomp` (ps3dev) loads NVIDIA's `libCg` at runtime and ps3dev does not ship
  it; the only copy on this machine is inside the Steam runtime. It works with
  `LD_PRELOAD=$CG_LIB/libCg.so` (putting `CG_LIB` on `LD_LIBRARY_PATH` instead
  makes an older bundled libstdc++ win and cgcomp dies on GLIBCXX_3.4.21).
- Decision (user): commit the compiled microcode, keep the `.cg` sources, and
  regenerate with `tools/ps3-shaders.sh` where `libCg` exists. The build reads
  `ps3/demo/shaders/demo_shaders.c` (aligned C arrays) and needs no Cg toolkit.
  Uniform names survive compilation - checked with `strings` on the blobs
  (`vertexPosition`, `mvp`, `worldPosition`, `baseColour`, `heightRange`).
- `raw2h` also emits a GAS `.s`; CMake does not enable the ASM language, and
  teaching a cross toolchain file an assembler for 768 bytes was not worth it,
  hence the C array.

The demo program (`ps3/demo/main.cpp`, target `ps3_demo`, TITLE_ID `DEMO00001`):
- video + RSX context (same flow as `ps3_rstest`), 1 MiB command buffer and
  8 MiB host buffer (2 MiB / 4 MiB was never tried; 0.5 MiB / 4 MiB is what
  ran in milestone 3),
- xrCore locator with the same `-fsltx /dev_hdd0/tmp/xrtest/fsgame.ltx` route
  as `ps3_fstest`/`ps3_geom_test`,
- `level` read whole (4 MB) for the visual -> container references, `level.geom`
  streamed (never materialized) and its 19 VBs (36 MiB) and 10 IBs (18 MiB)
  copied straight into RSX memory - the RSX pointer is the destination of the
  stream read, so there is no staging copy,
- one draw per MT0/MT2 visual: vertex attribute offset = `vb_offset +
  v_base * 32`, index range = `[i_base, i_base + i_count)` at `ib_offset +
  i_base * 2`. That is exactly the `v_base`-relative indexing the host verifier
  proved, so no index is ever rewritten,
- two fragment-constant buffers, one per colour group: the colour is rewritten
  between MT0 and MT2, and the GPU may still be reading the first one,
- 60 s of orbiting the level's own bounding box, fps logged every 5 s, then a
  clean `Core._destroy()`.

Numbers (from the dumps, logged again at runtime): 3,272 draws, 4,019,745
indices, 1,339,915 triangles per frame; 54.5 MiB of geometry in RSX memory plus
10.5 MiB for the two colour and one depth buffer; 4 MB `level` + an 8 MiB
window in main memory.

Host-side check of the camera math (`/tmp` only, nothing committed): with
`fov_y = 60 deg`, `orbit = 1.10 * extent` and `height = 0.45 * orbit`, all
eight corners of the level bbox stay inside NDC (worst |x| 0.54, |y| 0.71) for
the whole 26 s revolution, and the level centre projects to (0, 0) with
`0 < z_ndc < 1`. At `0.65 * extent` the box left the screen at some angles.

Build: `ps3_demo` ELF 1,974,416 B, `ps3_demo.gnpdrm.pkg` 680,048 B,
`USRDIR/EBOOT.BIN` 664,432 B. TLS is still 0x227d8.

First hardware run (log: `ps3_demo.log`): every number above came out as
expected - 11,538 visuals in 199 ms, 57 MB of `level.geom` in 893 ms, 55,297 KiB
uploaded in 1,337 ms, 3,272 draws / 1,340,015 triangles, and both colour groups
on screen. The picture, though, was a soup of white and green triangles and the
first frame took ~30 s. The expectation written here before the run,
`shaders: vp 320 bytes, fp 448 bytes`, was simply wrong: the actual log says
`vp 112 bytes, fp 272 bytes`, which are the microcode lengths inside the
320/448-byte Cg blobs. The cause was the payload byte order, diagnosed and fixed
on `master` (step 7, `ps3/geom/endian_swap`); this branch now converts the
payloads while uploading them.

## 2026-10-21 - Milestone 5, step 7: the RSX fetches big-endian; payload swap

Trigger: the first hardware run of the `ps3-demo` presentation (its own entry on
that branch). The level rendered as a soup of white and green triangles at about
30 s per frame. The demo log agreed with every previous measurement, so the
geometry, the containers and the draw ranges were all as verified on the host;
what reached the GPU was not.

Cause: **the RSX fetches vertex and index data big-endian, and level.geom stores
its payloads little-endian.** The demo copied the payload bytes straight into RSX
memory, so the GPU read e.g. the float 100.0f (stored `00 00 C8 42`) as
`0x0000C842` = 1.1e-41, or a negative coordinate's low bytes as an exponent near
2^38: vertices flew to +-1e38, triangles covered the screen, and 1.34 M of them
explained the 30 s frame.

Evidence, not a guess:
- PSL1GHT's own graphics sample reorders texture bytes for exactly this reason:
  `samples/graphics/rsxtest/source/main.cpp`, `loadTexture()`, reads a GIMP RGBA
  dump (`R,G,B,A`) and writes memory as `A,R,G,B` for
  `GCM_TEXTURE_FORMAT_A8R8G8B8` - the byte order a big-endian 32-bit word means.
- The header fields of the same files already had to be swapped
  (`open_chunk`, `archive_file_header`, `level_format.cpp`), and the parser's
  header reads and the host verifier's world-space bbox check both agree with
  the hardware, so the files are little-endian beyond doubt.
- The `ps3_demo` log line that looked wrong, `shaders: vp 112 bytes, fp 272
  bytes`, is *correct*: those are the microcode lengths inside the 320/448-byte
  Cg blobs (`ucode_off` 0xd0 in the VP header, 0x70 in the FP header). The
  shaders were never the problem.

New shared module, `ps3/geom/endian_swap.{h,cpp}` (in `ps3geom`, no PSL1GHT
dependency):
- `swap_vertex_payload(data, count, stride, decl, stream)` converts one stream in
  place, element by element, driven by the buffer's own D3D9 declaration
  (`vertex_element_units()` maps every `D3DDECLTYPE` to a 16- or 32-bit unit),
  and refuses an element that falls outside the stride instead of running off the
  end.
- `swap_index_payload(data, count)` swaps a u16 index buffer.
- The demo runs it on a cached staging buffer, not in RSX memory (which is mapped
  uncached): one buffer sized for the largest VB.

Verified on the host against the real dumps (`tools/level-verify.cpp`, now
including the payload):
- VB 0's first vertices after the swap are `(1.42 0.33 1.41) (1.42 0.15 1.27)
  (1.42 0.15 1.27)` - the exact values the hardware probe printed for the same
  bytes in the geomtest run, so the converted payload is the data the console
  parsed.
- All 1,165,444 positions decode finite and in range; their union is
  `(-706.3 -96.9 -1132.8) .. (791.9 115.4 1284.6)`, the same box the demo's
  MT0/MT2 draw list reported on hardware.
- Read big-endian *without* the swap, the same first vertex is
  `(-5.9e23 -4.5e12 -3.2e19)` - the failure mode, now a recorded number.
- `level-verify`: 7 checks, 0 failures. `tools/geom-selftest.cpp` covers the new
  module: every declaration type's unit table matches the D3D9 size table, the
  real SoC layout is reversed per element, a second swap restores the original
  bytes, stream 1 is left alone, and short/zero-stride declarations are rejected.
- `ppu-g++ -std=c++17 -O2 -Wall -Wextra` compiles the module clean; `ps3geom`
  rebuilds.

Next: the demo branch consumes it - swap while uploading - and the next hardware
run should show the level instead of the soup.

## 2026-10-21 - Milestone 5, step 8: demo uploads converted payloads (built, not run)

`ps3-demo` merged `master` (step 7, the byte-order fix) and now converts every
payload on its way into RSX memory:

- `ps3/demo/main.cpp`, upload loop: `level.geom`'s 19 VBs and 10 IBs are read
  into one cached staging buffer (sized for the largest payload, 2,048 KiB),
  converted with `ps3geom::swap_vertex_payload()` (driven by each buffer's own
  declaration) / `swap_index_payload()`, and only then `memcpy`-ed into the RSX
  allocation. RSX memory is mapped uncached, so converting it in place would
  mean reading it back through that mapping.
- The demo now refuses to draw data it does not trust, because a wrong payload
  is invisible in a screenshot but obvious in a number:
  - a vertex buffer whose stride is not the 32 bytes `draw_frame()` binds is an
    error (l01_escape uses 32 for all 19);
  - after conversion, every position of every buffer is read back on the PPU -
    which is big-endian like the RSX, so the same four bytes are the same float
    as the GPU fetches - and a position outside +-100 km (or NaN/inf) makes the
    program stop with `not level coordinates, refusing to draw`.
  - the converted range is logged as `vertex positions: ...`, which on this
    level must read `(-706.3 -96.9 -1132.8) .. (791.9 115.4 1284.6)` - the same
    box the draw list reports.
- The log line that looked like a shader mismatch is renamed:
  `shaders: vp microcode 112 bytes, fp microcode 272 bytes`, with a comment
  that those are the code lengths inside the 320/448-byte blobs. It cost a
  session to re-derive; it should not cost another.

Expected next log: the same numbers as the first run plus the converted vertex
range, and a real frame rate instead of ~0 fps. Then the demo measures what it
exists to measure: 3,272 MT0/MT2 draw calls, 4.02 M indices per frame.

## 2026-10-21 - Milestone 5, step 9: the blank screen was a missing viewport

The step-8 package ran on hardware (log: `ps3_demo.log`): the payload fix
worked exactly as designed - 59.6-59.9 fps, and

    uploaded 55297 KiB to RSX in 2295 ms (payload converted to the RSX byte order)
    vertex positions: (-706.3 -96.9 -1132.8) .. (791.9 115.4 1284.6)

which is the level's own bounding box to the millimetre. The screen, however,
showed only the clear colour (`0x00101820`, the dark blue-grey that was
mistaken for black) for 60 s and then the XMB.

Cause: **the demo never called `rsxSetViewport()`.** The RSX viewport transform
is not part of the surface or the clip rectangle; it powers up as a 4096x4096
target (`rsxSetViewport` doc block, `rsx/commands_inc.h:290-297`: scale
`(2048, 2048, 0.5, 0)`, offset `(2048, 2048, 0.5, 0)`), and
`rsxSetViewportClip()` only writes `NV40TCL_VIEWPORT_CLIP_HORIZ`
(`librsx/commands_impl.h:251-260`) - it does not touch the scale or the offset.
So the scene was projected into a 4096x4096 screen and the 1280x720 target only
showed its top-left corner: NDC x in [-1, -0.375] and y in [0.65, 1], which for
this camera is empty sky. The 3,272 draws therefore rasterised almost nothing,
which is also why the frame rate was a full 60 fps - the number was a warning
sign, not a good result.

Fixes and bring-up aids (all `ps3-demo`):
- `draw_frame()` now sets the viewport every frame (y scale negated, so NDC +y
  is up - the same values as the PSL1GHT `rsxtest` sample's `setDrawEnv()`),
  and sets the rest of that sample's state explicitly: colour mask, shade model,
  front face, `rsxSetZMinMaxControl(GCM_FALSE, GCM_TRUE, GCM_FALSE)` and the
  six user clip planes disabled.
- The vertex attribute slot is no longer assumed: `rsxVertexProgramGetAttrib(
  vpo, "vertexPosition")->index` is logged and used
  (`rsxVertexProgramGetAttribIndex` is declared in the header but is not in
  `librsx.a` - checked with `ppu-nm`).
- `docs/ps3/DEMO.md` entries 7 and 8: a magenta clip-space marker triangle drawn
  with `mvp = identity` after the level (needs only the vertex program, the
  viewport and the draw path), and a one-shot framebuffer readback on frame 30
  that logs how many pixels differ from the clear colour, their bounding box and
  a sample value.

Expected in the next log:
    shaders: vertexPosition is attribute 0
    framebuffer N: corner 0x00101820, <large> of 921600 pixels differ ..., x 0..1279, y 0..719
and a screen that shows the Cordon plus the magenta marker. If the readback
count is 0 but the log is otherwise complete, the GPU is not drawing at all and
the marker/level data are both innocent; if the count is large but the screen is
still clear-coloured, the fault is on the display/flip side, not in the
pipeline.

Build: `ps3_demo` ELF 1,974,416 B, `ps3_demo.gnpdrm.pkg` 683,248 B,
`USRDIR/EBOOT.BIN` 667,632 B, TLS unchanged at 0x227d8.

## 2026-10-23 - Step 10: the hard crash after the shader line; trace build

Hardware: the step-9 package stopped right after
`shaders: vertexPosition is attribute 0`. Black screen (the TV lost the
signal), HDD blinking, no return to the XMB. `emit()` flushes stdout and the
log after every line, so the log genuinely ends there, and the step-8 package
(which reached 300 frames) differs only by the new code: the attribute lookup,
a third fragment-constant allocation and `init_marker()`.

Ruled out, with evidence (no console time spent):

- **The attribute lookup worked** (it printed index 0), so it is not the
  lookup itself.
- **Tiny `rsxMemalign` allocations.** The PSL1GHT heap (`librt/heap.c`,
  `heapAllocateAligned`/`__heap_block_split`) runs with
  `page_size = CPU_ALIGNMENT = PPU_ALIGNMENT = 8`, `HEAP_BLOCK_HEADER_SIZE` 16,
  `HEAP_BLOCK_ALLOC_BONUS` 8, so `min_block_size = 30` and tiny blocks are
  legal. It was compiled for the host with spinlock stubs
  (`/tmp/opencode/heaptest`, not committed) and fed the demo's exact sequence -
  3 display buffers, 3 x 272-byte constants, the 96 + 6-byte marker buffers,
  then 2 MB + 6 KB geometry buffers - for 6 heap sizes x 8 base alignments,
  validating the free list and the block chain after every allocation:
  **48 runs, 0 failures**. The 6-byte allocation does not corrupt the heap.
- Stack: `main`'s frame is 1,488 bytes (`ppu-objdump`); the crash is not a
  stack overflow in the demo's own code.
- RSX heap size: step 8 already uploaded 55 MB into it, so exhaustion is not
  plausible at 10.5 MB of display buffers.

Built (not yet run): the log is now a trace, because the level load is the one
silent stretch (its first line comes after `r_open` + parse) and a crash there
is indistinguishable from a crash in `init_marker()`:

- `trace()` in `ps3/demo/main.cpp` writes `[ps3] >> <ms> ms: <step>` and
  flushes, *before* each step (never after), so the last line of a truncated
  log names the call that was entered. It covers the program setup, every
  fragment-constant allocation (with the pointer and the offset), the marker's
  allocation / fill / `rsxAddressToOffset`, the level search / `r_open` /
  parse / `rs_close` (and the same for `level.geom`), every vertex and index
  buffer upload, frame 0 and the frame-30 readback.
- `init_marker()` now allocates **one** 4 KiB RSX block (vertices at 0,
  indices at byte 128) instead of two sub-128-byte blocks, and it no longer
  aborts the demo: `g_marker_ready` skips the marker, the level is still drawn.
- The marker is allocated *after* `load_level()`, so it cannot hide the level
  log.
- `demo_exit()`: every exit path waits for the last flip, calls `rsxFinish`,
  closes the log and returns - a failed run should now come back to the XMB
  instead of looking like a hang, and the log says `demo exiting with N`.

Build: `ps3_demo.gnpdrm.pkg`, `USRDIR/EBOOT.BIN` 668,720 B (the trace strings
cost ~1 KB). Next: read the log - the last `>>` line names the failing call.

## 2026-10-23 - Step 11: trace run - the crash is the marker's first store

The step-10 trace build ran on hardware (log: `<logs>/ps3_demo.log`).
Same symptom as before: black screen, HDD LED blinking, no return to the XMB.
The log is complete up to the marker and ends there:

    uploaded 55297 KiB to RSX in 2204 ms (payload converted to the RSX byte order)
    vertex positions: (-706.3 -96.9 -1132.8) .. (791.9 115.4 1284.6)
    user memory (after upload): total 209 MiB, available 179 MiB, used 29 MiB
    MT0: 2861 draws, 587021 triangles
    MT2: 411 draws, 752994 triangles
    frame: 3272 draws, 1340015 triangles
    drawable bbox: (-706.3 -96.9 -1132.8) .. (791.9 115.4 1284.6)
    >> 1752013169 ms: marker: init_marker()
    >> 1752013169 ms: marker: allocating one RSX block
    >> marker: filling 3 vertices at ca96f7c0

So the whole load path is now proven on hardware: 55,297 KiB (56.6 MB) of
converted geometry copied into RSX memory in 2.2 s, the vertex range equal to
the level's bbox to the millimetre, 3,272 draws / 1,340,015 triangles built,
memory at 29 MiB of 209. The 4 KiB marker `rsxMemalign(64, 4096)` returns
`0xca96f7c0` and **the first PPU store into it is where the program dies** -
inside the fill loop of `init_marker()`, since `marker: filling 3 indices` (the
next line) never printed. `demo_exit()` never ran either (no `demo exiting with
0`), so the process is destroyed without any C++ unwinding, which is the
signature of a kernel-level exception, not an `abort()`.

Ruled out for this entry (host evidence only, no console time spent):
- **The address is legitimate.** The fragment-constant pointers
  (`cdf72e00/cdf72cc0/cdf72b80`) minus their printed offsets put
  `localAddress` at `0xc0000000`, so the marker is at offset `0xa96f7c0`
  (177.6 MB) - inside the 256 MB window. It is 64-byte aligned (`0x7c0`).
  The geometry span ends at about `0xa972f80` (constants at `0xdf72b80` minus
  the 0x3601c00 bytes uploaded), so the marker sits ~14 KB below the last VB/IB
  block: exactly where the next allocation after 56 MB of geometry belongs.
- **The stores are ordinary.** `std::memset(vertex, 0, 32)` plus three `float`
  stores compile to four `std` (8-byte) and three `stfs` (4-byte) stores at
  `-mcpu=cell -O2` - no `dcbz`, no vector stores, all naturally aligned inside
  the block. (Checked by compiling the same construct standalone.)
- Still ruled out from step 10: the attribute lookup, tiny `rsxMemalign`
  allocations (heap swept on the host over the demo's exact sequence, 48 runs,
  0 failures), stack size (`main`'s frame is 1,488 B), RSX heap exhaustion.

What is left as a hypothesis, and is deliberately *not* a conclusion: the
geometry path has only ever written RSX memory through `memcpy`, so a 56 MB
`memcpy` is proven and a hand-written store loop is not. The cheap way to test
that is to build the marker's 3 vertices and 3 indices in main RAM and
`memcpy` them into the 4 KiB block - the same operation class that is already
known to work - with a trace on each side of the memcpy. If that still dies,
the next refinement is per-store tracing (the `memset` 8-byte stores vs the
`stfs` 4-byte stores) and logging the geometry span next to the marker offset
to prove the block does not overlap a geometry allocation.

Open question for the next session, worth answering from the PSL1GHT sources
before another console run: whether a PPU store into the RSX local-memory
window at `0xc0000000 + offset` can fault for reasons other than a bad address
(the mapping's attributes, and what `rsxMemalign` does when the heap has been
allocated downward by 56 MB).

## 2026-10-23 - Step 12: marker deferred to frame 120, filled by memcpy (built, not run)

Step 11 left one change worth trying and one workflow problem. This step does
both, on `ps3-demo` only (the marker is a demo aid, so nothing here is master
work).

Workflow change - the fault can no longer hide the level:
- `init_marker()` is now called **at frame 120** (`kMarkerFrame`) instead of
  before the draw loop. The reasoning is in `docs/ps3/DEMO.md` entry 7: the
  marker writes into RSX memory, which is the only operation in this program
  that has killed the console, so it must not be able to run before the level
  has been drawn. By frame 120 the level has been on screen for two seconds and
  the frame-30 readback has already been logged, so this run measures the level
  even if the marker kills the console again. `draw_frame()` already guards the
  marker with `g_marker_ready`, so frames 0..120 simply draw the level alone.

The fill itself, changed to the one write class hardware has accepted:
- `init_marker()` builds the three vertices and three indices in **main-RAM
  stack buffers** and `std::memcpy`s them into the 4 KiB RSX block (vertices at
  byte 0, indices at byte 128). That is the same operation as the geometry
  upload, of which 56 MB is proven on hardware, and it is now the only way this
  program writes into the RSX window.
- The block is then **read back on the PPU** and logged as
  `marker: block holds %lx %lx, first index %u` - expected
  `0 3f0cccd, first index 1` (word 0 is x = 0.0, word 1 is y = 0.55f, the second
  index is 1). Reading a mapped window is legal, and a wrong value means the
  write silently went somewhere else rather than that the draw is broken.
- Traces (`trace()`, so timestamped and flushed before the call) surround both
  memcpys and the readback, so a truncated log again names the exact statement.

New diagnostics for the address question, answered from this run rather than
guessed at:
- `init_rsx()` logs `rsx: localAddress %lx, localSize %lu MiB` from
  `gcmGetConfiguration()` (`rsx/gcm_sys.h:1171`, fields `localAddress` /
  `localSize` in `gcmConfiguration`, `gcm_sys.h:745-753`). This is the window
  the PSL1GHT heap in `librsx/mm.c` is laid over, so it says definitively
  whether `0xca96f7c0` (step 11's crash address) is inside it.
- `gpu_alloc()` keeps the lowest and highest address it has handed out
  (`g_rsx_low` / `g_rsx_high`, geometry only) and `init_marker()` prints them
  next to its own block: `marker: block at %lx, RSX heap %lx..%lx`. If the next
  block lands below the geometry's low water mark it is a fresh block; if it
  lands inside `low..high` the PSL1GHT heap has handed the same memory out
  twice, which would be the actual bug rather than a memory-ordering mystery.

Build: `ps3_demo` ELF 1,974,416 B, `ps3_demo.gnpdrm.pkg` 684,592 B,
`USRDIR/EBOOT.BIN` 668,976 B, no new warnings (only the two pre-existing
`PlatformPS3.inl` `TRUE`/`FALSE` redefinitions and the `#pragma warning` noise
from `xrCore.h`).

Expected log next run: the load lines as before, then
`rsx: localAddress c0000000, localSize N MiB`, `frame 0: presented`, the frame-30
readback numbers, and at frame 120 the marker block address with the heap range
and its readback values. The screen should show the Cordon from the first
second, and the magenta triangle two seconds in.

## 2026-10-23 - **Milestone 5 closed**: l01_escape on the RSX, 60 fps, clean exit

Hardware run of the step-12 package (log: `<logs>/ps3_demo.log`). The
Cordon is on screen - untextured, flat colours by design - with the magenta
marker triangle over it, 60 s of orbit, then a clean return to the XMB. Whole
log is 106 lines, no gap, no crash.

    user memory (after upload): used 29 MiB     (of 209 MiB total)
    >> 1755537054 ms: frame 0: clear and draw
    frame 0: presented
    >> 1755537595 ms: frame 30: framebuffer readback
    framebuffer 1: corner 0xff101820, 60048 of 921600 pixels differ from the clear colour (6.5 %)
    framebuffer 1: drawn pixels x 308..982, y 293..457, first 0xff88857d
    >> marker: block at ca96f7c0, RSX heap ca970800..cdf72780
    marker: memcpy the vertices into the block / the indices / memcpys returned
    marker: ready, block offset 177665984, vertices 177665984, indices 177666112
    marker: block holds 0 3f0ccccd, first index 1
    frame 269: 53.7 fps        (first 5 s, includes the frame-30 readback hitch)
    frame 300: 59.9 fps        (every 5 s interval after that, vsync-bound)
    demo finished after 3565 frames
    demo exiting with 0

What those numbers settle:
- **Performance**: 3,272 draw calls and 1,340,015 triangles per frame at a
  locked 59.9 fps (vsync, not the limit). The draw-call question that
  `docs/ps3/DEMO.md` entry 4 exists to answer is answered: per-visual draws are
  cheap enough on RSX, so the index/vertex merge is *not* needed for one level,
  and the 53.7 fps in the first interval is the readback stall plus startup, not
  steady-state cost. Remaining headroom for lighting/textures is unknown; it is
  no longer unknown whether the submission path can carry this level.
- **The frame is really drawn**: 60,048 of 921,600 pixels (6.5 %) differ from
  the clear colour, inside one contiguous box (`x 308..982, y 293..457`), which
  is what a 2,098 m wide, 130 m tall level looks like from an orbit radius of
  1.1 x extent (2,300 m) at 60 deg vertical FOV. The 6.5 % is the fix for a
  "black screen" report: it makes "drawn but small" a number.
- **The marker's address was never the problem**: the block came back at
  `ca96f7c0`, the exact address that died in step 11, and the logged heap range
  `ca970800..cdf72780` shows the block sits 0x1040 bytes (4,160 = 4,096 + 64)
  *below* the geometry's low-water mark. So it is a fresh block, freshly carved
  below 56 MB of geometry, and the PSL1GHT heap behaved correctly all along.
- **The memcpy lands byte-exact**: `marker: block holds 0 3f0ccccd, first index
  1` read back through the PPU is exactly the 96 bytes written (x = 0.0, then
  y = 0.55f = 0x3f0ccccd; second index 1), and the offset `177665984` equals
  0xca96f7c0 - 0xc0000000. PPU reads *and* writes of the RSX window both work.

Still open, and recorded as open rather than explained: **why step 11's store
loop faulted**. Two things changed at once between that run and this one (the
block is now created at frame 120 instead of before the loop, and it is filled
by `std::memcpy` from stack buffers instead of a `memset` + float-store loop),
and the store loop's instruction mix is provably ordinary (four `std` + three
`stfs`, no `dcbz`, no vector stores, verified by compiling the same construct
for the PPU). The experiment that would separate the two variables is small and
deliberate: at some late frame, run the store loop into a *separate* 4 KiB block
and read it back. If it faults, hand-written stores into the RSX window are
banned for the whole port and `ps3/` needs that rule written down; if it works,
the startup timing was the variable. The workaround in the tree (stack buffer +
`std::memcpy`) is on the demo branch and costs nothing, so this is not urgent -
but it must not be closed as "understood" without that run.

Milestone 5 is therefore done: `level` + `level.geom` parsed on the PPU, 54.5 MiB
of geometry converted to the RSX byte order and uploaded, drawn with a
purpose-built RSX path (no `xrRender`), 60 fps, clean shutdown. Next on the port
proper is milestone 6, and the first questions there are shaders (the Cg
toolkit), textures, and the sector/portal traversal that replaces the flat draw
list.

`ps3-reviewer` over the step-12 diff found nothing blocking: `gcmGetConfiguration`
and the `gcmConfiguration` fields are as declared in `gcm_sys.h:1171/745-753`,
the marker's frame-120 ordering (initialised after `draw_frame()`, before
`flip()`) has no stale-buffer hazard, and the block's alignment is correct for
the word and halfword reads. Two cosmetic notes, both left as they are because
the committed tree must equal the binary that produced the log above:
- the marker readback reads `rsxMemalign`ed storage through `u32*`/`u16*`, which
  is a strict-aliasing violation by the letter of the standard (harmless here,
  and `volatile` is what forces a real hardware read rather than letting the
  compiler fold the just-written bytes into a constant);
- `trace()` formats `SDL_GetTicks()` (a `u32`) with `%lu`; `%u` is the correct
  specifier.

## 2026-10-23 - Milestone 6, step 1: DDS header reader + texture survey (built, not run)

Milestone 5 drew the level untextured, so the next question is what the level's
textures actually are, and it is not answerable by guessing: the RSX samples
DXT1/DXT3/DXT5 natively (`GCM_TEXTURE_FORMAT_COMPRESSED_DXT1` and friends in
`rsx/gcm_sys.h`), which would mean the archive bytes go straight into RSX memory
with no PPU decode and no uncompressed copy, while a TGA or uncompressed-DDS set
would need a decode step and four times the memory. Both are plausible for a
2007 D3D9 title, so this step measures it on master (this is shared work, not a
demo shortcut) before any texture code is designed.

Works (host-side so far):
- `ps3/tex/dds.{h,cpp}` - a DDS header reader with no xrCore and no PSL1GHT
  dependency, in the same shape as `ps3/geom`: every field is assembled from
  bytes because a DDS header is little-endian and the PPU is big-endian. It
  reports format (DXT1/DXT3/DXT5, A8R8G8B8, X8R8G8B8, A8B8G8R8, X8B8G8R8,
  R5G6B5, A1R5G5B5), dimensions, mip count, the pixel-data offset (128), and
  computes level-0 and full-mip-chain byte counts from the dimensions rather
  than trusting `dwPitchOrLinearSize`, which archivers write inconsistently.
  Odd sizes are handled the way the hardware does: a mip smaller than one 4x4
  block still costs one block.
- `tools/dds-selftest.cpp` - builds synthetic headers and checks 29 assertions:
  the parsed fields of a DXT1 256x256 9-mip header, a DXT5 128x64 without
  `DDSD_MIPMAPCOUNT`, an uncompressed A8R8G8B8 with 3 mips, X8R8G8B8 mask
  detection, R5G6B5, a 4-level DXT1 chain where every level is one block, and
  nine rejection paths (truncated header, bad magic, header size 120, pixel
  format size 24, zero width, width > 8192, 20 mips, a `DX10` extended header, a
  TGA renamed to `.dds`). **All checks pass.** Two expectations written from
  memory were wrong (10,944 vs the correct 43,704 bytes for the 256x256 chain,
  14,336 vs 10,752 for the 3-mip RGBA chain) and were recomputed independently
  with a Python script before the test was changed - the implementation was
  right, the arithmetic in the test was not.
- `ps3/textest` (target `ps3_tex_test`, package `ps3_tex_test.gnpdrm.pkg`,
  TITLE_ID `TEXTEST01`) - the survey: walks every file in `$game_data$` through
  the real locator, counts an extension histogram (20 slots), counts files under
  `textures\`, and for every `.dds` reads the 128-byte header - `rs_open` first,
  `r_open` as the fallback - then prints format/dimension/mip histograms,
  on-disk vs level-0 vs full-chain byte totals, and eight real entries. The two
  open counters (`streamed`, `materialized`) also answer a separate question:
  whether textures are stored compressed inside the archives.
- Progress is printed every 2,000 files, so a truncated log still says how far
  the walk got, and memory is reported before and after `Core.Initialize`.

Build: `ps3_tex_test` ELF links, `ps3_tex_test.gnpdrm.pkg` 632,624 B,
`USRDIR/EBOOT.BIN` 617,008 B.

Expected log next run:
    [ps3] user memory (before init): total 209 MiB, ...
    [ps3] $game_data$: 29879 files
    [ps3] ... 2000 files walked, N dds
    [ps3] extensions (N distinct): dds ..., tga ..., ogf ..., ...
    [ps3] dds: N files, N parsed, 0 unreadable, N streamed, 0 materialized
    [ps3] dds formats: DXT1 N (x%), DXT5 N (y%), ...
    [ps3] dds level 0 total N MiB, full mip chains N MiB
    [ps3] e.g. textures\...\x.dds: 512x512, 9 mips, level 0 131072 bytes, DXT1

What each answer means for the design:
- Mostly DXT5/DXT1 with mip chains: upload the archive bytes as they are, RSX
  does the decode, and the budget is the on-disk total (level 0 chains only if
  we drop mips). This is the cheap path and it keeps `ps3/tex` to a header
  reader.
- A large uncompressed or TGA share: a decode step and 4x memory per texture is
  forced, and the level's texture set has to be budgeted per level (54.5 MiB of
  geometry already lives in RSX memory for `l01_escape`).

## 2026-10-23 - Milestone 6, step 2: the survey ran; the DDS set is DDS, and the parse was dead

First hardware run of the texture survey (`ps3_textest.log`, engine log
`xrtex survey_playstation 3 user.log`). It answered two questions and exposed a
bug in the third.

What the run measured, independent of the DDS parsing:

    $game_data$: 29879 files
    FS: 33752 files cached 15 archives, 7168Kb memory used.
    Init FileSystem 2.044257 sec
    extensions: efd bak ppe anm log ltx xml scc ltx~ script bin graph xr txt
                dds 5306 (none) 30 ai 18 cform 30 details 23 env_mod 15
                (other) 22180
    files under textures\: 5094
    dds: 5306 files, 5306 streamed, 0 materialized
    tga: 0 files
    dds on disk 2009 MiB
    survey took 42017 ms

- **There are no TGA textures.** 5,306 `.dds` and nothing else, so the format
  question has only one possible answer and no decode branch is needed for a
  mixed set.
- **`rs_open` opened all 5,306 of them**, 0 fell back to `r_open`. `rs_open`
  only streams *uncompressed* entries (`file_from_archive(CStreamReader*)`
  refuses a compressed one and returns null - step 2's upstream guard), so the
  textures are stored raw inside the `.db` files. Uploading a texture is
  therefore a straight copy from the archive window, with no LZO step in
  between - a different situation from `level.geom`, and worth knowing before
  writing the uploader.
- 2,009 MiB of DDS for the whole game, 5,094 of them under `textures\` (~397 KB
  average). For the RSX budget the interesting number is one level's share plus
  the shared tree it references, which is what the next survey breaks out.
- Cost: 42 s for 5,306 `rs_open`+close (about 8 ms each), which sets the
  expectation for loading a level's own texture set later.
- 22,180 files fell outside the 20-slot extension table, so the tree's real
  contents were only half visible; the table is now 40 slots.

The bug: **`dds: 5306 unreadable (shorter than 128 bytes)`, 0 parsed.**
`read_dds_header()` started with `unsigned got` and `got = stream->r(...)`, then
moved to `bool got` when `CStreamReader::r()` turned out to return `void` - but
the older `if (got < sizeof bytes)` guard was left in place below it. With `got`
a `bool`, `got < 128` is `1 < 128`, always true, so every file was rejected by
the *second* check before `parse_header()` was ever reached. The log's own
numbers disprove the message it printed: 5,306 files totalling 2,009 MiB cannot
be shorter than 128 bytes. Removed; the module was never at fault.

Host check added so this class of mistake is caught without a console:
`parse_header()` now also runs over the 25 real `.dds` files in the user's
`_appdata_/savedgames/` (savegame thumbnails written by the game itself):
**25 of 25 parse**, all `128x128, 1 mip, DXT1, 8192 bytes`. That is the first
confirmation against data this engine produced, and it is consistent with a DXT
set - though the archive survey is what decides that for the level textures.

Added to the survey for the rerun, to get the texture budget right the first
time:
- a histogram by larger dimension (`<=64` .. `>2048`), which is what decides how
  many textures fit and whether any exceed the RSX limit;
- an accumulator for `levels\l01_escape\*.dds` (count, on-disk, level 0), since
  one level's own textures are what the demo needs, not the game's 2 GB;
- the names of the six `.xr` files, which are where the R1-era shader/material
  tables live and therefore where the shader names in `level` resolve from.

Build: `ps3_tex_test.gnpdrm.pkg`, `USRDIR/EBOOT.BIN` 617,712 B.

## 2026-10-23 - Milestone 6, step 3: the survey works; DXT is 96 %, and a level needs 255 textures

Second hardware run of the fixed survey (`ps3_textest.log`). This one answered
the format question completely, and the shader strings turned out to name the
textures directly.

    dds: 5306 files, 5305 parsed, 1 unreadable, 5306 streamed, 0 materialized
    tga: 0 files
    dds largest 2048x2048, 3984 of 5305 are mipmapped
    dds formats: DXT1 2046 (38.6%) DXT3 416 (7.8%) DXT5 2614 (49.3%)
                 A8R8G8B8 225 (4.2%) R5G6B5 4 (0.1%)
    dds on disk 2009 MiB, level 0 1632 MiB, full mip chains 1958 MiB
    dds by larger dimension: <=64 546 <=128 434 <=256 1197 <=512 1763
                             <=1024 1235 <=2048 130 >2048 0
    levels\l01_escape: 15 dds, 29 MiB on disk, 26 MiB level 0
    survey took 42285 ms

- **95.8 % of the textures are DXT** (DXT5 49.3 %, DXT1 38.6 %, DXT3 7.8 %), so
  the RSX samples almost the whole game natively: no PPU decode, no
  uncompressed copy, and the archive bytes are the texture. The 229
  uncompressed exceptions (225 A8R8G8B8 + 4 R5G6B5, 4.3 %) need a per-pixel
  byte swap on upload but no format conversion.
- Nothing exceeds 2048 pixels, 130 files are 2048x2048, and 3,984 of 5,305 carry
  mip chains. `full mip chains` (1958 MiB) is slightly *below* `on disk`
  (2009 MiB) because 51 MiB is the one unreadable file plus files that carry
  more data than the chain this reader computes.
- `textures\sunmask.dds` is the single unreadable file: "pixel format not
  supported by this reader", i.e. neither DXT nor one of the RGB masks the
  module knows. One file, not on the level path; left open rather than guessed
  at (the next probe's missing/unreadable list would name it again if needed).
- Cost is unchanged at 42 s for 5,306 `rs_open`+close, ~8 ms each.

What the level actually references (`find_level_file` + `ps3geom`, host run on
the l01_escape dump, so this is a property of the level file, not of the
console):

    shader chunk: count 396, parsed 396 strings, 17864 bytes consumed of 17864
    textures: 255 distinct base, 10 lightmaps, through 340 drawable shader entries

- A shader entry is `shader/texture_list` and the list is comma separated
  (`r2_loader.cpp:33-52` splits at '/'), e.g.
  `default/wood\wood_doski2,lmap#2_1,lmap#2_2` or
  `def_shaders\def_vertex/grnd\grnd_zemlya_iov`. So the level file names its
  textures; no separate material library lookup is involved for the demo's
  MT0/MT2 draws.
- `lmap#N_M` entries are the level's own lightmaps (the `levels\l01_escape\*.dds`
  the survey counted: 15 files, 26 MiB level 0), the rest resolve under
  `$game_textures$`. That is the rule the new probe section implements.
- 340 of the 396 entries are used by drawable visuals; 255 distinct base
  textures is the demo's texture *count* budget. The two hottest are
  `grnd\grnd_zemlya_iov` (810 draws) and
  `terrain\terrain_escape` + its lightmaps (654 draws).

Works (shared code, `master`):
- `ps3geom` now keeps `Level::shaders` (the names, validated: count matches,
  every entry terminated inside the chunk, `shader_id` in range) instead of only
  counting them; `tools/level-verify.cpp` gained three checks and a
  base-texture/lightmap summary, and the selftest covers a name without a
  terminator. `level-verify` on the real dump: **11 checks, 0 failures**.
- `ps3/textest` gained a level section: it parses `level` through the locator,
  collects the textures the drawable visuals bind, resolves each through
  `$game_textures$` (or `$game_levels$\l01_escape\` for `lmap#*`), reads its DDS
  header, and reports resolved/missing/unreadable, the format histogram, the
  level-0 and full-chain totals, the eight textures with the most draws, and
  how many were streamed vs materialized.

Build: `ps3_tex_test.gnpdrm.pkg` 658,800 B, `USRDIR/EBOOT.BIN` 643,184 B
(+25 KB for the linked `ps3geom`).

Expected next log, and why it matters:
    level l01_escape\level: 4094604 bytes, parsed, 396 shaders, 11538 visuals
    level textures: 255 distinct base, 10 lightmaps, through 340 shader entries
    level texture files: 265 resolved, 0 missing, 0 unreadable (265 streamed, 0 materialized)
    level texture bytes: level 0 N MiB, full mip chains N MiB
- The byte total is the demo's texture budget next to 54.5 MiB of geometry in
  RSX memory. If it is small (say < 80 MiB) the demo can upload the whole set;
  if not, the "hottest eight" list is the fallback subset, and level 0 without
  mips saves ~20 %.
- `0 missing` proves the `$game_textures$` / `$game_levels$` resolution rule; any
  other number names the paths in the log and the rule gets fixed before any
  uploader is written.

## 2026-10-23 - Milestone 6, step 4: level texture set measured; UV rule and RSX upload helpers

Hardware run of the step-3 package (`ps3_textest.log`). The level's texture set
is small enough to upload whole, and one name did not resolve.

    level l01_escape\level: 4094604 bytes, parsed, 396 shaders, 11538 visuals
    level textures: 255 distinct base, 10 lightmaps, through 340 shader entries
    level texture files: 264 resolved, 1 missing, 0 unreadable (264 streamed, 0 materialized)
    level texture formats: DXT1 231 DXT3 5 DXT5 28
    level texture bytes: level 0 44 MiB, full mip chains 55 MiB

- **Budget**: 54.5 MiB of geometry + 55 MiB of textures + 10.5 MiB of display
  buffers is about 120 MiB of the 256 MiB of RSX memory, so the demo uploads the
  entire set with mip chains - no subsetting, no mip dropping, no PPU decode
  (the 264 are 100 % DXT). That closes the question step 1 was written to ask.
- All 264 were `rs_open`ed, 0 fell back to `r_open`: the level's textures are
  stored uncompressed inside the archives, like `level.geom`.
- `1 missing`: `terrain\terrain_escape_lm.dds`, referenced by the terrain shader
  (the second hottest, 654 draws) as a second name that is not an `lmap#`
  lightmap. Not on the critical path for an unlit demo (the base
  `terrain\terrain_escape.dds` resolves), but the resolution rule needs a second
  candidate directory before the terrain can be lit. Open, not guessed.
- `textures\sunmask.dds` is still the one DDS the header reader refuses
  ("pixel format not supported by this reader"), unchanged from step 3.

UV rule, taken from the engine's own level-compiler header
(`src/Common/OGF_GContainer_Vertices.hpp`), not from the shaders:

    tc0.x = (packed.tc0.x + T.a) * (32.f / 32768.f);   // diffuse: /1024
    tc0.y = (packed.tc0.y + B.a) * (32.f / 32768.f);
    tc1.x = packed.tc1.x * (1.f / 32768.f);            // lightmap: /32768
    tc1.y = packed.tc1.y * (1.f / 32768.f);

- The diffuse UV is a 24-bit quantity split across two elements: the `s16`
  texcoord is in units of 1/1024 of a texture tile (range +-32 tiles) and the
  low 8 bits are stored in the **alpha byte of the tangent and binormal
  `D3DCOLOR` elements** (`s24_tc_base()`: `primary = floor(uv * 1024)`,
  `secondary = floor(255.5 * frac)`). Reading the texcoord alone truncates the
  UV to a 1/1024 grid - up to a quarter tile of error.
- Measured on the real dump: 66,370 of 89,658 sampled vertices (74 %) have a
  non-zero `T.a`, 66,520 a non-zero `B.a`, both up to 255. So the rule is
  load-bearing, and the demo's vertex program has to fetch both colour elements.
- `level.geom` has two vertex layouts, both 32 bytes:
  `r1v_lmap` (P@0, N@12, T@16, B@20, tc0@24, tc1@28 - the file may declare the
  last 8 bytes as one `SHORT4@24` instead of two `SHORT2`, which is the same
  bytes) and `r1v_vert` (P@0, N@12, T@16, B@20, color@24, tc@28, no lightmap
  UV). So attribute *offsets* come from each buffer's declaration; the UV
  *formula* is the same for both.
- Cross-check on the dump: VB 0-4's diffuse components divided by 1024 span
  +-4 tiles (plausible tiling), while the lightmap components divided by 32768
  stay inside 0..0.08 (one lightmap page) - the two scales behave as the header
  says they should.

Works (shared code, `master`): `ps3/tex/rsx_texture.{h,cpp}`
- `rsx_format(Format)` -> `RsxFormat` (dxt1, dxt23, dxt45, a8r8g8b8, d8r8g8b8,
  r5g6b5, a1r5g5b5) or `none`; `rsx_swap_unit(Format)` -> the byte unit that has
  to be reversed (4 for DXT and 32-bit colour, 2 for 16-bit colour, 0 for
  A8B8G8R8/X8B8G8R8, which the RSX has no B/R-swapped format for);
  `swap_payload()` reverses every unit in place and returns the bytes converted,
  so a caller can catch a truncated payload.
- `RsxFormat` is this module's own enum and the GCM constants stay in the demo
  (which can include `<rsx/gcm_sys.h>`), so the module still builds on the host.
- Byte-order derivation (written up in the header): the RSX reads texture memory
  as 32-bit words with the first byte most significant - PSL1GHT's own
  `rsxtest` `loadTexture()` proves that by writing RGBA dumps as A,R,G,B for
  `GCM_TEXTURE_FORMAT_A8R8G8B8`. A DXT block is a sequence of such words (2 for
  DXT1, 4 for DXT3/DXT5) and the hardware extracts every field - RGB565
  endpoints, 2-bit DXT1 indices, DXT3 alpha nibbles, DXT5 alpha endpoints and
  3-bit indices - by bit position from the word, so reversing each 32-bit word
  restores all of them at once. This is a derivation, not a measurement; the
  demo's 1:1 point-sampled DXT1 readback settles it, and the alternative model
  ("16-bit fields are big-endian too") is expressible with the same primitive
  (`unit=2` for the endpoint word plus `unit=4` for the index word).
- `tools/dds-selftest.cpp` grew 29 checks for this (mapping, units, round trips,
  partial group, the DXT1 block property, the A8R8G8B8 B,G,R,A -> A,R,G,B
  case): **67 checks, 0 failures**. `ps3tex` rebuilds clean for the PPU with
  `-Wall -Wextra`; nothing references the new symbols yet, so the packaged test
  ELF is unchanged in size.

Next:
- `ps3-demo`: new Cg shaders with a `sampler2D`, upload the 264 textures
  (55 MiB) from the archive bytes, bind tc0 + T.a/B.a (and tc1 when present),
  draw textured, and settle the DXT byte order numerically on a known texture.

## 2026-10-24 - Milestone 6, step 5: textured l01_escape (built, not yet run)

Branch `ps3-demo`, `master` merged in first (the float-vertex repack and the
texture-name rules are master work). Every shortcut added here is listed in
`docs/ps3/DEMO.md` (entries 2, 2a, 2b, 9, 10).

Master work in this step - `ps3/geom/vertex_repack.{h,cpp}`:
- `repack_vertices()` converts one `level.geom` vertex buffer into the demo's
  float layout: position + diffuse UV, 20 bytes, applying the engine's 24-bit UV
  rule. It exists because **PSL1GHT exposes only two vertex fetch types** -
  `GCM_VERTEX_DATA_TYPE_F32 = 2` and `_U8 = 4` in `rsx/gcm_sys.h`, and the same
  two values as `NV40TCL_VTXFMT_TYPE_FLOAT/UBYTE` in `rsx/nv40.h`. The level's
  texcoord is an s16 pair and its UV fraction lives in the alpha bytes of two
  D3DCOLOR elements, so neither can be bound through this API.
- Every value is assembled from bytes with the payload read as **big-endian
  (RSX order)**, not reinterpreted from memory. That is what makes it testable
  on a little-endian host: the first version used `memcpy` and read the swapped
  payload as little-endian on the PC, which turned `tc0 = 1695` into `-24826`
  and made 99.8 % of the level's UVs look wrong. `tools/level-verify.cpp` now
  compares the conversion against an independent little-endian decode of the
  same bytes, so the byte-order assumption is checked on real data instead of
  restated.
- Verified on the real dump: 1,165,444 vertices convert, UVs match the
  independent decode, all finite and inside the s24 range
  (u -32.000..32.248, v -32.000..32.248 tiles). `level-verify`: **15 checks, 0
  failures**. `geom-selftest` covers the SHORT2 and SHORT4 declaration forms,
  a declaration without tangent/binormal, and five rejection paths.
- The float layout *shrinks* the geometry: 37.3 MB native -> 23.3 MB, because
  the unlit demo binds no normal, tangent, binormal, colour or lightmap UV.

Shaders (`ps3/demo/shaders/demo.{vcg,fcg}`, regenerated with
`tools/ps3-shaders.sh` and the `LD_PRELOAD`-libCg trick):
- Vertex program: `vertexPosition` + `vertexTexCoord` in, clip position and UV
  out, one `mvp` uniform. Fragment program: `sampler2D diffuseMap`,
  `float4 flatColour` (a = 1 means "output the flat colour", used by the
  marker) and `float3 tint`, `tex2D` and a lerp.
- The sampler is bound through its *attrib* index
  (`rsxFragmentProgramGetAttrib(fpo, "diffuseMap")->index`), which is the
  texture unit `rsxLoadTexture` takes - the same shape as PSL1GHT's `rsxtest`
  (`rsxFragmentProgramGetAttrib(fpo, "texture")`). Microcode: vp 128 B, fp 320 B
  (the blobs are 352 B each).

Textures (`ps3/demo/main.cpp`, `upload_textures()` / `bind_texture()`):
- Only the shader entries the MT0/MT2 visuals use are uploaded, one
  `gcmTexture` per distinct *base* texture name, level 0 only for this run. The
  lightmaps are not uploaded at all yet (nothing binds them), so this is the 255
  base textures and about 18 MiB - the measured 44 MiB level-0 total minus the
  level's own 26 MiB of lightmaps - rather than the 55 MiB of the full set with
  mip chains.
- The archive bytes are the texture: `rs_open` -> 128-byte header ->
  `ps3tex::parse_header` -> `rsx_format`/`rsx_swap_unit` -> payload read into a
  4 MiB staging buffer -> `swap_payload` -> `memcpy` into RSX memory. Pitch is
  "one line in bytes" (`gcm_sys.h`), i.e. a row of 4x4 blocks for DXT and a row
  of pixels otherwise; format is `GCM_TEXTURE_FORMAT_DXT*|_LIN`; wrap mode is
  `GCM_TEXTURE_REPEAT` because the level's diffuse UVs span +-32 tiles.
- Draw loop: `rsxBindVertexArrayAttrib` for position (F32x3 at 0) and texcoord
  (F32x2 at 12) at stride 20, and `bind_texture()` whenever the draw's texture
  differs from the last one bound.

DXT byte-order check (`init_dxt_check()`, `report_dxt_check()`, DEMO.md entry 9):
- The 32-bit-word rule in `ps3/tex/rsx_texture.h` is a derivation, so the run
  settles it numerically in one console session: the first DXT1 texture up to
  512x512 is uploaded twice - as the level uses it, and with the *alternative*
  model (16-bit fields big-endian) - drawn as two 16x16 quads at 1:1 with
  `GCM_TEXTURE_NEAREST`, read back on frame 30, and compared against a DXT1
  block decoded on the PPU from the file bytes. The log prints
  `dxt check A/B: N of 16 texels match, worst channel error N` plus
  expected/read values for the first texel.

Build: `ps3_demo` ELF 2,039,952 B, `ps3_demo.gnpdrm.pkg` 702,640 B,
`USRDIR/EBOOT.BIN` 687,024 B, TLS unchanged at 0x227d8. `ps3_tex_test` and the
other probes still build.

Expected log next run, and what each line decides:
    level: 4094604 bytes, 11538 visuals, ... parsed in ~200 ms
    geom: 19 VBs (1165444 verts), 10 IBs (9665442 indices), 97 SWI items
    vertex buffer 1/19: 65532 vertices, 2097024 native -> 1310640 float bytes
    uploaded 42690 KiB to RSX in ... ms      (23.3 + 18.4 MiB, down from 55.3)
    vertex positions: (-706.3 -96.9 -1132.8) .. (791.9 115.4 1285.0)
    textures: 25x uploaded for 396 shader entries, ~18 MiB, 1 missing, ...
    dxt: quads ready, expected first texel 0x......
    frame 0: presented
    dxt check A (32-bit word byte order): 16 of 16 texels match, worst channel error 0..2
    dxt check B (16-bit field byte order): 0 of 16 texels match, worst channel error N
    framebuffer 1: <large> of 921600 pixels differ ..., x 0..1279, y ... (now coloured)
    frame N: 5x.x fps

- If `A` matches and `B` does not, the model in `ps3/tex/rsx_texture.h` is
  confirmed and recorded here as measured, not derived.
- If `B` matches instead, the payload rule is "16-bit fields are big-endian" and
  only the swap unit changes (`unit=2` for the endpoint word, `unit=4` for the
  index word) - a one-line change in the upload.
- If neither matches, the CPU decode and the texture setup are both suspect, and
  the logged expected/read values say which way to look.

Memory budget, now measured against the meter in the log: geometry 23.3 MiB +
textures ~18 MiB + display 10.5 MiB + the 128 KiB check copy = ~52 MiB of the
256 MiB of RSX memory, plus a 4 MiB texture staging buffer in main RAM. The
lightmaps (26 MiB) and the mip chains (another 11 MiB) are the next 37 MiB when
lighting lands, which still fits.

Review pass on step 5 (`ps3-reviewer`, same day): 12 findings, none blocking.
Four were fixed before the console run:

- `gcmTexture.mipmap` is **1**, not `GCM_FALSE`. `gcm_sys.h` documents the field
  as a boolean, but librsx writes it into `NV40TCL_TEX_FORMAT_MIPMAP_COUNT` (a
  count, `rsx/nv40.h:4867`) and all six PSL1GHT samples that sample a
  single-level texture set 1 (`rsxtest` and friends). If 0 meant "zero levels",
  the texture would never be sampled and the DXT check would report `0 of 16` for
  *both* variants - a result that reads as "the byte-order derivation is wrong"
  and would have sent the next session after the wrong thing.
- The payload read is bounded by the archive entry
  (`header.data_offset + size <= stream->length()`) in both the upload and the
  check: `CStreamReader::r()` has no end-of-entry guard and the `VERIFY` in
  `map()` is compiled out in release, so a header that overstates its size would
  upload neighbouring archive bytes as texture data.
- A draw whose shader entry resolved to no texture now samples texture 0 instead
  of running `tex2D` on a unit that was never enabled (only `bind_texture` calls
  `rsxTextureControl`).
- The DXT check refuses textures narrower than one 4x4 block, where the quad's
  UVs exceed 1 and `GCM_TEXTURE_REPEAT` wraps instead of showing the block the
  CPU decoded.

Also fixed: the memory-budget comment said 44 MiB of textures (the whole level-0
set) when only the ~18 MiB of base textures are uploaded; the "slight tint per
geometry kind" comment described a tint the code does not apply; `ps3/tex/dds.h`
named `GCM_TEXTURE_FORMAT_COMPRESSED_DXT1`, which does not exist; and
`repack_vertices()` now requires the tangent/binormal elements to be
`D3DCOLOR`s (a `Float4` there would have produced a plausible wrong UV instead
of an error). The frame report now prints the number of texture binds per frame,
which is the number that decides whether sorting draws by texture is worth doing.

Left as is, deliberately: RSX blocks are not released on the check's error paths
(the process exits), and `dwPitchOrLinearSize` is only cross-checked for
uncompressed formats - none of l01_escape's 264 textures is uncompressed.

## 2026-10-24 - Milestone 6, step 6: first textured run - two bugs, both explained

Ran the step-5 package on hardware (log: `ps3_demo.log`, `xrdemo_playstation 3
user.log`). The screen showed the Cordon **as coloured static**, rotating
correctly, with a purple-black streak running from the magenta marker to the
top-left corner. Both symptoms have a cause, and the log localises both.

What worked, on hardware:
- 254 textures uploaded for 396 shader entries, 35,081 KiB, **0 missing, 0
  unmapped, 0 unreadable, 0 too big**, in 6.2 s. (More than the ~18 MiB
  predicted: the base set of the *drawable* entries is bigger than the survey's
  level-local count. Still inside the budget.)
- Geometry: `uploaded 41640 KiB to RSX in 2084 ms` - 23.3 MiB of float vertices
  plus 18.4 MiB of indices, down from 55.3 MiB, and the vertex range is the
  level's own bbox to the millimetre. The repack is therefore right.
- 3,272 draws / 1,340,015 triangles at **59.9 fps** with **643 texture binds per
  frame** - so the per-draw `rsxLoadTexture` costs nothing measurable and the
  draw order does not need sorting by texture.
- Marker, readback and exit all fine; 60 s then back to the XMB.

Bug 1 - the streak: **the check quads' index area overlapped their vertices.**
8 vertices at the new 20-byte stride are 160 bytes, and the index area was at
byte 128, so 12 indices overwrote the last two vertices; their triangles
stretched from the corner towards the screen centre. Fixed: the index area is at
384 for the 16 vertices the new check draws, and both the marker and the check
now have a `static_assert` that the index area starts after the vertices.

Bug 2 - the static noise: **DXT payloads must not be byte-swapped.** The 1:1
readback said `dxt check A: 0 of 16, B: 0 of 16` (expected 0x9c9a84, read
0x9f27be / 0x8433a9), i.e. neither candidate byte order was right, and the
per-block scrambling that produces "static" is exactly what swapping a block
does. The correct rule, from an independent reference rather than another
guess: RPCS3's `get_format_type()` (`Emu/RSX/GL/GLTexture.cpp`) returns
`swap_bytes = false` for `compressed_rgba_s3tc_dxt1/3/5` and `swap_bytes = true`
for `rgba8`/`bgra8` - it hands RSX DXT data to the host GPU verbatim, as
BC1/BC2/BC3, and renders this game correctly on a little-endian host. So the
RSX decodes a DXT block exactly as a PC does: **the DDS bytes are the RSX
bytes**, and only the 32-bit and 16-bit colour formats need reversing (which is
what PSL1GHT's own A8R8G8B8 sample does).

`ps3/tex/rsx_texture.h` therefore gives DXT a swap unit of 0 ("copy as is"),
which is not an error, and the demo's upload treats 0 that way. The header now
records the evidence and why the first version was wrong: it generalised "the
RSX reads texel words big-endian" - true for the uncompressed formats, whose
channels live inside a 32-bit word - to the block formats, where the hardware
takes the block as bytes.

Consequence for the milestone-5 record: the *vertex* byte-order rule
(`ps3/geom/endian_swap`, 32-bit words reversed) is unaffected and still correct;
it was proved by positions decoding to the level's bbox, and it is a different
mechanism (vertex fetch, not block decode).

Next run's package replaces the archive-based check with four synthetic quads -
DXT1 unchanged, DXT1 with 32-bit words reversed, A8R8G8B8 with the 4-byte swap,
A8R8G8B8 unchanged - each a 64x64 texture drawn at 1:1 with point sampling and
compared against a pattern computed on the PPU, printing all 16 pixels read per
quad. Expected: quads 0 and 2 at 16 of 16, quads 1 and 3 not, and a textured
Cordon. If quad 2 fails while quad 0 passes, the sampler/pitch setup is at fault
and the log says so without another experiment.

## 2026-10-24 - Milestone 6, step 7: **texture formats measured on hardware**

Ran the step-6 package (`ps3_demo.log`, `xrdemo_playstation 3 user.log`). The
four synthetic 1:1 quads answered the question completely, with no derivation
left in the texture path:

    check 0 (DXT1 unchanged):             16 of 16 texels match, worst channel error 0
    check 1 (DXT1 32-bit words reversed):  0 of 16 texels match, worst channel error 231
    check 2 (A8R8G8B8 4-byte swap):       16 of 16 texels match, worst channel error 0
    check 3 (A8R8G8B8 unchanged):          8 of 16 texels match, worst channel error 255

- **DXT1/DXT3/DXT5: the .dds bytes are the RSX bytes.** A block decoded by the
  hardware equals a PC decode exactly (error 0 on all 16 texels), and reversing
  the 32-bit words produces `18e300 001cc6 10a142 085e84` - the green/cyan
  scramble that was the "coloured static" of step 6. That is the number behind
  the old bug.
- **A8R8G8B8/X8R8G8B8: the 4 bytes are reversed** (error 0). Uploaded unchanged,
  8 of 16 texels still "match" because the pattern is symmetric under R/B swap
  (`00ffff` where `ff0000` was due) - which is why the check compares all 16
  against distinct colours instead of just looking at one.
- So `ps3/tex/rsx_texture.h`'s rule is now a measurement: unit 0 for DXT, 4 for
  32-bit colour, 2 for 16-bit colour. The RPCS3 reference that predicted it
  (`swap_bytes = false` for s3tc, `true` for rgba8/bgra8) is recorded in the
  header as the *reason*, not as the proof.
- The Cordon renders textured. Nothing else in the log moved: 254 textures in
  5.7 s, `uploaded 41640 KiB to RSX in 2152 ms`, 3,272 draws at a locked
  59.9 fps with 643 texture binds per frame.

Corrected number: the base texture set is **35,081 KiB for 254 textures**, not
the ~18 MiB estimated in step 5. The estimate subtracted the level-local files
as if they were all lightmaps; some are base textures (the terrain ones), and
the drawable shader entries also reference textures outside the level folder.
RSX total is therefore ~86 MiB of 256: 23.3 (vertices) + 18.4 (indices) + 34.3
(textures) + 10.5 (display).

Cleanup in the same step: the check quads are deleted (DEMO.md entry 9 closed -
their result is the table above and their code is in the branch history), along
with their fragment-constant buffer and draw. The magenta marker stays for now,
deliberately: it is one draw call and it answers "is the draw path alive" while
the pipeline still changes every step; it goes when the demo stops being the
bring-up vehicle.

Open items this step did not touch, in the order they are worth doing:
- **Mip chains** (DEMO.md 2b): 11 MiB more, removes the shimmer on distant
  surfaces. Needs `mipmap` = the level count and a `..._MIPMAP_LINEAR` min
  filter; the layout of a DDS chain is already contiguous.
- **Lightmaps** (26 MiB): a second sampler and a second UV (`tc1 / 32768`,
  which `vertex_repack` currently drops), which is what makes the level look
  lit rather than evenly bright.
- **Trees** (MT7/MT11, DEMO.md 3): per-instance transforms from `OGF_TREEDEF2`;
  the containers are already proven shared (`level-verify` counts 79 and 97
  distinct tuples for 4,510 visuals).
- **Culling** (DEMO.md 1 and 4): winding is now visible on screen, so
  `GCM_FRONTFACE_CCW/CW` can be settled from one screenshot; sector/portal
  traversal replaces the flat 3,272-draw list.

## 2026-10-24 - Milestone 6, step 8: mip chains (built, not yet run)

DEMO.md 2b closed. `upload_textures()` now uploads the whole mip chain instead
of level 0: `ps3tex::mip_chain_bytes()` for the size, `gcmTexture.mipmap` = the
number of levels, and the min filter follows the texture - `LINEAR_MIPMAP_LINEAR`
when there is a chain, plain `LINEAR` when there is not, because 1,321 of the
game's 5,305 textures have no mips and would otherwise sample levels that were
never uploaded.

Facts that made this cheap:
- A DDS stores its levels back to back, in the order the hardware expects, so
  the chain is one read and one copy - no per-level loop, no repacking.
- `gcmTexture.mipmap` is a **count**, not the boolean `gcm_sys.h` documents: it
  goes into `NV40TCL_TEX_FORMAT_MIPMAP_COUNT` (a 4-bit field, `nv40.h:4867`), and
  every PSL1GHT sample sets 1 for a single-level texture. Max chain in this game
  is 12 levels, so the field cannot overflow.
- The survey already measured the cost: 1,632 MiB level 0 vs 1,958 MiB with
  chains game-wide, i.e. +20 %. For l01_escape's 254 base textures that is
  34.3 -> ~42 MiB.

Robustness: a file whose header claims more levels than it stores now falls back
to level 0 (and says so in the log) instead of being dropped by the size check -
the texture still draws, just without mips.

Memory: RSX ~94 MiB of 256 (23.3 vertices + 18.4 indices + ~42 textures + 10.5
display); the staging buffer grows from 4 to 8 MiB in main RAM for the largest
chain (2048x2048 DXT5 + mips = 5.3 MiB).

Package: `ps3_demo.gnpdrm.pkg` 700,272 B, `USRDIR/EBOOT.BIN` 684,656 B.

Expected in the log next run:
    texture 1: DXT5 256x64 DXT45, 6 mips, 20480 bytes, pitch 1024
    textures: 254 uploaded for 396 shader entries, ~42 MiB, 0 missing, ...
    (and no "holds N bytes but M levels need K" lines unless a file is short)
Visual: the shimmer on distant surfaces should be gone, and the fps should not
move - mip sampling is free, and the texture cache working set gets *smaller*.

## 2026-10-24 - Milestone 6, step 9: the backdrop was the mip layout (built, not yet run)

Step 8's run: most textures correct, mipmapped (`texture 1: DXT5 256x64 DXT45, 6
mips, 20480 bytes`), 254 textures / 46,096 KiB / 0 failures, 59.9 fps. But the
backdrop geometry - the low-detail terrain and tree ribbons that surround the
playable area - was slightly dark, and some of its textures were solid purple.

Cause: **the RSX's linear texture layout gives every mip level the level-0 row
pitch**, so a .dds chain (tightly packed, each level half as wide) is read at
the wrong offsets from level 1 up. Level 0 is byte-identical either way, which
is exactly the observed pattern: correct near geometry, garbage far away, where
high mip levels are sampled. The purple was blocks read from the wrong offsets.

Reference (RPCS3, `Emu/RSX/Common/TextureUtils.cpp`,
`get_subresources_layout_impl`, the comment above the upload template):

    - For linear texture every mipmap level share rowpitch (which is the one of
      mipmap 0). This means that for non 0 mipmap there's padding between row.
    - There is no padding between 2 mipmap levels. This means that next mipmap
      level starts at offset rowpitch X row count

and the code that follows it: `slice_sz = src_pitch_in_block * block_size *
height_in_block` per level, with `src_pitch_in_block = suggested_pitch /
block_size` (the level-0 pitch) for every level.

Works (shared code, `master`): `ps3/tex/chain.{h,cpp}`
- `chain_layout()` computes, per level: the RSX offset, the RSX size
  (`pitch0 * rows`), the row length without padding, and the offset in the .dds
  payload; plus `total` (the RSX image) and `dds_total` (the tight chain).
- `repack_chain()` copies a stored chain into that layout row by row.
- Host tests: a 512x512 DXT1 with 10 levels is 1024 x 257 = 263,168 bytes in the
  RSX layout against 174,776 stored; level 1 is still pitch0 wide with only 512
  of its 1024 bytes data; an 8x8 DXT1 with 4 levels is 16 x 5 = 80 bytes against
  the 56 bytes the hardware log showed; the .dds total equals
  `mip_chain_bytes()` (two independent code paths agreeing); and after
  `repack_chain()` every row lands at pitch0 with the padding untouched.
  `dds-selftest`: **all checks pass**.
- `ps3_tex_test`'s old `texture_pitch()` in the demo is gone: the layout owns the
  pitch now, so there is one source of truth.

Demo (`ps3-demo`): `upload_textures()` reads the stored chain into an 8 MiB
buffer, swaps colour formats there (DXT has no swap), repacks into a 16 MiB
image buffer, then copies to RSX memory. The log prints both sizes per texture:
`<n> bytes (<m> stored)`.

Cost: the RSX image is `pitch0 * sum(rows)`, i.e. **about twice level 0**
instead of 1.33x, so textures go from 46 MiB to ~68 MiB and the RSX total to
~120 MiB of 256 (23.3 vertices + 18.4 indices + ~68 textures + 10.5 display).
That is the price of linear textures: the swizzled format packs tightly, but it
needs a tile layout this port does not have yet - the obvious optimisation when
memory or texture-cache pressure starts to matter.

Package: `ps3_demo.gnpdrm.pkg` 701,232 B, `USRDIR/EBOOT.BIN` 685,616 B.

Expected next run: every texture line gains a second size, the total is ~68 MiB,
and the backdrop is textured like the rest of the level. If the backdrop is still
wrong, the remaining suspect is the level's *pitch alignment* for the small
levels (an 8x8 texture has pitch 16, far below the 64-byte alignment render
targets need) - which would show as the smallest textures being wrong while the
large ones are right, and can be tested by raising every pitch to 64.

## 2026-10-24 - Milestone 6, step 10: lightmaps (built, not yet run)

Step 9's run closed the mip layout question with the numbers the host test
predicted - `texture 4: DXT1 512x512, 10 mips, 263168 bytes (174776 stored), pitch
1024` (1024 x 257) and `texture 3: DXT1 8x8, 4 mips, 80 bytes (56 stored)` (16 x
5) - 254 textures / 68,441 KiB, and the backdrop renders like the rest of the
level at 60.0 fps. The 2x memory of linear mipmapped textures is real and
affordable: RSX is at ~120 MiB of 256.

This step adds the baked lighting, i.e. DEMO.md entry 2.

Master work - `ps3/geom/vertex_repack`:
- `FloatVertex` is 28 bytes now: position, diffuse UV, lightmap UV.
- `repack_vertices()` reads texcoord1 as `tc1 / 32768` (the engine's
  `s16_tc_lmap`), in both forms level.geom uses: its own SHORT2 at 28, or the
  upper half of the SHORT4 at 24 that covers tc0 and tc1 together. No texcoord1
  gives (0,0).
- Checked on the real dump: **922,250 of 1,165,444 vertices carry a lightmap UV
  and every one stays inside 0..1** - a lightmap addresses one page, unlike the
  tiled diffuse UV, which is exactly the property that proves the decoding.
  `level-verify`: 16 checks, 0 failures.

Demo (`ps3-demo`):
- The fragment program samples two textures and outputs
  `diffuse * (lightmap * 2)`. X-Ray stores lightmaps at half brightness and the
  game's shaders double them, so the baked term is `* 2`; a material with no
  lightmap is bound to a 16x16 128-grey page, which makes the multiply a no-op.
  That keeps one shader and one bind path - no per-draw flag, no second program.
- The upload loop became a lambda called twice (diffuse, then lightmaps), so
  both maps go through exactly the same code: resolve, parse, lay out, repack,
  upload. Lightmap names resolve under `$game_levels$\l01_escape\` through
  `ps3geom::texture_path_for`, which already handled `lmap#`.
- Lightmap binds use `GCM_TEXTURE_CLAMP_TO_EDGE` (a lightmap UV stays inside one
  page; wrapping would sample the neighbouring page) while diffuse keeps
  `GCM_TEXTURE_REPEAT`.
- If RSX memory runs out during the lightmap pass the level keeps its diffuse
  textures and the log names the page that stopped it, instead of failing.

Budget: the diffuse set is 68.4 MiB; the 10 lightmap pages are 26 MiB at level 0
and up to ~52 MiB once mip chains and the linear layout are applied, so the RSX
total lands somewhere between 146 and 172 MiB of 256. The log reports the real
number (`textures: ... KiB`) and the memory meter after the pass.

Package: `ps3_demo.gnpdrm.pkg` 702,192 B, `USRDIR/EBOOT.BIN` 686,576 B.

Expected next run:
    shaders: attributes position 0, texcoord 8, lightmap 9; units diffuse 0, lightmap 1
    textures: 264 uploaded ... (~94 MiB, the 254 diffuse + 10 lightmap pages)
    and a level that looks lit: darker corners, brighter open ground, instead of
    the flat even brightness of the last screenshot.
If the picture is washed out or too dark, the `* 2` is the first knob: it is the
engine's convention, but a lightmap whose mean is not ~0.5 would want 1.0.

## 2026-10-24 - Milestone 6, step 11: sun + hemi lightmaps (built, not yet run)

Step 10's run (log: `ps3_demo.log` 18:49): the level was lit, but props were
black and the terrain fullbright. The log and the dump together named the cause
before another run was needed:

    shaders: attributes position 0, texcoord 8, lightmap 9; units diffuse 0, lightmap 1
    textures: 260 uploaded for 396 shader entries, 73561 KiB, 0 missing, ...

260 = 254 diffuse + **5** lightmaps + the neutral page. Ten `lmap#N_M` names
exist, so only five were requested - and `0 missing` proves the terrain's
`terrain_escape_lm` was never asked for at all.

The mistake was treating the material's third texture as a second *page* of one
lightmap. `blenders/BlenderDefault.cpp` (`SE_R1_NORMAL_HQ`) shows what the R1
level pass binds:

    R_ASSERT2(C.L_textures.size() >= 3, "Not enought textures for shader");
    C.SampledImage("s_base", "s_base", C.L_textures[0]);
    C.SampledImage("s_lmap", "s_lmap", C.L_textures[1]);
    C.SampledImage("smp_rtlinear", "s_hemi", C.L_textures[2]);

so `lmap#N_1` is the **direct/sun** lightmap and `lmap#N_2` the **ambient
("hemi")** one, and the fragment colour is `base * lmap * hemi`. Binding only the
sun page makes everything in shadow black - which is exactly "fences, buildings,
railroad", the `default` material (1,398 draws) - and the terrain has a single
extra name (`terrain_escape_lm`, no `lmap#` prefix) that the old rule never
requested, so it fell back to the neutral page: fullbright.

What the dump says about the material shapes (MT0/MT2 draws only):
- 1,200 draws, no lightmap name: `def_shaders\def_vertex` 1,016,
  `def_aref_v` 121, `def_trans_v` 27, `selflight` 10, `effects\lightplanes` 5,
  `effects\wallmarkblend` 21. Every one of them also has **no lightmap UV** in
  its vertex buffer - the pairing is consistent, so those are genuinely
  vertex-lit and keep their diffuse colour.
- 674 draws, one extra name: `levels\escape_grass` 654, `escape_asfalt` 17,
  `escape_sand` 2 - all `*_lm`. The terrain.
- 1,398 draws, two extra names: the `default` material, always
  `lmap#N_1` + `lmap#N_2` (five pairs: 1..5).

Changes (`ps3-demo`):
- `material_maps()` takes texture 1 as the sun map and texture 2 as the hemi
  map; the upload pass runs three times (diffuse, sun, hemi) through the same
  code, so all maps get the same layout/repack/mip handling.
- The fragment program samples three maps and outputs
  `diffuse * (sun * 2) * (hemi * 2)`; a missing slot is the neutral 128-grey
  page, so one shader and one bind path still cover all 3,272 draws.
- A name that does not resolve under `$game_textures$` is also tried in the level
  folder by its bare file name, and the log says when that worked.
- Each group's draws are sorted by (diffuse, sun, hemi). Step 10 measured
  **30-46 fps** with 941 binds in file order (60 before lightmaps), which is
  texture-cache thrash across 2048x2048 pages, not bind overhead; grouping is
  what the cache wants. The fps line will show whether it recovers.

Package: `ps3_demo.gnpdrm.pkg` 705,264 B, `USRDIR/EBOOT.BIN` 689,648 B.

Expected next run:
    shaders: ... units diffuse 0, sun 1, hemi 2
    textures: 26x uploaded ... (~94-100 MiB: 254 diffuse + up to 10 lightmaps)
    texture terrain\terrain_escape_lm resolves in the level folder   (or a
        "texture missing" line naming both paths tried)
    and props lit by their ambient term instead of black, terrain lit by its
    own lightmap instead of fullbright, at 50-60 fps if grouping worked.

If props are still black, the next suspect is the sun/hemi order being swapped
for some materials - a one-line swap, and the screenshot distinguishes them
(shadows lift).

## 2026-10-24 - Milestone 6, step 12: sun + hemi bound; fps and page probe (built, not yet run)

Step 11's run (log 19:13, screenshot `obs64_R3CK9jQTtD.png`): the three-sampler
path works - `units diffuse 0, sun 1, hemi 2`, `265 uploaded` (254 diffuse + 10
lightmap pages + the neutral page), 78,681 KiB - but the picture is close to the
previous one (4.6 % of sampled bytes differ, max delta 135) and the props are
still dark. Two separate things came out of it.

1. **fps fell to a locked 30.0** (from 60) and stayed there. Binds went 941 ->
   716 with the material sort, so it is not bind count. The likely cost is
   `rsxInvalidateTextureCache` on *every* bind (716 a frame): texture data never
   changes after upload, so it now runs once, after all uploads. The fps line
   next run says whether that was it.

2. **The props' lightmap data is not obviously at fault.** Checked on the dump:
   the vertex buffers the `default` material uses (VB 6, 9, 10, 12-18) all carry
   lightmap UVs spanning 0..1, and their materials name real `lmap#N_1`/`N_2`
   pages, all ten of which uploaded. So the next question is what the pages
   contain, which is cheaper to answer on the console than by inference: each
   lightmap page is DXT1-decoded at upload (every 64th block) and the log gets
   its mean brightness and near-black block count. A black page where the props
   stand explains black props; a bright one moves the suspicion back to binding.

Also fixed: the per-texture log line lost its path in step 9, which is exactly
how the log would tell a lightmap page from a diffuse map. It is back.

Data finding worth keeping, from the same dump: **VB 0-4 have a degenerate
lightmap UV** - u spans 0.000..0.078 and v is exactly 0 for all 65k vertices,
i.e. their `SHORT4@24` upper half is a 1-D coordinate, not a lightmap UV. Those
buffers are not used by the `default` material (they belong to the terrain-side
geometry), so they are not the black props, but any material that binds a
lightmap and uses them samples a single row of the page. Either those buffers
are a special case (a hemi-only lookup) or their lightmap UV lives somewhere
else; the probe above will show whether it matters.

Package: `ps3_demo.gnpdrm.pkg` 705,712 B, `USRDIR/EBOOT.BIN` 690,096 B.

Expected next run:
    probe l01_escape\lmap#N_M.dds: <n> blocks sampled, mean <m> of 255, <k> near black
    for each of the ten pages - the numbers decide whether the props are sampling
    a black page;
    frame N: 5x.x fps (if the per-bind invalidate was the 30 fps cause);
    and terrain\terrain_escape_lm still missing (tried $game_textures$ and
    l01_escape\terrain_escape_lm.dds), so the terrain keeps the neutral page.

## 2026-10-24 - Milestone 6, step 13: the light is in the lightmap's alpha (built, not yet run)

Step 12's run (log 20:2x, screenshot `obs64_*`): the terrain's lightmap
**resolved** - `texture terrain\terrain_escape_lm resolves in the level folder`,
266 textures, 82,777 KiB, 0 missing - and the playable area went **pitch black**,
with the low-detail distance unchanged. That is the signature of the light being
sampled from the wrong channel, and the file the user copied from the X-Ray SDK 0.4
data confirms it. Decoded on the host
(`<logs>/testdata/terrain_escape_lm.dds`, outside the repo):

    DXT5 2048x2048, 1 mip
    colour: mean RGB 0.0 0.0 0.0, max (115 89 41)   <- the RGB channels are black
    alpha:  mean 85.7, min 0, max 134               <- the light lives here

So X-Ray stores lightmaps as **luminance in the alpha channel** - which is why
they are DXT5 - and `diffuse * lm.rgb * 2` multiplies everything by black. It also
explains the earlier steps exactly: before lightmaps were bound at all, every
draw used the neutral grey page, so the level looked fullbright; once the pages
were bound and sampled through .rgb, every lightmapped surface went black and only
the materials with *no* lightmap (vertex-lit props, the neutral page) kept their
colour. The "black fences and buildings" of step 10/11 were the same thing.

Changes (`ps3-demo`):
- The fragment program takes the light from `.a` (doubled) for both the sun and
  the hemi map: `diffuse * (sun * hemi)` where each is `alpha * 2`.
- The neutral page is 128 in the alpha channel too, so a material without a
  lightmap still multiplies by 1 rather than by 2.
- The probe now handles DXT1 and DXT5 and logs the RGB *and* alpha means per
  page, so the log says for itself whether all eleven lightmaps are luminance
  maps (it printed nothing in step 12 because it was DXT1-only and the lightmaps
  are DXT5).
- Draws are sorted **lightmap-first** instead of diffuse-first. There are 11
  lightmap pages against 254 diffuse maps, so this changes the sun/hemi texture
  units a few dozen times per frame instead of on every material change. Moving
  the cache invalidate out of `bind_texture` did **not** fix the locked 30 fps, so
  the per-unit state changes are the remaining suspect; the binds line will show
  whether they dropped.

Also worth recording: the terrain lightmap was in the game's own archives all
along, at `levels\l01_escape\terrain\terrain_escape_lm.dds`. Both the texture
survey and the first demo attempts missed it because they only looked under
`$game_textures$`, and the level's other textures are `lmap#N_M` (also in the
level folder). The resolution rule now tries the level folder with the full name
and with the bare file name, which is why this run found it.

Package: `ps3_demo.gnpdrm.pkg` 706,032 B, `USRDIR/EBOOT.BIN` 690,288 B.

Expected next run:
    probe l01_escape\lmap#N_M.dds: ... rgb mean ~0, alpha mean ~85 of 255
    probe l01_escape\terrain\terrain_escape_lm.dds: ... rgb mean ~0, alpha mean ~86
    a level that is lit again, with props no longer black
    frame N: 5x.x fps (if the lightmap-first sort cut the unit changes enough)

## 2026-10-24 - Milestone 6, step 14: the level is lit; tree shadows are baked data

Step 13's run (screenshot `obs64_zSAvubCtJ9.png`): the level renders lit and
textured, with no black props. The **playable area is dark with long streaky
shadows** and the outer ring is bright - which is correct data, not an artifact of
the sampling:

- Those shadows are **cast by trees that are not drawn**. The level compiler bakes
  them into the lightmaps, so the forested middle of the Cordon is shaded and the
  open field around it is lit. They look smeared because a lightmap page is
  1024x1024 over a whole region, i.e. a tree shadow spans a few texels. Drawing
  MT7/MT11 (step 3 of the plan) is what makes them read as tree shadows.
- The vertex buffers whose lightmap UV is degenerate (VB 0-4, v == 0 for every
  vertex, recorded in step 12) turn out to have **no MT0/MT2 draws at all** - they
  are referenced only by MT1/MT6/MT7/MT11, the node and tree types the demo does
  not draw. So they cannot affect this picture, and the question stays open for
  when trees arrive.
- Every vertex buffer that *is* drawn has lightmap UVs spanning 0..1.

The probe confirmed the channel convention on every page: the five `lmap#N_1`
pages decode to a black RGB (mean 1.0-5.1) with the light in the alpha (mean
12.8-53.1), and the `lmap#N_2` pages carry RGB means of 17.1-77.2 with the *same*
alpha as their `_1` partner. So each pair shares one light intensity and differs
in colour; taking the light from `.a` for both is consistent with the result.

fps is still a locked 30.0, and the lightmap-first sort did what it was meant to:
binds fell from 720 to **395**. So the frame time is not bind-bound; the next
diagnostic is a timing probe around the draw loop (SDL_GetTicks before and after)
rather than another guess. Not blocking - the demo is vsync-bound at half rate,
and the milestone-5 baseline of 60 fps was with one texture unit and no lightmaps.

Next, in the order already agreed: **trees (MT7/MT11)**, which need per-instance
transforms from `OGF_TREEDEF2` - new shared parsing work on `master` first, and
the containers are already proven shared (79 and 97 distinct tuples for 4,510
visuals).

## 2026-10-24 - Milestone 6, step 15: measuring the 30 fps instead of guessing (built, not yet run)

Two fixes aimed at the 30 fps lock changed nothing measurable: moving
`rsxInvalidateTextureCache` out of `bind_texture`, and sorting draws lightmap-first
(binds 720 -> 395, frame rate identical at a locked 30.0). So this step stops
guessing and measures, in one run, with no screenshot needed to interpret it.

- **Draw-loop timing.** `CLOCK_MONOTONIC` is the PPU timebase through the ps3compat
  shim, so it is sub-millisecond; the 5 s line now reads
  `frame N: X fps, B binds, draw loop A ms of T ms`. If A is most of T the cost is
  submission or fill; if A is small, the frame time is in presentation and the
  renderer is innocent. That single number decides which of the two remaining
  hypotheses to chase.
- **Culling probe** (DEMO.md entry 1, rewritten). Three phases of 100 frames:
  culling off, `GCM_FRONTFACE_CCW`, `GCM_FRONTFACE_CW` (with
  `rsxSetCullFace(GCM_CULL_BACK)`). Each phase reports its own frame rate, and the
  two culled phases also report the framebuffer coverage from the existing readback
  (entry 8). The correct winding keeps coverage and, if fill is the cost, doubles
  the rate; the wrong one collapses coverage. Culling is off outside the probe, so
  the picture is unchanged if the probe is inconclusive.

The two hypotheses this separates:
1. **Fill** - no culling and no frustum culling means every back-facing triangle of
   the level is rasterised with three texture samples each, for a camera that orbits
   outside the level. Culling should then halve the frame time, and the probe's
   coverage keeps the picture identical.
2. **Texture memory traffic** - 11 lightmap pages of 1 MiB (plus one of 4 MiB) against
   a small RSX texture cache; each draw touching a different page pays a miss. The
   lightmap-first sort should already have helped here, and did not, which argues
   against it - but the draw-loop timing will show whether the cost is even in the
   draw path.

Package: `ps3_demo.gnpdrm.pkg` 706,608 B, `USRDIR/EBOOT.BIN` 690,992 B.

Expected log next run:
    frame 30+: frame N: 30.0 fps, 395 texture binds, draw loop A ms of 33.3 ms
    cull phase 1: 100 frames in ... ms (30.0 fps)
    framebuffer 1: ... 6.x % of 921600 pixels differ          (culling off)
    cull phase 2: 100 frames in ... ms (?? fps)
    framebuffer 1: ... (coverage with CCW: same as off = right winding)
    cull phase 3: 100 frames in ... ms (?? fps)
    framebuffer 1: ... (coverage with CW: near zero = wrong winding)

If the coverage holds in phase 2 and the rate doubles, the winding is CCW and fill
was the whole story - then culling goes on permanently and the probe comes out.
If the draw loop is only a few ms of the 33, the next step is to time the flip and
the wait, because the renderer is not the cost.

## 2026-10-24 - Milestone 6, step 16: the frame is not the renderer (built, not yet run)

Step 15's run gave the number that matters and exposed two bugs in my own probe.

**The number: `draw loop 1.28 ms of 37.4 ms`.** Submitting 3,272 draws costs
1.3 ms; the frame takes 37 ms. So the fill hypothesis is dead - the renderer is
not the cost - and the time is in `clear` + `flip`, i.e. waiting for the display
or for the GPU to finish. That is the opposite of what the last two steps assumed,
which is exactly why it was worth measuring instead of guessing again.

**Two bugs in the culling probe, both mine:**
- `draw_frame()` re-asserted `rsxSetCullFaceEnable(GCM_FALSE)` every frame, so the
  probe's state never took effect. Culling now goes through `g_cull_mode`, which
  `draw_frame()` applies (and `rsxSetCullFace(GCM_CULL_BACK)` is set explicitly).
- The probe read the framebuffer right after `clear_frame`, so every phase reported
  `0.0 %` coverage - it was measuring a cleared buffer. The readback now happens
  after the draw and before the flip, like the frame-30 one.

**New measurements:**
- The flip is timed separately, so the log splits a frame into `draw X ms` and
  `flip Y ms`. If `flip` is ~35 ms, the wait is the frame.
- `init_video` logs the display's refresh-rate mask from `videoGetState`
  (`VIDEO_REFRESH_59_94HZ/60HZ/50HZ/30HZ` bits, `video.h:52-56`). A capture card in
  the HDMI path can advertise only 30 Hz, which would make every flip wait 33 ms
  and look exactly like a slow renderer - the user asked, and it is now a logged
  fact rather than a suspicion.
- The culling phases still run (100 frames each: off, CCW front, CW front) and now
  actually cull, with coverage read at the right moment. If fill were the cost the
  culled phases would show it; if `flip` stays ~35 ms with culling on and the draw
  time unchanged, the GPU is not the limit either.

Package: `ps3_demo.gnpdrm.pkg` 707,184 B, `USRDIR/EBOOT.BIN` 691,568 B.

Expected log next run:
    video: 1280x720, pitch 5120, resolution id 2, scan 0, refresh mask 0x?? (60 ...)
    frame N: 30.0 fps, 395 texture binds, draw loop 1.2x ms of 3x.x ms
    timing: draw 1.28 ms, flip 3x.xx ms per frame
    cull phase 2 (CCW front): ... draw ... ms/frame
    framebuffer 1: ... 6.x % (same coverage as off = CCW is the right winding)

- `refresh mask` without 60/59.94 and `flip` ~33 ms -> the display path (capture
  card) is the limit, and the renderer is fine. Nothing to fix in the demo.
- `refresh mask` with 60 but `flip` ~33 ms -> the GPU is taking 33 ms to finish the
  frame; then the culled phases (now working) say whether fill is it.
- `flip` small and `draw` small but the frame still 33 ms -> the cost is in
  `clear_frame` or the flip bookkeeping, which is the next thing to time.

## 2026-10-24 - Milestone 6, step 17: the capture card was the 30 Hz; culling keeps the wrong face (built, not yet run)

Step 16's run was straight HDMI into the TV, no capture chain:

    video: 1280x720, pitch 5120, resolution id 2, scan 1, refresh mask 0x01 (59.94)
    timing: draw 1.33 ms, flip 31.53 ms per frame
    cull phase 1 (off):        draw 1.33 ms/frame, coverage 9.3 %
    cull phase 2 (CCW front):  draw 1.34 ms/frame, coverage 0.4 %
    cull phase 3 (CW front):   draw 1.34 ms/frame, coverage 0.5 %
    frame 228: 43.3 fps, draw loop 1.34 ms of 23.1 ms

Three conclusions, in order of value:

1. **The capture card was the 30 Hz.** With it in the chain every earlier run was
   locked at exactly 30.0 fps; straight into the TV the display reports
   `refresh mask 0x01` = 59.94 Hz. The user's suspicion was right, and the demo was
   never rendering at 30 because of its own work. Worth remembering for every future
   measurement: a locked "half refresh" rate is a display-path symptom, not a
   renderer one, and `videoGetState().displayMode.refreshRates` says which.

2. **The GPU is a real cost, and culling is the lever.** As culling dropped the drawn
   coverage, the frame rate rose 24.4 -> 34.4 -> 43.3 fps and the flip wait fell
   31.5 -> 27.6 -> 23.1 ms. So fill does matter (3 samplers per fragment, no culling,
   no frustum culling) - it was simply invisible behind the card's 30 Hz cap.

3. **`rsxSetFrontFace` has no effect here.** With `GCM_CULL_BACK` the level vanished
   (6.6 % -> 0.4 %) under *both* `GCM_FRONTFACE_CCW` and `_CW`, which cannot happen
   if the register worked and the geometry had one winding. So the RSX classifies the
   level's visible faces as **back** faces, and the configuration that keeps them is
   `GCM_CULL_FRONT`. The probe's two culled phases now compare cull *modes* (back vs
   front) instead of front-face values, and the coverage line decides which is right:
   `GCM_CULL_FRONT` should hold coverage at ~6.6 % and keep the frame-rate gain.

What the numbers also say about the remaining budget: with almost nothing drawn
(0.4 % coverage) the frame is still 23 ms, so after culling there is a second,
smaller fixed cost to chase - the flip wait alone was 23 ms with an empty screen,
which is not a vsync multiple. Once culling is settled, the next measurement is
where that 23 ms goes (`gcmSetWaitFlip` vs the GPU), not another guess.

Package: `ps3_demo.gnpdrm.pkg` 707,184 B, `USRDIR/EBOOT.BIN` 691,568 B.

Expected next run:
    cull phase 2 (cull back):  coverage ~0.4 %   (the level is gone - known)
    cull phase 3 (cull front): coverage ~6.6 %   (the level is back)
    frame N: 4x.x fps with draw ~1.3 ms
If phase 3 holds coverage, culling goes on permanently with `GCM_CULL_FRONT`, the
probe comes out, and the tree step starts from a measured baseline.

## 2026-10-24 - Milestone 6, step 18: neither cull mode keeps the level; the flip is the cost (built, not yet run)

Step 17's run (screenshot: culling "looked the same"):

    cull phase 2 (cull back):  coverage 0.4 %
    cull phase 3 (cull front): coverage 0.5 %

So **both** cull modes remove the level - `GCM_CULL_BACK` and `GCM_CULL_FRONT` alike,
with `rsxSetFrontFace` making no difference. The registers are being written
(librsx writes `NV40TCL_CULL_FACE_ENABLE`, `NV40TCL_CULL_FACE` and
`NV40TCL_FRONT_FACE` directly, and the constants match `nv40.h:2559-2565`), so the
open question is what the RSX classifies as front for this geometry. Culling is
therefore **parked**: the demo keeps it off (DEMO.md 1), and the question gets a
known-winding test triangle of its own later rather than another level-sized run.

What the same run confirmed: the capture card was the 30 Hz (straight HDMI reports
`refresh mask 0x01` = 59.94), and fill is real - with culling on the rate rose
24.4 -> 43.3 fps and the flip wait fell 31.5 -> 23.1 ms, even though the picture was
nearly empty.

**The cost that is left is the flip, not the drawing.** With almost nothing on
screen the frame is still 23 ms, and the rate *jitters* between 24 and 43 fps
instead of locking to a vblank multiple. `flip()` matches the PSL1GHT sample
(`rsxutil.cpp:186-203`: `waitflip()` with `usleep(200)`, `gcmSetFlip`,
`rsxFlushBuffer`, `gcmSetWaitFlip`), so the sequence is not the difference. The
remaining suspects are the 200 us poll granularity (which can miss a vblank by a
hair and cost a whole frame) and the pre-flip wait itself.

The probe now measures three flip strategies over 100-frame phases:
1. the sample's order - wait for the previous flip with a 200 us poll, then
   `setFlip` + `waitFlip` (this is what every run so far used);
2. no pre-flip wait at all - `setFlip` + `waitFlip`;
3. the pre-flip wait with a **tight poll** instead of `usleep(200)`.

Package: `ps3_demo.gnpdrm.pkg` 707,056 B, `USRDIR/EBOOT.BIN` 691,568 B.

Expected next run:
    cull phase 1 (flip: sample order):   N frames in M ms ... (2x.x fps)
    cull phase 2 (flip: no pre-wait):    ... (?? fps)
    cull phase 3 (flip: tight poll):     ... (?? fps)
    timing: draw 1.3x ms, flip ??.?? ms per frame

- A phase that locks to ~16.7 ms / 59.9 fps is the answer, and becomes the flip.
- All three at ~23 ms means the wait is inherent to `gcmSetWaitFlip` at this refresh,
  and the next step is to measure the GPU's own completion time (a `rsxFinish`
  label read) to see whether the RSX is still busy when we wait.

## 2026-10-24 - Milestone 6, step 19: the flip was never the cost - the GPU is (built, not yet run)

Step 18's run, three flip strategies over 100-frame phases:

    cull phase 1 (flip: sample order):  draw  1.35 ms/frame
    frame 135: 27.0 fps, draw loop 2.07 ms of 37.0 ms
    timing: draw 2.07 ms, flip 30.97 ms per frame
    cull phase 2 (flip: no pre-wait):   draw 32.68 ms/frame (30.6 fps)
    frame 150: 30.0 fps, draw loop 18.51 ms of 33.4 ms
    timing: draw 18.51 ms, flip 14.68 ms per frame
    cull phase 3 (flip: tight poll):    draw 33.31 ms/frame (30.0 fps)
    timing: draw 23.62..26.10 ms, flip 9.62..7.16 ms per frame

Read together, those numbers say one thing: **the flip was waiting for the GPU, and
the GPU is the limit.** Removing the pre-flip wait did not make the frame faster - it
moved exactly the same wait into the draw loop (2 ms -> 33 ms of "draw"), because the
CPU then runs ahead of the RSX and blocks on FIFO space. The frame rate stayed at
**30.0 fps = exactly two vsyncs at 59.94 Hz**: the frame's work is a little over one
vsync (16.7 ms), so it quantises to two. That also explains the earlier "locked 30"
runs without the capture card, and why culling appeared to give 43 fps - a frame just
under a vsync boundary lands differently.

Consequences:
- The flip keeps the PSL1GHT sample's order; the other two variants are strictly
  worse (they only move the wait). No pre-flip wait is *not* a speedup.
- **The remaining work is to get the GPU frame under 16.7 ms.** What is known: with
  the level culled to 0.4 % coverage the frame was still 23 ms, so a nearly empty
  frame is already over one vsync - fill of the level accounts for ~10 ms of the
  ~33, and something else accounts for the rest.
- The probe now submits all / every 2nd / every 10th draw, which separates a
  **per-draw** cost from a **fill** cost. 3,272 draws in a 23 ms empty-ish frame
  would be ~7 us per draw, which is plausible for the RSX and would mean the fix is
  fewer, bigger draws (the merged-buffer option already listed in DEMO.md 4) rather
  than anything about pixels.

Package: `ps3_demo.gnpdrm.pkg` 706,928 B, `USRDIR/EBOOT.BIN` 691,568 B.

Expected next run:
    cull phase 1: 100 frames ... (2x.x fps)   all draws
    cull phase 2: 100 frames ... (?? fps)     every 2nd draw
    cull phase 3: 100 frames ... (?? fps)     every 10th draw
- If every 10th draw reaches ~60 fps, the cost is per draw and the answer is merging
  (fewer draws, bigger index ranges), not culling.
- If every 10th draw is still ~30 fps, the cost is per frame and independent of both
  draws and pixels: the next suspect is the clear/surface setup or the RSX's own
  frame overhead, and the next measurement is a frame that draws nothing at all.

## 2026-10-25 - Milestone 6, step 20: the cost is per draw call - merge is the fix

Step 19's run (draw-count probe):

    cull phase 1 (all 3,272 draws):  draw 1.40 ms/frame, frame 36.2 ms -> 27.6 fps
    cull phase 2 (every 2nd):        draw 0.86 ms/frame
    cull phase 3 (every 10th):       draw 0.33 ms/frame
    frame 300: 59.9 fps, 154 texture binds, draw loop 0.77 ms of 16.7 ms
    timing: draw 0.77 ms, flip 20.82 ms per frame

**With 327 draws the frame locks to 59.9 fps at 16.7 ms; with 3,272 it is 36 ms.**
So the GPU is bound by the *number of draw calls* (~6 us each), not by fill, not by
the flip, not by texture binds (154 with 1/10 of the draws). Every earlier hypothesis
is now settled: capture card = the old 30 Hz cap, flip = waiting for the GPU, fill =
~10 ms of the 36, draws = the other ~20 ms.

Sized the fix on the host, from the same dump:

    draws 3272, indices 4,020,045
    distinct (vertex buffer, shader) pairs: 370   <- the merged draw count
    vertex buffers used by MT0/MT2: 14

So merging per (vertex buffer, material) takes 3,272 draws to **370**, a 9x
reduction, and the probe already showed 327 draws fitting inside one vsync. That is
DEMO.md entry 4's "merged index buffer per vertex buffer", now with a number behind
it instead of a guess.

The merge itself is the next change (not in this build):
- group the MT0/MT2 visuals by (vertex buffer, shader) - 370 groups;
- for each group allocate one index buffer and copy each visual's range into it,
  adding `v_base` to every index so the whole group can be drawn against the vertex
  buffer's base (u16 indices still fit: a vertex buffer is <= 65,532 vertices);
- one draw per group, with that group's diffuse/sun/hemi textures;
- cost: 4.02 M indices x 2 = 8.0 MiB of extra RSX memory (152 MiB total of 256), and
  the original index buffers can be released later once the node/tree types are
  drawn through the same path.

Package unchanged this step (`ps3_demo.gnpdrm.pkg` 706,928 B): the verdict is
recorded, the fix is the next build.

## 2026-10-25 - Design constraint for the port: the draw-call budget

Measured on hardware, not estimated: **~6 us per draw call**, i.e. about
**2,700 draws fit in one 16.7 ms frame** on this GPU, and 3,272 do not (36 ms).
The number comes from the draw-count probe (step 20): the same geometry, the same
textures and the same fill at 1/10 of the draws locked to 59.9 fps at 16.7 ms, while
the full 3,272 took 36.2 ms, with the draw loop itself at 0.3-1.4 ms - so the cost is
in the GPU's per-draw work, not in the submission, the textures, the flip or the
pixels.

What this means for the port proper, and it is worth stating before any `xrRender`
work starts:

- **Batching is a first-class requirement, not an optimisation.** A level section
  that would be 3,000 individual draws has to become a few hundred. X-Ray's own
  design does this with `CBackend`'s state sorting and the sector/portal traversal;
  both have to exist from the start rather than be retrofitted, or the port will
  stall at 27 fps on the first level it draws.
- **The budget is per frame, and it competes with everything else.** 2,700 draws is
  the ceiling with nothing else happening; shadows, the sun cascade, particles and
  the UI all spend from the same 16.7 ms.
- **The demo's number to beat is 370.** Merging MT0/MT2 by (vertex buffer, material)
  gives 370 draws for the whole of `l01_escape`, which is 14 % of the ceiling - so
  the merged path is the shape the real renderer should aim for: batch by material
  and by vertex buffer, then draw.

The same probe also bounds fill: with the level culled to 0.4 % coverage the frame
was 23 ms, so the level's pixels cost ~10 ms of a 36 ms frame at 720p with three
texture samples per fragment. Batching first, then culling, is the order that pays.

## 2026-10-25 - Milestone 6, step 21: merged index buffers - 3,272 draws to ~370 (built, not yet run)

The fix the draw-call budget asked for (DEMO.md 4). Built in `load_level()`:

- **Plan before the uploads.** The MT0/MT2 visuals are grouped by (type, vertex
  buffer, shader) and each visual's index range is recorded with its `v_base`.
  Host estimate from the dump: 370 groups for 3,272 visuals.
- **Merge while the source is staged.** The per-visual index buffers are no longer
  uploaded; each is read and byte-swapped as before, and its ranges are appended to
  their group's merged buffer with every index rebased by `v_base`. The whole group
  then draws against the vertex buffer's base with one `rsxDrawIndexArray`.
  u16 stays sufficient because a vertex buffer holds at most 65,532 vertices; the
  plan refuses a visual whose rebased range would not fit, and also refuses ranges
  that fall outside their buffers (the check the per-visual path used to do).
- **One copy to RSX.** The merged indices are built in one main-RAM buffer and copied
  into per-group RSX allocations after the loop.
- **18.4 MiB of RSX memory freed**: the per-visual index buffers are gone, so the
  geometry upload drops from 41,640 KiB to 32.6 MiB of vertices + ~7.7 MiB of merged
  indices. RSX total is now ~32.6 + 7.7 + 82.8 (textures) + 10.5 (display) = 134 MiB
  of 256.
- The three-phase probe is off (`kCullProbeStart = 0`), so this run is a plain demo.

Package: `ps3_demo.gnpdrm.pkg` 709,680 B, `USRDIR/EBOOT.BIN` 694,064 B.

Expected next run:
    merge: 3xx draws for 11538 visuals, 4020045 indices, ~7852 KiB
    uploaded ~41200 KiB to RSX in ... ms        (vertices + merged indices)
    MT0: 1xx draws, ... triangles
    MT2: 1xx draws, ... triangles
    frame N: 59.9 fps, ~150 texture binds, draw loop ~1 ms of 16.7 ms

Two things to check in the log, both visible without a screenshot:
- `merge: 3xx draws` - if it is ~370, the grouping is as sized; a much larger number
  means the (type, vb, shader) key splits more than the (vb, shader) estimate did.
- `59.9 fps` with the whole level drawn - that closes the performance question for
  the demo and gives the tree step a clean baseline. If it is still ~30, the merged
  draws are not the only per-draw cost and the next suspect is the number of *texture
  binds* (which scale with draws), not the draws themselves.

For the port proper this is the pattern to keep: batch by material and vertex buffer,
then draw. 370 draws for a whole level is 14 % of the measured ceiling.

## 2026-10-25 - Milestone 6, step 22: the merge worked; the cost is triangles, not draws (correction to step 20)

Step 21's run:

    merge: 407 draws for 11538 visuals, 4020045 indices, 7851 KiB
    MT0: 340 draws, 587021 triangles      MT2: 67 draws, 752994 triangles
    uploaded 39719 KiB to RSX in 2318 ms
    frame 136: 27.2 fps, 395 texture binds, draw loop 0.40 ms of 36.8 ms
    frame 150: 30.0 fps, ... draw loop 0.41 ms of 33.4 ms

The merge did what it was built to do - 3,272 draws became **407**, the geometry
upload fell to 39,719 KiB and 18.4 MiB of per-visual index buffers are gone from RSX
memory - and the frame rate did **not** move: 33.4 ms against 36.2 ms before.

**Step 20's conclusion was wrong, and this corrects it.** The draw-count probe cut
the draw count *and* the geometry by 10x, so it could not tell the two apart. Putting
all four measurements side by side separates them:

    before merge:  3,272 draws, 1.34 M triangles, 36.2 ms
    after merge:     407 draws, 1.34 M triangles, 33.4 ms
    probe, 1/10:     327 draws, ~0.13 M triangles, 16.7 ms
    culling probe: 3,272 draws, ~0.09 M triangles, 23 ms

- **per draw ≈ 1 us**, not 6: removing 2,865 draws bought 2.8 ms.
- **geometry ≈ 16 ms for 1.34 M triangles**, i.e. ~12 ns per triangle or ~84 M
  triangles/s at 720p with three texture samples per fragment. That is the cost.
- the floor is one vsync (16.7 ms), which the 1/10 probe sat exactly on.

So the demo's remaining problem is **triangle count**, and reaching 60 fps needs the
frame under ~700 k triangles (half of what it draws now). The levers, in the order
they are worth trying:

1. **Frustum culling per visual.** The camera orbits outside the level and the picture
   covers 6.6 % of the screen, so most of the 1.34 M triangles are off screen and
   still submitted. Every visual has a bbox (`has_header`, `bb_min`/`bb_max`), so this
   is a CPU-side test per visual against the six clip planes. The merged index buffers
   stay useful: each visual's indices are one contiguous range inside its group's
   buffer, so the visible ranges can be drawn - coalescing consecutive ranges of the
   same group into one draw.
2. **MT2 LOD.** MT2 is the "progressive" type and contributes 752,994 of the 1.34 M
   triangles. The engine draws it through a progressive mesh; drawing its full
   triangle set is the single biggest over-draw in the demo.
3. **Culling** (2x) once the winding question is settled - still blocked on why both
   cull modes remove the level.

The draw-call budget recorded earlier stands as a port constraint (~2,700 draws per
frame), but it is not what limits this demo: 407 draws is 15 % of it, and the geometry
is what fills the frame. Batching remains right for the port; geometry reduction is
right for the demo.

## 2026-10-25 - Milestone 6, step 23: frustum culling measured before it is built (built, not yet run)

The step-22 correction says the demo is limited by triangle count (~16 ms for 1.34 M
triangles) and that ~700 k would fit in a vsync. The obvious lever is per-visual
frustum culling: the camera orbits outside the level and the picture covers 6.6 % of
the screen, so most of that geometry is off screen and still submitted.

Rather than restructure the draw path on faith, this build measures the win first.
At frame 30 it extracts the six clip planes from the same view-projection the frame
was drawn with (`frustum_from`: left = row3+row0, right = row3-row0, bottom =
row3+row1, top = row3-row1, near = row2 for D3D-style 0..1 depth, far = row3-row2,
row-major with a column vector) and tests every MT0/MT2 visual's bbox with the
standard "furthest corner along the normal" test. The draw path is untouched, so the
frame rate is unchanged and the new line is the only result:

    frustum: <visible> of 3272 draws and <visible> of 1340015 triangles would survive culling

Why measure first: the merged index buffers make each visual's indices a contiguous
range inside its group's buffer, so culling means drawing only the surviving ranges
and coalescing consecutive ones per group - a real restructure of the draw list, worth
doing only if the count says it pays. It also composes with the merge: 407 draws
becomes "however many visible ranges coalesce to", which will be larger than 407 but
should still be far under the ~2,700 draw ceiling.

Package: `ps3_demo.gnpdrm.pkg` 710,960 B, `USRDIR/EBOOT.BIN` 694,064 B.

If the surviving triangle count is well under ~700 k, the restructure is the next
change and should land the demo at 60 fps with the whole level drawn. If it is close
to 1.34 M (i.e. the bboxes overlap the frustum even when the triangles do not), then
culling will not pay for this camera and MT2 LOD is the better lever.

## 2026-10-25 - Milestone 6, step 24: frustum culling has nothing to cull for this camera

    frustum: 3272 of 407 draws and 1340015 of 1340015 triangles would survive culling

**Every triangle survives.** That is not a broken test, it is the camera: the orbit
radius is 1.1 x the level extent (2,660 m for l01_escape) and the vertical FOV is 60
degrees, so the frustum is ~3,071 m tall and ~5,460 m wide at the level's distance -
the whole 2,417 m level fits inside it. The picture covers only 6.6 % of the screen
because the level is *small in the view*, not because it is clipped. (The "3272 of 407"
in the line is a counting slip: the total counts merged draws, the visible count counts
visuals. Cosmetic; the triangle pair is the meaningful one.)

So the step-23 decision rule applies: **frustum culling will not pay for this camera,
and the restructure it would need is not worth building now.** That closes the
performance investigation with a complete account of the frame:

    1.34 M triangles         ~16 ms   <- the cost
    407 draws                ~0.4 ms
    texture binds (395)      ~0
    clear + flip             1 vsync floor (16.7 ms)
    capture card             was a 30 Hz cap, gone with straight HDMI

Levers left, and their honest price:
- **MT2 LOD**: 752,994 of the 1.34 M triangles are the "progressive" type, which the
  engine draws through a progressive mesh. Halving the frame's triangles needs the
  engine's LOD data, which is a level-format job on `master`, not a demo tweak.
- **Backface culling**: 2x, but both cull modes currently remove the level and the
  winding question is unresolved.
- **A closer camera**: the demo could orbit at 0.6 x extent instead of 1.1 x, which
  would fill the screen (better-looking shot) but cull nothing and cost *more* fill.

Recommendation: accept ~30 fps for the demo at this geometry budget, and go to the
trees next - they are the last big visual gap. Trees add ~4,510 visuals and their own
triangles, so the frame will get slower unless LOD or culling lands first; the tree
step should therefore start with a triangle budget measurement of MT7/MT11 rather than
with drawing them.

## 2026-10-25 - Next step: MT2 LOD (handoff notes, nothing built yet)

The frame is triangle-bound (~16 ms for 1.34 M triangles) and 752,994 of those are
MT2, the "progressive" type. The data for LOD is **already parsed and unused**:
`level.geom`'s `fsL_SWIS` chunk, which `ps3geom` keeps as `Geometry::swis` (97 items,
45,910 windows on l01_escape) plus `Geometry::swi_windows`:

    struct SwiWindow { u32 offset; u16 num_tris; u16 num_verts; };  // FSlideWindow
    struct SwiItem   { u32 reserved[4]; u32 first_window; u32 window_count; };

`SwiWindow` is a progressive-mesh step: `offset` is the first vertex of that step and
`num_tris`/`num_verts` the count, so drawing window *k* instead of the whole range is
the LOD. The demo already logs the item and window counts (`97 SWI items`, `45910
windows`) but draws every triangle.

**The missing piece is the visual -> SWI item mapping.** `ps3geom::Visual` has no SWI
field yet; the engine's `FVisual` gets it from the OGF, so the next session starts by
finding which OGF chunk carries it (`fsL_VISUALS` is walked in
`ps3/geom/level_format.cpp::parse_visuals`, which currently stops after
`OGF_GCONTAINER`; look for `OGF_SWIDATA` / a `swi` id next to the container, and check
`openxray/src/Layers/xrRender/FVisual.cpp` for how the engine reads it).

First measurement, host only, no console run: extend `tools/level-verify.cpp` to report,
for the MT2 visuals, how many triangles each SWI window index costs and what the total
frame would be at a few fixed LOD choices (e.g. always window 0, always the last
window, and a distance-based pick). That answers "what does LOD buy" the same way step
23 answered the frustum question - before any rendering change.

Expected shape of the change once measured:
- `ps3geom`: keep the per-visual SWI index (validated against `swis.size()`), and
  expose the window range so the demo can pick one.
- demo: per frame, per MT2 merged group, choose a window index from the visual's
  distance to the camera and draw only that window's triangle range. The merged index
  buffers already hold each visual's indices contiguously, so a window is a sub-range of
  an existing range - no new buffers, and the draw count only grows by the number of
  distinct windows drawn per group.
- measure: `frame: N draws, M triangles` and the fps line say what it bought.

Also still open from step 24, in case LOD is not enough: backface culling (2x, blocked
on the winding question - both cull modes remove the level), and the tree step, which
should begin with the same kind of triangle measurement for MT7/MT11 before drawing
4,510 more visuals.

## 2026-10-25 - Milestone 6, step 25: MT2 LOD - the mapping, the measurement, and the draw

### 1. Where the visual -> SWI mapping lives (found, on the host)

There is no id beside the container for MT2: **the windows are inline in the
visual**. `FVisual.cpp` only reads `OGF_GCONTAINER`, but `FProgressive.cpp:40-48`
(`FProgressive::Load`) then opens **`OGF_SWIDATA` = chunk id 6** inside the same
visual and reads it into `nSWI`:

    OGF_SWIDATA (id 6), payload 20 + 8 * count bytes:
        u32 reserved[4]
        u32 count
        FSlideWindow windows[count]      // 8 bytes each
    FSlideWindow:
        u32 offset
        u16 num_tris
        u16 num_verts

That is exactly `FSlideWindowItem` minus its pointer, which is why `ps3geom`
already parses the same layout from `fsL_SWIS` (`SwiItem` + `SwiWindow`).
`FProgressive.cpp:94` draws it as

    Render(TRIANGLELIST, vBase, 0, SW.num_verts, iBase + SW.offset, SW.num_tris)

so **`offset` is an index offset** (the old note that called it "first vertex" was
wrong - same fields, different meaning) and a window is the index range
`[i_base + offset, + num_tris * 3)` of its visual.

What the file says (all checked by `tools/level-verify.cpp` on the dump):

- MT2: **411 of 411 visuals carry OGF_SWIDATA**, 38,599 windows total, 19..1150
  per visual, 2 (u32 count) + 8 bytes each = 309 KiB for the whole level.
- MT11 (tree progressive) uses the *other* mechanism: **`OGF_SWICONTAINER` = chunk
  id 20**, one u32 id into level.geom's `fsL_SWIS`. 1,688 MT11 visuals reference
  97 items (ids 0..96, one per item), i.e. shared models. That is
  `FTreeVisual.cpp:220-224` + `getSWI()`, and it is the tree step's mapping, not
  MT2's.
- Every one of the 38,599 windows fits: `offset + 3 * num_tris <= i_count`,
  every index is below the visual's `v_count`, and `num_verts == max index + 1`
  in all 38,599 (so `num_verts` is the exact vertex prefix the window uses).
- **The windows slide and overlap.** For one visual: window 0 = (offset 1131,
  160 tris, 128 verts), window 1 = (1119, 158, 127), window 2 = (1107, 156, 126)
  ... last = (0, 64, 80). The offsets *decrease* as the window coarsens and each
  window is a complete LOD over its own vertex prefix (`num_verts`, which also
  decreases), not a prefix of one index list. `i_count` is therefore **every
  LOD's indices concatenated** (2,258,982
  indices for 752,994 triangles' worth of geometry): drawing the whole range, as
  the demo did, is the over-draw. A visual's highest-detail LOD costs 160
  triangles while its `i_count` holds 537, and the whole file holds 2.26 M MT2
  indices for 0.75 M triangles - that ratio is the sliding windows, not
  corruption.

`ps3geom` now keeps the inline windows in one pool, `Level::swi_windows` (one
vector, not 411), with `Visual::has_swi / swi_first_window / swi_window_count`,
and the MT11 id as `Visual::has_swi_id / swi_id`. `swi_window_for_lod()` is the
engine's pick (`iFloor((1 - LOD) * (count - 1) + 0.5)`), and `visual_lod()` is
`calcLOD()` (`r__dsgraph_render.cpp:19` with `r2_R_calculate.cpp:71-78`), shared
by the tool and the demo so they cannot disagree.

### 2. Measurement, host only (`tools/level-verify.cpp`, extended)

    MT2 LOD: 411 visuals, 411 with OGF_SWIDATA, 38599 windows (19..1150 per visual),
             full draw 752994 tris
    MT0 is 587021 tris, so the frame is 1340015 at full MT2

    window index   MT2 tris   frame tris
               0     131617       718638
               1     130795       717816      (-822 tris per step)
            ...                                (12 steps shown)
         first     131617       718638   (window 0, most detailed)
          last      55203       642224   (last window, coarsest)
           all     752994      1340015   (full i_count, what the demo drew)

    window fraction  MT2 tris   frame tris
              0.00     131617       718638
              0.25     112403       699424
              0.50      93221       680242
              0.75      74223       661244
              0.90      62807       649828
              1.00      55203       642224

    engine GLOD pick, camera D from each visual:
      2900 m     55203   642224   (411 of 411 at the coarsest window)
      1500 m     55203   642224   (411 of 411 at the coarsest window)
       800 m     55207   642228   (410 of 411)
       400 m     55563   642584   (369 of 411)
       200 m     69095   656116   (104 of 411)
       100 m     93323   680344   ( 70 of 411)

What it says: the whole of MT2's detail (window 0) is **131,617 triangles**, 17 %
of what the demo submits, and the coarsest window is 55,203. At the demo's orbit
(1.85..4.08 km from the visuals, computed with its own eye formula) the engine
curve picks the coarsest window for **411 of 411** at every angle, so the frame
becomes **642,224 triangles** - under the ~700 k that step 22 said fits a vsync.
LOD does not need to be subtle here: even the most detailed window is already a
5.7x cut. The camera has to come inside ~800 m before the pick begins to vary.

### 3. The demo change

- `load_level()` copies `Level::swi_windows` out for the draw loop (301 KiB) and
  logs the count.
- The MT2 merged groups are no longer drawn as one range: each visual's range in
  the merged index buffer is one draw, so the frame picks a window per visual.
  **411 MT2 draws instead of 67**, MT0 unchanged at 340. The handoff guessed the
  draw count would only grow by the number of distinct windows per group; that is
  wrong, because a window is a sub-range and the unselected part of the range is
  between it and the next visual's. 411 draws at ~1 us is ~0.3 ms, against ~8 ms
  of triangles.
- Per frame, per MT2 draw: distance to the visual's `bs_center`, `visual_lod()`
  with this screen, `swi_window_for_lod()`, then
  `index_offset += window.offset * 2; index_count = window.num_tris * 3`.
  No new buffers, no new uploads.
- Logging: the load-time line is now `frame geometry: ... at full detail`, and
  the 5 s line carries what the frame really submits:
  `frame N: XX fps, 751 draws, 642224 triangles, 411 MT2 at the coarsest LOD, ...`.
  The frame-30 frustum probe now reports against the submitted triangles.
- `tools/geom-selftest.cpp` gained the two chunk cases and the two pure-function
  tests (LOD pick clamps, near/far LOD); `level-verify` reports 20 checks, 0
  failures and the selftest passes.

Package: `ps3_demo.gnpdrm.pkg` 716,656 B, `USRDIR/EBOOT.BIN` 701,040 B.

Expected in the next run's log:

    MT2 LOD: 38599 windows from OGF_SWIDATA
    MT2 LOD: 411 per-visual draws, 38599 windows total
    MT0: 340 draws, 587021 triangles at full detail
    MT2: 411 draws, 752994 triangles at full detail
    frame geometry: 751 draws, 1340015 triangles at full detail (MT2 drawn through LOD)
    frame N: 59.9 fps, 751 draws, 642224 triangles, 411 MT2 at the coarsest LOD, ...

Check two things: `642224 triangles` (if it is 1,340,015 the pick is not being
applied) and the fps. At ~642 k triangles step 22's ~12 ns/triangle predicts
~7.7 ms of geometry, well under the 16.7 ms vsync, so 59.9 fps is the expected
result. If it is not 59.9 with 751 draws, the 1 us/draw figure is wrong at this
draw count and the next suspect is per-draw state, not triangles.

Still open: backface culling (2x, blocked on the winding question), and the tree
step (MT7/MT11). The tree LOD mapping is now recorded above: `OGF_SWICONTAINER`
-> `fsL_SWIS`, one id per visual, 97 shared items - measure MT7/MT11's triangles
the same way before drawing 4,510 more visuals.

## 2026-10-25 - Milestone 6, step 26: MT2 LOD on hardware - 59.9 fps, and the tree budget

### The run (ps3_demo.log, 3,565 frames)

    MT2 LOD: 38599 windows from OGF_SWIDATA
    MT2 LOD: 411 per-visual draws, 38599 windows total
    MT0: 340 draws, 587021 triangles at full detail
    MT2: 411 draws, 752994 triangles at full detail
    frame geometry: 751 draws, 1340015 triangles at full detail (MT2 drawn through LOD)
    framebuffer 1: 60080 of 921600 pixels differ from the clear colour (6.5 %)
    frame 300: 59.9 fps, 751 draws, 642224 triangles, 411 MT2 at the coarsest LOD,
               395 texture binds, draw loop 0.75 ms of 16.7 ms
    timing: draw 0.75 ms, flip 15.91 ms per frame

Exactly the predicted 642,224 triangles and 411/411 at the coarsest window, and the
frame went from ~30 fps to **59.9 fps, locked to vsync** (flip 15.91 ms of 16.7).
Coverage stayed 6.5 % against 6.6 % before, so the coarsest LOD is visually
indistinguishable at this camera. The draw loop is 0.75 ms for 751 draws (1 us per
draw still holds at this count), i.e. the CPU side is now 4 % of the frame.

What this does **not** say: 642 k triangles at 12 ns would be ~7.7 ms, but the
frame is flip-bound at 16.7 ms, so the remaining GPU cost is only bounded from
above. Measuring it needs vsync off or more geometry - not a question for the demo.

One defect the log exposed: the new frustum line printed
`frustum: 3272 of zu visible visuals, 3272 of 1340015 ...`, i.e. **`%zu` is not
supported by the PPU printf** - it prints "zu" literally and consumes no argument,
so every later conversion shifted by one and the submitted count was never shown.
`ps3/xrlink/main.cpp:105` had already recorded this; the demo and the parser's
warning string (`snprintf`, same printf) were fixed to `(unsigned long)` + `%lu`.
Left alone on purpose, for their own change: `ps3/platform/src/mman_ps3_stub.c`
and `ps3/smoke/main.cpp` still pass `%zu` (error paths only).

Package after the fix: `ps3_demo.gnpdrm.pkg` 716,656 B, `USRDIR/EBOOT.BIN` 700,992 B.

### The tree budget (host, `tools/level-verify.cpp`)

The tree step is next, and its handoff said to measure before drawing. The tool now
reports MT7/MT11, and then what the engine itself would submit at a distance
(LOD windows for MT2/MT11 plus the engine's `r_ssaDISCARD` from
`r__ssa_discard = 3.5`: discard when `R / d^2 <= 3.5^2 / g_fSCREEN`):

    trees (not drawn by the demo):
      MT7   2822 instances,     792314 tris, no LOD data (placed by OGF_TREEDEF2)
      MT11  1688 instances,    7782129 tris at full i_count, 1536939 at window 0,
                               921955 at the last, 97 shared models

    engine pick at camera D (LOD + r__ssa_discard 3.5, 1280x720 FOV 60):
        D m      MT0      MT2      MT7     MT11 discarded v/tris      frame  vs 642224
        2900     4168      644        0        0     7740/2351681        4812    -637412
        1500   261321    18253    54656    11132     5797/2011131      345362    -296862
         800   431170    33559   497313   653065     3762/741390      1615107    +972883
         400   526932    46560   779958   908979      817/94424       2262429   +1620205
         200   582902    68003   792182   941449      216/5343        2384536   +1742312
         100   585897    93323   792314  1110479      103/1124        2582013   +1939789

All 4,510 tree visuals are valid: every MT11 `swi_id` is a `fsL_SWIS` item, every
MT11 window fits its container and vertex range, MT7 has no SWI data (no LOD at all).
MT11 at full `i_count` would add 7.78 M triangles, so it must go through its windows
like MT2; MT7 has nothing to pick from.

Two conclusions:

1. **The trees are not an LOD problem, they are a "should this instance be drawn"
   problem.** With MT11 on LOD and MT7 whole, the demo camera would go from 642,224
   to **2,356,493 triangles** (~28 ms, ~35 fps) - the trees alone are 2.7x the
   current frame, and MT7's 792 k have no LOD to cut.
2. **The engine's own SSA rule empties the screen at the demo's orbit.** At 2.9 km
   `r_ssa_discard = 3.5` keeps 4,812 triangles of the whole level (0 trees): the
   orbit is far outside the range the game is built for. The tables cross over
   around 1 km, and at 800 m the frame is 1.6 M triangles with the trees as the
   biggest part (1.15 M).

So the tree step is a camera decision as much as an LOD one:
- draw trees at the current orbit without a discard rule: ~35 fps, and the trees
  are ~1.5 px tall, so the shot gains nothing;
- or adopt the engine's SSA discard and move the camera in (0.3-0.5 x extent). At
  800 m the level+trees is 1.6 M triangles - 30-60 fps territory - and the trees
  are actually visible. That is what the engine does, and what the next step should
  probably be, but it changes the demo's framing, which is the user's call.

Also still open: backface culling (2x, blocked on the winding question). The SSA
discard table suggests checking it too: if the engine would discard MT0 props far
away, that is a bigger lever than culling for any camera outside ~1 km.

Housekeeping: the empty root `STATUS.md` stub (0 bytes, from the initial project
setup) was deleted; the log is and was `docs/ps3/STATUS.md`.

## 2026-10-25 - Milestone 6, step 27: the trees, the engine's SSA rule, and a closer camera

Three things were decided on measurement, not on faith: the trees' placement,
the engine's "too small to draw" rule, and the camera distance.

### 1. The tree transform (shared, `ps3geom`)

`OGF_TREEDEF2` is chunk id 12, 104 bytes: a 4x4 `Fmatrix` (row 3 is the position)
then two `_5color` lighting scales (`FTreeVisual.cpp:56-66`). `ps3geom` keeps the
matrix as `Visual::has_treedef / tree_xform`. The proof that it is read and used
correctly, on all 4,510 trees, is that transforming each model's vertices by it
reproduces the OGF_HEADER bbox: **worst error 0.0011 m**. The earlier guess that
"the position lies inside the bbox" was wrong for 1,520 of them - many tree models
are authored away from their local origin - which is why the check transforms the
vertices instead.

### 2. The engine's SSA rule (shared, `ps3geom`)

`visual_too_small()` is `r__dsgraph_build.cpp:57-58`: discard when
`R / d^2 <= r__ssa_discard^2 / g_fSCREEN`, with `r__ssa_discard = 3.5`. Together
with `visual_lod()` it now shares `ssa_screen_size()` (the `g_fSCREEN` of
`r2_R_calculate.cpp:72`), so the tool and the demo use one formula. At 720p/FOV 60
the threshold is a ~14 px object at 2.9 km, ~30 px at 1 km.

What it says about camera distance (per-visual distances from the demo's own eye
formula, LOD + discard, azimuth 0):

    factor    eye m      MT0      MT2      MT7     MT11  kept 0/2/7/11  draws     frame
      1.10     2916     7019      964        0        0  63/ 16/   0/   0     23      7983
      0.80     2121    45425     4049     1850        0 470/ 97/   2/   0     36     51324
      0.70     1856    80368     7582    12196        0 761/149/  13/   0     51    100146
      0.60     1591   182347    14954    30548     3880 1274/250/  33/   4    101    231729
      0.50     1325   255296    20768   141960    71407 1547/294/ 228/ 107    139    489431
      0.40     1060   339452    24086   278370   223333 1846/311/ 455/ 255    174    865241

1.10 x is where the demo was, and the engine would draw 4,812 triangles there -
the level would be a few specks. **0.60 x (1,591 m) is the chosen middle ground**:
232 k triangles with the trees on, and the level fills the frame.

The caveat this table also exposes: `draws` counts *merged* groups, and the demo
cannot discard MT0 per visual because an MT0 draw is a merged group of hundreds of
visuals. So in the demo MT0 is still drawn whole (587 k triangles at 0.60 x, not
the 182 k the table shows), MT2 and the trees get the rule, and the frame is
~637 k. Applying it to MT0 needs the draw list restructured (each visual's range
drawn separately, coalescing consecutive survivors): at 0.60 x that is 1,274 draws
for 182 k triangles - 934 more draws (~0.9 ms) for ~4.9 ms of triangles, so it
pays. That is the next step, not this one.

### 3. Trees in the demo

- Instances of a tree model share one container, so the index range is built once
  per model: **79 MT7 full ranges + 97 MT11 windows = 546,540 indices, 1,067 KiB**
  (per-instance copies would be 10 MiB). MT11 uses its coarsest window (see
  DEMO.md 12); MT7 has no LOD data at all.
- One draw per surviving instance, with `OGF_TREEDEF2` folded into the MVP:
  `mvp = view_projection * model`. `rsxSetVertexProgramParameter` writes
  FIFO-ordered `VP_UPLOAD_CONST` commands (`librsx commands_impl.h:709`), so
  changing the constant between draws is safe - that was the one API question.
- A load-time check proves every tree draw points inside its index and vertex
  buffers before the first frame is drawn (`trees: 4510 draws checked, 0 outside
  their buffers`).
- The demo-only `kTreeMaxDistance = 2000 m` cap sits on top of the shared SSA
  rule (DEMO.md 12); with SSA it removes 0 at this orbit.
- Camera: `kOrbitFactor = 0.60` (DEMO.md 5).

Package: `ps3_demo.gnpdrm.pkg` 721,456 B, `USRDIR/EBOOT.BIN` 705,792 B.

Expected in the next run's log:

    trees: 4510 instances, 176 models, 546540 indices, 1067 KiB
    trees: 4510 draws checked, 0 outside their buffers
    frame geometry: 751 draws, 1340015 triangles at full detail (MT2 drawn through LOD)
    frame N: 59.9 fps, ~630 draws, ~637000 triangles, 250 MT2 at the coarsest LOD,
             ~4600 too small, 0 past the tree cap, ...

The numbers to check:
- `0 outside their buffers` - the tree index/vertex arithmetic is the new risk;
  a non-zero count means a draw would read into the next model or buffer.
- `~4600 too small` - 161 MT2 visuals + 4,473 trees at this camera. If it is 0,
  the shared discard is not wired in.
- `~630 draws` / `~637 k triangles` and the fps. If the fps drops despite few
  triangles, the per-tree MVP constant (one 4x4 upload per draw) is the suspect,
  not geometry.

Next steps, in order of measured value: (a) per-visual MT0 draws with coalescing
so the SSA rule covers MT0 (4.9 ms of triangles for 0.9 ms of draws at 0.60 x);
(b) a closer camera once (a) lands, which is what makes the trees a forest rather
than 37 instances; (c) backface culling, still blocked on the winding question.

## 2026-10-25 - Milestone 6, step 28: the tree binder counted v_base twice (found and fixed)

The step-27 package produced the first broken frame since the texture step: big
grey stripes stretching from the map centre into the camera, 1-17 fps, and the
frame-30 readback showed **921,600 of 921,600 pixels differing - a fully white
frame**. The level itself was intermittently visible and looked right.

The counters were *consistent*, which is the trap: 340 MT0 + 250-411 MT2 + trees
matched `draws`, `too small` and `triangles` in every line (the algebra
`too small = 5261 - draws` holds for all of them). So nothing was drawn that the
demo did not intend to draw - the geometry was simply fetched from the wrong
place.

The bug: the tree index buffer rebases every index by its visual's `v_base`
(`source_indices[...] + v_base`, the absolute form the MT0/MT2 merged buffers
use), and then the draw bound the vertex attributes at
`vb.offset + v_base * stride` as well. The RSX fetched vertex
`v_base + (v_base + local)` - modulo 65,536, so the lucky ones landed inside the
same 65k-vertex buffer and the unlucky ones wrapped. Triangles then connected
vertices from all over the buffer: long grey stripes (the neutral lightmap the
trees use), full-screen fill, and the 1-17 fps that came with it.

The fix is one line: the attribute base for a tree is the **buffer** base,
`vertex_buffers[vb].offset`, because the indices are already absolute.

    - tree.vertex_offset = vertex_buffers[...].offset + v_base * kVertexStride;
    + tree.vertex_offset = vertex_buffers[...].offset;

Replayed against the dump, the buggy bind fetched outside the vertex buffer for
**2,912,631 of 5,142,807 tree indices (56.6 %)** - those are the stripes.

`TreeDraw::v_base` is gone with it, so the field cannot be used for the bind
again. The load-time check from step 27 (`0 outside their buffers`) did not catch
it: it verified that the offsets point inside their blocks, and both halves were
individually inside - it was the *pair* that was wrong. What would have caught it
is a check that the fetched vertex range `vertex_offset + [min,max] * stride`
lies inside the vertex buffer, which is what the merge already guarantees for
MT0/MT2 by construction (`v_base + v_count <= 65535` plus rebasing).

Package rebuilt: `ps3_demo.gnpdrm.pkg` 721,456 B, `USRDIR/EBOOT.BIN` 705,824 B.
Expected now: the same ~630 draws / ~637 k triangles / ~4,600 too small, with
the trees as actual trees, and the frame back at 59.9 fps if the step-22
triangle cost still holds. The frame-30 coverage is the first thing to read: it
should be back to ~40 % (the closer camera), not 100 %.

## 2026-10-25 - Milestone 6, step 29: the tree matrix was composed in the wrong convention

Step 28's fix was real (the double `v_base` bind) but not the whole story: the
stripes stayed. The frame-30 readback in the next run still covered **96.2 %** of
the screen, at 16 fps with a 2.1 ms CPU draw loop. The draw list was not the
problem - replaying the demo's own eye, LOD, discard and tree counts on the host
reproduces the logged `the frame submits 647788` exactly at the orbit angle of
that frame (15 degrees: 587,021 MT0 + 15,517 MT2 + 45,250 trees, 640 draws). So
the number of draws and triangles was right; the vertices went to the wrong
place.

`OGF_TREEDEF2`'s Fmatrix is row-major with the position in row 3 and applies as
**p * M** (row vector). That is the convention `level-verify` uses to reproduce
the OGF_HEADER bbox from the model vertices. The demo composed
`mvp = view_projection * M` and the vertex program does `mul(mvp, p)`
(column vector) - so it needed `M^T`, not `M`. With `M` directly:

    model p' = M * p     -> translation stays in the w row, rotation transposed
    w' = (row 3) . p     -> thousands, not 1
    clip w               -> -z_view(M*p), which runs through zero inside a triangle

A vertex with w > 0 next to one with w < 0 makes the triangle wrap through
infinity, i.e. enormous screen-space triangles: the grey stripes, the full-screen
fill and the 16 fps. Measured on the host for the 51 trees of that frame: with
`VP * M` every tree centre landed on the *same* NDC point (0.037, 0.017) with
|w| ~ 7x10^5; with `VP * M^T` every centre matches its world-space projection to
1e-16.

The fix is shared and tested now: `ps3geom::tree_model_matrix()` returns the
column-vector form (M^T), the demo calls it instead of composing `M` itself, and
`geom-selftest` checks that a column multiply by the result equals the row-vector
formula that reproduces the bbox. `TreeDraw::xform` stays the raw file matrix, so
the convention is converted in exactly one place.

Package: `ps3_demo.gnpdrm.pkg` 721,456 B, `USRDIR/EBOOT.BIN` 705,808 B.

What to check: frame-30 coverage (the level should fill the frame at 0.6 x, so
still a high number, but not a uniform wash), the trees standing in the level
rather than collapsed on one point, and the fps. The triangle budget is
unchanged at ~637-725 k depending on the orbit angle; if it is still ~16 fps with
the same counts, the remaining cost is fill at this camera, not the trees.

## 2026-10-25 - Milestone 6, step 30: the trees were sampling texture 0 (turquoise)

The geometry is right now (the stripes are gone), and the discard removes the
distant instances as intended. The tree colour was not: every tree sampled
**texture unit 0**, because `upload_textures()` marked a shader entry as used
only for MT0/MT2 (`kDrawableTypes`). The 51 shader entries the trees and props
reference are **disjoint from MT0/MT2's 340** (checked on the dump: 0 shared
ids), so none of their materials was uploaded, `shader_texture[id]` stayed
`kNoTexture`, and the draw fell back to index 0 - which happens to be
`effects\lightplanes\glow_galogen`, a blue glow sprite. That is the turquoise.

Fix: `is_drawn_type()` covers the instanced types too, so the upload pass now
walks all four leaf types (MT0/MT2/MT7/MT11), and a load-time line
`trees: N instances, M without a diffuse texture` makes this visible without a
screenshot. The tree shaders have **no `lmap#` entries** (0 of 51), which is
correct for them: they are vertex-lit in the engine through `c_scale`/`c_bias`,
which the demo does not do yet, so they bind the neutral 128-grey page and show
their diffuse at roughly full brightness.

What is expected in the picture, not a bug:
- **Black under the trees**: the level's lightmaps are baked with the trees in
  them, so the shadow is in the data. The demo only samples it.
- **Soft/stretched lightmaps**: the lightmap pages are stored with a single mip
  (`lmap#N: 1024x1024 DXT5, 1 mips` in the log), so magnification near the
  camera is blocky. Generating lightmap mips is a later step; the diffuse chains
  are uploaded (DEMO.md 2b).
- **Distant geometry and small props vanishing**: the engine's SSA rule
  (`r__ssa_discard 3.5`) at the 0.6 x orbit, as measured in step 27.
- **Trees/props with no lighting variation**: no `c_scale`/`c_bias`, no wind
  (the flora shader is `flora\leaf_wave`, animated in the engine).

The 17:52 log in `<logs>/` is still the step-29 run (96.2 %
coverage, 16 fps); the post-fix run's log has not arrived, so the number below is
from the host: the material fix does not change any count, it only uploads 51
more material sets (266 -> ~290 textures, more RSX memory and a few seconds of
load).

Package: `ps3_demo.gnpdrm.pkg` 721,584 B, `USRDIR/EBOOT.BIN` 705,920 B.
Check next run: `trees: 4510 instances, 0 without a diffuse texture`, the texture
count and KiB in the `textures:` line (memory headroom), and the tree colours.

## 2026-10-25 - Milestone 6, step 31: foliage alpha test (the trees' opaque cards)

Step 30's run landed as predicted: `textures: 304 uploaded ... 102557 KiB`
(was 266 / 82,777), `trees: 4510 instances, 0 without a diffuse texture`, still
**59.9 fps** with a 2.15 ms draw loop, 28.0 % coverage, clean exit after 3,563
frames. The tree materials were then correct but every foliage card was a solid
rectangle, because the fragment program had no alpha test (`DEMO.md` 2 already
said so).

The engine decides alpha test from the shader/blender: `def_aref*` uses an alpha
reference, `flora*` is alpha-tested foliage, and the blended ones
(`def_trans*`, `wallmarkblend`, `lightplanes`, glass) need real blending. The demo
has no shader library yet, so the rule reads the level's shader name:

    material_alpha_test(name) = name starts with "flora\" or contains "aref"

That flags 2,084 `flora\leaf_wave` + 2,273 `flora\trunk_wave` instances (4,357 of
4,510) and 131 alpha-reference visuals in the merged set. The threshold is 0.5,
one fixed value for now.

Implementation:

- `demo.fcg` gained `uniform float4 alphaTest` and a `discard` on
  `base.a < alphaTest.x` when it is non-zero; the blob was rebuilt with
  `tools/ps3-shaders.sh` (fragment microcode blob 544 -> 720 bytes). This is the
  first shader change since the demo began that needed the Cg path, and it works
  (the script needs `CG_LIB` pointed at a libCg.so, see its header).
- The flag is per material, so the draws are sorted **by the flag first**; each
  pass then changes the constant at most once. The instanced (tree) pass got its
  own fragment-constant buffer (`kTreeConstant`), because it runs after the merged
  groups with a different tint, and the marker moved up one index.
- `alpha test: N of M draws, 4357 of 4510 tree instances` is logged, so a rule
  that matches nothing is visible without a screenshot. The expected values are
  **23 of 751 draws** (7 of the 340 MT0 merged groups, 16 MT2 visuals) and
  **4357 of 4510** tree instances.

Package: `ps3_demo.gnpdrm.pkg` 723,056 B, `USRDIR/EBOOT.BIN` 707,424 B.

Expected: leaf cards become leaf-shaped (branch/leaf silhouettes instead of
rectangles), and the fused/solid green quads disappear. The level's
alpha-reference surfaces (fences, ladders) also start showing their cut-outs. If
the count line is 0, the name rule missed; if the trees vanish entirely, the
threshold is above the textures' alpha.

Still not done: real alpha **blending** - glass, wallmarks and glow planes are
still drawn opaque, and the engine's own shader flags/thresholds are not parsed
(a string rule stands in for both).

## 2026-10-25 - Milestone 6, step 32: MT0 culled per visual, and a closer camera

Step 31's run confirmed the alpha test is live: `alpha test: 23 of 751 draws,
4357 of 4510 tree instances`, 59.9 fps. The picture barely changed, and that is
the honest reading of the data rather than a bug: at 0.60 x every tree the SSA
rule keeps is 1.5-5 px tall, and the DXT1 mips of a leaf card average the cut-out
away, so the leaves vanish first and then the trunk (which is exactly what the
user saw). The alpha test cannot matter until the trees are worth pixels.

So the camera became the lever, and the measured blocker was that MT0 (587 k
triangles of the frame) could not be discarded because its draws were merged
groups of hundreds of visuals. That is the restructure step 24 priced and
deferred. It pays now:

    factor  draws   frame    MT0    MT2   trees   MT0runs
      0.60    475  242175 181408  15517   45250       175
      0.50    860  523760 253983  20856  248921       187
      0.45   1036  682896 298789  23029  361078       206
      0.40   1250  888655 341089  24086  523480       196

At the *current* 0.60 x, MT0 culling alone takes the frame from 637 k to 242 k
triangles for +~0 draws (340 -> 175 runs). 0.45 x then costs the same triangle
budget as today (683 k) with 529 tree instances instead of 51.

Implementation:

- `Group::ranges` keeps every MT0 visual's `MergeRange` (sphere + index range) in
  `dst_index` order; `Draw::first_range/range_count` points at them (`0` = the MT2
  path, which is already one visual per draw).
- The draw loop tests each range with `ps3geom::visual_too_small()` and draws runs
  of consecutive survivors; a discarded range breaks the run, because its indices
  are between the neighbours'. `g_frame_draws` now counts what is issued.
- The camera is `kOrbitFactor = 0.45` (1,193 m from the centre). Measured at 15
  degrees: MT0 1,687 of 2,861 visuals kept, MT2 301, trees 529; 5,265 visuals
  discarded.

Package: `ps3_demo.gnpdrm.pkg` 723,888 B, `USRDIR/EBOOT.BIN` 708,256 B.

Expected in the log:

    frame N: ~60 fps, ~1000-1100 draws, ~680000 triangles, ... ~5200 too small ...

What to check: the fps at ~683 k triangles and ~1 k draws (the same budget ran at
59.9 in step 29, so it should hold); the trees being visibly bigger (529 instances
at 0.45 x against 51); and the alpha-tested leaf cards now resolving instead of
collapsing into mip soup. If the frame drops below 60, the next step is 0.50 x
(524 k) before anything else - one constant.

## 2026-10-26 - Milestone 6, step 33: the poplars - alpha measured, not guessed

Step 32's run holds: **59.9 fps**, 988-1,165 draws, 654-814 k triangles, 47.1 %
coverage, 5,108-5,273 visuals discarded (the host predicted 5,265 at that
angle). MT0 culling plus the 0.45 x camera works.

The remaining visual complaint is specific: "the trees around the main road look
solid (poplars)". The data says they cannot be missing the alpha test *by
shader*: every tree-like visual in the level is `flora\leaf_wave` or
`flora\trunk_wave` (the only tree textures under `def_objects_lod` are 11 + 11
bark instances), and both prefixes are in the rule. So the question is the
*texture*, and it is a data question - the answer is now measured instead of
reasoned about.

`ps3tex::alpha_coverage()` (ps3/tex/dds.cpp) counts the texels of a level whose
alpha is below 0.5:

- DXT1 only counts index 3 when the block is in the 3-colour + transparent mode
  (c0 <= c1); a 4-colour block is opaque even with index 3.
- DXT3's 4-bit alpha, DXT5's interpolated palette (both branches), A8R8G8B8's
  alpha byte and A1R5G5B5's bit.
- `tools/dds-selftest.cpp` builds synthetic blocks for each case, including the
  "short payload is rejected" path.

The demo measures it for the instanced materials' diffuse textures only (45 of
them; scanning all 304 would spend seconds of PPU time on a decision nothing else
uses), logs `alpha cut N%` in every texture line and
`N with an alpha cut-out` in the textures summary, and enables the test for an
instanced material when the name rule matches **or** the texture is >2 % cut-out.
That second arm is what would catch a card whose shader name the rule misses.

Package: `ps3_demo.gnpdrm.pkg` 725,488 B, `USRDIR/EBOOT.BIN` 709,872 B.

What the next log decides:

    texture NNN: DXT1 512x512 DXT1, ... alpha cut NN%, trees\trees_vetkagreen1.dds

- If the poplar textures (`trees_vetkagreen1`, `trees_bark_a_02`) show a large
  cut-out and the trees still look solid, the alpha test is *on* and the problem
  is mip collapse at that distance: the next step is a texture LOD bias or a
  lower threshold for cut-out materials.
- If they show `alpha cut 0%`, the poplar canopy texture is opaque data and the
  solid look is inherent to the asset - then the lever is lighting
  (`c_scale`/`c_bias`, which the demo still ignores), not alpha.

## 2026-10-28 - Milestone 6, step 34: the poplars measured - cut-out confirmed, mips next

The run with per-texture alpha measurement settles the question that started it:
the roadside poplars are **not** a missing alpha test.

    texture 266: DXT1 512x512 ..., alpha cut 49%, trees\trees_vetkagreen1.dds
    texture 260: DXT1 256x1024 ..., alpha cut  0%, trees\trees_bark_a_02.dds
    textures: 304 uploaded ..., 9 with an alpha cut-out
    alpha test: 23 of 751 draws, 4357 of 4510 tree instances
                (4357 by shader name, 0 more by texture cut-out)

`trees_vetkagreen1` (the tall canopy model, 99 instances, 27.6 m) is 49 %
transparent at level 0 - a genuine cut-out - and every one of the 4,357 flora
instances is already alpha-tested by shader name, so the texture arm adds
nothing. The bark is 0 %, as expected for solid geometry.

That leaves two explanations, and they are distinguishable in one run: either
the **mip chain loses DXT1's 1-bit alpha** (a coarse level recompressed as a
4-colour block is opaque, which is exactly "solid at distance"), or the poplar
canopy is simply a stack of dense cards and looks solid at 30-50 px.

This build measures the first one: for each cut-out texture the upload walks the
chain with `ps3tex::alpha_coverage()`, finds the last mip level that still has at
least a quarter of level 0's cut-out, and clamps the sampler's max LOD
(`rsxTextureControl`) to it. If the cut-out dies by mip 1, the clamp would be
level 0 - no filtering, full shimmer - so that case is only logged, not applied.

Package: `ps3_demo.gnpdrm.pkg` 725,808 B, `USRDIR/EBOOT.BIN` 710,176 B.

What the next log decides (one line per cut-out texture):

- `the alpha cut-out is gone by mip N, max lod M` with N >= 2: the clamp is on;
  the poplars should get their edges back, and their distance aliasing is the
  price.
- `already gone by mip 1`: the mips are the problem but a clamp would alias, so
  the next step is to **regenerate alpha-preserving mips** for the 9 cut-out
  textures at load (decode level 0, box-filter with alpha, re-encode DXT1 in the
  3-colour mode where any texel is transparent).
- no line at all: the mips keep the cut-out, the poplars are dense cards at this
  distance, and the visual lever is the per-instance lighting
  (`c_scale`/`c_bias`) the demo still ignores.

## 2026-10-28 - Milestone 6, step 35: the poplar mip clamp worked; the leaf colour is not a bug; a clean culling probe

Step 34's run is the first time the poplars resolved: the user sees individual
leaves and the trunk. The mechanism was exactly what the measurement predicted -
three textures lose DXT1's 1-bit alpha in their own mip chain:

    trees_vetkagreen1: the alpha cut-out is gone by mip 8, max lod 7
    trees_elka:        gone by mip 9, max lod 8
    trees_elka_sux:    gone by mip 9, max lod 8

The other six cut-out textures keep it all the way, so no clamp. The frame held
at 59.9 fps (988-1,343 draws, 653-994 k triangles, 3.3 ms draw loop), so the
max-LOD clamp costs nothing measurable and fixes the solid canopy.

**Leaf colour vs the ground is not a bug.** The trees are drawn with their raw
diffuse and the *neutral* lightmap (their shaders carry no `lmap#` entries), so
they show the texture unshaded; the ground is darkened by its baked sun/hemi
pages. The engine also colours each tree instance from `OGF_TREEDEF2`'s
`c_scale`/`c_bias` (the two `_5color` blocks the parser currently skips) and
applies fog. The tree shaders themselves are only shipped as compiled `.xr`
blobs - there is no source in `openxray/` - so reproducing their exact
`base * (c_scale * light + c_bias)` mix now would be invention, not porting.
Lighting and fog are the honest fixes and both are later steps.

### The culling question, asked properly

Backface culling is the last 2x lever and it has been blocked since step 16 on
"both cull modes remove the level". That probe was confounded in the way step 22
documents: it changed the draw stride (1/2/10) between phases *and* the cull
mode, while the camera kept orbiting, so its coverage numbers could not separate
the two. This build re-asks it with one variable:

- camera frozen at the angle of frame 240, `g_draw_stride = 1` for every phase;
- four phases of 120 frames: (1) cull off, front CCW - baseline; (2) cull back,
  front CCW; (3) cull back, front CW; (4) cull front, front CCW;
- coverage read on each phase's last frame, after the draw, before the flip;
- cull state reset to off afterwards, so the rest of the run is the normal demo.

Package: `ps3_demo.gnpdrm.pkg` 726,896 B, `USRDIR/EBOOT.BIN` 711,280 B.

What each outcome means:

- phase 2 or 3 keeps most of the baseline coverage: that (cull face, winding)
  pair is the correct one, backface culling can go in permanently for ~2x, and
  the trees/props need the same treatment.
- all culled phases ~0 %: culling is not usable with this geometry as drawn
  (mixed winding, or the RSX state does not do what the samples do), the question
  is closed with evidence, and the demo keeps double-sided drawing.
- phase 3 only: the winding is CW, and the one-line fix is `GCM_FRONTFACE_CW`.

## 2026-10-28 - Milestone 6, step 36: the X-Ray SDK 0.4 is available; the tree lighting is now known

Reference data is installed at `/usr/local/Xray_sdk_0.4/` (recorded in AGENTS.md
under "Reference data outside the repo"). It carries what the vendor tree does
not: the R1 shader **sources** (`gamedata/shaders/r1/*.vs|*.ps`, `shared/common.h`),
the shader definition database (`gamedata/shaders.xr`, binary), the level
compiler's material map (`gamedata/shaders_xrlc.xr`) and the environment presets
(`gamedata/config/weathers/*.ltx`). Only derived facts go into this repo.

### The flora lighting, exactly (`r1/tree_wave.vs` + `FTreeVisual::Render`)

The vertex program computes a per-vertex colour and the pixel pass multiplies the
diffuse by it; there is **no lightmap** and no second UV. The chain is:

    L_base   = v.nc.w                          // per-vertex, the normal's alpha
    L_unpack = c_scale * L_base + c_bias       // per instance, float4 each
    L_rgb    = L_unpack.xyz                    // precalculated RGB lighting
    L_hemi   = v_hemi_wrap(N, .75) * L_unpack.w
    L_sun    = v_sun_wrap(N, .25) * (L_base * c_sun.x + c_sun.y)
    L_final  = L_rgb + L_hemi + L_sun + L_ambient

with `N = normalize(m_xform * unpack_normal(v.nc))`, `unpack_normal(v) = 2v-1`,
and (from `shared/common.h` in this SDK version)

    v_hemi_wrap(n, w) = L_hemi_color                        // flat, the n.y mix is commented out
    v_sun_wrap(n, w)  = L_sun_color * (w + (1-w)*dot(n, -L_sun_dir_w))

The per-instance constants come from `FTreeVisual::Render` (R1 branch), with
`ps_r__Tree_SBC = 1.5` and the two `_5color` blocks *halved at load*
(`FTreeVisual::Load`: rgb/hemi/sun all * 0.5):

    s       = ps_r__Tree_SBC                                     // 1.5
    c_scale = (s*scale.rgb.xyz, s*scale.hemi)
    c_bias  = (s*bias.rgb.xyz + env.ambient.xyz, s*bias.hemi)     // R1 adds ambient!
    c_sun   = (s*scale.sun, s*bias.sun)                           // x=*, y=+

and the globals `L_ambient`, `L_hemi_color`, `L_sun_color`, `L_sun_dir_w` are the
current environment descriptor (`weathers/*.ltx`: `ambient`, `hemi_color`,
`sun_color`, `sun_dir`).

The vertex data it reads is already in `level.geom` and currently discarded by
the repack: the 32-byte vertex is position float3, **NORMAL D3DCOLOR (packed
normal xyz, alpha = L_base)**, TANGENT and BINORMAL D3DCOLOR (the diffuse UV
fraction bytes), **TEXCOORD SHORT4 (diffuse u,v then lightmap u,v)**. For trees
the shader uses only TEX0 from `misc.xy`; the lightmap pair is unused.

What this means for the demo (next step, not built yet):

1. `ps3geom`: keep `c_scale`/`c_bias` (rgba + sun) from OGF_TREEDEF2 - 4,510 x 40
   bytes - with the halving, and expose the normal + L_base of tree vertices.
   A dedicated tree vertex buffer is cheap because models are shared: 176 models,
   ~90 k vertices, ~3.6 MB at 40 bytes, against 106 MB if instances were baked.
2. A second vertex program for the tree pass implementing the formula above
   (per-instance mvp + c_scale/c_bias/c_sun + environment constants, FIFO
   uploaded per draw like the mvp), and the same fragment program (diffuse x
   COL0, alpha test already in place).
3. The environment values: `weather_default.ltx` in the SDK is the reference for
   l01_escape's day preset; the game's own level config names the weather set.
   Until that is read, one documented preset is enough for a demo.

That is what the leaf-colour question needed. Nothing above is guessed: it is the
SDK's formula and the engine's constant setup, and the plan fits the existing
tree path (one draw per instance, one index range per model).

Follow-up to step 36, the pixel half: the flora pair is `tree_wave.vs` with
`r1/vert.ps` (`tex2D(s_base) * COLOR0 * 2`, alpha = the diffuse alpha). So the
lighting is doubled in the pixel shader, which is why the load-time halving and
`ps_r__Tree_SBC = 1.5` appear in the constants; and the alpha that the PS passes
through is the same channel the demo's alpha test already discards on. That
completes the recipe: no lightmap, no second UV, vertex colour times the texture.

## 2026-10-28 - Milestone 6, step 37: the tree lighting data is parsed and validated

The shared half of the flora lighting (the recipe is step 36). `ps3geom` now
keeps the data the SDK's formula needs, and the dump proves it is all there:

- **`Visual::tree_scale[5]` / `tree_bias[5]`** - the two `_5color` blocks of
  OGF_TREEDEF2 (rgb, hemi, sun), raw as on disk. The engine's halving and
  `ps_r__Tree_SBC = 1.5` are applied by the consumer, not the parser. Measured
  over all 4,510 instances: c_scale rgb -0.001..0.088, hemi 0.009..1.056, sun
  -0.048..0.716; c_bias rgb 0.000..0.024, hemi 0.053..0.485, sun 0.000..0.282.
  After the engine's `*0.5*1.5`: c_scale rgb <= 0.066, hemi <= 0.79,
  c_sun.x <= 0.54.
- **`TreeVertex` + `repack_tree_vertices()`** - position, diffuse UV (the same
  fraction rule as the level repack), the packed normal decoded as `2*v-1`, and
  its alpha as `L_base`; 36 bytes, range form so only the models are converted.
  Validated on every distinct model: **279,266 vertices in 176 models**,
  |normal| 0.987..1.013 (an 8-bit packed normal), and **L_base 0.047..0.976 with
  236 distinct values** - so the alpha really is the live per-vertex hemisphere
  channel the shader reads, not a constant.

`geom-selftest` covers the `_5color` parse, the tree repack (normal decode,
`L_base`, UV fractions, the range form, and the missing-normal rejection);
`level-verify` is 28 checks, 0 failures.

Memory for the next step: the dedicated tree vertex buffer is 279,266 x 36 B =
**10.05 MB** of RSX, against ~42 MB if the shared 1.17 M vertices carried the
normal too. The tree indices only need re-rebasing: they are already
`v_base`-relative, so `index + new_model_base` puts them in the tree buffer.

Left for step 38 (demo): a tree vertex program with the step-36 formula and the
per-instance `c_scale`/`c_bias`/`c_sun` plus the environment constants (from the
weather preset), a fragment program that multiplies the diffuse by the vertex
colour (`vert.ps` semantics, x2, alpha kept for the test), the tree vertex
buffer above, and the index re-rebase.

## 2026-10-28 - Milestone 6, step 38: backface culling works, and buys nothing (the 2x was an illusion)

The step-35 probe ran with the camera frozen and the stride fixed; only the cull
state changed. Coverage per 120 frames, same shot:

    phase 1  cull off,  front CCW   408128 px  44.3 %   draw 3.34 ms
    phase 2  cull back, front CCW   408127 px  44.3 %   draw 3.34 ms
    phase 3  cull back, front CW     17545 px   1.9 %   draw 3.34 ms
    phase 4  cull front,front CCW    17545 px   1.9 %   draw 3.34 ms

Three conclusions, all clean:

1. **The winding is CCW-front and consistent.** Culling back faces with
   `GCM_FRONTFACE_CCW` removes exactly **one pixel** in the whole frame, i.e. the
   visible geometry is (almost) entirely front-facing. That is the level being a
   heightmap seen from above plus two-sided tree cards; the closed props' back
   faces are below the noise floor at this camera.
2. **The step-17 "both cull modes remove the level" is explained.** Its phases
   were only ever the *wrong* pair - cull back with CW and cull front with CCW -
   both of which cull everything. The right pair (back + CCW) was never tried;
   the step-22 lesson about varying two things per phase cost that step its
   answer, not the hardware.
3. **There is no 2x to win.** Draw time is 3.34 ms in every phase and the
   coverage is identical, so backface culling is free but worthless for this
   level and camera. The old estimate "culling is 2x" assumed half the drawn
   triangles were back-facing; at 47 % screen coverage they are not.

So culling is *correct* with `GCM_CULL_BACK` + `GCM_FRONTFACE_CCW` and can be
enabled without changing the picture; it is left off because it saves nothing and
two-sided cards are then at the mercy of the winding. The performance levers that
remain are not culling: the frame is 59.9 fps at 653-994 k triangles, and the
visual levers are the tree lighting (step 37 data, step 39 plan) and fog.

Package unchanged by this run's analysis: `ps3_demo.gnpdrm.pkg` 729,328 B
(the step-37 build; the culling probe build was 726,896 B).

## 2026-10-28 - Milestone 6, step 39: the trees use the engine's per-vertex lighting

The demo half of the flora lighting (recipe: step 36; data: step 37). The level
pass is untouched; the tree pass switches to its own programs and back.

### What the demo does now

- **Dedicated tree vertex buffer.** The 176 models (79 MT7 + 97 MT11) are
  repacked once from the shared 32-byte level payload into the 36-byte
  `ps3geom::TreeVertex` layout (position, diffuse UV, decoded normal, L_base):
  **279,266 vertices, 10.05 MB / 9.59 MiB RSX**, plus a 10.05 MB cached staging
  copy that is freed after the one upload. The shared 28-byte buffers still carry the tree
  ranges too (they are part of level.geom), so this is an addition, not a
  replacement.
- **`tree.vcg`** implements the step-36 formula with per-draw `mvp` + `model`
  (the lighting normal is world space but the vertices are model space) and
  `c_scale`/`c_bias`/`c_sun`, plus per-frame `L_ambient`, `L_hemi_color`,
  `L_sun_color`, `L_sun_dir_w`.
- **`tree.fcg`** is `vert.ps`: `tex2D(s_base) * COLOR0 * 2`, alpha passed
  through to the existing cut-out test. It has its own fragment-constant buffer
  (alphaTest only), and the old demo-pass tree buffer is gone.
- **Per-instance constants on the PPU** (`tree_lighting_constants`): both
  `_5color` blocks are halved (FTreeVisual.cpp:56-66), multiplied by
  `ps_r__Tree_SBC = 1.5`, and only the R1 bias gets `env.ambient` added
  (FTreeVisual.cpp:158-163). `c_sun = (scale.sun, bias.sun)`.
- **Environment**: `[default_weather_09]` (09:00) of the SDK's
  `weathers/weather_default.ltx` - ambient 0.0775/0.07/0.0725, hemi
  0.775/0.7/0.725, sun 0.50/0.47/0.415, sun_dir (-24, 291). l01_escape names the
  `default` weather set; the demo has no clock, so one documented preset is the
  honest stand-in. The direction is built with the engine's
  `setHP(altitude, heading)` (Environment_misc.cpp:341, vector.cpp:415), giving
  `sun_dir = (0.8529, -0.4067, 0.3274)` and `-L_sun_dir_w` the light direction.
- `tools/ps3-shaders.sh` now compiles `tree.{vcg,fcg}` too; all four programs
  are emitted into the committed `demo_shaders.c` (2,560 bytes of microcode).

### The u16 correction (host, measured)

Step 37's handoff said "tree indices only need re-rebasing by + new_model_base".
That cannot be done with u16 in one 279k-vertex buffer: packing the 176 models in
first-seen order puts **162 of them past 65,535 (max model base 276,970)**,
measured on the real level. The source indices are already `v_base`-relative
(0..v_count-1 of their model), so they stay that way; the model base is applied
to the vertex attribute offset, exactly like the old `v_base`. Largest model is
11,255 vertices, so u16 still addresses it. This keeps the tree index buffer at
1,067 KiB (546,540 u16; MT11 draws only its coarsest window), not 2,134 KiB with
u32.

### Before/after, host only

A temporary host probe (`/tmp/tree-light-probe`, not committed) applies the same
formula to every tree instance/vertex of l01_escape with the weather_09 values:

    raw diffuse factor      1.000 1.000 1.000
    lit factor mean         0.862 0.780 0.801   (R G B)
    luminance min/mean/max  0.356 0.814 2.210
    luminance p05/p50/p95   0.517 0.774 1.257
    darker / brighter       82.6 % / 17.4 %
    negative components     0

So the tree layer should get its own baked-lighting colour and be a little
darker than the raw texture, not the flat unshaded leaves of step 35. This is the
one variable the console run adds a picture for.

### Build

Clean: `ps3_demo` builds and packages. `ps3_demo.gnpdrm.pkg` **731,632 B**,
`USRDIR/EBOOT.BIN` **716,016 B** (step 37: 729,328 B). The compiled program
tables were checked on the host: the tree VP carries all four inputs and all
nine uniforms the demo queries; the tree FP carries `diffuseMap` and
`alphaTest`. A missing name would have made `init_shaders()` exit before frame 0.

What the next console log should show, in order:

- `shaders: tree vp microcode ... attribs position ... texcoord ... normal ...
  hemi ...; unit diffuse ...`, then `shaders: tree environment ambient ...`
  with the numbers above (not zero, not NaN).
- `trees: 4510 instances, 176 models, 546540 indices, 1067 KiB; 279266
  vertices, 9817 KiB`, then `trees: vertex buffer 9817 KiB at RSX offset ...`.
- `trees: 4510 draws checked, 0 outside their buffers`.
- the usual 5-second frame lines at 59.9 fps; tree draws/triangles unchanged
  (the lighting is a constant/ALU change, not a geometry change). A small fps
  or draw-time change is the only expected cost.
- the screenshot: leaves/trunks should now carry the scene's warm/green light
  instead of raw texture, still alpha-tested, still crisp at distance (the step
  35 mip clamp is untouched).

If the tree pass fails to link or a constant is wrong, the tree program will
either not draw or paint garbage only on MT7/MT11 while the level stays correct;
that separation is the point of switching programs for the tree pass only.

## 2026-10-28 - Milestone 6, step 40: the tree lighting is confirmed on hardware; 59.9 fps

The step-39 package ran on the SuperSlim. The tree lighting is correct: the user
confirms foliage and trunks now carry the scene's light instead of raw diffuse.
The log matches the host numbers line for line:

    shaders: tree vp microcode 400 bytes, fp 208 bytes; attribs position 0 texcoord 8 normal 2 hemi 9; unit diffuse 0
    shaders: tree environment ambient (0.0775 0.0700 0.0725), hemi (0.7750 0.7000 0.7250), sun (0.500 0.470 0.415), sun_dir (0.8529 -0.4067 0.3274)
    trees: 4510 instances, 176 models, 546540 indices, 1067 KiB; 279266 vertices, 9817 KiB
    trees: vertex buffer 9817 KiB at RSX offset 182247424, 176 models
    trees: 4510 instances, 0 without a diffuse texture
    alpha test: 23 of 751 draws, 4357 of 4510 tree instances (4357 by shader name, 0 more by texture cut-out)
    trees: 4510 draws checked, 0 outside their buffers

Performance is unchanged: frame 30 coverage **47.2 %** (434,881 of 921,600
pixels), frame 300 **59.9 fps**, 1,166 draws, 785,087 triangles, 302 MT2 at the
coarsest LOD, 381 texture binds, draw loop **3.92 ms of 16.7 ms**. The run
finished after 2,976 frames and exited 0. The culling probe still reports the
same phase coverage as step 38 (44.0 / 44.0 / 1.9 / 1.9 %), as it should - it is
now drawing lit trees, but the cull answer does not change.

One correction to step 39: the demo's tree index buffer is **546,540 indices
(1,067 KiB)**, not the 5,645,397 full-i_count total; MT11 only copies its
coarsest window. The u16 argument is unaffected (it is about the 279,266-vertex
tree buffer, not the index count), and the corrected size is also what step 29
had measured. The step-39 entry above is fixed.

Package: `ps3_demo.gnpdrm.pkg` 731,632 B, `USRDIR/EBOOT.BIN` 716,016 B.

### Next, in measured order

1. **Fog** - the level and the trees still share no atmosphere at distance.
   The engine's own numbers are known (Blender_Recorder_StandartBinding.cpp:
   fog_plane/fog_params from `CurrentEnv.fog_near/fog_far`, fog_color from the
   weather preset). The demo's orbit is ~1.09 km from the centre while the
   weather preset's `fog_distance` is 350 m, so the real preset would fog the
   whole level; the distance range needs a measured demo decision, not a guess.
2. Real alpha blending for def_trans*/glass/wallmarks/lightplanes.
3. MT11 multi-window LOD (the tree LOD is frozen to the coarsest window at load).
4. Flora wind (wave/wind from the SDK's tree_wave.vs).

## 2026-10-28 - Milestone 6, step 41: weather fog over the level and the trees

The first of the remaining visual items: both the level and the trees now use
the R1 weather fog, so they share an atmosphere at distance instead of staying
equally sharp to the horizon.

### Recipe

The engine's R1 fog is the DX9 fixed-function stage fed by the vertex shader's
`o.fog = calc_fogging(w_pos) = dot(w_pos, fog_plane)`
(`r1/common.h`, `lmap.vs`, `tree_wave.vs`). The demo does the same explicitly:

- both vertex programs compute the per-vertex factor from the world position and
  a per-frame `fog_plane` (the tree program gets world position from `model`);
- both fragment programs `lerp(fog_color.rgb, colour, saturate(fog))` after the
  alpha test;
- the marker's flat clip-space triangle skips fog via `flatColour.a = 1`,
  because its per-vertex factor is meaningless.

`fog_plane` is built on the PPU per frame from the camera forward and the
engine's near/far relation:

    factor = (far - dot(p - eye, forward)) / (far - near)
           = dot(float4(p, 1), fog_plane)

This is the same linear view-depth fog D3D's vertex fog stage produces. The
engine derives its plane from `mFullTransform`; the demo's direct view-depth
form differs only by the projection's near offset (~2.5 m at N = 5).

Colour and density are the same `[default_weather_09]` used by the tree
lighting: `fog_color = 0.478, 0.506, 0.545`, `fog_density = 0.9`,
`fog_distance = 350`. R1 multiplies the colour by
`ps_r1_fog_luminance = 1.1` in the DX9 fog stage
(`dxEnvironmentRender.cpp:213-218`), so the screen colour is
**(0.526, 0.557, 0.600)**. The shader uniform binder leaves it unscaled, but no
R1 pixel shader reads it - the fog is the fixed-function stage - so the demo
uses the screen value.

### The one deliberate number: distance

The weather's `fog_distance = 350 m` is the game's playable view distance. The
demo orbit is 1.19 km from the centre and the level is 2.42 km across, so the
faithful range would fog essentially everything. Host probe over all 7,782
drawable visuals and tree instances, triangle-weighted over 32 orbit angles:

    fog distance              mean fog factor   fully fogged   clear
    weather 350 m                  0.1 %            99.7 %       0.0 %
    1 x extent (2.42 km)          54.8 %             0.0 %       0.3 %
    2 x extent (4.83 km)          82.1 %             0.0 %       1.7 %
    fixed 800..4000 m             87.4 %             0.0 %      17.7 %

`2 x extent` is used: near half clear, far edge ~47 % fog, nothing fully fogged.
It is a documented demo scale of the same colour and density, not a new
atmosphere. The engine's near/far relation is kept exactly
(`Environment_misc.cpp:509-510`):

    fog_near = (1 - 0.9) * 0.85 * 4834.8 = 411.0 m
    fog_far  = 0.99 * 4834.8           = 4786.5 m

The clear colour is deliberately **not** changed in this step, so fog is the
only variable. The demo has no sky; if the far edge reads as a bright band
against the dark clear colour, the next decision is the sky/clear colour, not
the fog math.

### Build

Clean: `ps3_demo` builds and packages. `ps3_demo.gnpdrm.pkg` **732,528 B**,
`USRDIR/EBOOT.BIN` **716,912 B**. The compiled tables were checked on the host:
the level VP has `fog_plane`, the level FP `fog_color`; the tree VP has
`fog_plane` (index 15), the tree FP `fog_color`; the fragment programs receive
fog in TEXCOORD2 (the level FP's texcoord mask is 0x7, the tree's 0x5).

What the next console log should show:

- `fog: weather_09 colour (0.478 0.506 0.545) x1.1 = (0.526 0.557 0.600),
  density 0.9, demo distance 4835 m (2 x extent) -> near 411.0 m, far 4786.5 m`
- `shaders: fog uniforms ready (level plane 1 colour 1, tree plane 1 colour 1)`
- the usual frame lines: the geometry and draw count are unchanged, so the fps
  should stay at 59.9 and the draw loop around 3.9 ms. Fog adds one dot per
  vertex and one lerp per pixel, which is inside the noise.
- the screenshot: near half clear, far half fading to the weather's blue-grey;
  the trees now sit in the same atmosphere as the ground instead of staying
  equally sharp at the horizon.

If the far edge is too hazy or too bright, the single knob is
`kFogDistanceScale` (1.0 = heavier, 2.0 = this build, 3.0 = subtler); if the
background band is the problem, the clear colour / sky is the next step.

### Next, in measured order

1. Real alpha blending for def_trans*/glass/wallmarks/lightplanes.
2. MT11 multi-window LOD (the tree LOD is frozen to the coarsest window at load).
3. Flora wind (wave/wind from the SDK's `tree_wave.vs`).

## 2026-10-28 - Milestone 6, step 42: fog colour fix, marker unfogged, culling probe retired

The fog package ran. The tree lighting is still correct and the frame still
holds, but the picture is wrong in one clear way: the terrain and the magenta
marker read as a **bright cyan**, while the trees do not. The user's description
is exact: "everything including terrain and purple triangle, but not trees, is a
really noticeable cyan, doesn't look grey at all".

### Why

The weather's `fog_color` (0.478/0.506/0.545) is a **sky/horizon** colour. R1
uses it with the skybox and its 1.1 luminance; the demo has no skybox, only the
dark clear colour 0x101820. Blending level geometry toward that sky-blue against
a dark background reads as a cyan band, and it is most obvious on the flat
terrain. The trees keep their green/light-lit base and read as trees, not fog.

The marker's fog skip was an `if (flatColour.a < 0.5f)`; the RSX build did not
reliably keep the magenta triangle out of the fog, so it went cyan too.

Host check before rebuilding: `cgcomp -d` dumps of the old and new level
fragment program show the **same TEX0/TEX1 instructions** - the diffuse fetch
`TEX R0, fragment.texcoord[0]` and the two `fragment.texcoord[1]` lightmap
fetches are unchanged. Only the fog tail (TEX2, the two lerps) was added, so the
level's texture/lightmap sampling is not the cause; the colour of the fog is.

### Fix

- The fog colour is now the weather colour **mixed 50/50 with the demo's clear
  colour** (the only sky the demo has), then R1's 1.1:

      weather (0.478, 0.506, 0.545) + clear (0.063, 0.094, 0.125)
        -> 50/50 (0.270, 0.300, 0.335)
        -> luminance 0.295 * 1.1 = (0.325, 0.325, 0.325)

  A neutral dark grey that fades into the background instead of glowing. The
  density and the 2 x extent distance are unchanged; only the colour is a demo
  blend, and the log prints the weather value, the clear value and the result.
- The marker's skip is branchless:
  `colour = lerp(lerp(fog_color, colour, saturate(fog)), colour, flatColour.a)`.
  With `flatColour.a = 1` the magenta triangle is exactly `colour`; no branch
  for the RSX compiler to fold away.
- **The culling probe is retired.** Step 38 already answered it: CCW-front,
  `GCM_CULL_BACK` removes one pixel, draw time identical in all phases. The
  probe was still burning 8 s per run and its 30/48/53 fps lines were the
  probe, not the demo. `kCullProbeStart = 0`; the code stays behind that
  constant for a future culling question, but it no longer runs by default.

### Build

Clean. `ps3_demo.gnpdrm.pkg` **731,696 B**, `USRDIR/EBOOT.BIN` **716,080 B**.

What the next log should show:

- `fog: weather_09 colour (0.478 0.506 0.545) x1.1, 50% with clear (0.063 0.094
  0.125) -> demo (0.325 0.325 0.325); density 0.9, demo distance 4835 m
  (2 x extent) -> near 411.0 m, far 4786.5 m`
- **no `cull phase` lines** - the run stays on the normal orbit for the whole
  60 s.
- frame 300 still 59.9 fps, ~1,166 draws, ~785 k triangles, draw loop ~3.9 ms.
- the screenshot: terrain should be a dark grey-blue haze at distance, not a
  cyan band; the magenta marker must be magenta again; the trees should share
  the same haze at distance.

If the terrain still reads cyan after this, the remaining suspect is not the fog
colour but the level's texture/lightmap sampling changing when TEXCOORD2 was
added; the next probe would compare the level pass with and without the fog
interpolant at a frozen camera, one variable only.

### Next, in measured order

1. Real alpha blending for def_trans*/glass/wallmarks/lightplanes.
2. MT11 multi-window LOD (the tree LOD is frozen to the coarsest window at load).
3. Flora wind (wave/wind from the SDK's `tree_wave.vs`).

## 2026-10-28 - Milestone 6, step 43: fog is neutral grey and the culling probe is gone

The step-42 package ran. The user's verdict: "The fog is grey now, as it should
(little bit less noticeable, but that's a good middle-ground. Great)". The log
confirms all three changes:

    fog: weather_09 colour (0.478 0.506 0.545) x1.1, 50% with clear (0.063 0.094 0.125)
         -> demo (0.325 0.325 0.325); density 0.9, demo distance 4835 m (2 x extent)
         -> near 411.0 m, far 4786.5 m

- **No `cull phase` lines** anywhere in the run - the probe is gone and the
  camera stays on the normal orbit for the full 60 s.
- Frame 30 first drawn pixel `0xff444035` (brown, not the cyan `0xff00524a` of
  step 41); coverage 47.2 %.
- Frame 300 lines are 59.9 fps, 1,132-1,168 draws, 785-815 k triangles, 3.89-3.91
  ms draw loop, 381-382 texture binds.
- 2,958 frames, clean exit 0.

Package unchanged by the confirmation: `ps3_demo.gnpdrm.pkg` 731,696 B,
`USRDIR/EBOOT.BIN` 716,080 B.

The fog is kept at the middle-ground 2 x extent and the neutral-grey colour.
No further fog change is needed for now; the next open item is real alpha
blending.

## 2026-10-28 - Milestone 6, step 44: real alpha blending for the level's transparent materials

The second remaining visual item. The level's blended materials are no longer
drawn opaque; they get the R1 blend states, the level fragment program outputs
the diffuse alpha, and the blended items are drawn after the opaque pass and the
trees, sorted back to front.

### What the data says (host, `tools/`-style probe on l01_escape)

The level has 392 shader-entry names; the blended ones are a small, specific set:

    def_shaders\def_trans_v/prop\prop_bed1          13 vis   16,332 tris
    def_shaders\def_trans_v/prop\prop_bed1a         10        3,168
    def_shaders\def_trans/prop\prop_barbwire3      109        2,720
    effects\wallmarkblend/wm\...                   11        1,023
    def_shaders\def_trans_v/prop\prop_mask_setka     2          376
    def_shaders\def_trans/... (fences, flags, glass) 6          254
    effects\lightplanes/glow\glow_galogen             5          384

Host probe total (MT2 at its coarsest window): **163 alpha items / 24,137
triangles**, **5 add items / 384 triangles**. The console log counts the whole
ranges and reports **30,776 / 857** (step 45); no multiply, no `wallmarkset`.
The level's glass is `def_trans/glas\glas_dirt`, so it follows the def_trans
rule.

### The modes (from the SDK, not guessed)

- `def_shaders\def_trans` / `def_trans_v`: the compiled `shaders.xr` record
  carries "Alpha-Blend" ("Alpha-blend" for def_trans_v), i.e. SRC_ALPHA /
  INV_SRC_ALPHA, depth write off.
- `effects\wallmarkblend`: `r1/effects_wallmarkblend.s` -
  `blend(srcalpha, invsrcalpha)`, `zb(true,false)`.
- `effects\lightplanes`: `r1/effects_lightplanes.s` -
  `blend(srcalpha, one)`, `zb(true,false)`, `fog(false)`.
- `effects\wallmarkmult`: ZERO / SRC_COLOR, not present in l01_escape.
- Everything else is opaque; `effects\wallmarkset` is opaque and also not
  present.

### Implementation

- `ps3/demo/shaders/demo.fcg` now outputs `float4(colour, base.a)`, matching
  R1's `lmap.ps` (`half4(final, t_base.a)`). Opaque draws ignore alpha because
  blend is off; the transparent pass uses it as the source alpha.
- `material_blend()` classifies the names; `Draw::blend` carries the result and
  the alpha test is disabled for blended materials.
- The opaque MT0/MT2 loop skips blended draws. After the opaque pass and the
  tree pass, the transparent pass builds one item per MT0 range or MT2 visual,
  applies the engine's SSA rule, sorts by camera distance (far to near), and
  draws with:
  - alpha: `SRC_ALPHA / INV_SRC_ALPHA`, depth write off;
  - add: `SRC_ALPHA / ONE`, depth write off;
  - depth test on, blend equation ADD.
  The level fragment program is reloaded with its group buffer and applies fog
  as usual.
- An MT0 merged draw is split into its per-visual ranges for this pass; MT2
  uses the same `apply_lod_window()` helper as the opaque loop, so the two
  cannot disagree.

### Build

Clean. `ps3_demo.gnpdrm.pkg` **735,856 B**, `USRDIR/EBOOT.BIN` **720,240 B**.

What the next console log should show:

- `blend: 163 alpha items (30776 tris), 5 add items (857 tris), 0 multiply
  items (0 tris)` (full detail; the host probe with MT2's coarsest window gave
  24137 / 384), then one `blend material: <name> -> alpha/add` line per
  classified shader entry.
- frame 300 still 59.9 fps at 4.04-4.11 ms draw loop. The transparent pass adds
  168 items, but the opaque pass drops the merged blended draws, so the net is
  +71 draws (1,166 -> 1,210-1,237) and +0.12-0.19 ms; still well inside 16.7 ms.
- the screenshot: beds/fences/barbwire/wallmarks should now be translucent
  (texture alpha), the glass should let the background through, and the
  halogen glow planes should add light instead of being opaque cards. Nothing
  should disappear.

Known deviations, deliberate for this step: the transparent sort is by distance
only (the engine also uses material priority and its `sorting` flag);
`lightplanes` has `fog(false)` in the SDK but the demo still fogs it; there is
no refraction/distortion; `wallmarkset`/`wallmarkmult` are not exercised by this
level.

### Next, in measured order

1. MT11 multi-window LOD (the tree LOD is frozen to the coarsest window at load).
2. Flora wind (wave/wind from the SDK's `tree_wave.vs`).

## 2026-10-28 - Milestone 6, step 45: alpha blending confirmed; the blend counts corrected

The step-44 package ran. The log is clean:

    blend: 163 alpha items (30776 tris), 5 add items (857 tris), 0 multiply items (0 tris)
    blend material: effects\lightplanes/glow\glow_galogen -> add
    blend material: def_shaders\def_trans_v/... -> alpha
    ... (23 classified entries in total)
    trees: 4510 draws checked, 0 outside their buffers
    frame 300: 59.9 fps, 1210-1237 draws, 785-815 k triangles, 398-403 texture binds,
               draw loop 4.04-4.11 ms of 16.7 ms
    demo finished after 2922 frames
    demo exiting with 0

No new errors or warnings. The only warning is the long-standing
`level.geom: vertex and index buffer counts differ`.

### The one correction: the triangles

The step-44 host probe used MT2's **coarsest window** and reported
163 alpha / 24,137 tris and 5 add / 384 tris. The load-time log counts the whole
ranges, so the console numbers are **30,776 / 857**. The item counts (163 and 5)
match exactly, so the classification is right; only the triangle totals in the
step-44 text were from the probe's LOD-selected geometry. Both STATUS and
DEMO.md now quote the log's full-detail numbers and the probe's coarsest-window
numbers separately.

The net draw cost is +71 (1,166 -> 1,210-1,237), not +168: the opaque pass no
longer submits the merged blended draws, while the transparent pass submits 168
per-range/per-visual items. The draw loop moved 3.92 -> 4.04-4.11 ms; the final
frame reports are 59.9 fps.

### The low fps lines are not a blend regression

The log still has 26-36 fps lines in some 5-second windows. They are the same
pattern as step 40: the draw loop is 4.07 ms and the flip is 15.3-17.3 ms, so
the frame misses a vsync at those angles. The culling probe is off, and the
alpha pass is only ~0.15 ms of the draw loop. This is a pre-existing
flip/fill/vsync effect, not the transparent pass; a performance step can look
at it separately. The last reports are 59.9 fps.

Package: `ps3_demo.gnpdrm.pkg` 735,856 B, `USRDIR/EBOOT.BIN` 720,240 B.

### Next, in measured order

1. MT11 multi-window LOD (the tree LOD is frozen to the coarsest window at load).
2. Flora wind (wave/wind from the SDK's `tree_wave.vs`).

## 2026-10-28 - Handoff after step 45 (next session)

State for a fresh session. **No history split and no new branch** - the earlier
"split" note was a misunderstanding; the work is committed normally on
`ps3-demo`.

- Branch `ps3-demo`: code at **ce00a0d** (`ps3-demo: tree lighting, neutral
  fog, real alpha blending (steps 39-45)`), followed by this docs-only handoff
  commit; working tree clean.
- `master` at 2e9431e, submodule `openxray` at e3876a6b on both branches.
- Package: `openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg` **735,856 B**,
  `USRDIR/EBOOT.BIN` **720,240 B**.
- Build: `PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev cmake --build
  build/ps3-openxray5 --target ps3_demo -j 8`; check
  `pkg -l .../ps3_demo.pkg | grep EBOOT`.

### What is done (steps 39-45)

- Step 39/40: trees use the R1 `tree_wave.vs` formula with the step-37
  `_5color` data, a dedicated 279,266-vertex / 36-byte tree buffer, and their
  own VP/FP. Confirmed on hardware.
- Step 41-43: R1 weather fog in both passes; neutral-grey demo colour
  (weather x1.1 mixed 50/50 with the clear colour, then luminance), `2 x extent`
  distance, `fog_near 411.0 / fog_far 4786.5`. Marker skips fog branchlessly.
  Culling probe retired (`kCullProbeStart = 0`).
- Step 44/45: real alpha blending for `def_trans*`, `wallmarkblend` and
  `lightplanes`; level FP outputs `base.a`; transparent items are collected after
  the trees, SSA-tested, sorted back-to-front, depth write off. 163 alpha + 5
  add items at full detail (30,776 / 857 tris); 168 pass items, +71 net draws.

Current measured frame: 59.9 fps at frame 300, 1,210-1,237 draws, 785-815 k
triangles, 47.2 % coverage, 398-403 texture binds, draw loop 4.04-4.11 ms of
16.7 ms. The 26-36 fps windows in some 5-second reports are the pre-existing
flip/vsync pattern (draw loop 4.07 ms, flip 15.3-17.3 ms), not the transparent
pass. No new errors; the only warning is the long-standing
`level.geom: vertex and index buffer counts differ`.

Do not re-open: the leaf colour is not an alpha bug (steps 30/34/36), the poplar
mip clamp works (step 34), and backface culling is correct but worthless
(step 38; culling stays off).

### Next, in measured order

**1. MT11 multi-window LOD - measure first, likely a no-op at this orbit.**

Current demo: MT11 uses the *coarsest* window uploaded at load (546,540 tree
indices / 1,067 KiB total). The data: 1,688 MT11 instances, 97 shared models,
7,782,129 tris at full i_count, 1,536,939 at window 0, 921,955 at the last.
At the 0.45 x orbit the eye is ~1.19 km from the centre and every kept MT11
instance is >= ~1.5 km away; the engine LOD pick is already the coarsest (the
same host table shows 411/411 MT2 at the coarsest at 1.5-2.9 km). **Do this
before writing code:** extend the host measurement to report, for MT11 at
several orbit angles, the window index `glod_from_distance()` +
`swi_window_for_lod()` selects and the triangle cost. If it is 100 % the last
window, the current picture and fps cannot change, and the step is deferred.

If implemented: upload every MT11 window per model (the full window list is
~46 MiB of index data, measured in step 29, against the current 1,067 KiB),
store the window list per `TreeModel`/`TreeDraw`, and pick per frame exactly as
the MT2 path does. Check the RSX budget first: textures ~100 MiB + level
geometry ~49 MiB + frame/depth 10.5 MiB + tree vertex 10 MiB is already ~170 MiB
of 256 MiB; +46 MiB is tight. It only pays off if the camera moves closer
(0.4 x or less), so a camera change would be a separate measured step.

**2. Flora wind - the recommended visual step if MT11 LOD is a no-op.**

`tree_wave.vs` (step 36) has the recipe:

    wave   = (tree_wave.x, .y, .z, time * tree_speed) / 2pi
    wind   = (sin(2pi*time/rotation), 0, cos(2pi*time/rotation), 0) * amplitude
    dp     = calc_cyclic(wave.w + dot(world_pos, wave.xyz))
    H      = world_pos.y - instance_base_y
    inten  = H * dp
    frac   = misc.z * consts.x                 // consts.x = 1/FTreeVisual_quant
    result = calc_xz_wave(wind.xz * inten, frac)
    world  = (world.x + result.x, world.y, world.z + result.y)

`weather_default_09` has no tree keys, so the engine defaults apply:
`m_fTreeAmplitude 0.005`, `m_fTreeSpeed 1.0`, `m_fTreeRotation 10.0`,
`m_fTreeWave (0.1, 0.01, 0.11)` (`Environment.h:186-189`;
`FTreeVisual_quant = 2048`). The wave is in world space; `instance_base_y` is the
tree model matrix's translation y. The displaced world position must feed both
the MVP and the fog factor, as in the SDK.

**Data gap to measure first:** `ps3geom::TreeVertex` does not carry `misc.z`, the
per-vertex rigidity/fraction. The tree TEXCOORD is a SHORT4; the third short is
the candidate. Decode it on the host over all 176 models, check its range and
whether it varies (0..2048 would make `frac = misc.z/2048` 0..1), and check
whether it matches the tangent/binormal alpha fraction used for UVs or is a
separate channel. Only then add it to `TreeVertex` (36 -> 40 bytes, +1.1 MB for
the tree buffer) and the selftest. If it is not the fraction, find the correct
source before writing the shader; do not guess.

The wind uniforms are per frame (`wave`, `wind`, `consts`), the displacement is a
few ALU per tree vertex, and the fog/mvp use the displaced position. Measure the
fraction channel and the displacement range on the host first (one probe, one
variable), then build the console package for the picture/fps.

**3. Optional: the 26-36 fps / flip windows.** The draw loop is 4.07 ms but
the flip is 15.3-17.3 ms and some angles miss a vsync. This predates the alpha
pass (step 40 had the same shape). If the visual items are finished, a separate
performance step can look at the flip path; it is not blocking.

## 2026-10-28 - Milestone 6, step 46: MT11 multi-window LOD measured a no-op; flora wind implemented

Host-only measurements first (`tools/level-verify.cpp`), then one demo change.
`level-verify` is now **31 checks, 0 failures**; `geom-selftest` passes.

### 1. MT11 multi-window LOD: deferred, it cannot affect this camera

New table: MT11 at the actual demo orbit (factor 0.45, 8 azimuths), with the
engine's SSA discard (`r__ssa_discard 3.5`) and the 2,000 m tree cap, per
instance `engine_lod(bs_radius, distance)` -> `swi_window_for_lod(item.window_count, lod)`:

    azimuth   kept   tri(pick) tri(coarse)    delta    at coarsest
       0.0    154      119357      119357       +0      154/154
      45.0    220      197904      197904       +0      220/220
      90.0    258      249584      249584       +0      258/258
     135.0    291      280798      280798       +0      291/291
     180.0    344      339547      339547       +0      344/344
     225.0    375      379428      379428       +0      375/375
     270.0    357      361056      361056       +0      357/357
     315.0    240      220354      220354       +0      240/240

Every kept MT11 instance picks the **last** window at every angle, and the
triangle cost is identical to the fixed coarsest. Multi-window upload (~46 MiB)
would be invisible and is **deferred**, per the handoff rule.

### 2. Flora wind: the data gap

Before changing the vertex layout, `level-verify` decoded TEXCOORD0 over all 176
tree models / 279,266 vertices:

- declaration: **176 x SHORT4 at offset 24, no TEXCOORD1, stride 32**;
- `.z` (**TEXCOORD0.z**): **5..3398**, 2,896 distinct values, 15,227 vertices
  above 2048 (94 models peak above), **0 constant / 176 varying** models;
- `.w`: **0..0** on every vertex, so it is unused;
- `.z` vs local height: **171 of 176 models have Pearson r > 0.5** (r -0.05..1.00,
  mean 0.91).

So the third short is the per-vertex rigidity/fraction, not the UV fraction byte
(that is still the tangent/binormal alpha). `FTreeVisual_quant` is 2048, and the
engine does not clamp `frac`; the data legitimately exceeds 1.0, so the shader
does not clamp either.

### 3. Implementation

- `ps3geom::TreeVertex` is **40 bytes** (was 36): position, UV, normal, `hemi`,
  `frac` (raw TEXCOORD0.z). `repack_tree_vertices` reads the third short of a
  SHORT4; a SHORT2 tree yields frac 0 (D3D's missing-z default, i.e. rigid).
  `kTreeWindQuant = 2048`.
- `tree.vcg` implements `calc_cyclic` + `calc_xz_wave` and displaces the world
  position before **both** `view_projection` and the fog dot product.
- Per frame: `wave` (.1,.01,.11,time)/2pi, `wind` ((sin,0,cos)*.005), `consts`
  (1/2048,1/2048,0,0); per draw: `model` + the flora `c_*`. The per-draw MVP is
  replaced by a per-frame `view_projection`.
- Demo tree vertex buffer: 279,266 x 40 B = **11.17 MB / 10.65 MiB** (+1.1 MB),
  main staging the same +1.1 MB.

`geom-selftest` now covers the raw frac copy, the SHORT2 rigid case and the
SHORT4-without-eight-bytes rejection.

### 4. Expected on hardware

Structural only: the tree pass should log the extra `frac` attribute, the same
draws/triangles as step 45, and 59.9 fps at frame 300. **The wind is sub-pixel at
this camera**: the host bound is 0.425 m over all 4,510 instances, but at the
eight measured azimuths the kept trees are 577-905 m away and the largest shift
projects to **0.334 px** at 720p/60-degree FOV (0 of 5,368 kept instances reach
1 px). A screenshot cannot show it; this step buys engine parity and removes an
MVP multiply per instance, not a visible effect.

Package: `ps3_demo.gnpdrm.pkg` **736,176 B**, `USRDIR/EBOOT.BIN` **720,560 B**
(+320 B). (`pkg -l` must be run on the unfinalised `ps3_demo.pkg`; the finalised
`.gnpdrm.pkg` reports "Unsupported Type".)

### Next, in measured order

1. If wind **is** wanted on screen, the camera is the variable, not the shader:
   measure the orbit factor at which kept trees move by >= 1-2 px before changing
   it. This is a separate step.
2. The remaining known visual deviations: per-visual MT11 LOD (deferred),
   transparent sort by distance only, `lightplanes` fogged although the SDK says
   `fog(false)`, no refraction.
3. The 26-36 fps flip/vsync windows are still the pre-existing pattern (draw loop
   ~4.1 ms, flip 15.3-17.3 ms), not this pass.

## 2026-10-28 - Milestone 6, step 47: the step-46 wind runs on hardware; the flip margin is the open question

The step-46 package ran. The log is clean: no new errors or warnings beyond the
long-standing `level.geom: vertex and index buffer counts differ`.

What the log proves:

- `shaders: tree vp microcode 704 bytes, fp 288 bytes; attribs position 0
  texcoord 8 normal 2 hemi 9 frac 10` - the new fraction attribute resolved and
  the tree pass is the wind path, not the old one.
- `trees: 4510 instances, 176 models, 546540 indices, 1067 KiB; 279266 vertices,
  10908 KiB` - 279,266 x 40 B = 10,908 KiB, exactly the designed tree buffer.
- `blend: 163 alpha items (30776 tris), 5 add items (857 tris)` and `4510 draws
  checked, 0 outside their buffers` are unchanged from step 45; coverage is
  47.1 % (step 45: 47.2 %), so the picture is the same frame.
- frame reports: **30.0-45.2 fps**, 1,060-1,411 draws, 653,961-994,966 triangles,
  304-314 MT2 at the coarsest, **draw loop 3.85-3.99 ms**, **flip 19.75-26.45 ms**
  (the 30.0 fps reports are 33.4 ms frame time).

The first report is the same scene as step 45's sample (1,237 draws / 783,863
triangles vs 1,237 / 785 k) but at 37.9 fps / 19.75 ms flip; step 45's quoted
sample was 59.9 fps / 15.3-17.3 ms. The CPU draw loop actually **improved**
(4.04-4.11 -> 3.85-3.99 ms), which is the per-draw MVP multiply that step 46
removed. The difference is therefore on the GPU/flip side.

The only new GPU work in step 46 is the tree wind path (the tree VP blob grew
1184 -> 1584 bytes; microcode is 704 bytes now) plus the fifth vertex attribute.
The host bound says the wind moves the farthest tip by **0.334 px** at this
orbit, so that GPU work currently buys no visible motion.

This is not yet attributed. The handoff says the 26-36 fps / flip windows are
the pre-existing pattern and should not be chased, but this run's average is
35.5 fps (2,131 frames / 60 s) against step 45's 48.7 (2,922 / 60 s), and every
report is 30-45 fps rather than mixed with 59.9. The next measurement, if the
wind stays, is a one-variable A/B on the same console: step-45 tree path (or a
wind-off vertex program with the same layout) against this one. Do not change
the flip path or the camera to compensate before that A/B.

Separately, `tree.vcg` now reads the instance base height as `model[1][3]`
instead of `mul(model, float4(0,0,0,1)).y`. cgcomp compiles both to identical
microcode (the regenerated `demo_shaders.c` is unchanged), so this is a source
clarification, not a behaviour or performance change.

Package for this log: `ps3_demo.gnpdrm.pkg` **736,176 B**,
`USRDIR/EBOOT.BIN` **720,560 B** (same as step 46).

### Next, in measured order

1. A/B the wind path cost on the same console (one variable: step-45 tree path
   vs the step-46 wind path). If it is the cause, the defensible demo choice is
   to defer the displacement (keep the parsed frac channel and the host
   measurement) until a camera close enough to show it exists - the wind is
   0.334 px at 0.45 x.
2. If wind is to be seen, measure the orbit factor that reaches 1-2 px before
   changing the camera; a camera change is its own step.
3. The remaining known visual deviations: per-visual MT11 LOD (deferred, 100 %
   coarsest at this orbit), transparent sort by distance only, `lightplanes`
   fogged although the SDK says `fog(false)`, no refraction, no sky.

## 2026-10-28 - Milestone 6, step 48: the wind A/B is decisive; displacement deferred

Two packages built from the same tree and data, run back to back on the same
console. The only difference was the tree path: step 45 (36-byte vertices, no
wind, per-draw MVP) against step 46 (40-byte vertices, wind VP, per-frame
view-projection).

| | step 45 | step 46 (wind) |
|---|---|---|
| frames / 60 s | **2,939 (49.0 avg)** | 2,129 (35.5 avg) |
| reports | 52.9, 59.9, 36.0, 30.0, 51.7, 59.9, 59.9, 36.6, 30.0, 50.9, 59.9 | 37.6, 30.0, 30.0, 30.0, 44.6, 44.4, 30.0, 30.0, 30.0, 44.0, 45.2 |
| best | **59.9 fps** | 45.2 fps |
| flip | **12.73-17.65 ms** | **19.88-26.48 ms** |
| draw loop | 3.98-4.10 ms | 3.88-4.02 ms |
| first report (1,237 draws / 783,863 tris) | 52.9 fps, flip 12.92 | 37.6 fps, flip 19.88 |

The scene, draw counts and triangle counts match report for report (1,237 /
783,863, 1,210 / 812,781, 1,411 / 994,966, ...). The CPU draw loop was *lower*
in step 46; the GPU/flip side was 7-9 ms worse and never reached 59.9. The only
new per-vertex work was the wind path (tree VP microcode 480 -> 704 bytes, a
fifth attribute, ~19 extra instructions), and it buys 0.334 px of motion at this
orbit. The attribution is not an inference any more: it is the one variable.

### Decision and implementation

The displacement is **deferred on ps3-demo**. The parsed fraction channel and
the host measurement stay (they are shared `ps3geom` work and correct); the demo
returns to the step-45 tree vertex program (`mvp` + `model`, four attributes)
with the **40-byte** buffer, so the fraction is still uploaded but unused. This
keeps the data for a future camera step and removes the GPU cost.

- `ps3/demo/shaders/tree.vcg` and `demo_shaders.c` are the step-45 versions
  (tree VP microcode back to 480 bytes).
- `ps3/demo/main.cpp` is the step-45 tree path, with the buffer/stride/log
  comments updated to 40 bytes / 11.17 MB / 10,908 KiB.
- `ps3/geom/vertex_repack.*`, `tools/geom-selftest.cpp` and
  `tools/level-verify.cpp` keep the fraction parsing, the selftests and the
  eight-azimuth measurement from step 46.

Package: `ps3_demo.gnpdrm.pkg` **735,920 B**, `USRDIR/EBOOT.BIN` **720,304 B**
(+64 B over step 45 for the 40-byte/frac support; the step-45 control was
735,856 / 720,240).

The deferred package ran. The wind cost is gone and the step-45 behaviour is
back:

- `tree vp microcode 480 bytes ... hemi 9;` - no `frac` attribute, the step-45
  program.
- `trees: ... 279266 vertices, 10908 KiB` - the 40-byte buffer is retained.
- 2,668 frames / 60 s (44.5 avg), reports 53.5, 46.8, 30.4, 27.4, 50.1,
  **59.9**, 47.6, 30.7, 30.0, 49.6, **59.9**; flip **12.65-19.86 ms**, draw loop
  4.03-4.14 ms.
- Against the step-45 control (2,939 / 49.0 avg, 59.9 x3, flip 12.73-17.65) the
  wind regression is removed, but the average is ~9 % lower and the 59.9 reports
  sit at 17.51/18.11 ms flip instead of 15.59-16.56. That residual is the
  40-byte stride (the control was 36) and/or run variance; it is ~1-2 ms at some
  angles, not the 7-9 ms wind cost. It is not chased here: the package still
  reaches 59.9 and the draw/triangle counts match. If exact step-45 timing is
  wanted later, the next lever is dropping the unused fraction (36-byte
  `TreeVertex`) - a separate measured step.

### Next, in measured order

1. If the wind is to be seen, the camera is the variable: measure the orbit
   factor at which kept trees move >= 1-2 px before changing it (at 0.45 x the
   peak is 0.334 px). That is its own step, and it may need the deferred MT11
   multi-window LOD because the trees become close.
2. Remaining known visual deviations: per-visual MT11 LOD (deferred, 100 %
   coarsest at this orbit), transparent sort by distance only, `lightplanes`
   fogged although the SDK says `fog(false)`, no refraction, no sky.
3. The 30-36 fps reports in step 45 (and the step-46 run) are the pre-existing
   flip/vsync pattern; the A/B above isolates the wind from it, so do not chase
   the flip path as part of the visual work.

## 2026-11-02 - Milestone 6, step 49: cubemap support in ps3tex, for the real R1 sky

Host work only, the first half of the sky step. The demo still clears to its dark
colour; no console run is expected to change until the sky pass lands.

### The data

`weather_default_09` (the demo's 09:00 preset) names
`sky_texture = sky\sky_19_cube`. Every `*_cube.dds` in the game's `textures\sky`
was censused: **512x512 DXT1, 6 faces, no mips, `caps = 0x1008`,
`caps2 = 0xFE00`, 786,560 bytes (128 header + 6 x 128 KiB)**. The two exceptions
are `sky_23_cube` (64x64, 12,416 B) and `sky_cube` (256x256, 196,736 B); all are
the same format. So the sky costs 768 KiB of RSX memory and needs no decode.

### What changed (shared ps3tex)

- `Header` now carries `caps`, `caps2`, `cubemap` and `face_count` (1 or 6), and
  `parse_header` validates `DDSCAPS2_CUBEMAP` (all six face bits required, square
  faces) and rejects volume textures, missing faces and face bits without the
  cube flag.
- `level0_bytes()` stays **per face** (the alpha-coverage check wants one
  surface); `mip_chain_bytes()` now covers **all faces**, so the 512x512 sky is
  `131,072` per face and `786,432` total.
- `ChainLayout` gained `face_count`, `face_size`, `dds_face_size`,
  `face_offset[6]` and `dds_face_offset[6]`; `repack_chain()` repeats the same
  per-face RSX layout six times. 2D textures are unchanged (`face_count = 1`,
  offsets zero).
- `tools/dds-selftest.cpp` builds a 512x512 DXT1 six-face header and checks the
  parsed faces, both byte counts, the face offsets, a six-face repack, and the
  rejection paths (missing face, face bits without the flag, volume, non-square).
  **111 checks, 0 failures.**

The real files were also parsed with the new code in a host one-off:
`sky_19_cube.dds` -> 512x512 DXT1, cube, 6 faces, level0 131,072, chain
786,432, layout total 786,432 (= file size - 128). `sky_23_cube` and `sky_cube`
follow the same rule at their sizes.

### Build and smoke run

Clean: `ps3_demo.gnpdrm.pkg` **736,432 B**, `USRDIR/EBOOT.BIN` **720,816 B**
(+512 B of parser/layout code over step 48). The 2D texture path is unchanged:
`face_count = 1`, so the level's textures and the demo's frame are the same.

The console smoke run confirms it: `textures: 304 uploaded for 396 shader
entries, 102557 KiB, 0 missing, 0 unmapped, 0 unreadable, 0 too big, 9 with an
alpha cut-out` is byte-for-byte the step-48 line (a 2D texture mistaken for a
cube would be six times larger and land in `too big` or `unreadable`), the tree
VP is still 480 bytes with no `frac`, the tree buffer is 10,908 KiB, and the
frame reports 59.9 fps at two angles in 2,681 frames / 60 s. Only the usual
`level.geom: vertex and index buffer counts differ` warning.

### Next

Second half of the sky step (demo): upload `sky_19_cube` as an RSX cubemap
(`ps3/tex/rsx_texture` has no cube flag yet; the GCM description is
`GCM_FALSE`), generate the sky geometry (a cube/box in the camera's far plane or
a full-screen ray shader), sample the cube with the R1 `sky2` rule (the SDK
sampler is `samplerCUBE`, sky_color 1,1,1 for this preset), and draw it before
the level. Memory budget 768 KiB; one extra draw and one cube sample per pixel.
Then the fog colour can stop being mixed toward the dark clear colour, which is
the step-42 workaround.

## 2026-11-02 - Handoff after step 49 (next session)

State for a fresh session. No new branch, no history split; keep working on
`ps3-demo`.

- Branch `ps3-demo`: **8ece476** (`ps3tex: cubemap header and layout support for
  the R1 sky (step 49)`); `master` at 2e9431e; submodule unchanged; working tree
  clean.
- `ps3_demo.gnpdrm.pkg` **736,432 B**, `USRDIR/EBOOT.BIN` **720,816 B**. The
  step-49 smoke run is clean and its frame is the step-48 one: `textures: 304
  uploaded ... 102557 KiB, 0 unreadable, 0 too big`, tree VP 480 bytes with no
  `frac`, 10,908 KiB tree buffer, 59.9 fps at two angles (2,681 frames / 60 s).
- Build: `PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev cmake --build
  build/ps3-openxray5 --target ps3_demo -j 8`; check
  `pkg -l .../ps3_demo.pkg | grep EBOOT` (the finalised `.gnpdrm.pkg` reports
  "Unsupported Type").
- Shaders: `CG_LIB=<dir with libCg.so> tools/ps3-shaders.sh`.

### Done in steps 46-49

- Step 46: MT11 multi-window LOD measured a **no-op** at the 0.45 x orbit
  (100 % last window, zero triangle delta) -> deferred. Flora wind implemented
  from `tree_wave.vs`; TEXCOORD0.z proven to be the rigidity channel (5..3398,
  176/176 models varying, height r 0.91; quant 2048).
- Steps 47/48: the wind A/B showed the wind VP costs the frame its vsync margin
  (step 45: 59.9 fps / 12.7-17.6 ms flip; step 46: 30-45 fps / 19.9-26.5 ms)
  for 0.334 px of motion. The displacement is **deferred**; `TreeVertex` keeps
  the 40-byte frac channel, the demo uses the step-45 tree VP and a 40-byte
  buffer (10,908 KiB). The residual vs the 36-byte control is ~1-2 ms at some
  angles and is not chased.
- Step 49: `ps3tex` parses DDS cubemaps (`caps2`, `face_count`, 6 faces), 
  `mip_chain_bytes()` covers all faces, and `ChainLayout`/`repack_chain()`
  handle the six faces. `dds-selftest` 111 checks, 0 failures.

### Next: the demo sky pass (second half of the sky step)

The data is ready: `weather_default_09` uses `sky\sky_19_cube`, a **512x512
DXT1 cubemap, 6 faces, no mips, 768 KiB**, faces `caps2=0xFE00`, face size
131,072 bytes (128-aligned). The SDK's R1 shader is `sky2.{vs,ps}`: a
`samplerCUBE` sampled by the world direction, `sky_color` (1,1,1 for this
preset), output `*2`; the engine lerps two cubes, the demo can start with one.

Concrete work for the next session:

1. **Load/upload the cube** in `ps3/demo/main.cpp`: resolve
   `sky\sky_19_cube` with `ps3geom::texture_path_for` (the alias is
   `$game_textures$`), parse with `ps3tex::parse_header`, require
   `cubemap && face_count == 6` and DXT1, use `ps3tex::chain_layout` (face
   fields now exist) and `repack_chain`, allocate 6 x 131,072 bytes RSX
   (768 KiB). Add `bool cubemap` to the demo `Texture`; in `bind_texture` set
   `description.cubemap = GCM_TRUE`, `dimension = GCM_TEXTURE_DIMS_2D`,
   `mipmap = 1`, `pitch = 1024`, width/height 512. The faces are sequential and
   128-aligned (GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET 128).
2. **Draw it before the level**, depth test/write off, no fog, one draw. A
   full-screen triangle whose vertex program reconstructs the world ray from
   the camera basis (forward/right/up and the 60-degree FOV) is enough; a sky
   cube is the other option. Sample the cube in a new `sky.fcg`; use
   `sky_color` (1,1,1) and the R1 `*2`, and check the cube face orientation -
   D3D/RSX face order is the one open hardware question, so the first run should
   establish whether +X/-X/+Y/-Y/+Z/-Z need a swap or a Y flip. The `sky_19_cube`
   horizon should meet the level's fog at the far plane; once it does, the
   step-42 fog/clear colour mix can be replaced by the weather's real
   `fog_color` (the reason for the mix was that the demo had no sky).
3. Verify on hardware: same 304/102557 KiB texture line plus one sky line,
   +768 KiB RSX, one extra draw, no fog on the sky, no errors, and the frame
   budget (one cube sample per sky pixel; the level covers ~47 % of the frame).
   Screenshot: the dark clear background should become the 09:00 sky, and the
   fogged horizon should blend into it instead of into `0x101820`.

### Settled, do not re-open

- Leaf colour is not an alpha bug (steps 30/34/36); poplar mip clamp works
  (step 34); backface culling is correct but buys nothing (step 38; culling
  stays off).
- MT11 multi-window LOD is 100 % coarsest at this orbit; deferred.
- Tree wind displacement is deferred after the step-48 A/B; do not re-enable it
  without a camera close enough to show >= 1 px of motion.
- The 30-36 fps / flip windows are the pre-existing pattern; the step-48 A/B
  separated the wind from them. Do not chase them as part of the visual work.

## 2026-11-02 - Milestone 6, step 50: the demo uploads and draws the R1 sky cube

The demo half of the sky step. Builds and packages cleanly; the console run and
the brightness correction it needed are recorded in step 50a below.

### Host verification, before code

- `gcm_sys.h:877-963`: `gcmTexture` has `dimension` (`GCM_TEXTURE_DIMS_2D` = 2),
  `cubemap`, `mipmap`, `pitch` ("size of a texture line in bytes") and `offset`.
  `gcm_sys.h:697` gives `GCM_TEXTURE_CUBEMAP_ALIGN_OFFSET = 128`.
- `sky_19_cube.dds` re-read on the host: **786,560 B** = 128-byte header +
  6 x 131,072 B; 512x512 DXT1, no mips, `caps = 0x1008`, `caps2 = 0xFE00`
  (cubemap bit 0x200 plus all six face bits 0x400..0x8000), `dwPitchOrLinearSize`
  131,072. Faces are at file offsets `128 + n*131072` in DDS order
  `+X, -X, +Y, -Y, +Z, -Z`.
- A DXT1 decode of the six faces also agrees with that order: `+Y` (face 2)
  is sky (mean 121,129,154) and `-Y` (face 3) is a flat horizon/ground page
  (123,128,140); the four sides vary as expected.
- Real `ps3tex` code on that file: `chain_layout` gives `pitch = 1024`
  (128 DXT1 blocks x 8 B), `level_count = 1`, `face_size = dds_face_size =
  131,072`, `total = 786,432`, face offsets `0, 131072, ..., 655360`; every
  offset is `% 128 == 0`. `repack_chain` is byte-identical here (there is no
  mip padding). `dds-selftest` is still **111 checks / 0 failures**.
- RPCS3's documented RSX linear layout agrees: layer (face) outer, mip inner,
  faces back-to-back; only swizzled textures need an explicit inter-face
  alignment. So the data and `ChainLayout` express the upload exactly.
- R1 rule, derived from `r1/sky2.{vs,ps}` and
  `dxEnvironmentRender.cpp`: `sky = I.factor * lerp(s0, s1, I.factor.w) * 2`,
  with `factor.rgb = sky_color` and `factor.w = env.weight`; the sky box UVs are
  world directions. One cube means `factor.w = 1`, so the demo rule is
  `sky = sky_color * texCUBE(cube, worldDir) * 2`; `default_weather_09` has
  `sky_color = 1,1,1`.
- Ray check on the host: `dir = forward + right*ndc.x*tan(30 deg)*aspect +
  up*ndc.y*tan(30 deg)` matches the inverse view-projection ray at five NDC
  points to <= 8.4e-16.

**One open question:** the GCM header does not document cube-face order. DDS is
the D3D9 order above; the RSX is NV4x silicon and is expected to match, but only
the first hardware frame can settle it. The upload is an identity copy (no
guessed permutation) so that run answers it cleanly.

### What changed

- `ps3/demo/main.cpp`:
  - `Texture` has `bool cubemap`; `bind_texture()` is now a table lookup over
    `bind_texture_data(const Texture&, ...)`, and the descriptor sets
    `description.cubemap = texture.cubemap ? GCM_TRUE : GCM_FALSE`.
  - `upload_sky()` resolves `sky\sky_19_cube` with
    `ps3geom::texture_path_for` (`$game_textures$`), parses the header, requires
    cube/6 faces/DXT1, uses `chain_layout` + `repack_chain`, allocates
    `layout.total` (786,432 B = 768 KiB) with `gpu_alloc`, and sets `pitch 1024`,
    `width = height = 512`, `mip_count = 1`, `offset` = face 0. A second 48-byte
    RSX block holds the three full-screen-triangle vertices.
  - The sky is **not** in `g_textures`: the level's `textures: 304 uploaded ...
    102557 KiB` line is unchanged, and the sky has its own line.
  - `sky.vcg` / `sky.fcg` are compiled into `demo_shaders.c`; `init_shaders()`
    resolves `clipPosition`, `sky_forward/right/up`, `skyMap` and `sky_color`.
  - `draw_sky()` draws one triangle before the level with depth test/write off,
    blend off, cull off and no fog; the level's vertex program and per-frame
    constants are re-loaded right after it.
  - `camera_basis()` builds forward/right/up; the main loop scales right/up by
    `tan(30 deg)` and the aspect ratio and passes them to `draw_frame()`.
  - Fog: the step-42 50/50 clear-colour mix and its grey reduction are gone.
    `kFogColour = default_weather_09 fog_color (0.478, 0.506, 0.545) x 1.1`
    (the R1 `ps_r1_fog_luminance`), as the engine does. The sky provides the
    horizon the mix was standing in for.
- `tools/ps3-shaders.sh`: compiles and emits `sky_vpo` / `sky_fpo`.
- `docs/ps3/DEMO.md` entry 22 records the remaining demo shortcuts.

### Build and host checks

Clean (`-Wall`; only the pre-existing `TRUE`/`FALSE` and `#pragma warning`
warnings). Package `ps3_demo.gnpdrm.pkg` **739,888 B**, `USRDIR/EBOOT.BIN`
**724,272 B** (+3,456 B over step 49). `pkg -l` shows the EBOOT in the unfinalised
package. The sky shader blobs are 240 B each; their headers say 4 vertex
instructions (64 B microcode) and 7 fragment instructions (112 B), and the
strings `clipPosition`, `sky_forward`, `sky_right`, `sky_up`, `skyMap` and
`sky_color` survive compilation.

### Hardware verification (superseded by step 50a)

The lines this first build was expected to produce:

    [ps3] shaders: sky vp microcode ... bytes, fp ... bytes; position attrib ... unit sky ...
    [ps3] sky: sky\sky_19_cube.dds 512x512 DXT1 cube, 6 faces x 131072 bytes = 786432 bytes (768 KiB), pitch 1024, RSX offset ..., face align 128, DDS order +X -X +Y -Y +Z -Z, sky_color (1.000 1.000 1.000) x2
    [ps3] fog: weather_09 colour (0.478 0.506 0.545) x1.1 -> (0.526 0.557 0.600); density 0.9, ...
    [ps3] textures: 304 uploaded ... 102557 KiB, 0 unreadable, 0 too big ...
    [ps3] frame ...: ... draws (+1), ... triangles (+1), ... texture binds (+1), ...

Picture: the dark `0x101820` background becomes the 09:00 sky cube; the fogged
level horizon should meet it (weather fog colour, not grey). One draw and one
cube sample per sky pixel: the level covers ~47 % of the frame, so report the
fps/flip delta. Do not treat the pre-existing 30-36 fps flip windows as a sky
regression without an A/B.

If the sky is mirrored/rotated, only the cube face map/flip changes; that is a
separate one-variable run. Do not change fog or the camera in the same pass.

## 2026-11-02 - Handoff after step 50 (sky code in, console run pending)

- `ps3-demo` has the step-50 sky code and docs; committed, hardware-verified
  in steps 50a/50b below, and the history was later rewritten for publication.
  (The old proposal line is kept only as history.)
- Package `ps3_demo.gnpdrm.pkg` **739,888 B**, `USRDIR/EBOOT.BIN` **724,272 B**.
  Host checks: `dds-selftest` 111/0; ray-vs-inverse-VP <= 8.4e-16.
- Next: run the package on hardware. Read the new `sky:` line and the picture.
  The one open question is DDS vs RSX cube-face order (+X,-X,+Y,-Y,+Z,-Z);
  identity upload is the current state. If the picture shows the cube mirrored,
  remap/flip only that, rebuild, rerun; fog/camera stay fixed.
- Then the remaining known visual deviations are as before: per-visual MT11 LOD
  (deferred), transparent sort by distance only, `lightplanes` fogged although
  the SDK says `fog(false)`, no refraction. Sky clouds/second cube/sun and the
  engine's tonemap are deliberately out of the demo.
- Master replay note (shared work): step 49's `ps3tex` cubemap header/layout and
  this step's `chain_layout`/`repack_chain` use are the real port's answer; the
  demo-only parts are the fixed `default_weather_09` sky, the full-screen ray
  shader, and the single-cube selection. Keep the single `ps3-demo` history for
  this session; replay the shared pieces on `master` when the renderer grows.

## 2026-11-02 - Milestone 6, step 50a: first sky hardware run; the factor was doubled

The step-50 package ran on the console (log copied to
`<logs>/ps3_demo.log`). The upload, draw and log lines are
correct, but the sky was clipped white/cyan. The cause is in the engine's
weather loader, not the cube or the upload.

### What the run showed

- `shaders: sky vp microcode 64 bytes, fp 112 bytes; position attrib 0, unit sky 0`
- `sky: sky\sky_19_cube.dds 512x512 DXT1 cube, 6 faces x 131072 bytes = 786432
  bytes (768 KiB), pitch 1024, RSX offset 75046912, face align 128, ... sky_color
  (1.000 1.000 1.000) x2`
- `textures: 304 uploaded ... 102557 KiB, 0 missing, 0 unmapped, 0 unreadable,
  0 too big, 9 with an alpha cut-out` - unchanged, as intended.
- `framebuffer 1: corner 0xffdcffff, 921600 of 921600 pixels differ from the
  clear colour (100.0 %)`; step 49 was `corner 0xff101820, 433284 ... (47.0 %)`.
  The corner is the sky and the level still covers the rest.
- 2,398 frames / 60 s vs step 49's 2,681 (-10.6 %). Best reports 59.7/59.1 vs
  59.9; draw loop unchanged at 4.01-4.14 ms vs 4.02-4.15; flip at the 59.x
  reports **19.44-20.16 ms** vs **17.65-18.16**. There are more 30 fps windows.
  The only new work is the sky fill (the level covers 47 %, so the cube samples
  the other 53 %), and the draw loop is unchanged. This is a two-run comparison,
  not a same-console A/B; the pre-existing flip windows are still present, but
  the ~2 ms at the 59.x reports is attributable to the sky fill.

### Root cause and fix

`weather_default.ltx` is ShoC-style (`environment.ltx:18-21` maps
`default -> sect_default_weather`). `CEnvDescriptor::load()` does
`sky_color.mul(0.5f)` when `old_style` is set (`Environment_misc.cpp:297-299`),
and `Environment_misc.cpp:581` doubles it again for `env_color`. The sky shader
therefore sees `0.5,0.5,0.5` for the file's `1,1,1`; with `sky2.ps`'s `*2` the
net result is exactly **one** cube texture. Step 50 passed `1,1,1` and kept the
`*2`, i.e. double brightness, which clipped nearly the whole sky to white.

Host confirmation: a DXT1 render of the same demo-like camera at x1 is a normal
blue sky with cloud contrast; at x2 it is almost uniformly white. The cube's
`-Y`/horizon face mean is `(123,128,140)`, while the real fog is
`(134,142,153)` - a good match at x1 and hopeless once x2 clips.

The face order is also confirmed now, independently of the picture: RPCS3's
`GLTexture.cpp:703` uploads RSX layer n directly to
`GL_TEXTURE_CUBE_MAP_POSITIVE_X + n`, with no face remap or flip. RSX order is
therefore the DDS/GL order `+X,-X,+Y,-Y,+Z,-Z`, so the identity upload is
correct.

The host model reproduces the console's corner exactly. The readback happened
at frame 30, 574 ms after frame 0 (angle 0.1435 rad); the top-left NDC (-1,+1)
ray samples `(218,255,255)` at x2, and the console readback was
`0xffdcffff` = `(220,255,255)`. A 2/255 match proves the ray reconstruction,
aspect, cube face order and filtering are all right on hardware. After the x1
fix the same corner should read about `0xff6d82aa` = `(109,130,170)`.

The fix keeps the R1 `*2` in `sky.fcg` and passes the engine's effective
`sky_color` (`kSkyColour = config 1,1,1 x 0.5`). The sky log line now prints both
the effective and the config value, e.g. `sky_color (0.500 0.500 0.500) x2
(config 1.000 1.000 1.000, old-style x0.5)`. Package after the fix:
`ps3_demo.gnpdrm.pkg` **740,016 B**, `USRDIR/EBOOT.BIN` **724,400 B**. The shader
microcode is unchanged (64 B / 112 B), so the fps/flip cost is unchanged; only
the uniform value and the log format changed.

### The "stretched" impression

The ray math and the face order are not the cause: `forward +
right*ndc.x*tan(30 deg)*aspect + up*ndc.y*tan(30 deg)` matches the inverse
view-projection at five NDC points to <= 8.4e-16, a host render of the
demo-like camera at x1 has natural cloud proportions, and RPCS3's direct
layer-n-to-face-n upload confirms the `+X,-X,+Y,-Y,+Z,-Z` orientation. The x2
render loses all cloud contrast, which can read as smeared or stretched.
Re-check on hardware after the x1 fix. If it still looks stretched on a real
frame, take a screenshot at a known orbit angle before changing anything; the
remaining candidates are the demo's 60-degree FOV/display aspect rather than
the cube mapping.

### Next

1. Re-run the fixed package: the sky should be blue-grey (not white), the corner
   should be roughly half of `0xffdcffff`, and the fogged horizon should meet
   the cube's `-Y`/horizon colour.
2. If the picture is still stretched (not just brighter), capture a screenshot
   at a known camera angle and try **one** face-orientation change (V flip or
   face rotation) in `upload_sky`; leave the FOV, fog and camera alone.
3. If the sky is correct, the sky step is done and the next visual items are the
   deferred MT11 LOD, transparent sort, `lightplanes` fog and refraction.

## 2026-12-22 - Public repository preparation

Preparing the project for a public GitHub repository. No PS3 code or package
behaviour changed; the built `ps3_demo.gnpdrm.pkg` is still **740,016 B**
(`USRDIR/EBOOT.BIN` **724,400 B**).

### Added

- `README.md`: project overview, large AI-use disclosure directly below the
  title, current milestone status, repository layout, PS3 toolchain setup,
  configure/build commands, shader rebuild notes, host self-tests, hardware
  run instructions, game-data ownership statement and legal links.
- `LICENSE`: MIT for the original PS3 port code/docs, with an explicit scope
  note that the `openxray/` submodule keeps OpenXRay's own `License.txt`.
- `CREDITS.md`: OpenXRay and contributors (MIT), GSC Game World / X-Ray Engine
  (not affiliated; EULA/fan guidelines; no game assets), PSL1GHT/ps3dev, RPCS3
  (behavioural reference), NVIDIA Cg/cgcomp, SDL2 (zlib notice for the
  API-compatible stub), LZO (GPLv2+/commercial notice; independent LZO1X stream
  implementation), and the AI tooling.
- `CONTRIBUTING.md`: branch/submodule rules, build/test expectations, AI
  assistance policy, licensing and no-game-data rules.
- `.gitattributes`: LF normalization and `linguist-generated` on
  `ps3/demo/shaders/demo_shaders.c`.
- `.gitignore`: added logs and common editor/OS/Python byproducts.
- `.github/workflows/host-selftests.yml`: runs the DDS/cubemap and geometry
  host self-tests on pushes and pull requests (no PS3 toolchain required).

### Changed

- `AGENTS.md` rewritten as a public, environment-neutral agent/contributor
  guide: removed the personal repository path, local-only git rules, model
  context details and local machine specifics; kept the technical rules.
- `.gitmodules`: the `openxray` URL is now relative (`../xray-16.git`), so a
  clone of `<owner>/xray-ps3` expects the published OpenXRay fork at
  `<owner>/xray-16` with the `ps3` branch at the pinned commit.
- Current docs/tools: personal download/log paths replaced with `<logs>/`, the
  game install path with `<S.T.A.L.K.E.R. installation>/`, and the Steam
  runtime path with a generic placeholder. No secrets, API keys, passwords,
  private keys, firmware, game archives or X-Ray SDK 0.4 files were found in
  the tracked files.

### Audit notes

- No S.T.A.L.K.E.R. game data, X-Ray SDK 0.4 files, firmware, encryption keys
  or built binaries are tracked. `build/`, `*.self`, `*.pkg`, `*.elf`, `*.o`,
  `gamedata/` and the `.vpo`/`.fpo` shader intermediates are ignored. (The
  `openxray/` submodule contains upstream OpenXRay source and its own bundled
  third-party/SDK folders.)
- The histories were rewritten on 2026-12-22 to remove the earlier local path
  strings and personal git identity: the 190 pre-existing main-repo commits and
  the 12 local `openxray` `ps3` commits now use `Yrikonchik
  <81816814+Yrikonchik@users.noreply.github.com>`, and historical submodule
  pointers were remapped to the rewritten fork commits. The old refs and
  objects were pruned from both repositories; a full object scan found no
  remaining old email, old author name, or local path.
  Old commit hashes quoted in the historical handoff notes above were remapped
  to the rewritten commits.
- The `openxray` submodule's `ps3` branch (the PS3 commits plus upstream
  merges) must be pushed to the fork before publishing the main repository;
  otherwise `git submodule update` cannot find the pinned commit.

## 2026-12-22 - Step 50b: fixed sky verified on hardware; upstream OpenXRay merged

### Sky verification (fixed package)

The 17:02 hardware log of the fixed step-50a package (`740,016 B` /
`EBOOT.BIN` `724,400 B`) confirms the brightness correction:

- `sky: ... sky_color (0.500 0.500 0.500) x2 (config 1.000 1.000 1.000,
  old-style x0.5)`
- `framebuffer 1: corner 0xff6d83aa` = (109,131,170); the host predicted
  (109,130,170) from the same camera angle (1/255 in G). The previous x2 run
  was `0xffdcffff` = (220,255,255); the sky is no longer clipped to white.
- `textures: 304 uploaded ... 102557 KiB, 0 unreadable, 0 too big` unchanged.
- 2,400 frames / 60 s (pre-fix 2,398). FPS reports: 52.5, 30.2, 30.0, 30.0,
  49.0, 59.1, 30.3, 30.0, 30.0, 48.6, 59.3. The cost is unchanged from the
  pre-fix run, as expected: the shader microcode is identical and only the
  uniform value changed.
- The identity DDS face order/orientation is confirmed by the host-to-console
  match.

### Upstream OpenXRay sync

Fetched upstream `origin/dev` and merged `c62d9d343..2a8e51405` (14 commits)
into the fork's `ps3` branch: merge commit **`52056ded3`**, no conflicts.

- Only `src/xrCore/xrstring.h` (the `shared_str` move-assignment fix) is in a
  target built by the current PS3 milestone. The other 13 commits touch
  xrGame, xrSound, xrRender, xrPhysics and UI code that is not built yet.
- All PS3 targets (`ps3_xrcore_link_test`, `ps3_rsx_clear_test`, `ps3_fs_test`,
  `ps3_geom_test`, `ps3_tex_test`, `ps3_demo`) build cleanly.
- `dds-selftest` 111/0 and `geom-selftest` all checks pass.
- Package: `ps3_demo.gnpdrm.pkg` **740,144 B**, `USRDIR/EBOOT.BIN` **724,528 B**
  (+128 B over the pre-merge build from the xrCore fix). No PS3 code changed.
- Main repository submodule pointer updated to `52056ded3` on both `master`
  and `ps3-demo`.

### Toolchain check (not changed)

The installed toolchain is ps3dev release `nightly-2026-06-16` with
`ppu-g++` 7.2.0: PSL1GHT `f649a08`, ps3libraries `b2efde5`. Read-only
upstream checks show PSL1GHT at
`57d5fc4` (75 commits ahead) and ps3libraries at `f671e115`. The PSL1GHT
changes include replacing `cgcomp`/NVIDIA Cg with `rsx-cgc` and changing
`rsx_program.h`/librsx; adopting them would require shader-format/compiler work
(`tools/ps3-shaders.sh` currently uses `cgcomp`, and the committed shader blobs
are cgcomp output). `$PS3DEV` was left untouched; no toolchain update is merged.

### Current published state

- https://github.com/Yrikonchik/xray-ps3 (public; default branch `ps3-demo`)
- https://github.com/Yrikonchik/xray-16 (`ps3` branch at `52056ded3`)
- All commits use `Yrikonchik <81816814+Yrikonchik@users.noreply.github.com>`.
- Next: if a newer ps3dev toolchain is wanted, update it in a separate
  environment and adapt the shader rebuild/blobs to `rsx-cgc`; otherwise
  continue with the next demo visual step.

## 2026-12-22 - Step 51: optional automated debug screenshots

Added an opt-in debug feature to `ps3_demo` for visual A/B runs and glitch
hunts. It is compiled out of the default build.

### Build option and triggers

- `-DXRAY_PS3_SCREENSHOTS=ON` adds `ps3/demo/screenshot.cpp` and main.cpp's
  guarded screenshot path; default is `OFF`, so the normal package has no
  screenshot code or strings.
- `-DXRAY_PS3_SCREENSHOT_TRIGGER` is a comma-separated list of:
  - `frame:N` - trigger on frame N (counted from 0),
  - `time:S` - trigger at/after S seconds from the demo loop start,
  - `degree:D` - trigger at/after orbit angle D degrees (0 = start, 360 = one
    full orbit, about 25.13 s at 0.25 rad/s).
- Each trigger fires once, just before the frame is flipped. Several triggers
  may fire on the same frame (one `wait_rsx_idle()` then one PNG each).
- Output is written next to the chosen log path: e.g. the hardcoded
  `/dev_hdd0/tmp/ps3_demo.log` produces `/dev_hdd0/tmp/ps3_demo_frame_30.png`;
  USB/current-directory log fallbacks keep the PNG beside them.
- The log prints `[ps3] screenshot: enabled, N trigger(s): ...` at startup and
  `[ps3] screenshot: <path> WxH bytes (frame ..., ... s, ... deg)` after a save.

### Implementation

- `ps3/demo/screenshot.{h,cpp}` is PSL1GHT-free: trigger parsing, PNG writer
  using stored (uncompressed) deflate blocks, CRC32 and Adler-32; no zlib.
  The PNG is 24-bit RGB and maps framebuffer words as `0xAARRGGBB` (the same
  layout the framebuffer readback already uses), with memory row 0 at the top.
- `ps3/ps3-platform.cmake` adds the option and only adds `screenshot.cpp` /
  compile definitions when enabled.
- `tools/screenshot-selftest.cpp` checks parser cases, trigger firing, PNG
  chunks/CRCs, stored deflate and pixel bytes. It is also in the host-selftest
  GitHub Actions workflow.

### Build checks

- Default (`OFF`): `ps3_demo.gnpdrm.pkg` **740,144 B**, EBOOT **724,528 B** -
  unchanged; no screenshot strings in the ELF.
- Enabled with `frame:30,time:5.5,degree:180`: built and packaged
  `ps3_demo.gnpdrm.pkg` **747,248 B** (+7,104 B of debug code/strings).
- Host `screenshot-selftest`: all checks passed. A 1280x720 test image written
  by the same encoder was opened with PIL as RGB 1280x720 with the expected
  pixels (~2.77 MB file).
- No hardware run of the screenshot build yet; the next visual step can enable
  the option and pull the PNG next to the log.

## 2026-12-23 - Handoff after step 51 (next session)

State for a fresh session. Work on `ps3-demo`; keep `master` and the
`openxray` submodule pointer in sync as before.

### Current state

- Public repo: https://github.com/Yrikonchik/xray-ps3 (default branch
  `ps3-demo`; `master` is the proper-port branch).
- Fork: https://github.com/Yrikonchik/xray-16, `ps3` branch at **`52056ded3`**
  (upstream `dev` `2a8e51405` merged in; 14 upstream commits).
- Main branches at the last published state: `ps3-demo` `2a7b8a9`, `master`
  `c4397c1` (this handoff commit is on top of `ps3-demo` only). Working tree
  clean.
- All commits use `Yrikonchik <81816814+Yrikonchik@users.noreply.github.com>`
  (history rewritten; do not reintroduce the old email/paths).
- Default `ps3_demo` package (screenshot option OFF):
  `ps3_demo.gnpdrm.pkg` **740,144 B**, `USRDIR/EBOOT.BIN` **724,528 B**.
  Screenshot-enabled build packages at 747,248 B but has not been run on
  hardware yet.
- Last hardware run (step 50b, fixed sky): corner `0xff6d83aa` vs host-predicted
  `0xff6d82aa`; textures `304 / 102557 KiB / 0 unreadable / 0 too big`; sky
  factor `0.500 x2` (old-style halving); 2,400 frames / 60 s. The sky and real
  weather fog are verified.

### Done (steps 50-51)

- Step 50: R1 `sky_19_cube` uploaded as a six-face DXT1 cubemap (768 KiB RSX),
  full-screen world-ray triangle, `sky2` rule with old-style `sky_color`
  halving, real weather fog; hardware-verified in 50b.
- Public repository prep: README (AI-use disclosure under title, setup/build,
  legal), MIT LICENSE (PS3 code; openxray submodule keeps its own license),
  CREDITS, CONTRIBUTING, AGENTS, workflow, sanitized history/identity.
- Upstream OpenXRay `dev` merged into the submodule; all six PS3 targets build
  and host self-tests pass. Main submodule pointer updated on both branches.
- Step 51: optional debug screenshots for `ps3_demo`; default OFF. Enable with
  `-DXRAY_PS3_SCREENSHOTS=ON -DXRAY_PS3_SCREENSHOT_TRIGGER="frame:30"` (also
  `time:S`, `degree:D`, comma-separated); writes PNGs beside the chosen log
  (`/dev_hdd0/tmp/ps3_demo_<tag>.png`). Host selftest and PIL check pass.
- Toolchain pinned in README/AGENTS: ps3dev `nightly-2026-06-16`, ppu-g++
  7.2.0, PSL1GHT `f649a08`, ps3libraries `b2efde5`. Upgrade deliberately
  deferred: newer PSL1GHT (`57d5fc4`) replaces `cgcomp`/Cg with `rsx-cgc` and
  changes `rsx_program.h`/librsx; that needs shader-format/compiler work first.

### Next, in order

1. For the next visual change/glitch, enable the screenshot option with the
   exact trigger (`frame`/`time`/`degree`) and run on the console; copy the PNG
   beside `ps3_demo.log`. Leave the option OFF for normal builds/tests.
2. Remaining known visual deviations: per-visual MT11 LOD (deferred at this
   orbit), transparent sort by distance only, `lightplanes` fogged although the
   SDK says `fog(false)`, no refraction; sky clouds/second cube/sun and the
   engine's tonemap are intentionally out of the demo.
3. Toolchain upgrade, if wanted, is a separate step: install newer ps3dev /
   PSL1GHT, port `tools/ps3-shaders.sh` from `cgcomp` to `rsx-cgc`, regenerate
   and revalidate shader blobs, then re-run the PS3 build and hardware checks.

### Useful commands

```sh
# Configure/build (screenshot OFF by default)
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
cmake -S openxray -B build/ps3-openxray5 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/ps3-toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF
cmake --build build/ps3-openxray5 --target ps3_demo -j 8
pkg -l openxray/bin/ppc64/Release/ps3_demo.pkg | grep EBOOT

# Optional visual debug run
cmake -B build/ps3-openxray5 -DXRAY_PS3_SCREENSHOTS=ON \
  -DXRAY_PS3_SCREENSHOT_TRIGGER="frame:30"
cmake --build build/ps3-openxray5 --target ps3_demo -j 8
# (remember to reconfigure -DXRAY_PS3_SCREENSHOTS=OFF for normal builds)
```

### Settled, do not re-open

- Leaf colour is not an alpha bug (steps 30/34/36); poplar mip clamp works
  (step 34); backface culling stays off (step 38; buys nothing).
- MT11 multi-window LOD is 100 % coarsest at this orbit; deferred.
- Tree wind displacement is deferred after the step-48 A/B; do not re-enable it
  without a camera that makes it >= 1 px.
- The 30-36 fps flip windows are pre-existing; do not chase them as part of a
  visual step without an A/B.
- Host tests: `dds-selftest` 111/0, `geom-selftest` all pass,
  `screenshot-selftest` all pass.

## 2026-12-23 - Step 52: host-side FTP log/screenshot fetch helper

Added `tools/ps3-fetch.py`, a host-only optional debug helper for pulling logs
and debug screenshots from the console over FTP (the same anonymous
webMANftpd connection used by FileZilla). It is not compiled into the game and
does not affect normal/public builds; a public build still uses the default
`XRAY_PS3_SCREENSHOTS=OFF`.

- Defaults: `192.168.0.103:21`, anonymous login, passive mode; scans
  `/dev_hdd0/tmp` for `ps3_*.log` and `ps3_demo_*.png`, the USB fallbacks
  `/dev_usb000` and `/dev_usb001`, and `*.log` in
  `/dev_hdd0/tmp/xrtest/_appdata_/logs`. `--remote` / `--match` override the
  scan; `--host`/`--port`/`--user`/`--password`/`--active`/`--timeout` cover
  other FTP setups (env vars also supported).
- Output defaults to `<XDG download dir>/xray-ps3-logs` (on this PC that is the
  existing `xray-ps3-logs` folder) and can be overridden with `--out` /
  `PS3_FETCH_OUT`. Each run writes `history/<timestamp>/` plus a `manifest.json`
  (remote path, size, SHA-256, remote mtime) and keeps the newest 3 snapshots
  (`--keep`). The latest logs are copied to the output root and PNGs to
  `screenshots/`; a `.ps3-fetch-latest.json` state file limits cleanup to files
  the script itself placed, so manual logs/OBS screenshots are untouched.
- `--dry-run` lists matches without writing; `--self-test` checks name
  flattening/collision handling, 3-snapshot pruning, and latest-copy cleanup
  without a console. The helper self-test is also in the host GitHub Actions
  workflow.
- Verified live against the PS3's webMANftpd 1.47.48: dry run and three real
  fetches to `/tmp/ps3-fetch-test` downloaded 10 files / 91,860 B (all current
  logs; no screenshot PNGs exist on the console yet), and `--keep 2` pruned the
  oldest snapshot. Host self-test: all checks passed. A screenshot-enabled
  build's PNGs use `ps3_demo_<tag>.png` beside `/dev_hdd0/tmp/ps3_demo.log`, so
  the same fetch picks them up automatically.
- Landed on `master` first (`41d6a1e`), then merged into `ps3-demo`
  (`1e8bac0`), per the branch rules. Usage is documented in README section 7;
  run `tools/ps3-fetch.py` after a console test when asked.

## 2026-12-23 - Step 53: automatic FTP upload of ps3_demo.gnpdrm.pkg after build

Added an opt-in debug build hook that uploads the finalized
`ps3_demo.gnpdrm.pkg` to `/dev_hdd0/packages/` over the PS3's FTP server after
a successful `ps3_demo` build, replacing the previous package there.

- `tools/ps3-upload-pkg.py` (host-only helper, same anonymous FTP defaults as
  `tools/ps3-fetch.py`: `192.168.0.103:21`, passive) uploads one package with
  `STOR` and verifies the remote size afterwards. Supports `--dry-run`,
  `--remote-dir`, `--remote-name`, host/port/user/password/timeout overrides and
  `--self-test`. A wrong or missing remote dir fails clearly.
- `ps3/ps3-platform.cmake` on `ps3-demo` adds `XRAY_PS3_PKG_UPLOAD` (default
  **OFF**), plus `XRAY_PS3_PKG_UPLOAD_HOST=192.168.0.103`,
  `XRAY_PS3_PKG_UPLOAD_PORT=21`, `XRAY_PS3_PKG_UPLOAD_DIR=/dev_hdd0/packages`.
  When ON, a POST_BUILD command appended after `package_finalize` invokes the
  uploader for `ps3_demo.gnpdrm.pkg`. It runs only when `ps3_demo` actually
  links/packages; an FTP failure fails the build. Default builds and public
  builds keep it OFF (as with `XRAY_PS3_SCREENSHOTS`).
- Local `build/ps3-openxray5` was reconfigured with
  `-DXRAY_PS3_PKG_UPLOAD=ON` and left ON for our testing; screenshots stay OFF
  in this cache for now.
- Verified: uploader self-test passed; a probe upload of the 740,144 B package
  to `/dev_hdd0/tmp` downloaded back with matching SHA-256 and was removed.
  End-to-end `cmake --build ... --target ps3_demo` rebuilt, packaged
  (`ps3_demo.gnpdrm.pkg` 740,144 B, EBOOT 724,528 B) and uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`, replacing the old 740,016 B file;
  remote size and SHA-256 match the local package. A second build reported
  `ninja: no work to do` and did not re-upload.
- Shared uploader script and docs landed on `master` (`9806ee5`), then merged
  into `ps3-demo` (`d3a4fbb`); the CMake hook is `ps3-demo` commit `4b65728`.

## 2026-12-23 - Step 54: sky vertical stretch fixed with the engine's half-box UV projection

The debug screenshot run (3 PNGs at `frame:30`, `degree:90`, `degree:180`)
showed the sky was sampled by a plain cube lookup, and the PS3 frame matched
the standard-cube host model to 0.72/255 mean error over the sky rows. The
stretch was therefore not a sampler, cube-face or ray-math bug: our sky pass
did not reproduce X-Ray's skybox projection.

### Root cause

`dxEnvironmentRender.cpp`'s `hbox_verts` is a half box, not a plain cube lookup:

- side wall above the seam at y = `-0.01` spans geometry y `-0.01..+1` and
  carries cube UV y `-1..+1` (the full cube-face vertical range on the
  0..45 degree upper wall);
- the lower wall y `-1..-0.01` maps to UV y `-1.01..-1`;
- top/bottom vertices carry UV y `+1` / `-1.01`.

That mapping is upstream OpenXRay's `b166e1714` ("Sky box stretch fix") plus
`ad6544bca` (the `-0.01` seam). A direct world-direction cube lookup stretches
the sky vertically by about 2x relative to the engine; the fixed game maps the
same texture range onto a much smaller vertical angular range.

### Fix

- `ps3/demo/shaders/sky.fcg` intersects the full-screen ray `d` with the unit
  half box (`p = d / max(|d.x|, max(|d.y|, |d.z|))`) and remaps `p.y` with the
  same piecewise-linear function before `texCUBE`:
  - `p.y < -0.01`: `-1.01 + (p.y + 1) * (0.01 / 0.99)`
  - otherwise: `-1.0 + (p.y + 0.01) * (2.0 / 1.01)`
  - lookup direction is `(p.x, mapY, p.z)`.
- `sky.vcg` / `main.cpp` comments updated; no PS3 C++ or RSX API changes.
- Shader blobs regenerated with `tools/ps3-shaders.sh` (Stereo/Steam libCg):
  `sky_fpo` grew from **112 B / 7 instructions** to **368 B / 23
  instructions**; `sky_vpo` stayed 64 B. `demo_shaders.c` updated.
- `README.md` and `docs/ps3/DEMO.md` entry 22 updated to describe the half-box
  projection instead of claiming the box UVs are plain world directions.

### Verification

- Host render with the same half-box warp matches the new PS3 `frame:30`
  screenshot to **0.33/255** mean error over the top sky region; top-left
  prediction `(147,146,156)` vs console readback `0xff93919b` =
  `(147,145,155)` (1/255). The old standard-cube host model is what matched the
  pre-fix console frame, confirming the one-variable change.
- Hardware screenshot run (debug package `747,440 B`, EBOOT `731,824 B`;
  uploaded to `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`): `sky fp microcode 368
  bytes`; the sky horizon now shows the engine's haze band and clouds no longer
  look vertically stretched; level pixels unchanged; user confirmed the image
  looks good. The 3 PNGs and log were fetched with `tools/ps3-fetch.py` into
  the local `xray-ps3-logs` history.
- Cost (both runs had the same 3 screenshot triggers): 2,172 frames / 60 s vs
  2,226 before (-2.4 %); best fps reports 55.8/56.6 vs 59.1/59.5; flip
  17.7-17.9 ms vs 16.8-16.9 ms at the 60 fps reports; draw loop unchanged
  (4.16-4.21 ms vs 4.18-4.23 ms). The extra 16 sky fragment instructions cost
  about 1 ms at 60 fps.
- Local `build/ps3-openxray5` is left with `XRAY_PS3_SCREENSHOTS=ON`
  (`frame:30,degree:90,degree:180`) and `XRAY_PS3_PKG_UPLOAD=ON` for debug
  iterations; the CMake defaults stay OFF for normal/public builds.
- Committed on `ps3-demo` as `e492304` (plus this log entry).

## 2026-12-23 - Step 55: lightplanes honors the SDK `fog(false)`

The last per-material state deviation from step 44: `effects\lightplanes` is
`blend(srcalpha,one)`, `zb(true,false)`, **`fog(false)`** in
`r1/effects_lightplanes.s`, but the demo's transparent pass was still applying
the weather fog to those glow cards.

### Change

- `ps3/demo/main.cpp`: added `material_fog()` (`false` only for the
  `effects\lightplanes` prefix, `true` for everything else). `Draw` and
  `TransparentItem` carry the per-material flag.
- In the transparent pass the level vertex program's `fog_plane` is switched
  to `(0,0,0,1)` for unfogged items (so `dot(float4(pos,1), fog_plane) == 1`,
  clear) and back to the real fog plane for fogged items; restored after the
  pass. Sorting, blend state, depth state and textures are unchanged.
- The log now prints `... N unfogged items (M tris)` in the `blend:` line and
  `(fog off)` after the `blend material:` mode for matching shader entries.
- `docs/ps3/DEMO.md` entry 20 updated; no shader blob changes.

### Verification

- Host/existing level data: on `l01_escape` the only add-mode material is
  `effects\lightplanes/glow\glow_galogen`, **5 add items / 857 triangles**; no
  other material matches the unfogged prefix (the alpha materials keep fog).
- Console run of the screenshot+upload debug package (`ps3_demo.gnpdrm.pkg`
  **747,760 B**, EBOOT **732,144 B**, +320 B over step 54):
  - `[ps3] blend: 163 alpha items (30776 tris), 5 add items (857 tris), 0
    multiply items (0 tris), 5 unfogged items (857 tris)`
  - `[ps3] blend material: effects\lightplanes/glow\glow_galogen -> add (fog off)`
  - Screenshot build triggers `frame:30,degree:90,degree:180` ran normally;
    user confirmed the image looks good. 2,179 frames / 60 s vs 2,172 in step
    54; best reports 56.2/57.1 fps, draw loop 4.12-4.28 ms (unchanged within
    noise; the only change is one fog-plane uniform update per material item).
- Logs/PNGs fetched with `tools/ps3-fetch.py`; fetched history pruned to the
  last 3 snapshots.
- Local `build/ps3-openxray5` keeps `XRAY_PS3_SCREENSHOTS=ON` and
  `XRAY_PS3_PKG_UPLOAD=ON`; CMake defaults remain OFF.
- Committed on `ps3-demo` as `92e2ebd` (plus this log entry).

## 2026-12-23 - Step 56: transparent pass matches R1 strict/non-strict sorting

The transparent pass previously sorted every blended item together by distance
(far to near). R1's `R_dsgraph` actually uses the shader `sorting(priority,
strict)` flags, and l01_escape has both kinds of blended material.

### Source of the order (host)

- Compiled `shaders.xr` records for `def_shaders\def_trans`,
  `def_shaders\def_trans_v`, `def_shaders\def_refl_trans` (and the `_tuchi`
  variant): **Priority 2, Strict sorting 1**. Strict elements (`bStrictB2F`) go
  to `mapSorted`, keyed by `distSQ` (squared camera-to-sphere distance) and
  traversed right-to-left, i.e. **back-to-front by distance**, after the priority
  groups.
- Game/SDK r1 scripts `effects_lightplanes.s`,
  `effects_wallmarkblend.s`, `effects_wallmarkmult.s`: **`sorting(2, false)`**.
  Non-strict elements stay in priority group 1 (`iPriority / 2 = 1`), rendered
  by `render_graph(1)` **before** `render_sorted()`; within a pass they are
  ordered front-to-back by SSA (`CalcSSA = radius / distSQ`).
- On l01_escape the affected materials are `def_trans*` (strict alpha),
  `wallmarkblend` (non-strict alpha) and `lightplanes` (non-strict add);
  `wallmarkmult` is absent.

### Change

- `ps3/demo/main.cpp`: `material_strict_sort()` classifies the names using those
  flags; `Draw`/`TransparentItem` carry `strict_sort` and the item's SSA.
- Sort order is now: non-strict items first, descending SSA, then strict items
  descending `distance_sq`. Fog, blend, depth and texture state are unchanged.
  The engine also groups non-strict items by `SPass` before sorting; this demo
  sorts them globally by SSA (noted in DEMO.md).
- Log adds `N non-strict items (M tris), K strict items (L tris)` to the `blend:`
  line and marks each `blend material:` line with `strict` / `non-strict`
  (`lightplanes` still `add, non-strict, fog off`).
- `docs/ps3/DEMO.md` entry 20 updated; no shader blobs changed.

### Verification

- Hardware run of the debug package (`ps3_demo.gnpdrm.pkg` **748,336 B**,
  EBOOT **732,720 B**, +576 B over step 55):
  - `[ps3] blend: 163 alpha items (30776 tris), 5 add items (857 tris), 0
    multiply items (0 tris), 5 unfogged items (857 tris), 26 non-strict items
    (5463 tris), 142 strict items (26170 tris)`
  - `effects\lightplanes/... -> add, non-strict, fog off`; all 11
    `effects\wallmarkblend/...` entries `-> alpha, non-strict`; all
    `def_shaders\def_trans*` entries `-> alpha, strict`.
  - 2,247 frames / 60 s (step 55: 2,179); best reports 57.9/58.5 fps (step 55:
    56.2/57.1); draw loop 4.09-4.23 ms (step 55: 4.12-4.28); flip at 60 fps
    17.1-17.3 ms (step 55: 17.5-17.8). Texture binds observed 370-396 vs
    388-410 in step 55. No regression.
  - Screenshot triggers ran normally; fetched PNGs show the same scene with no
    new glitches.
- Logs/PNGs fetched with `tools/ps3-fetch.py`; history pruned to last 3
  snapshots. Local `build/ps3-openxray5` keeps `XRAY_PS3_SCREENSHOTS=ON`
  (`frame:30,degree:90,degree:180`) and `XRAY_PS3_PKG_UPLOAD=ON`; CMake
  defaults remain OFF.
- Committed on `ps3-demo` as `ab7d6a2` (plus this log entry).

## 2026-12-23 - Step 57: refraction/distortion probe - not used by l01_escape

The last item on the known visual-deviation list was "no refraction/
distortion". Before writing a render-target/distortion pass, the host checked
the actual level data (`<logs>/dump/level`, parsed with the shared
`ps3/geom/level_format.cpp`):

- all **396 shader entries** in `l01_escape`'s shader table were scanned for
  `water`, `distort`, `refl`, `anomal`, `pautina`, `xglass`, `xlens` and
  `xwindow`: **0 hits**;
- all 11,538 visuals were grouped by shader: the only glass-like material is
  `def_shaders\def_trans/glas\glas_dirt,lmap#5_1,lmap#5_2` (1 MT0 visual),
  which is already handled as strict alpha in step 44/56; no water/anomaly/
  distortion model or particle is part of the level geometry the demo loads.

R1's refraction/distortion path (`CBlender_...` `distort` flag -> `mapDistort`
-> `postprocess_d`/particle_distort) therefore has no input in this demo; it is
closed as **not exercised by l01_escape**, not implemented. A different level
or spawned anomaly/water object would need a separate render-to-texture +
distortion pass. `docs/ps3/DEMO.md` entry 20 updated accordingly. No code or
build change; default and debug packages unchanged (`748,336 B` / EBOOT
`732,720 B`). Committed on `ps3-demo` as the following docs commit.

## 2026-12-23 - Step 58: remove bring-up marker, readback and dead cull probe

The bring-up aids that were only needed while the demo was being brought up
were deleted, along with the shader constants that existed for the marker.

### Change

- Removed the magenta clip-space marker (`init_marker()`, its 4 KiB RSX block,
  `MarkerVertex`, `g_marker_*`, `kMarker*`, the end-of-frame marker draw and the
  frame-120 hook). The extra fragment-constant buffer it used is gone:
  `kFragmentConstantCount` is now just the two colour groups, and the startup
  log prints two offsets.
- Removed the one-shot framebuffer readback (`report_framebuffer()`,
  `kReadbackFrame`, the frame-30 hook, its frustum-culling count and the
  now-unused `Frustum`/`VisualBox`/`g_visual_boxes` code and `gpu_alloc` address
  tracking).
- Removed the disabled culling-probe code (`kCullProbe*`, `g_draw_stride`,
  `g_cull_mode`, `g_front_face`, probe branches in the main loop). Culling stays
  off and the front face stays CCW, as closed in step 38.
- Removed `flatColour` and `tint` from `ps3/demo/shaders/demo.fcg` and the
  marker fog-skip lerp; the level fragment program is now just
  `diffuse * sun * hemi` plus the weather fog. Regenerated `demo_shaders.c`:
  level `fp` microcode dropped from **544 B to 368 B** (vertex unchanged at
  144 B).
- `docs/ps3/DEMO.md` entries 7, 8, 17 and 19 updated (7/8/17 marked closed and
  deleted); optional debug screenshots remain, using `g_color_buffer` directly.

### Verification

- Hardware run of the debug package (`ps3_demo.gnpdrm.pkg` **744,944 B**,
  EBOOT **729,328 B**, -3,392 B from step 56):
  - log has no `marker`, `framebuffer`/readback, frustum or cull-phase lines;
  - `shaders: vp microcode 144 bytes, fp microcode 368 bytes`;
  - `shaders: fragment constant buffers ready (offsets 234302912 234302528)`;
  - blend/sky/fog lines unchanged (`163 alpha ... 142 strict ...`).
  - 2,256 frames / 60 s (step 56: 2,247); best reports 58.9/59.5 fps (step 56:
    57.9/58.5); draw loop 3.91-4.06 ms (step 56: 4.09-4.23); no new glitches.
  - Screenshot triggers ran normally; fetched PNGs show the scene with **no
    magenta marker** and no regression.
- Logs/PNGs fetched with `tools/ps3-fetch.py`; history rotated to last 3
  snapshots. Local `build/ps3-openxray5` keeps `XRAY_PS3_SCREENSHOTS=ON`
  (`frame:30,degree:90,degree:180`) and `XRAY_PS3_PKG_UPLOAD=ON`; CMake
  defaults remain OFF.
- Committed on `ps3-demo` as `470fc46` (plus this log entry). A local stub
  branch `ps3-rsx-cgc` was created at this head for the later rsx-cgc toolchain
  migration and is intentionally left untouched until that migration starts.

## 2026-12-23 - Step 59: PS3 pad input and a controllable orbit camera

The demo can now be inspected with a PS3 controller while keeping the old
automatic orbit for untouched/automated runs.

### API and binding (from the installed PSL1GHT headers)

- `<io/pad.h>` (`/usr/local/ps3dev/ppu/include/io/pad.h`):
  `ioPadInit(7)`, `ioPadGetInfo`, `ioPadGetData`, `ioPadClearBuf`, `ioPadEnd`;
  `padInfo::status[]`, `padData::len`, `ANA_L_H/ANA_L_V/ANA_R_H/ANA_R_V`
  (0..255, 128 centred, 0 = up/left), `BTN_*`/`PAD_CTRL_*`.
- `ioPadGetData` fills `padData` only on a change, so the demo keeps the last
  report with `len != 0` and clears state on connect/disconnect; the first
  connected port is used. `-lio` was added to `ps3_demo` in
  `ps3/ps3-platform.cmake`; pad init failure is non-fatal (old behaviour).
- Controls: left stick / D-pad = rotate + height; right stick Y / R1,R2 / L1,L2
  = zoom in/out; Square toggles auto-orbit; Cross resets; Start exits. Deadzone
  0.18; height factor clamped 0.05..1.50 of orbit radius; radius factor clamped
  0.08..0.90 of level extent.
- Default state is unchanged: angle 0, radius 0.45 x extent, height 0.45 x
  radius, auto-orbit 0.25 rad/s, 60 s auto-exit when the user never touches the
  controls. Any camera input stops auto-orbit and marks the run interactive
  (no 60 s timeout); Start exits; Cross resets and re-enables auto-orbit.

### Verification

- Hardware debug run (`ps3_demo.gnpdrm.pkg` **747,952 B**, EBOOT **732,336 B**;
  uploaded to `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`):
  - `[ps3] pad: ioPadInit(7) ok, waiting for a controller`
  - `[ps3] pad: controller connected on port 0`
  - `[ps3] pad: manual camera control, auto-orbit off`
  - axis/state lines show Y-up raising height (e.g. `L(129,24) ... height 0.78`),
    right-stick zoom reaching radius 0.16/0.11/0.08 x extent, left-stick yaw
    changing angle, height clamped at 0.05, and `Start pressed, exiting`
    (635 frames). User confirmed the controls feel fine and directions are not
    reversed.
  - While inspecting the zoomed-in view, the draw count rose to ~4,700 draws /
    2.19 M triangles (13-20 fps, draw loop 17-32 ms) because there is still no
    sector/portal or per-visual MT0 culling; this is an inspection view, not a
    new default-orbit cost.
  - The unchanged `frame:30` screenshot still fired during auto-orbit; PNGs
    fetched with `tools/ps3-fetch.py` show the clean scene (no marker).
- `docs/ps3/DEMO.md` entry 5 updated from fixed orbit to the controllable
  auto-orbit camera. Local `build/ps3-openxray5` keeps
  `XRAY_PS3_SCREENSHOTS=ON` and `XRAY_PS3_PKG_UPLOAD=ON`; CMake defaults remain
  OFF.
- Committed on `ps3-demo` as the following code commit (plus this log entry).

## 2026-12-23 - Handoff after step 59 (next session)

State for a fresh session. Work on `ps3-demo`; keep `master` and the `openxray`
submodule pointer in sync as before.

### Current state

- Public repo: https://github.com/Yrikonchik/xray-ps3 (default branch
  `ps3-demo`; `master` is the proper-port branch).
- Fork: https://github.com/Yrikonchik/xray-16, `ps3` branch at **`52056ded3`**
  (upstream `dev` `2a8e51405` merged in).
- Branches at this handoff:
  - `ps3-demo` **`6f8ab6c`** (pushed; this handoff commit is on top of it),
  - `master` **`624ac74`** (matches `origin/master`),
  - `ps3-rsx-cgc` **`e38ae1c`** (stub branch for the deferred rsx-cgc migration,
    matches `origin/ps3-rsx-cgc`; intentionally untouched until migration).
- All commits use `Yrikonchik <81816814+Yrikonchik@users.noreply.github.com>`.
- Working tree clean before the handoff commit.
- Local `build/ps3-openxray5` has the debug options **ON**:
  - `XRAY_PS3_SCREENSHOTS=ON`, trigger `frame:30,degree:90,degree:180`,
  - `XRAY_PS3_PKG_UPLOAD=ON` to `192.168.0.103:/dev_hdd0/packages`.
  - CMake defaults remain OFF; for a public/normal build configure both OFF
    separately. Current debug package: `ps3_demo.gnpdrm.pkg` **747,952 B**,
    `USRDIR/EBOOT.BIN` **732,336 B**. (Last default-OFF measurement predates
    steps 54-59; re-measure for a public package.)
- Hardware last run (step 59, pad camera): pad init/connected port 0, controls
  tested and user confirmed directions; debug package above was auto-uploaded.
  At the closest zoom (radius 0.08 x extent) the whole level/tree set submits
  ~4,700 draws / 2.19 M triangles and runs 13-20 fps (draw loop 17-32 ms) — no
  culling/portal traversal yet. Default auto-orbit is unchanged. Step 58 clean
  run: 2,256 frames / 60 s, best 58.9/59.5 fps, draw loop 3.91-4.06 ms.

### Done (steps 52-59)

- **Step 52:** `tools/ps3-fetch.py` — host FTP log/PNG fetcher from
  `192.168.0.103:21` (anonymous webMANftpd), default output
  `<XDG download dir>/xray-ps3-logs` with `history/<timestamp>/` snapshots and
  `--keep 3` rotation; `--dry-run`, `--self-test`, custom `--remote/--match`.
  Self-test in `.github/workflows/host-selftests.yml`.
- **Step 53:** `tools/ps3-upload-pkg.py` — FTP package uploader (`STOR`,
  verifies remote size) + CMake debug option `XRAY_PS3_PKG_UPLOAD` (default
  OFF) with `XRAY_PS3_PKG_UPLOAD_HOST/PORT/DIR`; when ON, a POST_BUILD step
  after `package_finalize` uploads `ps3_demo.gnpdrm.pkg` to
  `/dev_hdd0/packages`, replacing the old one. Helper self-test in workflow.
- **Step 54:** sky vertical stretch fixed. `sky.fcg` now applies the R1
  half-box UV warp from `dxEnvironmentRender.cpp` (`hbox_verts`: upper wall
  y -0.01..+1 -> UV y -1..+1, lower wall y -1..-0.01 -> UV -1.01..-1; upstream
  `b166e1714`/`ad6544bca`). Host render matched hardware to 0.33/255. Sky
  fragment microcode now 368 B (23 instr); tests/PNGs in local history.
- **Step 55:** `effects\lightplanes` honors SDK `fog(false)` by switching the
  transparent pass fog plane to `(0,0,0,1)` for those items; log shows
  `5 unfogged items (857 tris)` and `-> add, non-strict, fog off`.
- **Step 56:** transparent sorting matches R1 `R_dsgraph`: strict B2F
  `def_trans*` (shaders.xr Priority 2, Strict sorting 1) back-to-front by
  distance; non-strict `wallmarkblend`/`lightplanes` (r1 `.s` sorting(2,false))
  first by SSA (`radius/distSQ`). Log shows 26 non-strict / 142 strict items.
- **Step 57:** refraction/distortion closed as not exercised by `l01_escape`:
  all 396 shader entries checked on host, 0 water/distort/refl/anomaly/etc.;
  only glass is `def_trans/glas_dirt` (strict alpha).
- **Step 58:** removed bring-up aids: magenta clip-space marker, frame-30
  framebuffer readback + frustum count, dead cull-probe source/globals, and
  `flatColour`/`tint` shader uniforms (level fp 544->368 B). `report_framebuffer`
  is gone; optional screenshots still read `g_color_buffer` directly.
- **Step 59:** PS3 pad input (`<io/pad.h>`, linked `io`) + controllable orbit
  camera:
  - untouched run = old auto-orbit 0.25 rad/s, radius 0.45 x extent, height
    0.45 x radius, 60 s auto-exit (screenshot/automated runs unchanged);
  - left stick/D-pad = rotate + height; right stick Y = zoom; L1/L2 out,
    R1/R2 in; Square toggles auto-orbit; Cross resets; Start exits;
  - first manual input stops auto-orbit and marks the run interactive (skips
    60 s timeout); radius clamped 0.08..0.90 x extent, height 0.05..1.50 x
    radius; pad deadzone 0.18. `ioPadGetData` state kept when `len == 0`;
    connect/disconnect and 1 Hz axis/camera lines logged.
- **Tools/state:** local `xray-ps3-logs` folder is default fetch output; history
  holds the last 3 snapshots. Never commit logs/PNGs or game data. FTP host is
  `192.168.0.103:21` (webMANftpd; anonymous; FileZilla settings already exist
  on the PC). PS3 logs/PNGs live in `/dev_hdd0/tmp/` (screenshots named
  `ps3_demo_<tag>.png`); user runs builds from `/dev_hdd0/packages`.
- **Toolchain:** still pinned ps3dev `nightly-2026-06-16`, ppu-g++ 7.2.0,
  PSL1GHT `f649a08`, ps3libraries `b2efde5`. `rsx-cgc` migration deferred to
  branch `ps3-rsx-cgc`; current cgcomp needs `libCg.so` from Steam runtime via
  `tools/ps3-shaders.sh`. Never modify `$PS3DEV`.

### Next, in order (suggested)

1. If continuing demo polish, the obvious remaining issue is close-zoom
   performance: ~4,700 draws / 2.19 M triangles because there is no
   sector/portal traversal or per-visual MT0 culling (the clamp at 0.08 x
   extent exposes this). Measure host draw/triangle budget before changing.
2. Other possible next steps: a real free/player camera (pad input already
   present), detail/terrain visual work, next milestone subsystems (audio,
   A-Life, game loop — needs a split plan), or the deferred `ps3-rsx-cgc`
   toolchain migration on its stub branch.
3. For visual changes: leave debug screenshots ON locally, build with the
   upload hook ON, run on PS3, then `tools/ps3-fetch.py`; copy/verify the log
   and PNGs. Keep public builds with `XRAY_PS3_SCREENSHOTS=OFF` and
   `XRAY_PS3_PKG_UPLOAD=OFF`.

### Useful commands

```sh
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev

# Build/package (current local debug cache: screenshots+upload ON)
cmake --build build/ps3-openxray5 --target ps3_demo -j 8
pkg -l openxray/bin/ppc64/Release/ps3_demo.pkg | grep EBOOT

# Fetch logs/PNGs from the PS3 (last 3 snapshots kept)
tools/ps3-fetch.py
# Manual package upload
tools/ps3-upload-pkg.py openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg

# Normal/public configure: leave XRAY_PS3_SCREENSHOTS and
# XRAY_PS3_PKG_UPLOAD OFF (CMake defaults).
```

### Settled, do not re-open

- Culling: off by step 38 (winding test showed culling buys nothing for the
  current scene); cull probe removed in step 58.
- MT11 multi-window LOD is 100 % coarsest at the old orbit; deferred until a
  closer camera makes it measurable.
- Tree wind displacement deferred after step-48 A/B; need >=1 px motion.
- Leaf colour, poplar mip clamp, sky cube orientation and engine half-box sky
  warp are settled (steps 30-34, 36, 50-54).
- `lightplanes` fog and strict/non-strict transparent order are settled
  (steps 55-56); refraction has no input in `l01_escape` (step 57).
- Host tests: `dds-selftest` 111/0, `geom-selftest` all pass,
  `screenshot-selftest` all pass, `ps3-fetch.py --self-test` pass,
  `ps3-upload-pkg.py --self-test` pass.

## 2026-12-23 - Milestone 6, step 60: close-zoom draw budget measured on the host

The step-59 pad camera can zoom to `0.08 x extent`, inside the level, and the
measured cost there was ~4.7 k draws / 2.19 M triangles (13-20 fps). The old
frustum measurement (steps 23-24) was at the `1.10 x` orbit, where the whole
level fit in the view, so it could not say whether a view-frustum test would
pay now. This step adds the shared culling math and the host budget model
first, with no draw-path change.

### What changed

- `ps3/geom/level_format.{h,cpp}`: shared `Frustum`,
  `frustum_from_view_projection()` (Gribb/Hartmann extraction, normalised
  planes, OpenGL-style clip depth as used by `mat4_perspective`) and
  `frustum_sphere_outside()`. No PSL1GHT dependency; host-testable.
- `tools/geom-selftest.cpp`: `test_frustum()` checks inside/behind/far/side
  points, a sphere crossing a plane, and the near plane specifically
  (`row3 + row2`, not `row2` alone). All checks pass.
- `tools/level-verify.cpp`: `build_demo_groups()` / `demo_budget()` mirror the
  demo draw path (MT0 SSA + coalesced runs, transparent MT0 items, MT2 per
  visual + LOD, per-instance trees with the 2,000 m cap, transparent item
  accounting) and print the close-zoom budget with and without the shared
  sphere frustum test. The model matches the step-59 hardware log at the
  rounded log state (`0.08 x`, height 0.38, azimuth -18.5) to within ~1 %:
  model 4,670 draws / 2,185,312 tris vs log 4,695 / 2,191,480.

### Measured budget (1280x720, FOV 60, sphere frustum)

| camera | frustum | draws | triangles | kept trees | SSA cut | frustum cut |
|---|---|---:|---:|---:|---:|---:|
| orbit 0.45, az 0, h 0.45 | off | 1,068 | 655,646 | 488 | 5,276 | 0 |
| orbit 0.45, az 0, h 0.45 | sphere | 1,053 | 638,998 | 488 | 5,276 | 205 |
| orbit 1.10, az 0, h 0.45 | off | 49 | 7,984 | 0 | 7,703 | 0 |
| orbit 1.10, az 0, h 0.45 | sphere | 49 | 7,984 | 0 | 7,703 | 0 |
| zoom 0.08, az -18.5, h 0.38 | off | 4,670 | 2,185,312 | 3,850 | 1,130 | 0 |
| zoom 0.08, az -18.5, h 0.38 | sphere | 2,469 | 1,157,027 | 1,896 | 1,130 | 3,410 |
| zoom 0.08, az 0, h 0.08 | sphere | 2,655 | 1,200,576 | 2,053 | 1,141 | 3,240 |
| zoom 0.08, az 90, h 0.08 | sphere | 2,730 | 1,339,503 | 2,066 | 1,081 | 2,948 |
| zoom 0.08, az 180, h 0.08 | sphere | 1,991 | 809,358 | 1,499 | 669 | 4,575 |
| zoom 0.08, az 270, h 0.08 | sphere | 2,654 | 1,179,001 | 2,134 | 797 | 3,509 |

- Frustum culling removes ~47 % of close-zoom draws and triangles (about
  36-58 % of triangles across the four azimuths); it is a no-op at 1.10 x and
  only a ~1-2 % trim at the default 0.45 orbit, as expected.
- Trees are the remaining cost: 1,499-2,134 instances and 0.79-0.97 M
  triangles survive at close zoom. MT0 opaque runs can increase slightly when
  a culled range breaks a run (313 -> 337 at the log state).
- A bbox test was also measured in the scratch probe and saved at most a few
  visuals over the sphere test, so the cheaper sphere is enough.
- `level-verify`: 31 checks, 0 failures; `geom-selftest`, `dds-selftest`,
  `screenshot-selftest`, both Python helper self-tests all pass.

## 2026-12-23 - Milestone 6, step 61: per-draw sphere frustum culling in the demo

`ps3/demo/main.cpp`, `draw_frame()`: uses the shared
`ps3geom::frustum_from_view_projection()` once per frame and
`ps3geom::frustum_sphere_outside()` for every surviving MT2 visual, MT0 range,
tree instance and transparent item. The log line now reports
`<N> off frustum` between the SSA `too small` count and the tree-cap count.
`docs/ps3/DEMO.md` entry 23 records the shortcut, the host budget and its
replacement.

- Build: debug local cache (`XRAY_PS3_SCREENSHOTS=ON` trigger
  `frame:30,degree:90,degree:180`, `XRAY_PS3_PKG_UPLOAD=ON`).
  `ps3_demo.gnpdrm.pkg` **749,168 B** (+1,216 B), `USRDIR/EBOOT.BIN`
  **733,552 B** (+1,216 B); auto-uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`.
- Expected on the next console run: unchanged default orbit (~1,050 draws),
  and at close zoom about half the draws/triangles with a non-zero
  `off frustum` count; no visual change for geometry that was on screen.

### Hardware verification (2026-12-23, fetched snapshot 2026-12-23 16:27:34)

The uploaded package ran cleanly: pad connected, Start exited after 5,360
frames with `demo exiting with 0`; the `off frustum` field appears in every
frame report. The user reports the framerate feels solid.

- The close-zoom view is now **23.6-30.0 fps** (was 13-20 fps), with
  **1,553-3,404 draws / 0.78-1.67 M triangles** and **2.3-4.6 k visuals
  culled by the frustum** per frame. Examples from the log:
  - `0.08 x`, az 59.7, h 0.45: 23.8 fps, 2,721 draws, 1,349,022 tris,
    1,130 SSA cut, 2,904 frustum cut.
  - `0.08 x`, az 145.6, h 0.05: 23.7 fps, 2,005 draws, 814,161 tris,
    665 SSA cut, 4,568 frustum cut.
  - `0.08 x`, az 310.7, h 0.05: 29.5 fps, 2,597 draws, 1,133,913 tris,
    923 SSA cut, 3,552 frustum cut.
  - `0.08 x`, az 374.7, h 0.05: 30.0 fps, 2,904 draws, 1,378,922 tris,
    1,143 SSA cut, 2,884 frustum cut.
  - A reset toward the default `0.45 x` orbit reported 47.5 fps / 1,320 draws
    / 866,518 tris in a window that also contained camera movement.
- Draw/triangle counts and `off frustum` counts match the host model's order
  of magnitude (the exact log states are rounded and sampled at report time).
- Fetched screenshots (`frame_30`, `degree_90`, `degree_180` in the new
  snapshot) show no missing geometry; `degree_90`/`180` were taken while the
  user had zoomed in, and the scene still renders intact.
- Caveat for future varied-camera runs: `draw_us`/`draw_frames` and `flip_us`
  are accumulated for the whole run and not reset in the 5 s report block
  (only `frames`/`last_report` reset), so the `draw loop`/`timing` ms figures
  drift toward a cumulative average after the first report. FPS is per
  window and is the number to use here; the first report (before zooming)
  was 6.44 ms draw / 15.02 ms flip at 36.6 fps. A one-line reset there would
  make future timing lines per-window.

## 2026-12-23 - Milestone 6, step 62: per-report-window timing reset

The step-59 varied-camera run exposed that only `frames`/`last_report` reset
in the 5 s report block; `draw_us`, `flip_us` and `draw_frames` accumulated over
the whole run, so the `draw loop`/`timing` milliseconds drifted toward a
cumulative average. They now reset with the window, matching the FPS numbers.
Included in the step-63 package; hardware verification pending with that run.

## 2026-12-23 - Milestone 6, step 63: terrain diffuse detail from the R1 lmap_dt pass

The terrain is one 2048x2048 albedo plus lightmap; the SDK's texture
description for `terrain\terrain_escape` (`rawdata/textures/terrain/
terrain_escape.thm`) carries `ttTerrain`, `flDiffuseDetail`,
`detail_name detail\detail_grnd_grass` and `detail_scale 144.0`. R1's
`lmap_dt.vs`/`lmap_dt.ps` implements the detail layer as:

    dt_params = (scale, scale, scale, 1 / r__dtex_range), r__dtex_range = 50
    d = distance(world, eye) * dt_params.w; dtl = min(d*d, 1)
    dt_mul = 1 - dtl; dt_add = 0.5 * dtl
    detail = tex2D(s_detail, tc * dt_params.xy) * dt_mul + dt_add
    final = (light * base * 2) * detail * 2

### What changed

- `ps3/demo/main.cpp`: terrain entries (`terrain\terrain_escape`, the four
  `levels\escape_*` shader entries) set `Draw::detail`; the level vertex
  program gets per-frame `eye_position` and per-draw `detail_params`
  (scale 144, enabled flag, 1/50 range). `detailMap` is bound to sampler unit 3
  once per frame; `upload_detail_texture()` loads
  `detail\detail_grnd_grass.dds` through `$game_textures$` (2048x2048 DXT1,
  12 mips, 2,796,216 B stored / 4,198,400 B RSX layout = 4,004 KiB) outside
  `g_textures`, falling back to the neutral grey page if missing. Non-detail
  draws get `dt_mul = 0, dt_add = 0.5` (`detail * 2 = 1`), and the fragment
  branch skips the detail fetch entirely when `dt_mul == 0`, so the 60 fps
  default orbit should not pay a sample.
- `ps3/demo/shaders/demo.vcg` / `demo.fcg`: per-vertex distance/fade terms
  from `eye_position` and `detail_params`, `TEXCOORD3` detail UV and
  `TEXCOORD4` fade; fragment multiplies by `detail * 2` after the alpha test,
  before fog. Blobs regenerated with `tools/ps3-shaders.sh` (Steam Runtime
  libCg): `demo_vpo` 448 -> **736 B**, `demo_fpo` 640 -> **848 B**.
- `docs/ps3/DEMO.md` entry 24 records the shortcut (one material, fixed
  derived `.thm` values; 207 of 303 level textures have detail associations
  in the SDK, 28 distinct detail maps, not loaded yet).
- Host tests: `geom-selftest`, `dds-selftest` pass.
- Debug package: `ps3_demo.gnpdrm.pkg` **750,896 B** (+1,728 B), `USRDIR/EBOOT.BIN`
  **735,280 B** (+1,728 B); auto-uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`.

### Hardware check pending

Run the uploaded package, zoom in with the pad (detail fades to neutral past
50 m, so the default orbit should look unchanged), then fetch the log/PNGs:
expect `shaders: ... units diffuse 0, sun 1, hemi 2, detail 3`, a `detail:`
line with the texture's RSX offset and `scale 144, range 50 m`, per-window
`draw loop`/`timing` ms, and visible high-frequency ground texture close up.

## 2026-12-23 - Milestone 6, step 64: terrain detail was loaded but invisible; demo fade range

Fetched the step-63 run (snapshot 16:45:19). Both step-62 and the detail upload
worked on hardware:

- `shaders: vp microcode 352 bytes, fp microcode 496 bytes`
- `shaders: attributes ... units diffuse 0, sun 1, hemi 2, detail 3`
- `detail: detail\detail_grnd_grass.dds 2048x2048 DXT1, 12 mips, 4198400 bytes
  (2796216 stored), pitch 4096, RSX offset 71635968, scale 144, range 50 m
  ($game_textures$)`
- Per-window timing now resets: first report 36.8 fps / 4.78 ms draw / 14.42 ms
  flip, later close-zoom windows 22-30 fps / 24-28 ms draw (step 62 verified).
- The user reported the terrain did not look changed.

### Why it was invisible

The shader path was active, but the engine's `r__dtex_range = 50 m` is tuned
for a ~1.7 m player eye. The pad-orbit camera is much higher and looks at the
level centre; a host probe over the real terrain vertices (48,731 terrain
vertices) shows the visible ground distances at the close-zoom camera states:

| camera | visible terrain verts | <50 m | <100 m | <250 m | <500 m | nearest |
|---|---:|---:|---:|---:|---:|---:|
| 0.08 x, az 0, h 0.05 | 20,365 | 104 | 638 | 6,115 | 15,041 | 14.7 m |
| 0.08 x, az 90, h 0.05 | 28,272 | 45 | 455 | 4,671 | 16,386 | 35.7 m |
| 0.08 x, az 180, h 0.05 | 19,943 | 99 | 573 | 4,605 | 15,886 | 5.8 m |
| 0.08 x, az 229, h 0.05 | 24,840 | 10 | 542 | 5,339 | 15,275 | 46.4 m |
| 0.08 x, az 180, h 0.18 (step-63 `degree_180`) | 19,858 | 0 | 296 | 4,434 | 15,821 | 60.0 m |
| 0.45 x default orbit | 48,721 | 0 | 0 | 0 | 0 | 862.8 m |

So with the 50 m engine range almost every visible terrain pixel was already
at or past the fade-out, and the screenshot at the `degree_180` trigger had
zero detail because its nearest visible terrain was 60 m away.

### Fix (step 64)

- `ps3/demo/main.cpp`: cumulative `detail_params.w` is now
  `1 / (extent * kDetailRangeFactor)` with `kDetailRangeFactor = 0.2` (~484 m
  for `l01_escape`), documented as a demo scale of the engine's `r__dtex_range`
  like the entry-19 fog distance. Default 0.45 orbit (nearest terrain ~863 m)
  stays completely neutral; close zoom now covers ~80 % of the visible terrain
  within the detail range.
- Added load-time logs: `detail: N of M level draws use the terrain detail
  pass` and `detail: demo fade range 483.5 m (0.2 x extent; engine
  r__dtex_range 50 m)`.
- Build: debug package `ps3_demo.gnpdrm.pkg` **751,024 B** (+128 B),
  `USRDIR/EBOOT.BIN` **735,408 B** (+128 B); auto-uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`; hardware visual check pending.

### Hardware verification (step 64, 2026-12-23 snapshot 17:02:35)

- `detail: detail\detail_grnd_grass.dds 2048x2048 DXT1, 12 mips, 4198400 bytes
  (2796216 stored), pitch 4096, RSX offset 71635968, scale 144, engine range
  50 m`
- `detail: 126 of 751 level draws use the terrain detail pass`
- `detail: demo fade range 483.5 m (0.2 x extent; engine r__dtex_range 50 m)`
- Default orbit is unchanged at **59.9 fps** (1,140 draws / 739,283 triangles,
  draw loop 3.42-4.17 ms, flip 12.4-16.1 ms at 60 fps reports). The union of
  close-zoom views spans **19.3-30.0 fps / 0.98-1.67 M triangles / 2.1-3.2 k
  draws** (draw loop 16.8-35.5 ms); the extra detail fetch is active on the
  near terrain and the default orbit does not sample it.
- User feedback: the terrain now shows visible detail and is easier to look at,
  so the R1 `lmap_dt` detail pass is verified. The terrain still looks
  "mish-mashed" in places: it is still the single 2048x2048
  `terrain\terrain_escape` albedo plus one lightmap, not the engine's layered
  terrain materials; the detail fade range is no longer the blocker.

## 2026-12-23 - Milestone 6, step 65: textures.ltx detail-association parser (host)

The R1 detail pass (step 63/64) was hardcoded to terrain. The engine's generic
association table is `gamedata/textures/textures.ltx` `[association]` (the
text form `CTextureDescrMngr::LoadLTX` reads); the SDK copy has 970 entries
with `usage[diffuse]` / `usage[diffuse_or_bump]`. Added the shared,
xrCore-free parser:

- `ps3/geom/level_textures.{h,cpp}`:
  - `normalize_texture_name()` (case, `\` separators, `.dds` suffix);
  - `parse_detail_associations()` keeps only entries whose usage contains
    `diffuse` (bump-only skipped), parses the scale, normalizes keys/detail
    names, tolerates comments/CRLF/BOM and skips malformed lines; returns an
    error only when no `[association]` section / no usable entries.
- `tools/geom-selftest.cpp` checks both diffuse usages, bump-only skipping,
  bad lines, BOM/CRLF, other sections and the no-section failure.

Host measurement against the SDK table and the demo's 303 used textures:
- 207 diffuse-detail associations (201 MT0/MT2 + 6 tree textures); 28 distinct
  detail maps (26 level-pass maps + `trees\trees_det1/2`).
- 26 level-pass detail maps: **14.67 MiB** stored DDS data / **22.09 MiB**
  (22,623 KiB) RSX linear layout (the RSX layout pads every mip row to the
  level-0 pitch); 27 uploaded maps including a `trees_det1` association used
  by a level prop: 22.16 MiB; all 28 including unused `trees_det2`: 22.66 MiB.
  Scales used: 1, 2, 3, 4, 6, 8, 12, 144.
- The tree shader has its own R1 detail variant (`tree_wave_dt.vs`); the demo
  tree pass does not sample detail yet, so step 66 uploads only the 26
  level-pass maps and leaves tree detail for a later step.
- `geom-selftest`: all checks pass.

## 2026-12-23 - Milestone 6, step 66: generic diffuse detail from textures.ltx

`ps3/demo/main.cpp` now reads `$game_textures$/textures.ltx` at level load
(`load_detail_associations`), builds the per-shader `detail_texture`/scale
arrays from the shared parser, and uploads the detail maps for the MT0/MT2
shader entries that carry a diffuse association. `Draw` and `TransparentItem`
carry `detail_texture` + `detail_scale` instead of the terrain boolean; the
draw loop binds the unit-3 map and updates `detail_params` when the material
changes. If `textures.ltx` is missing the built-in terrain association
(`terrain\terrain_escape` -> `detail\detail_grnd_grass`, scale 144) is seeded
so the terrain detail path still works; a missing detail texture binds the
neutral page (factor exactly 1). Tree detail (`trees_det1/2`, 6 associations)
is deliberately left for later because the tree pass has its own shader pair.

- Host/selftest fix: ppu-g++ 7.2.0's libstdc++ lacks `std::strtof`; the parser
  uses `std::strtod` instead (host `geom-selftest` still passes).
- Debug package: `ps3_demo.gnpdrm.pkg` **762,096 B** (+11,072 B over step 64),
  `USRDIR/EBOOT.BIN` **746,480 B** (+11,072 B); auto-uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`.
- New logs to check on the next run:
  - `detail: textures.ltx parsed, N diffuse associations`
  - one `detail: <path> ... RSX offset ...` line per uploaded detail map
  - `detail: 27/27 detail textures uploaded for 254 of 396 level shader
    entries (about 22,687 KiB RSX), 0 missing`
  - `detail: N of 751 level draws carry a diffuse detail association`
  - `detail: demo fade range 483.5 m ...`
- Hardware check pending: default orbit should stay 59.9 fps, close zoom should
  show detail on concrete/metal/wood/brick/stucco/props as well as terrain, and
  memory should stay within the 256 MiB RSX budget (the 27 maps are 22.16 MiB,
  replacing the old single 4.0 MiB terrain map: net +18.2 MiB).


### Hardware verification (step 66, 2026-12-23 snapshot 17:27:37)

- `detail: textures.ltx parsed, 970 diffuse associations`
- 27 detail maps loaded from `$game_textures$` (26 level maps + `trees_det1`
  referenced by a level prop), `0 missing`:
  `detail: 27/27 detail textures uploaded for 254 of 396 level shader entries
  (22687 KiB RSX), 0 missing`. All RSX offsets allocated, no OOM; the old 4.0
  MiB terrain detail map was replaced by the set, net +18.2 MiB.
- `detail: 494 of 751 level draws carry a diffuse detail association`
  (the remaining draws have no association in `textures.ltx` or are
  transparent/missing maps).
- `detail: demo fade range 483.5 m (0.2 x extent; engine r__dtex_range 50 m)`
- Run completed cleanly (5,135 frames, exit 0); screenshots fetched, scene
  intact. The user's full run was at close zoom (the first 5 s window already
  contains pad zoom), 35 reports: **17.7-33.9 fps**, average 29.1, 1,796-2,903
  draws, 0.75-1.51 M triangles, **668-748 texture binds** per frame (up from
  415-475 with terrain detail only, as expected from per-material detail map
  switches), draw loop 9.73-30.48 ms. No clean default-orbit 60 s baseline was
  captured in this session.


### Hardware verification (default orbit, 2026-12-23 snapshot 17:32:06)

A second run left the pad untouched for the whole 60 s auto-orbit, specifically
to re-check the default orbit with the generic detail set:

- 2,156 frames / 60 s (35.9 average); 11 five-second reports, 19.5-51.9 fps,
  matching the pre-existing flip/vsync pattern: draw loop **4.68-5.15 ms**,
  flip 13.34-28.39 ms (30 fps reports are ~33.4 ms windows with ~28 ms flip;
  the 47-52 fps reports flip 14.46-16.24 ms).
- 1,084-1,414 draws, 0.65-0.98 M triangles, **624-660 texture binds**
  (376-418 with terrain-only detail), no culling surprises; exit 0.
- Compared with the terrain-only default-orbit baseline (draw loop 3.42-4.17 ms),
  the generic detail set adds ~0.9-1.2 ms of CPU draw loop from the per-material
  detail binds/fetch, still far below the 16.7 ms frame; all 27/27 maps remain
  loaded with 0 missing and no OOM. Default-orbit screenshots (`frame_30`,
  `degree_90`, `degree_180`) fetched and intact.

## 2026-12-23 - Milestone 6, step 67: tree bark detail from R1 tree_wave_dt

The tree pass now implements the R1 detail step from `tree_wave_dt.vs` +
`vert_dt.ps` for bark materials that `textures.ltx` maps to
`trees\trees_det1/2` (scale 2.0):

- `ps3/demo/shaders/tree.{vcg,fcg}`:
  - vertex program takes `eye_position` and `detail_params`, computes the
    same `calc_detail(world)` fade as the level pass from the model matrix
    world position (wind still deferred), emits `TEXCOORD3` detail UV and
    `TEXCOORD4` fade terms;
  - fragment sampler `detailMap` multiplies the lit base
    `(t_base * COLOR0 * 2)` by `detail * 2` after the alpha test, with the
    same `dt_mul == 0` fetch-skip branch; non-detail trees arrive with
    `(dt_mul, dt_add) = (0, 0.5)` (factor exactly 1).
- `ps3/demo/main.cpp`: `upload_detail_textures()` now includes all
  `is_drawn_type` shaders (MT0/MT2 + MT7/MT11), so the last bark map
  `trees\trees_det2` is uploaded (28 maps total); `TreeDraw` carries
  `detail_texture`/`detail_scale` from the shader association; the tree pass
  sets `eye_position`, switches the tree vertex-program `detail_params` and
  binds the tree detail sampler unit per material. `init_shaders()` resolves
  `g_tree_eye_position_const`, `g_tree_detail_params_const` and
  `g_tree_detail_unit` and logs them; the transparent level pass resets its
  own detail state after the tree pass.
- Tree material log: `trees: N of 4510 instances carry a diffuse detail
  association` and the detail summary now expects `28/28` maps (`23,201 KiB`
  RSX), 0 missing.
- Shader blobs regenerated with `tools/ps3-shaders.sh`: `tree_vpo` 1,184 ->
  **1,552 B**, `tree_fpo` 528 -> **720 B**; demo/sky blobs unchanged.
- Debug package: `ps3_demo.gnpdrm.pkg` **762,672 B** (+576 B), `USRDIR/EBOOT.BIN`
  **747,056 B** (+576 B); auto-uploaded to
  `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`.
- Host `geom-selftest` passes; hardware check pending (expect `trees: ...`
  detail line, `units diffuse 0, detail 1` in the tree shader line,
  `28/28 detail textures uploaded`, and bark detail visible close up on the
  trunk models).

### Hardware verification (step 67 default orbit, 2026-12-23 snapshot 17:43:11)

Untouched 60 s default-orbit run with the tree detail pass:

- `shaders: tree vp microcode 736 bytes, fp 416 bytes; ... units diffuse 0,
  detail 1`
- `detail: 28/28 detail textures uploaded for 292 of 396 level shader entries
  (23200 KiB RSX), 0 missing` (`trees_det2.dds` 525,312 B / 0.5 MiB added)
- `trees: 2416 of 4510 instances carry a diffuse detail association`
- 1,892 frames / 60 s (31.5 avg), 11 reports 19.7-46.2 fps, pre-existing
  flip/vsync pattern (flip 17.01-28.48 ms); 1,085-1,415 draws, 0.65-0.98 M
  triangles, 631-667 texture binds.
- Draw loop **4.55-5.04 ms** vs step 66's 4.68-5.15 ms: the tree detail path
  adds no measurable CPU draw-loop cost at the default orbit (the frame-rate
  differences are the flip/vsync pattern). Exit 0; default-orbit screenshots
  intact. Close-zoom tree-detail check still pending.

### Hardware verification (step 67 close-zoom orbit, 2026-12-23 snapshot 17:51:57)

The user ran the requested close-up orbit (zoom to `0.08 x`, height `0.05`,
manual orbit + Square auto-orbit; Start exit after 4,363 frames, exit 0):

- `shaders: tree vp microcode 736 bytes, fp 416 bytes; ... units diffuse 0,
  detail 1`; `detail: 28/28 detail textures uploaded ... 23,200 KiB RSX, 0
  missing`; `trees: 2416 of 4510 instances carry a diffuse detail association`
- 40 reports: **12.8-29.2 fps** (avg 21.8), 1,804-2,955 draws, 0.74-1.44 M
  triangles, **683-766 texture binds** per frame, draw loop 12.76-43.04 ms,
  flip 6.90-20.10 ms. With the generic detail pass alone (step 66 close-zoom
  snapshot) the range was 17.7-33.9 fps avg 29.1, 668-748 binds; the tree pass
  adds ~20 binds and the bark detail fetch, and this run's orbit spent more
  time among the dense close trees (different path/duration, not a controlled
  A/B).
- Fetched `degree_90` and `degree_180` close-up screenshots: tree cards and
  trunks render intact with no missing textures; `frame_30` default-orbit shot
  intact as well.

## 2026-12-23 - Milestone 6, step 68: tree draw/bind budget measured on the host

Before changing the tree path, measured the static-batching option on the real
`l01_escape` tree data (all 4,510 MT7/MT11 instances, 176 models; 0 models
have more than one shader/material, and every coarsest-window index is below
its `num_verts` - 0 bad indices). Instance vertices can be compacted to the
coarsest MT11 window's `num_verts` (MT7 uses its full `v_count`): **2,337,802
vertices** across all instances. At a 32-byte baked vertex layout (world pos
3f + diffuse uv 2f + prelit colour 3f) that is 71.3 MiB for every instance;
a 32 MiB budget selects the 94 highest draw-savings/MiB models (3,722
instances). The budget covers vertices; the per-instance u16 baked indices
add extra (the 16 MiB selection below is 3,022 instances / 1,068,276 indices
= 2,086 KiB, not the 1.1 MiB unique-model tree index buffer).

Predicted per-instance culling + coalesced runs (the same SSA/frustum tests
as now, one draw per contiguous run of visible instances in Morton order):

| budget | default orbit tree draws | close 90 | close 180 | close 0 |
|---|---:|---:|---:|---:|
| none (current) | 488 | 2,070 | 1,495 | 2,046 |
| 8 MiB | 401 | 1,298 | 937 | 1,214 |
| 16 MiB | 399 | 940 | 643 | 828 |
| 24 MiB | 262 | 763 | 506 | 651 |
| 32 MiB | 216 | 642 | 428 | 599 |
| 48 MiB | 149 | 429 | 343 | 476 |
| 64 MiB | 94 | 272 | 274 | 333 |

Triangle counts are unchanged by run coalescing (default 0.33 M, close
0.56-0.93 M tree triangles); only draw calls/binds fall. Current RSX use is
about 184.5 MiB of 256 (geometry 50.5 + textures 100.2 + detail 22.7 + sky
0.75 + display 10.5). A 32 MiB vertex budget plus ~2.5 MiB of indices would
leave ~37 MiB RSX free; the actual 16 MiB step below adds 16,348 KiB vertices
+ 2,086 KiB indices and leaves ~53 MiB free. Proposed step 69: bake the top 32 MiB of models into one
static vertex/index buffer with precomputed R1 lighting, add a small
`tree_baked.vcg` vertex program that reuses the existing `tree.fcg`, and draw
visible runs per model (material binds once per model group); unbaked models
stay on the current per-instance path. This is a memory/architecture decision
(32 MiB RSX + a new shader pair member), so it waits for confirmation.

## 2026-12-23 - Milestone 6, step 69: static tree bake (16 MiB) + run coalescing

Chosen after the user rejected the 32 MiB budget as too much memory: use a
**16 MiB** baked-vertex budget (~6 % of RSX, leaving ~55 MiB free), which
still targets the high-value small tree/prop models.

### What changed

- `ps3/demo/shaders/tree_baked.vcg` (new): world-space baked tree vertex
  program; inputs position/UV/prelit colour (stride 32), uniforms mvp,
  fog_plane, eye_position, detail_params; outputs the same varyings as
  `tree.vcg` so `tree.fcg` is reused unchanged. `tools/ps3-shaders.sh`
  regenerates `tree_baked_vpo` (752 B blob); `demo_shaders.c` updated.
- `ps3/demo/main.cpp`:
  - `TreeModel.compact_v` = highest coarsest-window index + 1; `TreeDraw`
    carries `model_index`; `BakedTreeInstance`/`BakedTreeGroup` hold baked
    index ranges and material state.
  - load-level bake: group instances by model, skip <2 instances or
    inconsistent materials, rank by `(instances-1)/(vertex_bytes +
    index_bytes)`, greedily select within 16 MiB of vertices; sort each
    selected model's instances by XZ Morton key; split into chunks of
    <=65,535 vertices; transform positions/normals and compute R1 flora
    lighting (`L_unpack + L_hemi + L_sun + ambient`) on the PPU into the
    32-byte vertex buffer + u16 index buffer; upload both to RSX; remove
    baked instances from the unbaked tree list and sort groups by material.
  - draw loop: unbaked trees keep their existing pass; baked groups load
    `g_tree_baked_vpo`, still run per-instance SSA/distance/frustum culling,
    coalesce contiguous visible instances into one indexed draw per run, and
    bind texture/detail/alpha state once per group. The tree fragment
    constants are initialized if either unbaked or baked trees exist.
  - `init_shaders()` resolves the baked program constants (`mvp`, `fog_plane`,
    `eye_position`, `detail_params`) and attributes (`vertexPosition`,
    `vertexTexCoord`, `vertexColor`), logging `shaders: tree baked vp ...`.
- Host: `geom-selftest` passes; package debug build: `ps3_demo.gnpdrm.pkg`
  **779,120 B** (+16,448 B), `USRDIR/EBOOT.BIN` **763,504 B** (+16,448 B).
  Logs: `shaders: tree baked vp microcode ...; attribs position 0 texcoord 8
  color 9`, `tree bake: N groups, N instances, ... KiB vertex + ... KiB index
  of 16384 KiB budget`, `trees: N unbaked instances, N baked instances in N
  groups`.

### Hardware verification (step 69 default orbit, 2026-12-23 snapshot 18:29:51)

- `shaders: tree baked vp microcode 368 bytes; attribs position 0 texcoord 8
  color 9`
- `tree bake: 79 groups, 3022 instances, 523147 vertices (16348 KiB),
  1068276 indices (2086 KiB); 16348 KiB vertex + 2086 KiB index of 16384 KiB
  budget` (16,348 KiB = 15.96 MiB + 2.04 MiB indices = 18.0 MiB total; actual
  RSX headroom ~53 MiB, corrected from the initial estimate of <=1.1 MiB
  indices, which counted unique model indices rather than per-instance ones).
- `trees: 1488 unbaked instances, 3022 baked instances in 79 groups`
- 60 s untouched default orbit: 1,923 frames, exit 0, 11 reports 23.7-48.8 fps
  (avg 32.3), 1,106-1,393 draws, 0.69-0.95 M triangles, 634-663 texture binds,
  draw loop **4.21-4.69 ms** (step 67: 4.55-5.04 ms, step 66: 4.68-5.15 ms),
  flip 16.20-28.84 ms (same pre-existing vblank/flip pattern). Default-orbit
  frames/colour are intact (frame_30 / degree_90 / degree_180 screenshots
  fetched). Close-zoom run still pending for the larger tree-draw reduction.


### Hardware verification (step 69 close-zoom orbit, 2026-12-23 snapshot 18:41:50)

Close-up orbit run (zoom to 0.08 x, height 0.05, manual + Square auto-orbit,
Start exit after 2,186 frames, exit 0):

- Same bake log: `79 groups, 3022 instances, 523147 vertices (16348 KiB),
  1068276 indices (2086 KiB)`; `1488 unbaked instances`.
- 20 reports: **13.6-28.1 fps** (avg 21.8), 2,012-2,872 draws, 0.85-1.38 M
  triangles, 692-778 texture binds, **draw loop 4.97-14.44 ms** (step 67
  close-zoom was 12.76-43.04 ms with the same fps range/average), flip
  16-20 ms; the FPS remains bounded by the pre-existing vblank/GPU pattern
  while the CPU draw loop dropped substantially. Fetched close-up screenshots
  intact.
- The 16 MiB budget catches the small props/trunks (79 models); the remaining
  1,488 unbaked instances are mostly larger leaf models and stay per-instance.
  `docs/ps3/IDEAS.md` now keeps the memory-reclaim / performance portfolio,
  including rebuilding the original tree buffers for unbaked models (~0.75 MiB
  with this selection, up to 11.7 MiB if all models are baked), compacting the
  baked vertex format, lazy detail/texture residency and render-target budgets.

## 2026-12-23 - Handoff after step 69 (next session)

State for a fresh session. Work on `ps3-demo`; `master` and the `openxray`
submodule pointer remain as handed over below.

### Current state

- Public repo: https://github.com/Yrikonchik/xray-ps3 (default branch
  `ps3-demo`; `master` is the proper-port branch).
- Fork: https://github.com/Yrikonchik/xray-16, `ps3` branch at **`52056ded3`**
  (unchanged).
- Branches:
  - `ps3-demo` **`a9c3953`** (pushed; this handoff commit is on top of it),
  - `master` **`624ac74`** (matches `origin/master`; note it does not contain
    the newer shared `ps3/geom`/`tools` work accumulated on `ps3-demo` in
    steps 60-69 - see consolidation item below),
  - `ps3-rsx-cgc` **`e38ae1c`** (stub branch, untouched).
- Working tree clean; submodule pointer unchanged.
- Local `build/ps3-openxray5` is the debug cache:
  `XRAY_PS3_SCREENSHOTS=ON` (`frame:30,degree:90,degree:180`) and
  `XRAY_PS3_PKG_UPLOAD=ON` (`192.168.0.103:/dev_hdd0/packages`). CMake
  defaults remain OFF; a public/off build needs re-measuring.
- Current debug package: `ps3_demo.gnpdrm.pkg` **779,120 B**,
  `USRDIR/EBOOT.BIN` **763,504 B**.
- Hardware last runs: default orbit snapshot 18:29:51 and close-up orbit
  18:41:50, both exit 0 and fetched. Default orbit: 1,923 frames/60 s (avg
  32.3 fps, pre-existing vblank/flip pattern), 1,106-1,393 draws, 0.69-0.95 M
  tris, 634-663 binds, **draw loop 4.21-4.69 ms**. Close-up: 2,186 frames,
  13.6-28.1 fps (avg 21.8), 2,012-2,872 draws, 0.85-1.38 M tris, 692-778 binds,
  **draw loop 4.97-14.44 ms** (down from 12.76-43.04 ms before the tree bake).
- RSX ledger after step 69: **~203 MiB used / ~53 MiB free of 256** (level
  geometry 50.5, level textures 100.2, detail maps 22.7, sky 0.75, display
  10.5, tree bake 16,348 KiB vertices + 2,086 KiB indices = ~18 MiB).
  `docs/ps3/IDEAS.md` is the memory-reclaim/performance ideas portfolio
  (tree-buffer rebuild for unbaked models, 24 B baked vertex, lazy
  detail/texture residency, render-target budgets, etc.). Do not implement
  those speculatively.

### Done (steps 60-69)

- **60-61:** shared frustum plane/sphere math (`ps3/geom/level_format.*`),
  geom-selftest, level-verify close-zoom budget; demo per-draw sphere frustum
  culling (MT2/MT0 ranges/trees/transparent), `off frustum` log field.
- **62:** fixed per-report-window timing reset (`draw_us`/`flip_us`/
  `draw_frames` now reset with the 5 s report).
- **63-64:** R1 `lmap_dt` terrain diffuse detail (`detail\detail_grnd_grass`,
  scale 144, engine r__dtex_range 50); demo fade range scaled to
  0.2 x extent (~484 m) so orbit camera sees it; default orbit neutral.
- **65-66:** shared `textures.ltx` `[association]` parser
  (`parse_detail_associations`, `normalize_texture_name`, geom-selftest);
  generic diffuse detail for MT0/MT2 (28/28 maps, 23,200 KiB RSX, 494 of 751
  draws); terrain fallback if ltx missing; ppu fix uses `strtod` not `strtof`.
- **67:** tree bark detail from R1 `tree_wave_dt`/`vert_dt` (`trees_det1/2`,
  scale 2.0, tree shader own `detailMap` unit 1, 2,416/4,510 instances).
- **68-69:** host-measured static tree bake; 16 MiB vertex budget (32 MiB
  rejected as too much memory): 79 model groups / 3,022 baked + 1,488 unbaked
  instances, 16,348 KiB vertices + 2,086 KiB indices; Morton-ordered
  contiguous visible runs with per-instance SSA/frustum culling preserved;
  new `tree_baked.vcg` (368 B microcode / 752 B blob) reusing `tree.fcg`;
  default-orbit and close-zoom hardware runs recorded; `docs/ps3/IDEAS.md`
  portfolio written; README layout row updated.

### Next chosen: player camera

The user chose a **player/free camera** as the next feature (after
the visual/detail/tree-perf work). Suggested split to keep steps small:
1. Host/design small: define camera modes and input map; keep the untouched
   default orbit exactly as-is (screenshots/auto-exit unchanged). Add a
   toggleable free/player camera driven by the existing pad code, camera
   position/yaw/pitch, movement speed, height clamp/ground inspection, and a
   clean mode/position log. Preserve `Cross` reset / `Start` exit behavior.
2. Hardware verification: test default orbit (untouched), free/player camera
   near the level (ground/bark/terrain detail inspection), and exit; record
   before/after no visual regression in default orbit. Avoid full collision/
   physics; keep the camera a documented `// PS3-DEMO:` shortcut in DEMO.md
   unless shared camera math belongs on master first.

Other options still open: milestone-6 subsystem split plan (audio/A-Life/game
loop), consolidation of shared `ps3/geom`+`tools` work onto `master` (currently
`master` is behind `ps3-demo` in shared code even though `BRANCHES.md` says
shared work lands there first), and the memory reclaim portfolio in IDEAS.md.

### Useful commands

```sh
export PS3DEV=/usr/local/ps3dev PSL1GHT=/usr/local/ps3dev
export PATH="$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin:$PATH"
cmake --build build/ps3-openxray5 --target ps3_demo -j 8
pkg -l openxray/bin/ppc64/Release/ps3_demo.pkg | grep EBOOT
tools/ps3-fetch.py
tools/ps3-upload-pkg.py openxray/bin/ppc64/Release/ps3_demo.gnpdrm.pkg
```

Host tests: `geom-selftest` (build line in README), `dds-selftest`,
`screenshot-selftest`, `tools/ps3-fetch.py --self-test`,
`tools/ps3-upload-pkg.py --self-test`. Rebuild shaders with
`CG_LIB=<SteamLinuxRuntime>/usr/lib/x86_64-linux-gnu tools/ps3-shaders.sh`
(now also emits `tree_baked_vpo.vpo`).

### Settled, do not re-open

- Per-draw sphere frustum culling (steps 60-61), shared `level_format`
  frustum math.
- Terrain/detail fade is 0.2 x extent (~484 m); engine range 50 m is too short
  for the orbit camera; default orbit is neutral.
- Detail associations come from `$game_textures$/textures.ltx`; all 28 detail
  maps (22.66 MiB) are resident; tree detail uses tree shader unit 1.
- Tree static bake budget is **16 MiB** (32 MiB was rejected for RSX
  headroom); per-instance culling stays; close-zoom draw loop is no longer
  the dominant limit - the old vblank/GPU frame pattern is (step 19/48).
- Flip order / GPU-vs-flip investigation (steps 17-19): do not re-open as a
  quick fix.
- `docs/ps3/IDEAS.md` ideas are portfolio only; do not implement without a
  new measured step.

## 2026-12-23 - Milestone 6, step 70: pad-driven free/player camera

`ps3/demo/main.cpp` (marked `// PS3-DEMO: 70`, documented in `DEMO.md` 27) adds
a second camera mode on top of the step-59 orbit camera, with no shared code,
CMake, or memory changes (`CameraMode`/`FreeCamera` are ~40 B of PPU state):

- **Default orbit is unchanged**: untouched run keeps auto-orbit, 60 s
  auto-exit, screenshot triggers, `Cross` reset and `Start` exit. `Triangle`
  toggles free/player mode; `Triangle` again restores the saved orbit state.
- **Free/player input map**: left stick/D-pad horizontal move (yaw-relative),
  right stick yaw/pitch (pitch clamped +/-85 deg), R1/L1 up/down, R2/L2
  fast (x8)/slow (x0.25), `Cross` resets to spawn, `Start` exits. Movement is
  clamped to the drawable bbox plus a 5 % XZ margin; no collision/gravity/ground
  query. Mode/spawn and 1 Hz free-camera lines log position, yaw, pitch and
  inputs.
- **Spawn**: host-derived from the real `l01_escape` dump; nearest terrain
  vertex to the chosen point is `(-55.82, -3.25, 88.94)` (terrain y range
  -4.74..2.50 within 30 m, 299 vertices; trees at 2.9 m/4.0 m), eye 1.7 m above
  it at `(-55.8, -1.5, 88.9)`, facing +X (yaw -90 deg) toward the level centre.
- **Build**: debug package **782,384 B**, `USRDIR/EBOOT.BIN` **766,768 B**
  (was 779,120 / 763,504 B); auto-uploaded to `/dev_hdd0/packages`.

### Hardware verification

Fetched with `tools/ps3-fetch.py`:

- **Default orbit** (snapshot 19:12:26, `/dev_hdd0/tmp/ps3_demo.log`):
  `camera: mode orbit (default)`, controller connected with no manual input,
  **1,880 frames / 60 s**, exit 0. 1,077-1,415 draws, 0.65-0.98 M triangles,
  633-668 texture binds, draw loop **4.23-4.67 ms**; 28/28 detail maps and
  79 groups / 3,022 baked tree instances unchanged. `frame_30`,
  `degree_90`, `degree_180` PNGs all 1280x720 / 2,765,798 B; compared with the
  step-69 snapshot, same scene/framing (only angle-timing differences).
- **Free/player camera** (snapshot 19:17:43): `Triangle` entered
  `mode free/player` at `(-55.8 -1.5 88.9), yaw -90.0, pitch 0.0`; movement
  and look lines tracked position/yaw/pitch (e.g. yaw 176.2 deg, pitch up to
  13.0 deg, position around `(-71.1 -1.5 80.4)` and back near spawn),
  `Cross` logged `camera reset (free/player)` and returned to the spawn,
  `Triangle` restored orbit (`angle 24.6 deg, radius 0.45 x extent, height 0.45
  x radius, auto 1`), then orbit controls (left stick rotate/height, right
  stick zoom, `Square` auto-orbit toggle) and `Start` exit still worked.
  Total 1,365 frames, exit 0; free-camera views rendered 912-2,266 draws /
  0.37-0.99 M triangles, 689-778 binds, draw loop **4.18-5.57 ms** (FPS
  20-42 with the pre-existing flip/vblank pattern). `frame_30` (default orbit)
  and `degree_90` (free view, frame 133, 4.68 s, 176.2 deg) were written by
  this run; `degree_180` did not re-fire, so the fetched file was the old
  default-orbit PNG.
- Not exercised by the run: R1/L1 up/down and R2/L2 fast/slow never appear
  with non-zero input (all 1 Hz free lines show `up 0.00`, `fast 0 slow 0`),
  so those paths are built and compile-verified but not hardware-tested. The
  bbox clamp, vertical clamp and nonzero pitch were only partially exercised.

Blocked / not done (as designed): no collision, gravity, terrain-height eye
sample or level start point; spawn is a fixed `l01_escape` coordinate. No
new shortcuts beyond `DEMO.md` 27; `IDEAS.md` and the settled list above are
untouched.

## 2026-12-23 - Step 70a: fix pad button bit aliasing (R1 was read as Start/exit)

The retest run (snapshot 19:22:49) appeared to crash when R1 was pressed; the
log actually ended normally with `demo finished after 197 frames`,
`Core._destroy()` and `demo exiting with 0`. The cause was the step-59
`pad_button_mask()`: PSL1GHT's `PAD_CTRL_*` constants are two separate 8-bit
per-byte masks (`digital1` and `digital2`), so ORing both into one u32 aliased
buttons. `PAD_CTRL_START` and `PAD_CTRL_R1` are both `1<<3`; the log showed
`Start pressed, exiting` and `up 1.00` in the same frame, and the same aliasing
also paired UP/TRIANGLE, DOWN/CROSS, LEFT/SQUARE, R3/L1, L3/R2 and
SELECT/L2 (which is why Triangle used to add a movement/height pulse too).

Fixed with the demo's own unique `PadButtonBit` mask (`kPadLeft`..`kPadL2`),
keeping the controls unchanged; `pad_button_mask()` and `update_camera()` now
use it. Rebuilt debug package **782,320 B**, `USRDIR/EBOOT.BIN` **766,704 B**,
uploaded to `/dev_hdd0/packages/ps3_demo.gnpdrm.pkg`.

Retest verified on hardware (snapshot 19:28:24, exit 0, 2,083 frames): 64 free
camera 1 Hz lines, including **20 non-zero `up` lines** (R1 ascend and L1
descend: y from -14.3 to 43.5), **13 `fast 1` lines** (R2, positions like
`(4.1 0.1 14.4)` and `(-258.8 0.1 -198.9)`) and **6 `slow 1` lines** (L2).
R1 no longer logs `Start pressed, exiting`; the run ended only on an explicit
`Start` press. Free-camera views (114-2,455 draws / 38 k-1.04 M triangles,
593-758 binds) had draw loop **4.14-5.59 ms**, FPS 18.6-44.6 in the usual
flip/vblank pattern, and screenshots `frame_30` plus free-view `degree_90`
(frame 141, 4.82 s, 178.4 deg) were written; `degree_180` did not re-fire.

## 2026-12-23 - Consolidate shared geometry/texture code and host checks from ps3-demo

Moved the non-demo shared work that had accumulated only on `ps3-demo` onto
`master`, without copying demo sources, shaders, the `ps3_demo` CMake target or
any `ps3-demo` shortcut:

- **ps3/geom:** frustum plane extraction and sphere test (steps 60-61),
  `textures.ltx` `[association]` detail parser (step 65, `strtod` for ppu-g++),
  and the tree wind-fraction field in `TreeVertex` (step 46).
- **ps3/tex:** DDS cubemap validation and six-face mip-chain layout/repack
  (step 49).
- **tools:** updated `dds-selftest.cpp`, `geom-selftest.cpp` and
  `level-verify.cpp` (frustum, detail associations, wind fraction, close-zoom
  budget model). Demo-only `ps3-shaders.sh` and `screenshot-selftest.cpp` stay
  on `ps3-demo`; `openxray` stays at `52056ded3`.

Host verification on `master`:

- `dds-selftest` -> all checks passed.
- `geom-selftest` -> all checks passed (level, LOD, frustum, endian, textures,
  vertex repack).
- `level-verify` on the `l01_escape` dump -> 31 checks, 0 failures; close-zoom
  0.08 x extent row still 4,670 draws / 2.185 M tris off vs 2,469 / 1.157 M with
  the sphere frustum.

`ps3-demo` merges `master` after this commit; the shared files are identical on
both branches.

## 2026-12-23 - Milestone 6, step 71: raw PCM audio sink + `ps3_audio_test` (phase 1)

First audio split step: a small xrCore-free wrapper around PSL1GHT's raw PCM
audio API, plus a standalone hardware bring-up test. No OpenAL symbols are
implemented yet and `OpenAL::OpenAL` stays the empty stub.

API references (installed toolchain):

- `$PS3DEV/ppu/include/audio/audio.h`: interleaved 32-bit float PCM,
  `AUDIO_BLOCK_SAMPLES = 256`, 2/8 channels, 8/16/32 blocks, `audioInit`,
  `audioPortOpen`, `audioGetPortConfig`, `audioPortStart/Stop/Close`,
  `audioCreateNotifyEventQueue`, `audioSetNotifyEventQueue`,
  `audioRemoveNotifyEventQueue`, `audioQuit`.
- `$PS3DEV/ppu/include/sys/event_queue.h`: `sysEventQueueReceive`,
  `sysEventQueueDrain`, `sysEventQueueDestroy`.
- `$PS3DEV/build/PSL1GHT/samples/audio/audiosync/source/main.c`: lifecycle and
  event-synchronised block-write sequence (also confirmed by the SDL_psl1ght
  backend at
  `$PS3DEV/build/ps3libraries/build/sdl_psl1ght/src/audio/psl1ght/SDL_psl1ghtaudio.c`,
  which sets the output rate to 48 kHz).

Added:

- `ps3/audio/ps3_audio.{h,cpp}` (`ps3audio` CMake target): one-to-one wrappers
  around the libaudio lifecycle/event calls, `Port` state, and a continuous
  16-bit-style float sine block filler (phase carried across blocks).
- `ps3/audiotest/main.cpp` (`ps3_audio_test` target, app id `AUDIOTST1`):
  opens a 2-channel, 8-block port, verifies the returned config, drains the
  notify queue, prefills all 8 blocks with a 440 Hz / 0.25-amplitude sine,
  starts the port, writes 600 blocks on notify events (log every 100 events,
  expected ~3,200 ms at 48 kHz), then stops/detaches/closes/destroys/quits.
  Every libapi result code is logged to stdout and
  `/dev_hdd0/tmp/ps3_audio_test.log` (USB/current-dir fallbacks).
- Memory: `8 * 256 * 2 * 4 B = 16 KiB` audio port buffer plus the notify event
  queue in main memory; no RSX memory.
- CMake: `ps3_add_audio_test` + `ps3audio` library in `ps3/ps3-platform.cmake`;
  no changes to the public CMake defaults or the `ps3_demo` target. README
  target list updated.

Build check on `master` (clean configure, pinned toolchain): `ps3_audio_test`
builds and packages; `ps3_audio_test.gnpdrm.pkg` **84,144 B**,
`USRDIR/EBOOT.BIN` **68,528 B**.

Hardware run verified (snapshot 20:12:39, log `/dev_hdd0/tmp/ps3_audio_test.log`
fetched with `tools/ps3-fetch.py`; user confirmed the 440 Hz tone was audible):
- all libaudio calls returned 0: `audioInit`, `audioPortOpen`,
  `audioGetPortConfig`, `audioCreateNotifyEventQueue`, `audioSetNotifyEventQueue`,
  `sysEventQueueDrain`, `audioPortStart`, `audioPortStop`,
  `audioRemoveNotifyEventQueue`, `audioPortClose`, `sysEventQueueDestroy`,
  `audioQuit`;
- port 0 config: status 1, channels 2, blocks 8, portSize 16384 bytes,
  dataStart `0x40020000`, readIndex `0x40010010`;
- 600 event blocks written with **0 empty waits**, elapsed **3,195 ms** vs
  expected **3,200 ms** at 48 kHz (confirms the 48 kHz block rate);
- `audio test passed`, clean exit. No RSX memory used.

## 2026-12-23 - Milestone 6, step 72: host-testable PCM block/ring contract (audio phase 2)

Split the PSL1GHT-free PCM rules out of the libaudio wrapper so the block
layout, waveform filling and ring/writer behavior can be checked on the host:

- `ps3/audio/ps3_pcm.{h,cpp}`: `PcmLayout` (channels, block count, fixed 256
  frames), size/offset helpers, `fill_silence`, `scale_block`, `fill_sine`, and
  `PcmRing` (libaudio-style in-order block writer with wraparound, start/stop,
  reset counters, and underrun-to-silence counting via a caller filler).
- `ps3/audio/ps3_audio.h/.cpp`: now `static_assert`s libaudio's
  `AUDIO_BLOCK_SAMPLES` == `kPcmBlockFrames` and uses `pcm_block_ptr()` for
  `block_ptr()`; lifecycle wrappers unchanged. `ps3audio` CMake library builds
  both sources.
- `tools/audio-selftest.cpp`: host checks for layout sizes (2ch/8 blocks =
  16,384 B; 8ch/16 blocks = 128 KiB), rejected layouts, interleaved L/R sine
  layout/continuity/amplitude scaling, block-level `scale_block`, ring write
  order and wraparound, underrun silence/count, stop refusal and reset
  behavior. Added to the README host test list and the GitHub host-selftest
  workflow.

Host verification (`g++ -std=c++17 -O2 -Wall -Wextra -I ps3/audio ...`):
**all checks passed**. PS3 rebuild of `ps3_audio_test` with the split module
still succeeds: `ps3_audio_test.gnpdrm.pkg` **85,744 B**, `USRDIR/EBOOT.BIN`
**70,128 B** (the phase-1 hardware-verified package was 84,144 B / 68,528 B;
no audio behavior changed, only the pure contract moved into its own file).
Next audio step: choose the `xrSound` integration path after inventorying the
OpenAL subset used by `SoundRender_CoreA.cpp`/`SoundRender_TargetA.cpp`.

## 2026-12-23 - Milestone 6, step 73: audio integration choice + voice mixer (phase 3a)

Phase-3 inventory: OpenAL headers are used in only four `xrSound` files
(`OpenALDeviceList.cpp`, `SoundRender_CoreA.{h,cpp}`, `SoundRender_TargetA.cpp`;
about 25 `al*`/`alc*` calls). Either integration path still needs a software
mixer/resampler and Ogg/Vorbis decoding. **Option B is chosen:** a small PS3
`xrSound` backend over `ps3/audio` instead of emulating OpenAL device/queue
semantics.

First slice, host-testable voice mixing in `ps3/audio/ps3_mix.{h,cpp}`:

- `SampleFormat::{pcm16_le, float32}` and `VoiceFormat` (mono/stereo, source
  rate). PCM16 is decoded byte-by-byte as little-endian (libvorbisfile
  `ov_read(..., bigendianp=0, word=2, sgned=1)`) so PS3/host agree; float32 is
  native interleaved.
- `PcmVoice`: configurable gain/pitch/output rate, streaming block input,
  linear-interpolation resampler with carry across source-block boundaries
  (last frame held as the interpolation predecessor), add-into-output stereo
  mixing at `kSinkChannels = 2` / `kSinkSampleRate = 48000`, and explicit
  `needs_input()` boundary signalling.
- `tools/audio-selftest.cpp` gained a `mix` section (invalid formats, stereo
  gain/channel layout, cross-block bridging, PCM16 little-endian 24 kHz -> 48
  kHz interpolation, pitch 2, additive mixing, null output). `ps3audio` CMake
  library now builds `ps3_mix.cpp`; README and GitHub host-selftest workflow
  compile it too.

Verification: host `audio-selftest` all checks passed; PS3 rebuild of
`ps3_audio_test` still succeeds (package 85,744 B / EBOOT 70,128 B; the mixer
object is unused by the test and not linked in). No changes to `xrSound` yet.
Note: the full `xrSound` target does not build on PS3 at this point -
`xrCDB/ISpatial_q_ray.cpp` still includes `<xmmintrin.h>` - so the next backend
slice needs either a standalone compile check or that prerequisite handled.

## 2026-12-23 - Milestone 6, step 74: standalone mixer -> libaudio hardware test (audio phase 3b)

Added `ps3/audiotest/mix_main.cpp` (`ps3_audio_mix_test`, app id `AUDIOMIX1`)
to exercise the phase-3a mixer contract on real libaudio hardware before wiring
`xrSound`:

- 24 kHz mono PCM16 little-endian source stream, 512 frames per generated block
  (440 Hz sine, amplitude 0.5), processed by `PcmVoice` (gain 0.5, 48 kHz stereo
  output, cross-block interpolation) into `PcmRing`;
- the ring prefills the 8-block port, then writes one block per libaudio notify
  event for 600 event blocks (~3.2 s expected at 48 kHz), logging return codes,
  source blocks fed, empty waits, write failures, underruns and elapsed ms to
  `/dev_hdd0/tmp/ps3_audio_mix_test.log` (USB/current-dir fallbacks);
- CMake target `ps3_add_audio_mix_test`; README target list updated; no xrCore
  or RSX dependency. Memory remains the 16 KiB port buffer plus one 512-frame
  source block and 256-frame output block in main RAM.

Build check on `master`: `ps3_audio_mix_test` builds and packages;
`ps3_audio_mix_test.gnpdrm.pkg` **88,752 B**, `USRDIR/EBOOT.BIN` **73,136 B**.
Hardware run is pending (upload/run, confirm tone and log event/underrun
counters).

## 2026-12-23 - Step 74a: fix mixer-test fuzz (source buffer reused before set_block)

First hardware run (snapshot 20:46:57): all libaudio calls returned 0, 600 event
blocks, **0 empty waits, 0 write failures, 0 underruns**, 153 source blocks fed,
3,196 ms vs expected 3,200 ms; the tone was audible but the user reported a
slight fuzz/buzz that the phase-1 48 kHz test did not have.

Cause: `mix_main.cpp` reused one `source_pcm` buffer for every generated source
block. It wrote the next block's bytes **before** calling `PcmVoice::set_block`,
and `set_block` reads the old block's last frame to carry interpolation into the
new block; it therefore read the new block's last frame instead, producing a
discontinuity at every 512-frame source block boundary (~21 ms). The host
selftest used two distinct block arrays, so it did not catch the caller-side
buffer reuse.

Fix: double-buffer the source blocks (`source_pcm[2]`) in `mix_main.cpp` and
document the ownership rule in `ps3_mix.h` (the old block must remain valid
until `set_block()` returns). Rebuilt package **88,816 B**,
`USRDIR/EBOOT.BIN` **73,200 B**; host `audio-selftest` all checks passed.

Hardware retest verified (snapshot 20:52:08, log
`/dev_hdd0/tmp/ps3_audio_mix_test.log`): all libaudio calls returned 0, 600
event blocks, **0 empty waits / 0 write failures / 0 underruns**, 153 source
blocks fed, 3,197 ms vs 3,200 expected, `audio mix test passed`; user confirmed
the tone sounds clean/right now (fuzz gone). The host-tested resampler + ring
path is verified on hardware, and phase 3a/3b commits are ready for the next
`xrSound` backend slice.

## 2026-12-23 - Milestone 6, step 75: xrSound PS3 backend + build prerequisites (Option B)

Turned the Option B plan into a buildable `xrSound` target:

- **Submodule `ps3` branch `e35f90800` - xrCDB scalar FPU path**: the Cell PPU
  has no SSE, but `ISpatial_q_ray.cpp` and `xrCDB_ray.cpp` pulled
  `<xmmintrin.h>` for `XR_ARCHITECTURE_PPC64` and compiled SSE-only helpers.
  Guarded the SSE include, intrinsics, `isect_sse`/`_box_sse` helpers and the
  `_mm_prefetch` for `XR_PLATFORM_PS3`; the existing scalar `isect_fpu` path is
  used (`CPU::HasSSE` is already false through the PS3 SDL stub). `xrCDB`
  builds cleanly on the pinned toolchain.
- **Ogg/Vorbis wiring** (`ps3/ps3-platform.cmake`): `Ogg::Ogg`,
  `Vorbis::Vorbis` and `Vorbis::VorbisFile` now point at the installed
  `$PS3DEV/portlibs/ppu` headers and `libogg.a`/`libvorbis.a`/`libvorbisfile.a`
  (checked at configure time) instead of empty stubs; `OpenAL::OpenAL` and
  `Theora::Theora` remain stubs.
- **Submodule `ps3` branch `ec687dbe5` - xrSound PS3 backend**:
  - `SoundRender_CorePS3.{h,cpp}`: owns the libaudio port/notify queue,
    `PcmRing` and `PcmVoice` mixer; creates `psSoundTargets` (default 32)
    `CSoundRender_TargetPS3` instances, prefills the 8 blocks with silence,
    starts the port, and polls the notify queue during `render()` to mix all
    active targets into 48 kHz stereo float blocks; `supports_float_pcm`
    follows `ss_UseFloat32`; master volume scaling is applied in the mixer.
  - `SoundRender_TargetPS3.{h,cpp}`: per-emitter `PcmVoice`, configures
    float32/PCM16 source format, pulls `emitter->obtain_block()` on demand,
    forwards gain/pitch (including time factor) and supports rewind/stop/restart.
  - `Sound.cpp` selects `CSoundRender_CorePS3` on `XR_PLATFORM_PS3`;
    `xrSound/CMakeLists.txt` excludes the OpenAL backend/EAX sources on PS3 and
    links `ps3audio` instead of `OpenAL::OpenAL`.
- Submodule pointer moves from `52056ded3` to `ec687dbe5` on both main
  branches.

Verification: clean PS3 configure with the Ogg/Vorbis portlibs succeeds;
`xrCDB` and `xrSound` build cleanly on the pinned toolchain
(`xrSound` static library, no hardware executable yet). No hardware run for
`xrSound` itself yet: the next slice is a link/run path (e.g. a small
`xrSound` + `xrCore` test that plays a bundled/generated Ogg file) and then
hardware verification of real `xrSound` playback.

## 2026-12-23 - Milestone 6, step 76: `ps3_sound_test` - real xrSound playback path

Added `ps3/audiotest/sound_main.cpp` and `ps3/audiotest/test_tone_ogg.h`:

- embeds a generated 1.5 s, 440 Hz, mono, 44.1 kHz Ogg Vorbis test tone
  (5,770 bytes; synthetic ffmpeg output, not game data) and writes it into
  `/dev_hdd0/tmp/xrtest/gamedata/sounds/test/tone.ogg` with a dedicated
  minimal `soundtest.ltx` fsgame (`$game_sounds$` -> gamedata/sounds);
- initializes real `xrCore`, then `CSoundManager::CreateDevicesList()` /
  `Create()`, creates a scene, loads `test\tone` through the locator (xrCore
  FS + Ogg/Vorbis portlibs decode), plays it once as `sm_2D`, and pumps
  `GEnv.Sound->update(...)` / `render()` at ~60 Hz for up to 3 s until the
  emitter finishes; logs every step to `/dev_hdd0/tmp/ps3_sound_test.log`;
- CMake target `ps3_sound_test` (`ps3_add_sound_test`), linked against
  `xrSound`, `xrCore`, `xrAPI`, `xrCDB`, `xrMaterialSystem`, `ps3audio`,
  Ogg/Vorbis portlibs and the PS3 platform libs; README target list updated.
- Submodule `ps3` branch `9d340ea3c`: enable the `OPCODE` external for PS3
  (skipped before, but `xrCDB` links `xrOPCODE`); `xrOPCODE` builds cleanly on
  the pinned toolchain and resolves the final `xrSound`/`xrCDB` link.

Build check on `master`: `ps3_sound_test` builds and packages;
`ps3_sound_test.gnpdrm.pkg` **842,288 B**, `USRDIR/EBOOT.BIN` **826,672 B**.
Hardware run is pending (upload/run; expect the 1.5 s 440 Hz tone and
`emitter finished`, `sound test passed` in the log).

## 2026-12-23 - Step 76a: fix xrSound target input block race (hardware buzz)

First `ps3_sound_test` hardware run (snapshot 21:26:20): the test itself passed
(`sound manager enabled`, Ogg source `test\tone` loaded, length 1.500 s,
emitter finished after 92 pumped frames / 1,512 ms, clean exit; engine log
shows `* SOUND: PS3 libaudio: port 0, 2 ch, 8 blocks, 32 targets, float32
PCM`), but the user heard a buzzy "bum-bum" tone with a volume drop inside it.

Cause: `CSoundRender_TargetPS3::mix()` passed the `emitter->obtain_block()`
pointer straight to `PcmVoice`. The emitter refills its 10-block `temp_buf`
ring asynchronously in `dispatch_prefill()` immediately after `obtain_block()`
returns, because OpenAL's `TargetA` copies data in `alBufferData` but the PS3
`PcmVoice` streams from the block over the following ~100 ms. The prefill task
therefore overwrote the block while `PcmVoice` was reading it.

Fix (submodule `ps3` branch `20f528488`): `CSoundRender_TargetPS3` now
double-buffers each target's input block (`m_block[2]`), copies the obtained
block immediately, and feeds `PcmVoice` from the private buffer; buffers are
released in `_destroy()`. Cost is up to 2 x one 100 ms source block per active
target in main RAM (about 35 KiB for the mono 44.1 kHz test; worst-case stereo
48 kHz float is ~77 KiB per active target). Rebuilt package **843,440 B**,
`USRDIR/EBOOT.BIN` **827,824 B**; hardware retest is pending.

## 2026-12-23 - Step 76b: xrSound buzz root-cause narrowing + PS3 ordering/start fixes

After the copy fix, one hardware run still reported a buzzy "trurururu"; the
next diagnostic build (logging only) sounded clean to the user, so the fault
was timing/nondeterministic rather than decoded data. Diagnostic evidence
(snapshot 21:45:41):

- engine log: voice format=2 (float32), ch=1, rate=44100, block=17640 B;
  obtained 16 source blocks, 0 failures; 86 renders, 287 emptied laudio blocks,
  0 empty renders, max 9 blocks/render, 0 ring underruns; all block-start
  samples matched the decoded Ogg tone (`0.00104, 0.00886` ...);
- raw mixed-output dump (`/dev_hdd0/tmp/ps3_sound_mix.raw`, 295 blocks,
  604,160 B, fetched and analyzed on the host): channels identical, 440.004 Hz
  zero-crossing estimate, max sample-to-sample step 0.0094, no spikes, 8 initial
  silence blocks then the clean 1.5 s tone. The host-decoded source and mixed
  output were therefore correct in the clean run.

Two nondeterministic PS3 hazards were fixed while removing the temporary
diagnostic dump/logs:

- **xrCore task completion ordering** (`177e351b0`): `Task::IsFinished()` used
  a relaxed load of `jobs`; on the weakly ordered PPU a waiter (the sound
  prefill `wait_prefill()`) could observe completion before the task's writes
  to `temp_buf`/counters were visible. It now uses `memory_order_acquire`,
  pairing with the existing `acq_rel` fetch_sub.
- **audio port start timing** (`17db6d914`): the libaudio port was started in
  `_initialize()` before any voice existed. A gap between `Create()` and the
  first `render()` longer than the 8-block (42.7 ms) silence prefill could let
  the port underrun/desync its event/ring order. The port now starts in
  `pump_audio()` only when the first active target is mixed; prefilled silence
  blocks stay queued until then.

Rebuilt package **844,016 B**, `USRDIR/EBOOT.BIN` **828,400 B**; final hardware
retest pending. (Submodule `ps3` branch now `17db6d914`.)

## 2026-12-23 - Step 76c: prefill real mixed blocks before starting libaudio

Retest (snapshot 21:54:34) still logged a healthy pump (92 renders, 288 blocks,
0 empty renders, 0 ring underruns, 16 source blocks, 0 failures), yet the user
heard the buzzy "trurururu" again. Root cause of the nondeterminism: starting
the port on the first active render left the 8-block (42.7 ms) silence prefill
running while the first `mix_filler` called `emitter->obtain_block()`, which
waits for the emitter's initial Ogg prefill task (10 x 100 ms blocks). If that
decode took longer than 42.7 ms, libaudio underran and desynchronised the block
ring/events; timing varied between runs (cache/worker scheduling), matching the
intermittent clean vs buzzy results.

Fix (submodule `ps3` branch `9297c2b71`): when `pump_audio()` sees the first
active target, it first fills all 8 ring blocks with real `mix_filler` output
(while the port is still stopped) and only then calls `audioPortStart()`. The
port therefore starts with 42.7 ms of real audio queued and no wait happens
while it is draining; the initial silence prefill remains only as a fallback.
Rebuilt package **844,208 B**, `USRDIR/EBOOT.BIN` **828,592 B**; hardware retest
pending.

## 2026-12-23 - Step 76d: publish xrSound prefill task before pushing it

Retest (snapshot 22:00:00) again logged a healthy pump (92 renders, 289 blocks,
0 empty renders, max 8 blocks/render, 0 ring underruns, 16 source blocks) but
sounded buzzy. Found a second, more direct race in
`CSoundRender_Emitter::dispatch_prefill()`: it called
`TaskScheduler->AddTask(...)` (which pushes the task to the worker immediately)
and stored the returned pointer into `prefill_task` **after** that call. On the
PS3's second thread the task could finish before the store, leaving a stale
completed-task pointer in `prefill_task`; a later `dispatch_prefill()`/`wait_prefill()`
could wait on that stale task while the new prefill task was still rewriting
`temp_buf`/`filled_blocks` concurrently with the mixer — intermittent block
corruption depending on scheduling.

Fix (submodule `ps3` branch `94789a539`): create the task first, publish
`prefill_task` with release ordering, then push the task; `wait_prefill()`
clears the pointer after waiting. (This is also a latent upstream task-publish
ordering bug, not PS3-specific in principle.) Rebuilt package **844,272 B**,
`USRDIR/EBOOT.BIN` **828,656 B**; hardware retest pending.

## 2026-12-23 - Step 76e: bad-run raw dump catches decoder/temp_buf race; synchronous PS3 prefill

After 76d one run was clean and the next was buzzy again. Captured the bad run
(snapshot 22:19:00): test log `max gap 34 ms, >30 ms 1, >40 ms 0`; pump counters
clean (`92 renders, 289 emptied blocks, 0 empty renders, max 8 blocks/render,
0 ring underruns, 16 source blocks, 0 failures`). The RAM-buffered mixed output
(dumped only at shutdown) had **two zero holes inside the tone**:
- frames 57856..58085 (230 frames) and 67328..67577 (250 frames), both inside
  source blocks 11 and 13 at ~2.7 k frames offset, plus the corresponding
  boundary spikes; L/R still identical. Clean-run raw had no holes.
This localised the intermittency to the source block content (decoded
`temp_buf` ring) — i.e. a prefill-task race on the shared `OggVorbis_File` /
`temp_buf`/`filled_blocks`, not libaudio timing.

Fix (submodule `ps3` branch `f252b0206`): for `XR_PLATFORM_PS3`,
`CSoundRender_Emitter::dispatch_prefill()` now decodes synchronously in the
calling thread instead of dispatching a `TaskScheduler` task. The PS3 backend
still prefills 8 real mixed blocks (42.7 ms) before starting libaudio; per
100 ms source block decode runs on the main thread until a dedicated audio
thread is introduced. This removes all concurrent access to the Ogg stream and
`temp_buf` ring. The RAM dump and frame-gap diagnostics remain temporarily for
the verification run. Rebuilt package **845,232 B**,
`USRDIR/EBOOT.BIN` **829,616 B**; hardware retest pending.

## 2026-12-24 - Step 76f: xrSound mixes into RAM scratch; 32-block ring; diagnostics removed

The raw-output diagnostics localised two separate playback issues:

1. Mixing directly into libaudio's hardware-shared block (`fill_silence` then
   `PcmVoice` `+=` read-modify-write) intermittently lost a block prefix
   (e.g. blocks 120/148/176/232 with 213/240/191/69 leading zero frames, while
   the suffix matched the clean waveform). Source blocks and the mixer were
   clean; only the ring-memory read-modify-write path was affected.
   Fix (submodule `ps3` branch `9fcc8feee`): `mix_filler()` mixes into a
   per-core cacheable RAM scratch block and copies the finished block once into
   the libaudio ring block.
2. After that fix the dumped mixed output was fully clean, but the first run
   with the old 8-block (42.7 ms) ring was still audibly bad. The event pump
   runs from the ~60 Hz main thread (observed max frame gap 34 ms), which is
   very tight against an 8-block buffer; the port now uses `AUDIO_BLOCK_32`
   (170.7 ms) for margin.

Temporary diagnostics were removed: the RAM mixed-output dump
(`/dev_hdd0/tmp/ps3_sound_mix.raw`), zero-prefix/source scans, per-render pump
logging and readIndex/position diagnostic helpers are gone; compact shutdown
pump counters remain. Test-only frame-gap logging in `ps3_sound_test` remains.

Hardware verification: after a clean PS3 boot, the latest 32-block/scratch
diagnostic build played cleanly in **~20/20 consecutive runs** (last run at
~50 min uptime); the previous boot had been up ~12 h with many test launches.
The final diagnostic-stripped build compiles cleanly (`ps3_sound_test.gnpdrm.pkg`
**845,104 B**) and only removes diagnostics from the verified path; a separate
hardware re-run of the stripped binary is pending. A dedicated audio thread
remains the longer-term robustness step for arbitrary game-frame stalls.
