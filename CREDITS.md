# Credits and third-party notices

This project is a PS3 port built on top of other people's work. Nothing here
relicenses third-party code; each component keeps its own license.

## OpenXRay

- Upstream: <https://github.com/OpenXRay/xray-16>
- License: MIT — see `openxray/License.txt`.
- Copyright © 2014-2025 OpenXRay and contributors.

The `openxray/` submodule is a fork of OpenXRay with a `ps3` branch (PS3
platform header/shim, big-endian archive work, memory fixes). The PS3 changes
in that fork are intended to remain under OpenXRay's MIT terms. OpenXRay itself
is a fan-created modification of the original X-Ray Engine and is not an
official GSC Game World product.

## GSC Game World / X-Ray Engine / S.T.A.L.K.E.R.

- *S.T.A.L.K.E.R.* and the X-Ray Engine are the work of GSC Game World.
- This project is **not affiliated with or endorsed by GSC Game World**.
- The original engine sources and game content remain subject to GSC's terms.
  When using or redistributing anything derived from a S.T.A.L.K.E.R. game,
  follow the official EULA and Fan Content Creation Guidelines:
  - <https://www.gsc-game.com/eula/>
  - <https://www.gsc-game.com/guidelines/>
- No S.T.A.L.K.E.R. game assets, levels, textures, models, sounds, archives,
  X-Ray SDK 0.4 files, encryption keys, firmware, or savegames are included in
  this repository.

## PSL1GHT / ps3dev

- Toolchain and libraries: PSL1GHT (<https://github.com/ps3dev/PSL1GHT>) and
  ps3dev (<https://github.com/ps3dev/ps3dev>).
- Used as an external build dependency: `ppu-gcc`/`ppu-g++`, `librsx`,
  `libgcm_sys`, `libsysutil`, `liblv2`, `librt`, `libpthread`, `pkg`,
  `make_self_npdrm`, `sfo`, `package_finalize`, `sprxlinker`, `fself` and
  `cgcomp`.
- Not vendored in this repository; see the upstream projects for their
  licenses.

## RPCS3

- Reference emulator and documentation: <https://github.com/RPCS3/rpcs3>
- Used as a behavioural reference for RSX/GCM texture layout, command
  semantics, and the linear texture pitch rule. No RPCS3 source code is
  included in this repository.
- RPCS3 is an independent project; see its repository for its license.

## NVIDIA Cg / cgcomp

- The demo shader sources in `ps3/demo/shaders/*.{vcg,fcg}` are compiled with
  ps3dev's `cgcomp` and NVIDIA's Cg runtime (`libCg.so`) into the committed
  microcode in `ps3/demo/shaders/demo_shaders.c`.
- The Cg toolkit is an external build-time dependency and is not included in
  this repository. Shader sources and generated arrays are original code for
  this port.

## SDL2 (API-compatible PS3 stub)

`ps3/sdl/` contains a minimal, independent PS3 stand-in for the subset of the
SDL2 API that xrCore compiles against. Prototypes, enums, and struct layouts
follow the public SDL2 headers so the code remains source-compatible with a
real SDL2 port. SDL2 is Copyright (C) 1997-2025 Sam Lantinga and contributors
and is distributed under the zlib license:

> This software is provided 'as-is', without any express or implied warranty.
> In no event will the authors be held liable for any damages arising from the
> use of this software.
>
> Permission is granted to anyone to use this software for any purpose,
> including commercial applications, and to alter it and redistribute it
> freely, subject to the following restrictions:
>
> 1. The origin of this software must not be misrepresented; you must not
>    claim that you wrote the original software. If you use this software in a
>    product, an acknowledgment in the product documentation would be
>    appreciated but is not required.
> 2. Altered source versions must be plainly marked as such, and must not be
>    misrepresented as being the original software.
> 3. This notice may not be removed or altered from any source distribution.

## LZO / LZO1X

`ps3/lzo/` provides a PS3-compatible subset of the LZO 2.10 API and an
independent implementation of the LZO1X stream format:

- LZO is Copyright (C) 1996-2017 Markus F.X.J. Oberhumer, distributed under
  the GNU General Public License v2 or later, or a commercial license:
  <https://www.oberhumer.com/opensource/lzo/>.
- The API declarations in `ps3/lzo/include/lzo/lzo1x.h` follow the LZO 2.10
  headers so OpenXRay's existing call sites compile unchanged.
- The compressor and decompressor in `ps3/lzo/src/lzo1x_compress.c` and
  `ps3/lzo/src/lzo1x_decompress.c` are written from the LZO1X stream format
  and are not copies of the upstream LZO implementation. The slower LZO1X-999
  compressor and dictionary variants are unimplemented stubs.

## AI tooling

Development used AI coding agents, primarily **OpenCode**
(<https://opencode.ai>) with **DeepSeek V4.1 Flash**. The disclosure is kept
directly under the README title. The human maintainer is responsible for the
project's content, review, testing, and license compliance.
