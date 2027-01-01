# Native PC version, built from your own game

This folder holds the source of the native Windows version of Mario Kart 8 Deluxe: no emulator. `build.py` translates the program in **your own** copy of the game to C++, translates its shaders, and compiles both with the runtime in this folder. It includes the 2-8 player mod from `mods/local-multiplayer`.

There is no download, and nothing from the game is in this repository. Everything `build.py` writes to `local/` is made from your game: keep it on your PC and do not share it.

## What you need

- Windows 11 and a graphics card with Vulkan 1.3.
- 32 GB of memory is best for compiling (use `--jobs 4` with less), and about 30 GB of free disk space.
- Visual Studio, or its free Build Tools, with "Desktop development with C++" (this includes CMake and Ninja).
- [LLVM](https://llvm.org) 22: `winget install LLVM.LLVM`
- Git, and Python 3.12 or newer, then: `python -m pip install capstone fonttools numpy`
- Your own copy of Mario Kart 8 Deluxe with **update 4.0.0**, already decrypted:
  - a folder with the ExeFS files `main`, `sdk`, `subsdk0` and `main.npdm`;
  - the RomFS with the update applied, as one file (about 12 GB).

This project does not help with making or decrypting those files.

## Build

```
git clone https://github.com/dougchansan/mk8-recomp
cd mk8-recomp/native
python build.py --exefs PATH_TO_EXEFS --romfs PATH_TO_ROMFS_FILE
```

If it stops, fix what it names and start it again: finished steps are kept. The RomFS is used where it is, so leave it there.

Options: `--jobs N` (how much runs at once), `--work FOLDER` (build somewhere else), `--dlc FOLDER` (RomFS images of your add-on content, each named `TITLEID.romfs`), `--mii-romfs FILE` (your own Mii face parts), `--font FILE.ttf`, `--tests`.

## Play

```
python tools/play.pyw
```

The window sets the number of players, full screen, frame rate (60, 120 or 240), picture size, sharpening and ultrawide, and shows which controller belongs to which player. On an ultrawide screen the display of races, time trials and battles moves out to the edges. What several players share, such as the map and the battle timer, stays between their views.

Your save is `local/play/runtime/user/save/userdata.dat`. The last ten are kept in `local/play/save-backups`, and the window can bring in a save of yours. A new save starts with one standard Mii, because the game insists on having one.

### Your own Miis

**Miis...** in the window opens a Mii maker: face, hair, eyes, glasses, beard, height and so on, with a picture you can turn. Save, start the game, and they are in the Mii list on the character screen. There is room for 60. They are kept in `local/play/runtime/user/mii.bin`, with the version before in `mii-before.bin`.

## Known problems

- Miis do not look exactly as on a console: the face parts belong to the console, not to the game, so `tools/make_mii_parts.py` draws a simpler set of its own. With `--mii-romfs` your own set is used instead.
- The few texts drawn with a system font use Arial. For Chinese, Japanese or Korean give a font that has them with `--font`.
- The first races stutter while the graphics driver compiles; later ones do not.
- In a 3-player test one kart was still drawn black at the edge of a view. One way this could happen is closed since, but not shown to be that one.
- Players 5-8 cannot open the Mii list: on the Mii tile they go through the Miis with L and R, and A confirms. They cannot choose a colour of Yoshi, Shy Guy and the like.
- It was tested with scripted input; eight real controllers were not tested.
- `build.py` is for Windows. The runtime has Linux and macOS code, but this version was not built there.

## How it works

| Folder | What it does |
|---|---|
| `recomp/` | translates ARM64 program files to C++ |
| `runtime/` | stands in for the console: memory, threads, files, sound, controllers, and graphics through Vulkan |
| `games/mk8d/` | what is special to this game |
| `tools/game_shaders/`, `tools/make_shaders.py` | find the shaders in your files and translate them to SPIR-V |
| `tools/make_system_files.py` | makes the fonts and version record |
| `tools/make_mii_parts.py` | draws the heads, hair and faces of Miis |
| `tools/mii_maker.py`, `tools/mii_draw.py` | the window to make Miis, and its pictures |
| `tests/` | unit tests: build with `--tests`, then `ctest --test-dir local/build` |

`IN-BETWEEN-FRAMES.md` explains the 120 and 240 fps modes, `BUILD-SPEED.md` the compile options. Some comments name `docs/` files of the original project that are not included here.

## Licence and credit

The recompiler and the runtime began as SuperMarioWonderRecomp by BelmanteGu (Projeto Belmante), MIT: see `LICENSE`. That project's repository is no longer online, so the complete source is here instead of a patch. The shader translator in `tools/game_shaders/` uses suyu's shader recompiler, which its build downloads; it and files marked so are GPL-3.0-or-later. SDL is zlib-licensed and is downloaded by `build.py`.

Other parts keep their own licence, named in each file: the Mii tables in `runtime/src/native_mii/` come from Ryujinx (MIT) and yuzu (GPL-2.0-or-later), and the sharpening shaders in `tools/shaders/fsr/` follow AMD FidelityFX FSR 1.0 (MIT). Because of the GPL parts, treat the finished program as a whole as GPL-3.0-or-later.

Mario Kart is a trademark of Nintendo. This project is not connected with Nintendo.
