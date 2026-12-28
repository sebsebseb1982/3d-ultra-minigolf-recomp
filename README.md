# 3D Ultra Minigolf — RECOMP

A C++20/SDL2 reimplementation of the engine of *3D Ultra Minigolf* (Dynamix / Sierra, 1997), for Windows, Linux and PortMaster handhelds. It is written from a study of the original executable, which is never run.

The whole game can be played on Windows: the 18 holes, practice, one to four players, the three sets of rules (*Normal*, *Hole-by-Hole*, *Race*), *Easy Putt* and *True Putt*, menus, best scores, sounds, music and films. It has been checked mostly with scripted games so far, so playing it by hand may still turn up bugs: please report them (see [Contribution](#contribution)).

At its first start, the game asks whether to play the **original** version or the **enhanced** one, with [computer players and other additions](#enhancements).

| Platform | State |
| --- | --- |
| Windows x64 | Playable from start to finish |
| Linux x64 | Built and passes the automated tests, **not played yet** |
| PortMaster aarch64 | Played on a console with muOS; other firmware not tried yet |

This repository contains **no game files**: you need your own copy of the original game, in one of the [supported versions](#supported-versions).

## Supported versions

Two versions are supported. The game recognizes them by itself and is played in their language.

**English 1.1**, that is the 1.0 CD updated with the official patch `MGPAT11.EXE`. The English CD alone is not enough:

| File | SHA-256 |
| --- | --- |
| 1.0 CD image (`.iso`) | `6ed424c875f35761c50e58b2f187626d328b19d6054e8e302c9345d20a21d1df` |
| `MGPAT11.EXE` | `9ac281f75c949e108a9fd8258ee9bd60d9b2b10a604cc8962934cbc87bb745c0` |
| `MINIGOLF.EXE` 1.1 | `d2a40f730ebe1b7b76d5dbbedd9cf10b5df52d22149451162ecd568421fc876c` |
| `DATA\MAIN.RBX` 1.1 | `66dc24937c410840887786452b9683f8e347688998dd5999716cd43b5f106755` |

**French 1.0**, as it is on the French CD, without any patch:

| File | SHA-256 |
| --- | --- |
| `MINIGOLF.EXE` French 1.0 | `611ecf32815818b7f46f2c0807f9abb840dfae3279ebdbfae3206ddb4b686666` |
| `DATA\MAIN.RBX` French 1.0 | `5a203992d2e99a76fd9bbdf3d74d8a1c00976f6ad0d5d271ddedbfe1b60104a4` |

Other versions are refused when the game starts.

## Running the game

### 1. Download

Download the latest release from the [Releases](https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/releases) page:

- Windows: `3d-ultra-minigolf-X.Y.Z-windows-x64.zip` — SDL2 is built into the executable; requires the *Visual C++ Redistributable* 2015-2022 x64
- Linux: `3d-ultra-minigolf-X.Y.Z-linux-x64.tar.gz` — requires SDL2: `sudo apt install libsdl2-2.0-0` (or your distribution's equivalent)
- aarch64 handhelds (PortMaster): `3d-ultra-minigolf-X.Y.Z-portmaster-aarch64.zip` — see [`tools/portmaster/port/README.md`](tools/portmaster/port/README.md)

Checksums are in `SHA256SUMS`.

### 2. Provide the game data

Copy the files of the game into the `data` folder of the archive. The case of the file names does not matter.

- **English 1.1:** the files of the installed and patched game.
- **French 1.0:** the content of the `MINIGOLF` folder of the CD; there is nothing to install.


```
minigolf(.exe)
data/
├── MINIGOLF.EXE        read, never run
├── *.DLX               MENGLISH and MENGDIBS, or MFRENCH and MFREDIBS
├── *.TTF, *.BMP
├── DATA/               *.RBX, *.AVI, *.CS
├── MID/                *.MID
└── *.cue, *.bin        optional: image of the CD, for its music
```

The CD also holds the music as audio tracks. To hear them, add an image of the CD as a `.cue` file and its `.bin` files, straight into `data`. An `.iso` file is not enough: it has no audio tracks. Without them, the game plays its MIDI files.

To check the files (names and sizes only) and see whether the music of the CD is found:

```sh
./minigolf --check-data data
```

### 3. Launch

```sh
./minigolf --play data        # Windows: .\minigolf.exe --play data
```

`--play` takes any folder that holds the game. Without it, the game is looked for in the current folder, then in that of the program, but **not** in `data`.

| Option | Effect |
| --- | --- |
| `--fullscreen` | Full screen; Alt+Enter switches at any time |
| `--no-intro` | No logo and no films |
| `--synthesizer` | Built-in synthesizer instead of the MIDI music of Windows |
| `--user-directory DIRECTORY` | Where the settings and best scores are kept |
| `--seed N` | Same random draws in every game |
| `--original`, `--enhanced` | Chooses the version without asking, for this time only |
| `--offline` | Never looks for updates |
| `--version` | Version of the port |

Settings (`MINIGOLF.INI`, and `ENHANCEMENTS.INI` for the additions) and best scores (`SCORES.BST`) are kept in `%APPDATA%\3d-ultra-minigolf` on Windows and `~/.local/share/3d-ultra-minigolf` on Linux. The English and French versions share them; use `--user-directory` to keep them apart.

### Controls

- **Mouse:** as in the original. Keep the pointer at the top of the screen for a second to show the menu bar.
- **Controller:** sticks to move the pointer, directional pad for the buttons of the menus or fine moves, **A** to click, **X** for the right click, **B** or **Start** for the options, **Y** held to go faster (enhanced version).

## Playing on a network

In the enhanced version, up to four players can play together, each on their own computer. In the main menu, use **Multi-Player** in the English version, or the **Network game** sign in the French one.

1. One player chooses *Create*, then the holes with *Courses*. The window shows the address of the game.
2. The others choose *Join*. Games on the same local network appear in the list; for another one, type its address.
3. The first player starts the game when everyone is there.

- Everyone needs the same release of the port, and the same edition of the game: English or French.
- The computer that creates the game uses port **19970**: TCP to play, UDP to be found on the local network. If Windows asks, let the game through the firewall.
- To play over the Internet, forward TCP port 19970 of the router to that computer, and give the others the public address. Nothing is encrypted: only open the port to people you trust, and close it afterwards. The project has no server of its own.
- A hole cannot be restarted, computer players cannot join, and the results do not enter the best scores. If the player who created the game leaves, it ends for everyone.

## Enhancements

In the enhanced version, the **Enhancements** sign of the *Preferences* screen; in both versions, *Preferences > Enhancements* in the menu bar. Each one can be turned off, and the original version has none of them.

- **Network games**: see [above](#playing-on-a-network).
- **Computer players**, in four levels: *Beginner*, *Amateur*, *Professional*, *Champion*. When a player signs in, click the *Human* sign to change it: its bulbs show the level. They play every course with the same physics as you, and never enter the best scores. A champion needs about 52 strokes for the 19 courses (par 55), a professional 61, a beginner 142.
- **Faster game**: hold the space bar while the balls roll or a computer plays; their speed can also be set.
- **Short waits** between the holes.
- **Longer aiming line**, with its bounces. The aiming line itself is turned on in the options of the game.
- **Smooth rotation of the club**: it follows the pointer exactly. In the original, it turns by steps of up to 3 degrees, and so does the shot.
- **Smoother picture** when the window is larger than 640×480.

In both versions:

- **Languages**: English, French, German, Spanish and Italian, whatever the version of the game files. Most words of the original menus are drawn in its pictures and keep their language, like the voices. See [docs/TRANSLATING.md](docs/TRANSLATING.md) to correct a language or add one.
- **Updates**: if you agree, the game asks GitHub for the latest release when it starts, and can install it. It sends nothing about you, checks the SHA-256 of the file, and never touches the `data` folder. On a handheld, it needs Wi-Fi and the libcurl of the system; the launcher `3D Ultra Minigolf.sh` is not updated.
- **Music**: that of the CD or the MIDI files, if there is an [image of the CD](#2-provide-the-game-data). The CD comes first, as in the original.
- **Full screen** is remembered.

## Known differences from the original

- **Network games**: those of the English version used services that no longer exist (SIGS, DirectPlay). The enhanced version has [its own](#playing-on-a-network), which cannot talk to the original program. In the original version, the button is greyed out. The French version 1.0 has a quick game there instead, which works.
- **Web Site**: the site of Sierra no longer exists; the button opens this repository.
- **Help** (`MGHELP.HLP`, "On-Line Manual"): not shown; the help buttons do nothing.
- **Music:** on Linux and handhelds, a simple synthesizer replaces the sound card. The music of the CD is played from an image, not from a disc in a drive.
- **Text:** same fonts, but the letters are drawn and smoothed by the project, not by Windows. The menu bar and the "About" box use the game's font instead of the system's.
- **Quick game** (French version): never enters the best scores. In the original, it could after another game, in the list of that game.
- **Loading:** the progress bar of the scoreboard is simulated, as loading is almost instant.
- **Jungle:** the door can close on the ball and hold it between its two leaves. As far as its code shows, no shot moves the ball any more in the original; the enhanced version lets it leave.
- **The Incredible Machine:** in our simulations, the ball may get stuck on a conveyor belt. The original code seems to do the same, without proof.

As the original is never run, faithfulness relies on reading its code and on comparisons with `PUTTING.AVI`, a film of the real game. See [docs/VALIDATION.md](docs/VALIDATION.md) (in French) for what was checked and how.

## Still to do

- Try the game on handhelds with other firmware than muOS.
- Play it on Linux.
- Play a network game between separate computers: so far, it was only tried with several copies on one computer.
- Listen closely to the music and sounds.

If you can help with any of these, please [open an issue](https://github.com/sebsebseb1982/3d-ultra-minigolf-recomp/issues/new/choose). To support the project, see [SPONSORING.md](SPONSORING.md).

## Building from source

Requirements: CMake 3.21 or later, a C++20 compiler (Visual Studio 2022 or GCC 11+) and, for the tests, Python 3.12.

```sh
python -m pip install -r tools/requirements-analysis.txt
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release     # Windows: -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

If SDL2 is installed on your system, the build uses it (`libsdl2-dev` on Linux). Otherwise, SDL2 is downloaded and built automatically.

The tests do not require game data; the few that use it are skipped when it is absent. In addition to the game (`minigolf`), the build produces `minigolf-data`, which checks and reads the original files.

More documentation, in French:

- [docs/DEVELOPPEMENT.md](docs/DEVELOPPEMENT.md): progress, all the commands (course viewer, sprite export, Ghidra, cross-builds) and the layout of the code
- [docs/RECONSTRUCTION.md](docs/RECONSTRUCTION.md): how the original is studied
- [docs/FORMATS.md](docs/FORMATS.md): the file formats of the game
- [docs/VALIDATION.md](docs/VALIDATION.md): the test report
- [docs/TRANSLATING.md](docs/TRANSLATING.md): the languages (in English)

## Versioning

Versions are calculated automatically from [Conventional Commits](https://www.conventionalcommits.org): `fix:` increments the patch version; `feat:` and breaking changes increment the minor version. Every release is built and tested on Windows and Linux, and cross-compiled for PortMaster. See [docs/RELEASING.md](docs/RELEASING.md) for details.

## Contribution

Contributions are welcome; see [CONTRIBUTING.md](CONTRIBUTING.md) for the full guide. For substantial changes, please open an issue first to discuss the proposed approach. When reporting a bug, include the port version, operating system, screenshot or video, steps to reproduce it, and any relevant error messages or logs.

## License and rights

The project's code and documentation are released under the [GNU GPL v3](LICENSE) or, at your option, any later version. You may use, study, modify, and redistribute them, provided that every redistributed version, modified or not, remains under the same license and includes its source code. Third-party components are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

This license applies only to this repository. *3D Ultra Minigolf* remains the property of its rights holders. This project does not distribute the game's code or data. You must own a copy of the game to play it.
