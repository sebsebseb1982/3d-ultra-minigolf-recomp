# 3D Ultra Minigolf — PortMaster

A reconstruction of the engine of *3D Ultra Minigolf* (1997). The whole game
can be played alone or with up to four players sharing the console. It has been
played on a console with muOS; other firmware has not been tried yet. Apart from the
screenshots of its cover, no original code, image, sound or other game data is
included: you need your own copy of the game, either the English one
updated to version 1.1 or the French one (version 1.0).

## Install by hand

1. Copy `3D Ultra Minigolf.sh` to `ROMS/Ports/` and the whole
   `3d-ultra-minigolf/` directory to `ports/` on the same SD card. On muOS these
   are often on SD2. Restart the front-end if the entry does not appear.
2. Copy the files of the installed game, or of the `MINIGOLF` folder of the
   French CD (`MINIGOLF.EXE`, `*.DLX`, `*.TTF`,
   `*.BMP`, `DATA/`, `MID/`) into `ports/3d-ultra-minigolf/data/`. Their parent
   directory containing `MINIGOLF/` works too.
3. Optional: add an image of the CD (a `.cue` file and its `.bin` files, not an
   `.iso`) to the same directory to hear its music instead of the synthesizer.

If the files are missing or are those of another version, the launcher says so
and `log.txt` gives the details. Settings and best scores are kept in `conf/`.

## Updates

If you agree, the game looks for a new version on GitHub when it starts, and can
install it over Wi-Fi. `data/` and `conf/` are never touched. The launcher
`3D Ultra Minigolf.sh` is not updated. If the search fails, `log.txt` says why.

## Controls

| Button | Action |
| --- | --- |
| Sticks | Move the pointer |
| Directional pad | Move the pointer slowly on a hole, change button in the menus |
| A | Left click; hold it to set the strength of an easy putt |
| X | Right click |
| B, Start or Select | Options on a hole, back in the menus |
| Y, held | Faster, in the enhanced version |
| M + Start, or Select + Start | Leave the game |

For a true putt, click beside the ball, then swing the stick towards it: the
pointer is the putter. Another click cancels. Keep the pointer at the top of the
screen for a second to show the menu bar.

## Not supported

The help file, and typing without a keyboard: choose one of the names offered
instead. Network games were never tried on a console; without a keyboard, only
those of the local network can be joined. Without an image of the CD, the music is
played by a simple synthesizer, not with the sounds of a PC of that time.

## Artwork

`cover.png` and `screenshot.png` are made of screenshots of this port running with
the original files; the pictures in them belong to the owners of the game.
PortMaster copies them to the catalogue of muOS, which shows them in the list of
ports. After an install by hand, copy them yourself, both renamed to
`3D Ultra Minigolf.png`: `cover.png` to
`MUOS/info/catalogue/External - Ports/box/` and `screenshot.png` to `preview/`
beside it.

`tools/portmaster/make_art.py` builds the cover from the screenshots.

## Build

From the project root, with CMake, Python, Ninja and Zig installed:

```sh
python -m pip install -r tools/requirements-portmaster.txt
python tools/portmaster/build.py
python tools/portmaster/inspect_elf.py build-portmaster/minigolf --require-sdl --require-stripped
python tools/portmaster/inspect_elf.py build-portmaster/minigolf-data --require-stripped
python tools/portmaster/package.py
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
must provide a compatible SDL2 and glibc.
