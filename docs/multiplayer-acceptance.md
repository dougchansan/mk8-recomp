# Multiplayer completion criteria

“CU” means the suyu emulator. Completion covers both pinned targets, local multiplayer from two through eight players, and rooms/LAN play over the internet. The separate retail Nintendo Switch Online check is skipped at the user's request and remains unverified.

## Pinned targets

| Target | Program ID | Main build ID | Path under test |
| --- | --- | --- | --- |
| Switch 1 | 0100152000022000 | 2C336A9BCF79C3040CE506CDD391B578 | Local Multiplayer 1.0.0: the 423-record package (412 plus the per-player pause guide) and paired guest |
| Switch 2 | 0400152000022000 | 870CBF290B308647CB615E9381C65FB1 | Native multiplayer, archived static-host build; update 1507328 |

Switch 1 tested 412 baseline patch SHA-256: `a54fc4f924f05f3f10e45daaffc2b24abaeb7908d652eaf535a7952d4ffa4c6c`; guest: `112ff1f425c688c9ef2cb1d3d3546e24ebd50dfda95d4fcdf1d13589c4db02eb`. Frozen actual files are preserved in `final412-five-20261116/candidate`; hashes match the six/seven/eight-player reports. Tested host: `01521faf8986094b08b6615e6d666c2c189c87d71c2615b6d0f06ceb9970ef54`. The 1.0.0 package adds the pause guide as ten more records: module SHA-256 `650afe4893a08f4a53b683c65139a94769ddbacf8565ae295554c7f18c939c2b`, mod commit `205bdb2` plus a header-comment-only patch change. The 2–5 player regression and the 8-player FPS figures below were measured on 412; the pause guide was tested on 423 at 4–8 players.

Switch 2 host SHA-256: `cf7af8d082499b3f8da8a6ff9242a379f0a08e84b9535e5a54e64c854576697a`; static bundle: `76d9368a733e21db63667295e84deb805c08d092ac5a05e43d6a34b6f001dc2f`. Executable/bundle hashes are pinned; linkage to a clean source revision remains unproven.

## Acceptance requirements

For each target/count, preserve original module/build pins, candidate/runtime hashes, controller profile, renderer, and owned process/ports. Verify selection/parts, then isolated acceleration, steering and look-behind for every seat. Review every view, HUD, border and spectator view through countdown, driving and effects. Reach legible standings with the expected human rows, then start another race with all intended HUDs/views. Stop only the owned process, verify restoration and release the rig.

Serialized bursts and screenshots establish sampled coverage, not exhaustive frames, full-cup, long-session or performance acceptance. Initial course-intro captures must not be labeled GO-confirmed.

## Current local evidence

Private paths below are relative to the mod repository's private `coordination/evidence/` folder; all referenced artifacts exist.

