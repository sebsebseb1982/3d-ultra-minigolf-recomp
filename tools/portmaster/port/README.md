# 3D Ultra Minigolf — PortMaster WIP smoke test

**This is not a playable port.** It packages the current SDL2/AArch64 foundation
and runs a generated 300-frame graphics test. No original game code, images,
audio, archives, or other game data are included.

## Install on RG40XX H (manual)

Copy `3D Ultra Minigolf.sh` to `ROMS/Ports/` and the whole
`3d-ultra-minigolf/` directory to `ports/` on the same SD card. On muOS these
are often on SD2. Restart the front-end if the entry does not appear.

Optionally copy your own 3D Ultra Minigolf **v1.1** files into
`ports/3d-ultra-minigolf/data/`. Both a direct game directory and a parent
containing `MINIGOLF/` are recognized by the size/layout check.

The launcher writes `log.txt`. It checks the data layout, initializes SDL2 using
the firmware's own `libSDL2-2.0.so.0`, displays a generated framebuffer for 300
frames, and exits. This validates neither gameplay nor controller mapping.

## Build

From the project root, with CMake, Python, Ninja and Zig installed:

```sh
python -m pip install -r tools/requirements-portmaster.txt
python tools/portmaster/build.py
python tools/portmaster/inspect_elf.py build-portmaster/minigolf --require-sdl --require-stripped
python tools/portmaster/inspect_elf.py build-portmaster/minigolf-data --require-stripped
python tools/portmaster/package.py --allow-wip
```

The build targets `aarch64-linux-gnu.2.28` and compiles against SDL 2.0.12
headers. A link-only stub is used at build time; it is not included in the ZIP.
Release executables are stripped at link time. The Zig global cache is shared
only within this project (`.tools/zig-global-cache`), while each build has its
own local cache. Use `build.py --keep-symbols` for debug, and then explicitly
pass `--allow-symbols` to `package.py`.

`build-info.json` is required and its binary hashes are verified before
packaging. The ZIP includes the exact Zig/libc++/libc++abi/libunwind license
texts and `licenses/RUNTIME-NOTICE.txt` for the static C++ runtime. The device
must provide a compatible SDL2 and glibc. Actual firmware, GPU,
audio, controller, performance, and save-data testing on the RG40XX H remains
required.
