# MK8D Local Multiplayer 1.1.5

Two to eight local players in one race of Mario Kart 8 Deluxe, on one screen: 2–4 players use the game's own layouts; 5–6 players a 3×2 grid and 7–8 players a 4×2 grid, as on Nintendo Switch 2. With five or seven players, the spare cell shows a rotating race camera.

This project is published as source only. You build the two mod files yourself from your own dump of the game (see `BUILD.md`); the build reads the few original instructions it needs from that dump. The source contains no Nintendo code, game data, keys or firmware. Do not redistribute the files you build.

## Requirements

- **Game:** Mario Kart 8 Deluxe for Nintendo Switch, **update 4.0.0**. The patch matches only main build ID `2C336A9BCF79C3040CE506CDD391B578` and does nothing on any other version.
- **Emulator:** tested with suyu from [`suyu-emu/suyu-main`](https://github.com/suyu-emu/suyu-main) (`mk8-recomp` branch, v0.0.12 line) on Windows, and with a Linux build of the same fork (v14.1.0) on Ubuntu 24.04 with an NVIDIA RTX 3090. Other emulators and versions have not been tested.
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

## Changes in 1.1.5

For players 5–8 on the character screen:

- L or ZL no longer stops the game.
- On the Mii tile, L and R (or ZL and ZR) go through your Miis; A confirms. The choice is kept for the next race, until the game is closed. Players 1–4 use the list as before.

Tested with scripted input in the native PC version only: two races with 8 players, all of players 5–8 on a Mii of their own; two with 6 players, with players 5 and 6 on theirs in the second; all kept their Mii in the race and on the next visit; and one race with 4 players. Not tested in suyu or on a real Switch, and not with real controllers.

Known flaw: players 5–8 cannot open the Mii list itself, nor choose a colour of Yoshi, Shy Guy and the like.

## Changes in 1.1.4

Character select, players 5–8:
- They race as the racer they pick. Before, picking one of the last eight Booster Course Pass racers (numbers 44–51 in the game, Birdo among them) gave them the racer their cursor had passed before.
- Their preview shows their Mii as soon as the cursor is on it. Before, it kept the last racer until the race.

Tested in suyu on Linux: one 8-player race with Miis on players 1, 5 and 8 and chosen racers on players 6 and 7. All eight raced as picked, and quitting came back to the menu.

Not tested in suyu on 1.1.4: the eight racers the first fix is about, because the test system does not own the pass (they were raced with this build in the native runtime only), whole cups, 2–7 players, Windows, macOS, and a real Switch.

Known flaw: players 5–8 cannot open the Mii list; they race as the Mii their seat already has.

## Changes in 1.1.3

Fixes for racing as a Mii. If you use 1.1.2, update: with a Mii it can freeze the game.
- An 8-player race with a Mii no longer freezes shortly after the start.
- The menu comes back after a race in which player 1 was a Mii. Without this fix the screen went black, with 4 players as well as with 8.

Tested on Linux with player 1 as a Mii: a whole 8-player cup, from character select to the menu after the award ceremony; quitting a race to the menu with 4 and with 8 players; and a second 4-player race after that.

Not tested on 1.1.3: 2, 3 and 5–7 players, a Mii picked by players 2–8, Windows, macOS, and a real Switch.

Known flaw: with 8 players, the top of player 1's Mii list is cut off by the screen edge.

## Changes in 1.1.2

Character and kart select, players 5–8:
- Their karts stand on turntable discs, as those of players 1–4 do.
- The body and glider icons of their characters show. With 6–8 players, player 1's own standard body icon could also be missing before.
- The part name and the glider on the kart follow the part they point at, and the glider opens again after they take a choice back.
- The white "chosen" mark appears on the character they picked. Before, player 5's pick marked player 1's character.
- Their button presses no longer get lost or blocked when a player 1–4 presses or picks at the same moment, and B takes a pick back.
- Their cursors use the Switch 2 colours, purple for player 7 and orange-red for player 8.
- On a second visit after a race with fewer players, their stands show their own racers again.
- Without the Booster Course Pass, players 5–8 can choose again after they pick one of its racers. Before, the notice came back again and again, or left that player stuck.

Race:
- All views fade in together and swing round the karts when a race opens. Before, players 5–8 saw the driving camera at once.
- The road no longer disappears in some views with 5–8 players. It was easiest to see in the race camera of a 5- or 7-player race.
- A race with 2–4 players after one with 5–8 uses its own screen layout again.

Tested on Linux: one cup each with 5, 7 and 8 players, from character select to the menu after the award ceremony, with no crash and the road visible on all four tracks. Cups with 4 and 6 players also ended cleanly, on the build before the road fix.

Not tested on 1.1.2: whole cups on Windows, the Booster Course Pass fix with the pass owned, macOS, and a real Switch.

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
