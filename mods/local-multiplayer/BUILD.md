# Building MK8D Local Multiplayer 1.1.0 from source

This produces the mod's two files, `exefs/eight-player.pchtxt` and `exefs/subsdk1`. You need your own dump of Mario Kart 8 Deluxe update 4.0.0. The source contains no instruction words from the game. Every original instruction the hooks replay, and every value the patch checks against, is read from your dump's `main` while you build; `subsdk0` is read only to place the module. The resulting files contain those few relocated instructions, so build them yourself and do not redistribute them.

## Requirements

- Windows (tested). Linux and macOS should work with LLVM's `clang` on `PATH` or `LLVM_BIN` set, but are untested.
- LLVM (tested with clang 22.1.8): `winget install LLVM.LLVM`, or set `LLVM_BIN` to its `bin` folder.
- Python 3.12 or newer.
- The update 4.0.0 ExeFS of Mario Kart 8 Deluxe (main build ID `2C336A9BCF79C3040CE506CDD391B578`), extracted from your own copy: a folder with `main` and `subsdk0`.

## Build

```
python runtime/build.py PATH_TO_YOUR_EXEFS
python generate_patch.py PATH_TO_YOUR_EXEFS
python verify.py PATH_TO_YOUR_EXEFS/main
```

1. `runtime/build.py` checks your `main` (build ID and segment hashes), reads the original instructions the hooks need from it into `runtime/build/orig_words.h`, and compiles the guest module into `runtime/build/subsdk1`, with its `manifest.json`. You can also pass the dump through the `MK8_EXEFS` environment variable.
2. `generate_patch.py` checks your `main` again (build ID, segment hashes and a SHA-256 fingerprint of the 449 locations the patch replaces), then writes `exefs/eight-player.pchtxt` and copies the module to `exefs/subsdk1`. It refuses any other game version.
3. `verify.py` checks the build ID, the segment hashes and every patched location again.

The tested build of these sources gives `subsdk1` SHA-256 `2663e2c9e2a1f7cf2b74b13f1c516776d5dce1adf66f0895bc644a4ffc273712` and `eight-player.pchtxt` SHA-256 `72d564ac9ad2db76930f6138a2c48aedf5cf1a0077f7e876efd316d42341cf97`. Install the two files as described in `INSTALL.md`.

## Layout

- `runtime/`: the module's C and AArch64 assembly, its linker script and the build script. `v3_pause_guide.S` and `v3_pause_page.c` are the per-player pause guide; `v3_pause_owner.c` lets players 5–8 pause and routes the pause menu and Quit dialog to the player who paused; `v3_dialog_layer.c` draws that dialog above the views; `v3_gp_end.c` widens the Grand Prix end (star rating, replay commentary) to eight players; `v3_voice_guard.S` keeps the cup end from crashing with players 5–8.
- `generate_patch.py`: the patch records (site → replacement or hook) and the patch writer.
- `verify.py`: the build ID, segment-hash and fingerprint checks for every patched location.
- `orig_words.py`: reads the original instructions from your dump at build time.

## Licence

MIT; see `LICENSE.txt`.
