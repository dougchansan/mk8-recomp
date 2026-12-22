# MK8D Local Multiplayer 1.1.1

Two to eight local players in one race of Mario Kart 8 Deluxe, on one screen: 2–4 players use the game's own layouts; 5–6 players a 3×2 grid and 7–8 players a 4×2 grid, as on Nintendo Switch 2. With five or seven players, the spare cell shows a rotating race camera.

This project is published as source only. You build the two mod files yourself from your own dump of the game (see `BUILD.md`); the build reads the few original instructions it needs from that dump. The source contains no Nintendo code, game data, keys or firmware. Do not redistribute the files you build.

## Requirements

- **Game:** Mario Kart 8 Deluxe for Nintendo Switch, **update 4.0.0**. The patch matches only main build ID `2C336A9BCF79C3040CE506CDD391B578` and does nothing on any other version.
- **Emulator:** tested with suyu from [`dougchansan/suyu-v0.0.4`](https://github.com/dougchansan/suyu-v0.0.4) (`mk8-recomp` branch, v0.0.12 line) on Windows, and with a Linux build of the same fork (v14.1.0) on Ubuntu 24.04 with an NVIDIA RTX 3090. Other emulators and versions have not been tested.
- **Memory layout:** 8 GB (System → Memory layout). This is the tested setting.
- **Controllers:** one per player. Configure players 1..N in the emulator's input settings.

## Install

1. In the emulator, right-click Mario Kart 8 Deluxe → **Open Mod Data Location**.
2. Create a folder `MK8D Local Multiplayer` there and copy the two files you built (`exefs/eight-player.pchtxt` and `exefs/subsdk1`) into its `exefs` subfolder, so they sit at `<mod location>/MK8D Local Multiplayer/exefs/eight-player.pchtxt` and `.../exefs/subsdk1`.
3. Right-click the game → **Properties → Add-Ons** and make sure **MK8D Local Multiplayer** is ticked.
4. If you launch the game from an extracted game folder instead of an installed or packaged copy, also copy `subsdk1` into that folder's ExeFS, next to `main`. Without it the game hangs at boot (seen on Linux).
5. Optionally compare your build with the reference hashes in `BUILD.md`.

## Play

Choose **Multiplayer** on the main menu and pick 2P–8P. When the controller window opens, make sure every player's controller is connected (for 5–8 players, tick each player's box), then press **OK**.

## What works (tested, 2026-11 and 2026-12)

- Character and kart selection for every player, a full race, the standings and the next race, at 2–8 players.
- Whole Grand Prix cups including the award ceremony: 16 cup ends at 4–8 players in an overnight run of 68 races (1.0.0), and 7 more at 5 and 8 players (1.1.0). A later 8-player cup on 1.1.0 did crash in the closing replay; with the 1.1.1 fix, three 8-player cups and one cup each with 5, 6 and 7 players on Linux, and one 8-player cup on Windows, ended cleanly, as did a 4-player cup on Linux. All human players count toward the cup's star rating, and the replay commentary plays.
- Any player can pause, at 2–8 players. The pause menu and its Quit dialog follow the player who paused; the other controllers do not move its cursor. Quitting a race was checked at 4–8 players, followed by a new race; only the pauser's B cancels the Quit dialog.
- Each player's controller accelerates and looks behind for their own kart only (checked at 2–8 players); steering was checked at 5 and 7 players.
- The pause screen shows one help panel per player at 5–8 players, and each player toggles their own Smart Steering, Auto-Accelerate and tilt controls.
- Frame rate on a Ryzen 9 9950X3D with a Radeon RX 9070 XT: a steady 60 FPS at 2–4 players; at 8 players medians of 41–60 depending on the course.

## Known limits

- Only update 4.0.0 of the Switch 1 game.
- The award ceremony keeps the game's single podium camera.
- 5–8 players is local split-screen only. Online Play, Wireless Play and LAN Play keep the game's own limit of one or two players per console. LAN Play still unlocks (L + R + left stick on the main menu) and behaves as it does without the mod; no LAN race between two machines was played in testing.

## Changes in 1.1.1

- Fixed: the replay after a Grand Prix cup could crash the game with 5–8 players.
- Fixed: a second 8-player cup in the same session got stuck at character select. On 1.1.0, restarting the game avoids it.

Not tested on 1.1.1: macOS hosts, a raced second cup in one session on Windows or with 5, 6 or 7 players, and a real Switch.

## Changes in 1.1.0

- Players 5–8 can pause, and the pause menu answers only the player who paused.
- The Quit dialog draws above the pause buttons and the race views, so Yes and No are visible at every player count.
- All human players count toward a Grand Prix cup's star rating, and the replay commentary plays at 5–8 players.
- Fixed: in 1.0.0, quitting a race with 5–8 players from the pause menu crashed suyu.

## Remove

Untick the mod in **Properties → Add-Ons**, or delete its folder.

## Licence

MIT; see `LICENSE.txt`. Nintendo, Nintendo Switch and Mario Kart are trademarks of Nintendo. This project is not affiliated with or endorsed by Nintendo.
