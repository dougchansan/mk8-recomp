# mk8-recomp

Mario Kart 8 Deluxe on PC, three ways:

- **Local multiplayer for 2–8 players** in one race, on one screen. This is a mod for the Switch game, played in the suyu emulator. Version 1.1.5 is the current source.
- **A static recompiler inside suyu.** It translates the game's AArch64 code to native x86-64 ahead of time. It reached 56–60 FPS in September 2026, and its releases live in the suyu fork.
- **A standalone native runtime**: recompiled CPU code with native graphics, audio, input and storage, without the emulator. The complete source is in [`native/`](native/README.md): one script builds it from your own copy of the game. There is no download.

This repository is `dougchansan/mk8-recomp`.

## Status

| Track | State | Details |
|---|---|---|
| Local multiplayer mod | **1.1.5**: 2–8 players; 1.1.4 is the last one tested in suyu | [below](#local-multiplayer-28-players) |
| Static recompiler in suyu | v0.0.11 (September 2026); no longer developed here | [below](#static-recompiler-in-suyu-historical) |
| Native PC version | **0.2.3** source: build it from your own game, 1–8 players, a Mii maker, up to 240 FPS, ultrawide | [native/](native/README.md) |
| Older native recipe | **0.1.1**, replaced by 0.2.3 on Windows; still the tested one for Linux and macOS | [below](#older-native-recipe-011) |

## Local multiplayer (2–8 players)

Two to eight local players race together on one screen:
- **2–4 players:** the game's own layouts.
- **5–6 players:** a 3×2 grid.
- **7–8 players:** a 4×2 grid, as Nintendo Switch 2 does. With five or seven players, the spare cell shows a rotating race camera.

The mod is a patch file plus a small module compiled from this project's own C. It is published as source only, in [`mods/local-multiplayer`](mods/local-multiplayer). You build both files from your own dump of the game: the build reads the few original instructions the hooks need from that dump, so the source holds no Nintendo code, game data, keys or firmware. Do not redistribute the files you build.

**Requirements**
- Mario Kart 8 Deluxe, update **4.0.0**. The patch checks main build ID `2C336A9BCF79C3040CE506CDD391B578` and does nothing on other versions.
- suyu from [`suyu-emu/suyu-main`][fork] (`mk8-recomp` branch, v0.0.12 line). This is the only emulator tested.
- Memory layout set to 8 GB.
- One controller per player.

Build: see [`BUILD.md`](mods/local-multiplayer/BUILD.md) (LLVM, Python 3.12 and your 4.0.0 ExeFS). Install and play: see [`INSTALL.md`](mods/local-multiplayer/INSTALL.md). In short, copy the two built files into the game's mod data location, enable the mod under Add-Ons, then choose **Multiplayer → 2P–8P**.

**What was tested (November–December 2026)**
- 2–8 players: character and kart selection, a full race, the standings and the next race.
- Each controller drives and looks behind for its own kart only.
- The pause screen shows one help panel per player, and each player toggles their own assists.
- Any player 1–8 can pause. The pause menu and the Quit dialog follow the player who paused; quitting a race works at 4–8 players, and only the pauser's B cancels the Quit dialog.
- Whole Grand Prix cups end and return to the menu; the 1.1.1 build was checked at 4–8 players. Every human player counts toward the cup's star rating, and the replay commentary plays.
- Frame rate on a Ryzen 9 9950X3D with a Radeon RX 9070 XT: a steady 60 FPS at 2–4 players; at 8 players medians of 41–60 depending on the course.

**Known limits**
- Only the Switch 1 game's update 4.0.0.
- 5–8 players is local split-screen only. Online, Wireless and LAN Play keep the game's own limit of one or two players per console. LAN Play behaves as it does without the mod; no LAN race between two machines was played.
- The award ceremony keeps the game's single podium camera.
- Linux was tested on one machine (RTX 3090) at 4–8 players; at 8 players races ran at about 27–42 FPS. macOS hosts are not tested.

**1.1.5 changes:** players 5–8 choose their Mii with L and R on the Mii tile, and L no longer stops the game on the character screen.

**1.1.4 changes:** players 5–8 race as the racer they pick. Before, picking one of the last eight Booster Course Pass racers gave them the racer their cursor had passed before. Their preview also shows their Mii as soon as they move to it.

**1.1.3 changes:** fixes racing as a Mii. On 1.1.2, an 8-player race with a Mii could freeze shortly after the start. With that fixed, the way back to the menu still ended in a black screen when player 1 was a Mii; that is fixed too.

**1.1.2 changes:** players 5–8 now get what players 1–4 have at character and kart select: discs under the karts, part icons, part names, a glider that follows the choice, and a mark on the chosen character. Their button presses no longer clash with those of players 1–4. All views open a race together, the road no longer disappears in some of them with 5–8 players, and a smaller race after a bigger one gets the right screen layout. Without the Booster Course Pass, players 5–8 no longer get stuck after picking one of its racers.

**1.1.1 changes:** fixes two 1.1.0 bugs. The replay after a cup could crash the game with 5–8 players, and a second 8-player cup in the same session got stuck at character select.

**1.1.0 changes:** players 5–8 can pause; the Quit dialog draws above the pause buttons and the race views; all human players count toward the star rating; the replay commentary plays at 5–8 players. It also fixes a 1.0.0 crash: quitting a race with 5–8 players from the pause menu closed suyu.

The full test record is in [multiplayer acceptance](docs/multiplayer-acceptance.md).

## Native PC version

The folder [`native/`](native/README.md) has everything to build Mario Kart 8 Deluxe as a Windows program from your own decrypted dump of update 4.0.0. The script translates the game's program and shaders on your PC and compiles them with our runtime. It includes the 2–8 player mod, the black-kart fix for split screen, a race display that moves to the edges of ultrawide screens, and 120 and 240 FPS modes. Nothing from the game is in the repository. Needs, steps and known problems are in its [README](native/README.md).

## Older native recipe (0.1.1)

The [Belmante runtime integration](integrations/belmante-runtime/README.md) connects statically recompiled CPU code to native Vulkan graphics, audio, input and storage.
- **Single player:** it completes the Mushroom Cup, including underwater and anti-gravity driving. Measured normal-speed runs average 59.50–59.96 FPS across those courses.
- **Input:** keyboard, XInput pads and wired Switch-layout USB pads (PowerA, HORI).
- **Saves:** they persist across restarts.

**Still open**
- Full-game compatibility.
- Subjective audio and control checks.
- Higher refresh rates.
- Local multiplayer at 7–8 players: 6–9 FPS in November 2026. Translating the game's GPU commands to Vulkan is CPU-bound there, and seven players also show a bloom flash.

**Native runtime 0.1.1 (source only, December 2026)**

The tag `native-runtime-v0.1.1` marks a tested recipe, not a download. You prepare the pinned upstream runtime, generate the recompiled code from your own 4.0.0 dump and compile it yourself; see [Prepare locally](integrations/belmante-runtime/README.md#prepare-locally). Nothing game-linked is published, and the executable you build must not be redistributed.

0.1.1 fixes the integrated-GPU boot hang in 0.1.0 (`native-runtime-v0.1.0`). On the 9950X3D's built-in Radeon graphics (driver 2.0.353) the 0.1.0 game hung about 11 s into boot (`GPU hang (vkQueueSubmit)`), because that driver writes the wrong layers when the game draws into compressed BC3 textures. 0.1.1 draws those into an ordinary staging image and copies the blocks in. Its Grand Prix race reaches the results table at about 20–38 FPS on the integrated GPU, with memory peaking near 8.6 GB (textures live in system memory there, so the default memory limit on integrated GPUs is 16 GB), and at 60.00 FPS on the RX 9070 XT (worst frame 41 ms). The GPU checks pass on both.

The 0.1.0 release test, on Windows 11 with a Ryzen 9 9950X3D and a Radeon RX 9070 XT (driver 26.11.2), building with no prebuilt modules:
- The generated code matched the private reference build file for file (406 of 406).
- All 57 test suites and the 8 device-fixture variants passed, including 3,253 GPU checks.
- A Grand Prix race ran through all three laps to the results table: 59.89 FPS over a 298 s racing window, median frame 16.67 ms, worst 37 ms, with no fatal errors.

Known issues:
- **Integrated GPUs:** only this one integrated GPU and driver were tested, with one race each.
- **Vulkan glue:** the release test reused previously generated `vk_gen.h/.cpp`. Regenerating them from the `vk.xml` of Vulkan-Headers 1.4.345 (on `main` after 0.1.1) gives byte-identical files.
- **Linux (on `main` after 0.1.1):** the 0.1.1 tag does not build on Linux. On `main` the recipe builds there with SDL3 and the system libavcodec, which decodes the menus' H.264 movies in place of Media Foundation. On Ubuntu 24.04 with a Ryzen 9 5900X and an RTX 3090 (NVIDIA 580.159.03), the Linux tests pass (37) and a Grand Prix race reaches the results table at 51.9 FPS (median 17.5 ms per frame). Translating the game's GPU commands is CPU-bound on that processor. That run used a virtual X display with muted audio and scripted keyboard input.
- **macOS (on `main` after 0.1.1):** the recipe builds on Apple silicon with Apple clang, SDL3, MoltenVK and the system libavcodec. On a MacBook with an Apple M5 (macOS 26.1, MoltenVK 1.4.2), the tests pass (37) and a Grand Prix race reaches the results table at 59.8 FPS (median 16.7 ms per frame). macOS 26 reserves a 24 GB block at a random address in the only free part of the guest's address range at every launch, so on macOS the runtime places the guest's heap, alias, stack and kernel regions at startup. MoltenVK has no BC3 render targets, conditional rendering or null descriptors, and Metal rejects depth formats as color targets; the runtime falls back for each. That run used muted audio and input scripted inside the runtime.
- **Not tested:** Windows 10, Intel GPUs, NVIDIA on Windows, Wayland, Intel Macs, macOS before 26, physical controllers in this build, and courses beyond the Mushroom Cup.

Progress and measurements: [native runtime progress](docs/native-runtime-progress.md). Older revision notes: [native runtime history](docs/native-runtime-history.md).

## Static recompiler in suyu (historical)

In September 2026 the suyu fork gained an ahead-of-time AArch64 recompiler. The last release from this line is [v0.0.11][v0011]; newer suyu releases are on the [fork][fork-releases].

| Mode | Use |
|---|---|
| Dynarmic JIT (default) | The most compatible. Runs Mario Kart 8 Deluxe at 60 FPS. |
| Hybrid JIT + AOT (experimental) | Pre-compiled code, with JIT fallback for anything it does not cover. |
| Static AOT (experimental) | Pre-compiled code only. Close to JIT speed on MK8D, tested on that game only. |

Race FPS for Mario Kart 8 Deluxe 4.0.0 (capped at 60), 3 runs each, 2026-09-22 to 2026-09-24:

| | Dynarmic JIT | Static, v0.0.10 | Static, v0.0.11 |
|---|---|---|---|
| Windows x64 (Ryzen 9 9950X3D, RX 9070 XT) | 60 | 23.7 | **56.1** |
| macOS Apple Silicon | 59–60 | 53.7 | **59.9** |
| Linux x64 (RTX 3090) | 60 | 39.4 | **59.8** |

The export workflow from that line was retired in October 2026. Its findings are kept in [archived suyu findings](docs/suyu-recompiler-findings.md). Static mode is a per-title result for MK8D 4.0.0, not a compatibility guarantee.

## Release policy

**Public game-linked binaries are prohibited.** No recompiled title code, linked executables, shaders, game data, keys or firmware are published. This holds even after the native runtime works. Only reviewed, authored material can be public. Every candidate archive must pass `python3 scripts/dist_audit.py --artifact <archive>` and a provenance review before it is published. See [LEGAL.md](LEGAL.md), the [distribution audit](docs/distribution-audit.md) and [build notes](docs/native-builds.md).

## What this repository contains

Our own code, build tooling and documentation. No game data, no Nintendo code, no keys, no firmware and no generated C; that material is produced locally from the user's own game and is gitignored. Title-specific tests use lawfully obtained, locally supplied game inputs.

```
docs/          architecture, measurements, policy
integrations/  the older native recipe (0.1.1)
mods/          the local multiplayer mod, source only
native/        the native PC version, built from your own game
scripts/       reproducible PowerShell/Python
tests/         decoder tests and differential validation
third_party/   the suyu submodule, pinned to a commit on our fork
```

**Start here**
1. [Native PC version](native/README.md)
2. [Native runtime progress](docs/native-runtime-progress.md)
3. [Multiplayer acceptance](docs/multiplayer-acceptance.md)
4. [Private development vs. public-source policy](docs/native-builds.md)
5. [Distribution audit](docs/distribution-audit.md)

## The emulator

`third_party/suyu` is a submodule of [`suyu-emu/suyu-main`][fork], branch `mk8-recomp`, pinned to an exact commit. suyu was archived upstream, so the fork continues it: the base is `suyu-emu/suyu-v0.0.4` at `d1d09321d7ab84252291e05b3efbc8a8dfa57481`, GPL-3.0-or-later. See [`PROVENANCE.md`][prov] in the fork for the base, the licensing and the significant changes:

```
git -C third_party/suyu diff d1d09321d7ab84252291e05b3efbc8a8dfa57481..mk8-recomp
```

Several of those commits fix defects in suyu itself, not just the recompiler. The most notable: installed updates and DLC were never indexed in NAND, for any title. The fork's `externals/dynarmic` points at [`dougchansan/dynarmic`][dyn] because upstream committed a header containing an absolute path from a developer's machine.

## Licence

GPL-3.0-or-later, matching upstream.

## References

Software this work builds on, studies or compares against. Each keeps its own licence; versions are the ones recorded in this repository or its build inputs.

1. **SuperMarioWonderRecomp**, BelmanteGu (Projeto Belmante). <https://github.com/BelmanteGu/SuperMarioWonderRecomp>, MIT. The native runtime and AArch64-to-C++ recompiler that the [Belmante integration](integrations/belmante-runtime/README.md) adapts, pinned at `010ed7a596a621c15d3a8dfa5795ca8c3668b066` (`UPSTREAM.json`, `LICENSE.upstream`). Its repository is no longer online; `native/` carries the complete adapted source under its licence.
2. **suyu v0.0.4**, suyu-emu, base commit `d1d09321d7ab84252291e05b3efbc8a8dfa57481`, continued as [`suyu-emu/suyu-main`][fork], GPL-3.0-or-later (with GPL-2.0-or-later files inherited from yuzu; see its [`PROVENANCE.md`][prov]). The emulator host of the static-recompiler track and the multiplayer mod, the reference for Switch GPU behaviour, and the side-by-side reference for native visual checks.
3. **Eden** <https://git.eden-emu.dev/eden-emu/eden> and **yuzu**, the emulators the current suyu line descends from. Its `shader_recompiler` (Maxwell to SPIR-V) is used offline to translate MK8D's shaders.
4. **sirit**, the SPIR-V emitter used by that translator: Eden's fork <https://github.com/eden-emulator/sirit> (from ReinUsesLisp's original sirit). Its v1.0.5 source carries GPL-3.0 and AGPL-3.0 licence texts.
5. **Ryujinx shader translator** (`Ryujinx.Graphics.Shader`, MIT), as maintained by Ryubing <https://codeberg.org/Software_arch/Ryubing> (upstream build input `a82350bb77`). It is used by upstream's offline SPIR-V harness with upstream's patches; MK8D's shader cache comes from item 3.
6. **dynarmic**, the ARM recompiler inside the suyu fork, via [`dougchansan/dynarmic`][dyn].
7. **Vulkan** headers and loader, The Khronos Group, Apache-2.0 / MIT; **SDL 3** <https://libsdl.org>, zlib; and **MoltenVK** <https://github.com/KhronosGroup/MoltenVK>, Apache-2.0, on the upstream runtime's non-Windows hosts.
8. **envytools** <https://github.com/envytools/envytools> and **Switchbrew** <https://switchbrew.org>: Maxwell GPU and Switch system documentation used by upstream and by this work.
9. *Sony Computer Entertainment v. Connectix* (9th Cir. 2000) and *Sony Computer Entertainment v. Bleem* (9th Cir. 2000), cited in [LEGAL.md](LEGAL.md).

Nintendo, Nintendo Switch and Mario Kart are trademarks of Nintendo. This project is not affiliated with or endorsed by Nintendo. As upstream states, the NVN API is reverse engineered from binaries; no leaked NVN headers are used.

[fork]: https://github.com/suyu-emu/suyu-main/tree/mk8-recomp
[fork-releases]: https://github.com/suyu-emu/suyu-main/releases
[prov]: https://github.com/suyu-emu/suyu-main/blob/mk8-recomp/PROVENANCE.md
[dyn]: https://github.com/dougchansan/dynarmic/tree/mk8-recomp
[v0011]: https://github.com/suyu-emu/suyu-main/blob/v0.0.11/docs/releases/v0.0.11.md