| Count | Switch 1 | Switch 2 |
| --- | --- | --- |
| 2 | Exact 412 (`claude412-regress-20261116`): acceleration, look-behind and own-kart checks 2/2 with the observed left/right layout (stock top/bottom layout reads UNCERTAIN); full race median 60.0 FPS with one ~3 s hitch; standings, next grid, pause/resume passed. | Fresh CF7 run: isolated A/X 2/2 and per-seat analog steering, two pause panels, two completed races, second-race all 12 point totals legible and two human highlights at 11–12. Water Park settled 32-sample burst: max near-white 0.21%, near-black 0.14%. Observed split is left/right; the initial default-layout uncertain result is retained alongside the observed-layout check. |
| 3 | Exact 412 (`claude412-regress-20261116`): acceleration, look-behind and own-kart checks 3/3; full race median 60.0 FPS (min 58.0); standings, next grid (3 views plus stock fourth quadrant), pause/resume passed. | Fresh replay in progress. First attempt stalled after an unlock-prompt navigation diversion; diagnostics preserved, unchanged-build retry underway. No three-player acceptance claim. |
| 4 | Exact 412 (`claude412-regress-20261116`): acceleration 4/4; look-behind 4/4 (P2 repeated twice clean after a passing-kart confound); full race median 60.0 FPS (min 57.0); standings, next grid, pause/resume passed. Stationary steering not separable (driver head turns). | Fresh isolated acceptance open. |
| 5 | Exact 412 (`final412-five-20261116`, reviewed in `claude412-regress-20261116`): acceleration and look-behind 5/5; own-kart steering 5/5; standings, next grid (5 views plus spare cam), pause/resume passed; settled burst max near-white 0.65%. | Archived race entry; fresh results/next-grid open. |
| 6 | Exact 412: acceleration/look-behind 6/6; pause/resume, standings, favorite toggle and Water Park 3×2 six-HUD grid passed. Settled 32-sample burst: max pane near-white 0.46%, near-black 0.55%. | Six human rows and all 12 names/icons/points legible; Water Park 3×2 six-HUD grid; six pause help panels. Isolated input checks open. |
| 7 | Exact 412: acceleration/look-behind 7/7; stationary left/right wheel response 7/7 with neutral-neighbor controls. Stadium standings have all 12 legible rows and seven human highlights; menu/badge/favorite checks and Water Park next grid passed. Settled 32 captures: active-human panes max near-white 0.60%, near-black 0.40%; spare pane bright sky reported separately. Parent stopped/restored/unlocked the rig after a read-only resource probe. | Seven human standings rows and next grid verified; final spectator geometry/clipping needs sequence/reference review. Isolated input checks open. |
| 8 | Exact 412: full-race FPS under suyu (`claude412-regress-20261116`) median 59.7, mean 58.3, 5th percentile 53.2, min 48.5. Acceleration/look-behind 8/8; actual 4×2 views, pause/resume, standings/menu and favorite toggle passed. Water Park next grid and a second complete race passed. Settled 32 captures over 32.735 s: max pane near-white 0.53%, near-black 0.33%; none excluded. Owned process stopped, five originals restored, rig unlocked. | All 12 standings rows legible, eight human highlights and Water Park eight-HUD grid. Acceleration/look-behind 8/8; static backend active, zero observed JIT transitions. Renderer assertions remain. |

Evidence:
- `final411-four-20261115/acceptance-report.json`
- `final412-six-20261115/handoff-report.json`, `guide-probe-summary.json`, and `restored-after-terminal-process.json` in that directory. The report records a live paused handoff; the later restoration artifact records cleanup.
- `final412-eight-20261116/report.json`
- `final412-seven-20261116/report.json`, `steering-summary.json`, and `parent-restored.json`. Stationary wheel response establishes steering input response, not trajectory handling.
- `switch2-six-20261115/acceptance-report.json`
- `switch2-two-20261116/acceptance-report.json`
- `switch2-seven-20261115/acceptance-report.json`
- `switch2-rig3-restore-20261115/eight-acceptance-report.json`

### 1.1.0 (449 records, December 2026)

Tested in suyu on two rigs with the 449-record build (`subsdk1` `2663e2c9…`, `eight-player.pchtxt` `72d564ac…`); details in the private `claude-campaign-20261202/` evidence and STATUS.
- Pause: players 5, 7 and 8 opened the pause menu at 8 players; the cursor followed the pauser, the other pads did nothing, and resume worked.
- Quit dialog: it follows the pauser and draws on a new layer above the pause buttons and race views (checked at 8 players with player 7 and at 4 players with player 1).
- Quit: pause → Quit → Yes survived at 8 players (player 7), 5 players (player 1) and 4 players (player 1); the next 5-player race started with six live cells. 1.0.0 (431) crashed suyu here at 5 and 8 players: the module re-showed its extra view layers in the frame between the game hiding its race layers and freeing their GPU memory. The extra layers now show only while the game's own race layer is visible.
- Grand Prix end: cups ended with no crash at 8 players (Mushroom, Flower, Star, Special, Banana) and 5 players (Banana, Leaf); the cup-grade telemetry counted all human players. The highlight reel played 354 commentary events with none skipped on the build just before the quit fix, and on the final build (8 players, after a Mushroom Cup) 379 more with none skipped.
- Quit at 6 players (player 6) and 7 players (player 7) returned to the menu with suyu running. At 7 players, player 1's B left player 7's Quit dialog open, player 7's B closed it, and Resume continued the race with seven live views.
- Not tested: non-Windows hosts, real hardware.

