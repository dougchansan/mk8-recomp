# Building MK8D Local Multiplayer 1.0.0 from source

This produces the mod's two files, `exefs/eight-player.pchtxt` and `exefs/subsdk1`. You need your own dump of Mario Kart 8 Deluxe update 4.0.0. The source contains no instruction words from the game. Every original instruction the hooks replay, and every value the patch checks against, is read from your dump's `main` while you build; `subsdk0` is read only to place the module. The resulting files contain those few relocated instructions, so build them yourself and do not redistribute them.

## Requirements

- Windows (the build script calls the `.exe` LLVM tools; on other systems set `LLVM_BIN` and adjust the tool names in `runtime/build.py`).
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
2. `generate_patch.py` checks your `main` again (build ID, segment hashes and a SHA-256 fingerprint of the 431 locations the patch replaces), then writes `exefs/eight-player.pchtxt` and copies the module to `exefs/subsdk1`. It refuses any other game version.
3. `verify.py` checks the build ID, the segment hashes and every patched location again.

The tested build of these sources gives `subsdk1` SHA-256 `ee8978409d7f859eaf533976b4c70951ce1c9597443ee0cea186e615f5894cd6` and `eight-player.pchtxt` SHA-256 `6e4197da2f5c01d4c38ed17e2f40b59f25d4249e73596cec9639530fb0e9b0c0`. Install the two files as described in `INSTALL.md`.

## Layout

- `runtime/`: the module's C and AArch64 assembly, its linker script and the build script. `v3_pause_guide.S` and `v3_pause_page.c` are the per-player pause guide; `v3_voice_guard.S` keeps the Grand Prix cup end from crashing with players 5–8.
- `generate_patch.py`: the patch records (site → replacement or hook) and the patch writer.
- `verify.py`: the build ID, segment-hash and fingerprint checks for every patched location.
- `orig_words.py`: reads the original instructions from your dump at build time.

## Licence

MIT; see `LICENSE.txt`.
