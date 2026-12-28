# Third-party notices

This project does not include or redistribute 3D Ultra Minigolf code or data,
except what is seen in the screenshots of the PortMaster cover
(`tools/portmaster/`), whose pictures belong to their owners.
The original ISO, patched game, extracted assets, and generated pseudocode are
local inputs/analysis products and are excluded by `.gitignore`.

## References and tools

- **REA / rea-agents**, https://github.com/morluto/rea — MIT. Used as an
  analysis workflow reference. REA orchestrates providers; it does not turn
  native pseudocode into a recompilable project automatically.
- **crusader-no-remorse-decomp**, https://github.com/sebsebseb1982/crusader-no-remorse-decomp
  — GPL-3.0-or-later. Architectural reference for CMake, SDL2, Zig AArch64,
  PortMaster packaging, and host-side tests.
- **RBXIT**, https://github.com/juanitogan/rbxit — GPL-3.0-or-later,
  copyright mj.Jernigan. Reference for Sierra RBX/WAX facts and ADPCM
  behavior. The current Python implementation was written independently;
  no RBXIT asset, patch executable, or `pickle` file is used.
- **crusader-no-remorse-decomp**, https://github.com/sebsebseb1982/crusader-no-remorse-decomp
  — GPL-3.0-or-later, by the same author. Source of the update code
  (`src/core/{archive,json,self_update,sha256}`, `src/platform/{http_get,process}`)
  and of its tests.
- **libcurl** — not included. On Linux, the copy of the system is loaded when the
  player agrees to look for updates.
- **SDL2**, https://github.com/libsdl-org/SDL — zlib license. Desktop builds
  may compile SDL 2.32.10 statically. PortMaster builds use SDL 2.0.12 headers
  and the firmware's own SDL2 runtime; the link-only stub is not packaged.
- **Zig**, https://ziglang.org/ — MIT. Used as the AArch64 cross-compiler.
- **Ninja**, https://ninja-build.org/ — Apache-2.0.
- **pefile**, https://github.com/erocarrera/pefile — MIT.
- **Capstone**, http://www.capstone-engine.org/ — BSD-3-Clause.
- **pycdlib**, https://github.com/clalancette/pycdlib — LGPL-2.1-only.
- **pyelftools**, https://github.com/eliben/pyelftools — public domain.

## Static runtime in PortMaster binaries

The AArch64 Release binaries statically include **libc++, libc++abi, libunwind
and Zig compiler_rt** from the pinned Zig 0.16.0 distribution. libc++/libc++abi/
libunwind use Apache License 2.0 with LLVM Exceptions; compiler_rt is implemented
in Zig sources and covered by the Zig MIT license. The exact texts are included
in `licenses/` and in every package's `licenses/` directory; see
`licenses/RUNTIME-NOTICE.txt` for the source paths and `BUILD-INFO.json` for the
build configuration.

Third-party projects retain their own licenses. Inclusion in this notice does
not relicense those projects or any Sierra/Dynamix material.