### 1.1.1 (450 records, December 2026)

Tested in suyu with the 450-record build (`subsdk1` `d7e4df38…`, `eight-player.pchtxt` `a53d399a…`), except where noted. Details are in the private STATUS.
- Cup-end crash in 1.1.0: seen in the one 8-player cup end run on 1.1.0 on Linux. The clip after a cup is a replay, and its loader leaves out local humans. With 5–8 humans too few of its 16 seats were left for the 12 recorded racers, so the game followed a missing racer. The last human seats are now lent to the replay and given back by the game's own restore.
- Second 8-player cup in 1.1.0: the game resets seven controller entries, so player 8's stayed behind and blocked the next character select. It is now cleared.
- Linux (Ubuntu 24.04, RTX 3090): two 8-player cups back to back in one session, one 5-player cup and one 4-player cup ended cleanly, with 12 of 12 racers in the clip and no guest exceptions. One more 8-player cup ended cleanly on a build with only the crash fix. At 4 players no seat is lent.
- Windows (Radeon RX 9070 XT): one 8-player cup ended cleanly and a second 8-player character select reached the cup screen. Race medians were 41–49 FPS.
- Players 5–8 pressing buttons during the clip did not disturb it (one clip at 8 players, one at 5).
- The highlight reel does not use this replay loader, so the reel runs listed under 1.1.0 did not cover the crash.
- Linux, 6 and 7 players: one full Mushroom Cup each in a fresh boot ended cleanly, with 12 of 12 racers in the clip and no guest exceptions. Two seats were lent at 6 players and three at 7. The grid was right in all four races of each cup: 3×2 at 6 players, and 4×2 with the spare race camera at 7.
- Not tested: a raced second cup in one session on Windows or with 5, 6 or 7 players, macOS hosts, real hardware.

### 1.1.2 (465 records, December 2026)

The published build is `subsdk1` `00e0a15c…`, `eight-player.pchtxt` `74b70199…`: the 465 records with the road fix. Only the first item below used it. "465 records" in the other items means the build before that fix (`89d12fad…`, `35af1a40…`). The Windows tests below used the 462-record build before it (`1c835d47…`, `6abdbed6…`) or an earlier one. Details are in the private STATUS.
- Linux (Ubuntu 24.04, RTX 3090), the published build: one full Mushroom Cup each with 5, 7 and 8 players, back at the menu after the award ceremony, with no guest exceptions. The game's own four views had view numbers 0–3 at all 12 race starts, which the road fix depends on. The road was visible in all 88 pictures of the spare race camera (5 and 7 players, four tracks) and in 96 views sampled with 8 players. The automatic screen check did not pass six of the race starts, where it miscounted the views, so the pictures were looked at instead.
- Windows (Radeon RX 9070 XT), the 462-record build: races with 8, then 4, then 8 players in one session, each with the right screen layout and no crash. A film of the 8-player opening shows all eight views fading in and swinging together.
- Windows, the build before the opening-camera change (same 462 patch records): races with 8, 4, 8, 6, 5 and 4 players in one session, each with the right layout. With 8 players, every chosen character had its mark in the first and third rounds.
- Windows, an earlier build (459 records): character select through driving at 4–8 players. At 8 players, all 76 part icons loaded, and the gliders of players 5–8 opened again after they cancelled.
- Players 5–8 and the Booster Course Pass racers: three 8-player runs on the 462-record build stuck at character select, on a system without the pass. The game unlocked player 1's row instead of the row of the player who was refused, and its notice looked for a controller that players 5–8 did not have there. Three more records fix both. The game's own ownership check is unchanged.
- Linux (Ubuntu 24.04, RTX 3090), 465 records, without the pass: one full 8-player Mushroom Cup in a fresh boot, with the notice shown and closed on the way. Four races, the replay and the award ceremony, then back at the menu, with no guest exceptions. The automatic screen check found all eight views at the start of three races and was unsure about the fourth.
- Linux, 465 records: one full 4-player cup as a control, also with no guest exceptions.
- Linux, 465 records, 6 and 7 players: one full Mushroom Cup each in a fresh boot, back at the menu after the award ceremony, with no guest exceptions. The automatic screen check found all six views at the start of all four 6-player races. It did not pass the 7-player races, because it counted the spare race camera as an eighth player; it read a rank and a lap for all seven players in each of them.
- Linux, 462 records: one full 5-player Mushroom Cup ended cleanly, with no guest exceptions.
- Not tested: 4- and 6-player cups on the published build, whole cups on Windows on 1.1.2, the race opening in suyu with 6 or 7 players, the refused pick with 6 or 7 players, the same screens with the pass owned, macOS hosts, real hardware.

### 1.1.3 (469 records, December 2026)

Tested in suyu on Linux (Ubuntu 24.04, RTX 3090) with the 469-record build (`subsdk1` `3af95ddc…`, `eight-player.pchtxt` `9f40cfd1…`), with player 1 as a Mii (checked in memory). Details are in the private STATUS.
- Freeze in 1.1.2: with 8 players and a Mii, the first race froze about 18 seconds after the start, in both of two tries. The Mii's face model had room for four views. It now has room for all of them.
- Black screen after a race: with only that fix, quitting a race to the menu ended in a black screen with 8 players (one try) and with 4 players (two tries). The unmodified game with 4 players came back to the menu. The mod builds eight menu entries, and those without a player borrow player 1's racer; the game then looked for the Mii through the entry's own empty seat. It now takes player 1's Mii. 1.1.2 contains the same code, but this was not run on it.
- With both fixes: quitting a race came back to the menu with 8 and with 4 players (one try each), and a second 4-player race followed in the same session. One full 8-player Mushroom Cup came back to the menu after the award ceremony. There were no guest exceptions in any of these runs. The automatic screen check found all eight views at the start of three of the four races and was unsure about the first.
- Known flaw: with 8 players, the top of player 1's Mii list is cut off by the screen edge.
- Not tested: 2, 3 and 5–7 players on this build, a Mii picked by players 2–8, Windows and macOS hosts, real hardware.

### 1.1.4 (469 records, December 2026)

The build is `subsdk1` `e8b01445…`, `eight-player.pchtxt` `e3c694e9…`; the public source reproduces both.
- Wrong racer: for players 5–8 the race read the menu's "last valid" racer, which the game does not write for racers 44–51. It now reads the player's own selection, and uses the other one only when that is empty or the racer is locked.
- suyu on Linux (Ubuntu 24.04, RTX 3090), without the Booster Course Pass: one 8-player race with Miis on players 1, 5 and 8, racer 10 on player 6 and racer 20 on player 7. The racers read from memory at character select and in the race were the same for all eight. Quitting came back to the menu, with no guest exceptions. The race ran at about 42–44 FPS.
- Native runtime on Windows, same module: races with 8, 6 and 4 players, with players 5–8 on racers 44–47 and 49–51 and on Miis. All raced as picked and came back to the menu.
- Not tested: racers 44–51 in suyu, whole cups, 2–7 players in suyu, a locked racer in a real race (host tests only), Windows and macOS hosts for suyu, real hardware.

## Rooms/LAN and internet

`room-transport-probe-20261116/README.txt` and `run.log` record a CPU-only localhost room-library harness: two members, distinct assigned IPs, eight byte-equal 1024-byte payloads across LDN ScanResp/Proxy UDP, both directions and unicast/broadcast, followed by clean leave. This bounded localhost transport pass does not establish gameplay, actual LDN service, multi-host LAN, internet/WAN, NAT traversal or retail NSO behavior.

The separate `room-transport-rejoin-20261116` extension passed sixteen phase/nonce-tagged packets before and after leave/rejoin. The remaining peer observed membership drop to one; the rejoined member had empty game metadata before fresh publication. Both pinned program IDs propagated as room metadata. Both test members left and the harness exited normally. These are transport/membership checks, with the same gameplay/WAN limitations.

Game-level rooms/LAN internet acceptance remains open: demonstrate discovery/join, completed race and next-race continuity between separate hosts, player/input ownership, disconnect/rejoin behavior and visual evidence. Retail NSO remains separately skipped/unverified.

The first fresh Switch 2 three-player navigation attempt entered a network-using path and aborted during socket initialization: unimplemented `bsd:s` command36, terminate result `0x1a80a`, then SDK panic. This is preserved in `switch2-three-20261116/independent-freeze-diagnosis.json`; the corrected local path does not fix that networking gap. Command36 registration ABI is being researched against the supplied SDK and [socket-service observations](https://switchbrew.org/wiki/Sockets_services#Cmd36). Implement and verify actual socket operations before accepting internet integration; a success-only registration reply is insufficient proof.

Source inspection shows room membership validates its protocol rather than requiring equal game program IDs; title/version fields are room metadata. In-game LDN discovery separately uses game-supplied communication and scene identifiers. This permits a mixed-target experiment but does not establish compatibility. First verify a same-title, same-update two-client baseline, then record actual LDN identifiers and the game handshake for the mixed Switch 1/Switch 2 case. Each target keeps its own guarded launch path; the Switch 1 patch must not be applied to the Switch 2 executable.

For the in-game LAN control, use the menu chord L + R + left-stick press, then create/join a room as described in [Nintendo's LAN instructions](https://en-americas-support.nintendo.com/app/answers/detail/a_id/25961/p/897). Those instructions cover retail Switch and Switch 2; they do not verify the pinned emulator builds. The inspected suyu TAS parser maps the stick press to `KEY_LSTICK`; use a bounded game-input script and verify the rendered LAN label before proceeding.

## Remaining work

1. Finish current-candidate four/five-player and two/three-player regression. Five-player Switch 1 and two/three-player Switch 2 replays are in progress; no completion claim for those runs yet. Complete fresh Switch 2 four/five coverage and seven-player spectator review.
2. Complete isolated steering coverage on both targets. Switch 1 seven-player stationary wheel response passed; acceleration/look-behind alone does not prove steering or assist ownership. Trajectory handling remains outside that stationary check.
3. Switch 1 assist guide: **implemented in the 423-record package** (`claude-pauseguide-20261116/RESULT.md`). 5p/6p show 3×2 and 7p/8p 4×2 help panels; players 5–8's Y/L/R toggle only their own panel; 4p stays native. A pausing player 5–8 (Resume/Quit ownership) is done in 1.1.0. Open: promoting 423 over the frozen 412 baseline after the regression rerun. Original finding: only four help panels were visible for six and eight players. Central pause guide creation and ownership initialization contain four-player limits; extra RaceView HUD forwarding does not create these panels. Offline parsing found the existing `rc_Pause_SgOunce_00` layout with eight `L_SwitchBtns8pl_00..07` parts in both the documented Switch 1 RomFS and Switch 2 update, with identical member hashes. Resource presence does not prove correct runtime selection, animation or input ownership. Trace the existing Ounce path before making a guarded change; do not simply raise the allocation loop bound. Findings and provenance limits: `pause-assist-static-20261116/report.json` and `resource-report.json`.
4. Review diagnostics without claiming error-free logs. A separate eight-player follow-up matches all 52 Switch 1 HW.Memory unmapped reads, in order and size, to speculative debugger probe reads (`final412-eight-20261116/unmapped-read-triage-followup.json`). This strongly supports diagnostic-read attribution; no binary call-stack or wire capture was collected. Both races completed, with no Critical/Fatal CPU fault entries. Switch 2 eight-player logs contain 48 nonfatal Critical cube-array `load_store_hint` assertions. Cube layout semantics and clean-source/archive provenance remain open.
5. Extend course/effects/underwater/transition sampling and back-to-back/long-session stress. Complete game-level rooms/LAN internet testing.

Target-aware launch/staging checks original main build IDs and owned debugger ports before interaction. Preserve those guards and keep unknown builds outside the guarded mod path. See [the roadmap](multiplayer-roadmap.md) for earlier history.

