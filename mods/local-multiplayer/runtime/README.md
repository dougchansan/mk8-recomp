# MK8D guest extension module

`python build.py PATH_TO_ORIGINAL_EXEFS_DIRECTORY` produces `build/subsdk1`, a small, uncompressed AArch64 NSO.
It uses only the checked-in C, assembly, and linker script plus an existing LLVM toolchain, and reads every
original game word it replays from your own dump of the game (the argument, or `MK8_EXEFS` / `MK8_ORIGINAL_MAIN`;
`orig_words.py`): no instruction word of the game is stored in this repository. `build/orig_words.h` is generated.
The build uses `LLVM_BIN` if set, else the default Windows install under `%ProgramFiles%`, else the `clang` on `PATH`.

The image contains a MOD0 header, a minimal static dynamic table, a SysV hash table,
empty dynamic symbol/string tables, and a zero-initialized module object for Nintendo
rtld. It has no imports, constructors, game asset dependencies, or startup writes.
The first instruction skips the MOD0 metadata and returns if called.

Direct module-relative entry points (from `subsdk1` load base):

- `0x28`: `mk8_guest_self_test()` returns `0x4d4b384447554553` (`MK8DGUES`).
- `0x3c`: `mk8_guest_self_base()` returns the module's `_start` address.
- `0x44`: `mk8_guest_state()` returns its own zero-initialized state pointer.
- `0x50`: `mk8_find_free_local`, intended for a `B` replacing the complete
  function at main `+0x87AAA8`. It scans up to 16 manager records, tracks used
  local IDs 0–7, and resolves the existing player pool getter at main
  `+0x8BD320` using the verified main-to-module stride `0x1A4F000`.
- `0x7C8`: `mk8_hook_global_init`, intended for a `BL` replacing main `+0x402BBC`.
  It writes `0xFF` to 160 bytes at `x20+0x2460`, restores `x9/x10` and SP,
  replays the displaced instruction, then returns through LR. It leaves NZCV untouched.
- `0x80C`: `mk8_hook_chara_init`, intended for a `BL` replacing main `+0x4BC7FC`.
  It zeros 64 bytes at `x19+0xA28`, restores `x9` and SP, replays
  the native instruction, then returns through LR. It leaves NZCV untouched.
- `0x128`: `mk8_append_local_pool(pool)` appends local controllers 4–7 after
  the original initializer has created controllers 0–3. It uses the original
  game allocator, derived controller constructor, and local initializer at
  main `+0x60B16C`, `+0xCB3C4`, and `+0x7DE638`, in that order for each
  0x7B8-byte object. It requires
  owning capacity at least 9, owning count 5, local capacity 4,
  local count 4, and local pointer `pool+0x60`. It copies the first four
  pointers to derived-pool storage at `pool+0x198`, sets capacity 8 and the
  new pointer, then appends four controllers. It returns without duplicating
  objects when owning count is 9 and local count is 8.
- `0x830`: `mk8_hook_pool_append`, intended for a `B` replacing main
  `+0xCA504`. It calls the C append routine with `x19` as pool, restores
  `x0/x30`, executes the original function's complete epilogue, and returns.
- `0x2C8`: `mk8_extended_get_handle(player_index)`, intended for a `BL`
  replacing the call at main `+0x3FDBB4`. Indices 4–7 use lazily constructed
  0x2C8-byte sidecar descriptors in four aligned, module-owned 0x2D0-byte
  storage slots, with IDs 5–8. Other indices delegate to the original getter.
- `0x660`: `mk8_extended_map_id(descriptor_id)`, intended for a `B`
  replacing main `+0x87F10C`. IDs 0–3 read the original manager map; ID 4
  and IDs above 8 return -1. IDs 5–8 resolve local players 4–7 by scanning
  UI records for the exact controller pointer in the expanded local pool.
- `0x850`: `mk8_hook_capture_global`, intended for a `BL` at main `+0x402C24`.
  Captures the global owner in module BSS, clears the 48-byte extra preference
  arrays, and replays the native instruction.
- `0x894`: `mk8_hook_multimode`, intended for a `BL` at main `+0x4D97B4`.
  With a captured owner, writes mode 3 to `owner+0x1FA8`; sets `w22=w21`.
- `0x8B8`: `mk8_hook_pref_read`, intended for a `BL` at main `+0x3FDBE0`.
  Replays the original three reads for indices 0–3 and reads three sidecar
  preference arrays for indices 4–7. Indices 8+ return zero values.
- `0x920`: `mk8_hook_pref_write`, intended for a `BL` at main `+0x3FDEF8`.
  Replays the original three writes for indices 0–3 and writes the sidecar
  arrays for indices 4–7. Indices 8+ skip writes. Both preference hooks
  restore the caller's NZCV flags and preserve all registers other than
  their original output registers (`x9/w8/w28/w27` for read, `x8` for write).
- `0x390`: `mk8_update_handles(table)`, intended for a `B` replacing main
  `+0x8CF56C`. It clears `table+0x30`, updates original descriptors 0–4 in
  order through main `+0x8CEB88`, then updates every constructed sidecar.
- `0x978`: `mk8_hook_ui_registry_capacity`, intended for a `BL` at main
  `+0x7365E4`. It raises the native UI registry capacity to 151 only when
  `x20` has the verified registry vptr; then replays the native instruction.
- `0x9F8`: `mk8_hook_ui_factory_select`, intended for a `BL` at main
  `+0x8CD100`. It selects module-owned factory/owner entries for registered
  custom IDs 0x88–0x93; otherwise it replays the original table address.
- `0x410` and `0xA5C`: `mk8_register_extra_chara` and its `BL` hook at main
  `+0x404C04`. They register IDs 0x88–0x8B with the Chara owner and factory,
  then perform the displaced `main+0x8CD170` table-getter call.
- `0x4D4`: `mk8_get_ui_page`, intended for a `B` replacing main `+0x8CF600`.
  It remaps candidate IDs 0x2C–0x2F to 0x88–0x8B only for 17 verified
  Chara caller return addresses, then performs the original registry lookup.
- `0xA74`: `mk8_hook_chara_id_decode`, intended for a `BL` at main
  `+0x4B2768`. It maps IDs 0x88–0x8B to local indices 4–7 and replays the
  original subtraction for other IDs.
- `0xAA4`: `mk8_hook_cursor_builder_offset`, intended for a `BL` at main
  `+0x49AC28`. It shifts the builder's `x26` pointer slot by `0x28`, leaving
  other registers and NZCV unchanged.
- `0x578`: `mk8_update_eight_cursors`, intended for a `B` replacing main
  `+0x49AD24`. It checks eight cursor visibility flags, invokes the native
  visible update with `S0=scene+0x1F0`, and stores the native final `S0` for
  cursor 0 when any cursor is visible; otherwise it stores zero.
- `0x634`: `mk8_set_eight_cursor_target`, intended for a `B` replacing main
  `+0x49ADEC`. It writes the target from `x1` to `+0xB8` in each of eight
  non-null cursors.

The BSS diagnostic words returned by `mk8_guest_state()` are: call count,
pool pointer, packed owning capacity/count and local capacity/count, appended
count from the latest call, last allocated object, and error code. Error codes
are 0 success, 1 null pool, 2 count/capacity mismatch, 3 missing or unexpected
pointer buffers, and 4 failed allocation. A repeated completed call returns
success without adding objects.
Diagnostic words 6–15 track descriptor getter calls, last player index and
descriptor pointer, sidecar construction count, mapper calls, last descriptor ID and
result, last manager and target pointers, and scanned record count.
`mk8_ui_state` is a separate eight-word diagnostic block whose offset is in
the manifest: registry hook calls/matches/final capacity, registered extra
Chara count, selector calls/last custom ID, last mapped lookup ID/caller.
HUD factory entries have reserved space; HUD registration is not enabled in
this build.

The first five global selection arrays have 48 guarded inline shims generated
from `selection_sites.json`. Each shim replays its exact original instruction
unless the raw player index is 4–7 and the recovered owner equals the captured
global owner. For that case it reads or writes the module-owned
`mk8_extra_selection[5][4]` sidecar. The capture hook initializes all 20
sidecar words to `0xFFFFFFFF`. One helper at main `+0x4B6374` stores the raw
index in a verified unused stack slot for seven later accesses in that frame.
Their module offsets and pinned original instruction bytes are in
`build/manifest.json` under `selection_hooks`.

## M5a guest package v1 (static; not yet run in an emulator)

Nine more patch sites aim at the stops R1 and R2 found in the five-player
character-select and race setup. Nothing here has been run in an emulator: the
build, the original-word checks and `tools/test_m5a_package.py` (which runs the
shipped stubs on a small interpreter) are the only evidence. Four-player
behaviour is unchanged by construction: `R <= 4` keeps `N = 4`, row indices 0..3
replay the original owner load and branch, and layout counts up to four keep
their index. Offsets below are in the manifest's `entry_offsets`.

- P1 `mk8_hook_scene_count`, a `BL` replacing the native instruction at main
  `+0x4BCB04` in scene constructor `0x4BCAE0` (its x30 is saved at `0x4BCAE4`).
  It returns `w8 = R` when `5 <= R <= 8`, else 4, with `R = [mk8_global_owner +
  0x1FA4]`; with no captured owner it returns 4. Every register except w8/x30
  and NZCV is preserved. `tools/stage_test.ps1` no longer appends the manual
  `004BCB04 A8008052` record.
- P3 `mk8_hook_null_local`, a `BL` replacing the native instruction at `+0x875504` in
  the seat-join handler `0x8754C0`. `0x7DF028` only stores one byte to
  `[x0+0x394]` and returns (3 words, no other effect), so a NULL x0 (no free local, R2)
  returns without the store; the caller re-tests `[rec+0x200]` at `0x875508` and
  takes its own failure path. A non-NULL x0 tail-branches with arguments and LR
  intact.
- D1 `mk8_hook_row_skip_<site>`, a `B` replacing the native instruction in each of
  six row-owner thunks (sites `0x4274DC`, `0x4274E8`, `0x4274F0`, `0x4274F8`,
  `0x42750C`, `0x42752C`; accessors `0x430B58`, `0x430BF0`, `0x430C10`,
  `0x430C20`, `0x430CB8`, `0x430CEC`). The stub is `cmp w1,#3; b.hi skip; ldr
  x0,[x0,#0x70]; b site+4`, so rows 0..3 take the original path and the
  existing `0x430CEC` hook is unchanged. Any other row, including the
  constructor default `0xFFFFFFFF` and 4..7, counts the skip per thunk and
  returns `x0 = 0` to the thunk's caller (thunks are entered by `BL` or a
  tail-branch, so `RET` is right either way). Site `0x42750C` is inside wrapper
  `0x427500` after its frame is built, so its skip path replays the wrapper
  epilogue.
  Since V3-turntables (`v3_turntables.c`, `v3_turntables.S`) the six records branch to
  `mk8_hook_v3tt_row_<site>`, which sends rows 4..7 to four extra turntable rows while
  its gate is open (5..8 players in the menu) and otherwise tail-branches to these stubs.
- Part icons `mk8_v3pi_begin`, `mk8_v3pi_desc`, `mk8_v3pi_request` and `mk8_v3pi_commit`
  (`v3_parts_icons.c`), `BL` records replacing four native calls of the function that loads the
  per-character body and glider icons when character select is left (`0x4BB2F0`, `0x4BB320`,
  `0x4BB34C`, `0x4BB360`). At 5..8 players they request every player's icons without repeats
  and, past 62 icons, use a larger heap, kept for reuse; at 1..4 players or with
  `mk8_v3pi_off` they make the native calls. `mk8_v3pi_cache_init` (`0x40C3D8`) forgets that
  heap when the cache is built again.
- Part cell events `mk8_v3pf_moved` (`v3_parts_focus.c`), called by `parts_poll` and not by a
  record: a move of players 5..8 between body, tire and glider sends the leave and enter events
  the native move sends, which name the strip and open or close the glider.
- Character cell looks `mk8_v3cm_decided` and `mk8_v3cm_hovered` (`v3_cell_mark.c`), `BL` records
  at `0x43B77C`, `0x43B654` and `0x43B6D0`: a cell keeps its white "chosen" plate, or its raised
  look, while one of players 5..8 has it locked or points at it. The native answer comes first,
  and with four or fewer players it is the only one.
- Borrowed Mii `mk8_v3_mii_seat` (`v3_mii_seat.c`), `BL` records at `0xD4F14`, `0xD51E8` and
  `0xD5310`: the menu's entries without a player show player 1's racer, and when that is a Mii the
  driver's constructor now takes player 1's Mii too. A player with a Mii of their own keeps the
  native answer, so races and seated players are untouched.
- Refused pick `mk8_s2_refused` (`s2_pick.c`), `BL` record at `0x4B93C4`: when the Booster Course Pass
  notice about a locked racer closes, the row of the player among 5..8 who asked is unlocked, so that
  player chooses again. The game's ownership answer is untouched; players 1..4 get the native call.
  The notice's own controller checks (`0x492194`, `0x492550`, one per player) use
  `mk8_extended_get_handle`; the native getter has no entry for players 5..8, so the check failed
  and the controller applet kept covering the notice.
- Race opening `v3_opening.c`, no record: the link wraps `mk8_v3e_frame` and
  `mk8_v3_is_spare_director`. With five to eight players, views 5..8 show the opening camera of
  their own view director, started when view 1's starts, instead of the chase camera; those
  directors keep out of player 1's camera slot. With seven or eight, the fader page draws on
  layer 18, above views 7 and 8. `mk8_v21_zcount` makes eight directors for eight players too.
- Layout kind `mk8_hook_layout_kind`, a `BL` replacing the native instruction at
  `+0x13E40C` in `0x13E3AC`. The next word sign-extends w8 as the index into the
  static kind table `{0,1,2,2}` at `0x132032C`, re-read by the four setter
  calls at `0x13E424/0x13E464/0x13E4A4/0x13E4E4`. For `n <= 4` (signed) w8 is
  the original `n-1`; for `n >= 5` it is 3 (kind 2, quad) instead of reading past
  the table. The four row guards on `T+0xC0` only test rows 0..3, so
  a count of five sets rows 0..3 and nothing else.

D1 return values (static): none of the six accessors' results is consumed. Every
`BL` site (`0x14841C 0x148458 0x148494` for `0x4274DC`; `0x147660 0x148228
0x1482B8 0x148688 0x148770 0x148B68 0x148CCC 0x149804 0x149AE8 0x149C44
0x149E30` for `0x4274E8`; `0x1481F8`; `0x148B9C`; `0x147E94`; `0x147F50`) is
followed by a call, a redefinition of x0/s0 or the caller's own `RET`, and every
tail-branch site (`0x1484DC`, `0x148D88`, `0x148E20`, `0x1493F4`, `0x149BA4`,
`0x149DA0`, `0x149898`) sits in a function Ghidra types as `void f(X*)`.
`0x430BF0` and `0x430C10` are leaf setters that never write x0 or s0. No
absolute or PC-relative pointer to any thunk or accessor exists in the image, so
the direct callers are complete. The default is therefore `x0 = 0`, a no-op.

Allocator: `mk8_extend_player_table` no longer needs GDB. With
`mk8_player_allocator == 0` it uses `pointer_at(table, 0xD0)` after checking
that the heap's `+0x38` span equals `0x30C8000` (CNE; `0x2064000` before). Static chain: builder
`0x13D588` sizes the arena at `0x13D820..0x13D834` (`0x30C8000` when `T+0xE9` is
nonzero, else `0x2C64000`; CNE builds the menu table's eight entries at boot, so this lazy path
only runs with `mk8_cne_off = 1`), calls `0x6157B4` with the name `KartWork` (`0x13D860`)
and stores the result at `T+0xD0` (`0x13D868`); `0x619020` stores that size at
heap `+0x38`. It then calls `0x61A634` with the heap (`0x13D880`), which sets
the thread's current heap, and every native entry allocation `0x13D8D4 ->
0x60AFEC` reads that heap (`x0` at `0x60B010`). New `module_state[22]` codes: 6
no heap at `T+0xD0`, 7 span mismatch (observed span and `T+0xE9` are in the M5a
counters), 8 no view descriptor at `entry+0x30` (table rolled back), 9 view-object
allocation failed (table untouched). An injected allocator keeps its unchanged path.

### C1b: fifth view row, native-shaped entry build, view object

`mk8_extend_player_table` now follows the native per-index sequence of builder
`0x13D588` (0x13D8C4..0x13D95C) and finishes the entry the way the builder does.
Steps, with the last completed step in `ext_stage`:

| stage | step | native address |
| --- | --- | --- |
| 1 | checks, allocator resolved (`T+0xD0` span or injected) | 0x13D820..0x13D884 |
| 2 | 0x60-byte view object allocated under the current heap, before any change (code 9 on failure) | 0x13DF24 |
| 3 | arena made current (`0x61A634`) | 0x13D880 |
| 4 | manager `0x8948BC`, table extended to five, fifth object updated (module-only) | 0x13D8C4..0x13D8CC |
| 5 | `0x16E1EC(entry, 4, [T+0xE9])` and entries[4] stored; the flag sizes the entry heap and slot count | 0x13D8D8..0x13D8F0 |
| 6 | if `[entry+0x340]`, that heap made current | 0x13D8FC..0x13D908 |
| 7 | `0x16C838(entry)` under the entry heap | 0x13D920 |
| 8 | `view = [entry+0x30]`; `view+0xC0 = 4` (`+0xC4/+0xC8` and setter `0x147488` untouched); NULL view fails with code 8 | R1 |
| 9 | state byte `[[[entry+8]+0x28]+0x27B] = 1`, `0x119AF4([entry+0x20], 1)` | 0x13D924..0x13D948 |
| 10 | entry heap restored, arena restored; on code 8 the count and array are rolled back | 0x13D94C..0x13D988 |
| 11 | `0x14186C(view_object, 4)` and `table+0x50+8*4 = view_object` | 0x13DF18..0x13DF4C |

Two replay bugs are fixed: the entry constructor got 0 where the builder passes
`[T+0xE9]` (0x13D8D8), and `0x119AF4` got the address `entry+0x20` where the builder
passes the pointer stored there (0x13D940; `0x119AF4` stores a byte at `+0xCB`, so it
had been writing `entry+0xEB`). With `T+0xE9 = 1` the entry heap is `0x608000`
(`0x308000` with 0), and the `0x800000` the arena grew by (0x13D820) holds one more.

X+0xC0 consumers (X is the 0x1C0-byte view descriptor, ctor `0x1470F4`), all in
`0x147xxx..0x14Bxxx`; nothing outside reads it. At row 4 with `T+0xC0 = 5`:
- The six owner thunks skip it (D1). 16 + 4 + 1 + 2 + 1 + 1 call sites.
- `GetEntry(T, row)` (`0x13D350`) callers `0x147E38 0x147EFC 0x147FC4 0x148348
  0x1483E0 0x1485A0 0x148630 0x148820 0x148898 0x148928 0x148EA8 0x148F20 0x1490C8
  0x149638 0x149720` now get entry 4 instead of NULL, so `0x16EF88`, `0x16EE70`,
  `0x16EF48` and the byte load at `0x1483E4` no longer fault.
- The setter `0x147488` (row reads `0x147514`, `0x1476B0`, `0x1476C8`) indexes the
  4-entry table `0x1320478` by row for kind 2, but the layout pass calls it only
  for entries 0..3, so it never sees row 4.
- `0x147C28..0x147D50` compare the row with a manager value; no indexing.
- `GetView(T, i)` (`0x13D28C`) callers (`0x14A638..0x14B6A8`, `0x399714`,
  `0x4B2E88..0x4C3F60`) pass an index argument, never `X+0xC0`; `GetView(T, 4)` now
  returns X5 instead of NULL.
None still misbehaves at row 4.

`T+0x50` is an inline array of 12 pointers (`T+0x50..T+0xAF`; the builder loop
ends at the bound 12 (0x13DF48), and every reader clamps an index `>= 12` to 0).
Per index below the count the builder allocates `0x60AFEC(0x60)` under the heap it
restored at 0x13D988, runs `0x14186C(obj, i)` and stores it (0x13DF40); higher
slots are NULL (0x13DF3C). The ctor reads `entries[i]` through `0x13D508` (no bounds
check; fields `+0x8`, `+0x8->+0x28`, `+0x10`) and links the object into the intrusive
list at `T+0x158` (count `T+0x168`). Slot 4 lies inside the array, so it is written
in place; the next `T` field is `T+0xB0`. Readers of the slots: `0x13E524` (`0x13E660
0x13E7C8 0x13E8B4 0x13E9A8 0x13EA40`, via `0x141FFC`), `0x13F430` (`0x13F478 0x13F58C
0x13F5EC 0x13F62C 0x13F680`), `0x108650` (via `0x1424B0`), and hundreds of callers
of the object's accessors `0x141FB8..0x1425F0` elsewhere.

Remaining divergence from the builder, and hazards not closed here:
- The entry is the module's static `extra_table_entry` (native `0x60AFEC(0x368)`,
  0x13D8D4) and the array is the static `extra_table_entries` (native
  `0x60B04C(count*8)`, 0x13D8A0). A table destructor that frees either goes to
  the heap with a BSS pointer. Native-shaped fix: allocate both under the arena.
- `T+0x170 + 200*k` (k < 6, or 7 when `T+0xE9` is 0) are lists with capacity `count`
  (`0x631A14(list, count, 0)`, builder tail). `0x13E140` pushes each entry's
  `[entry+0x210]` components into three of them with `0x631DF8`, which drops a push
  when the list is full, and a call made before the extension never sees the fifth
  entry, so its draw components may never be registered. Growing them means a larger
  array in each list (`+0xB0` capacity, `+0xB8` array) plus pushing the fifth's.
- `T+0x118..T+0x150` (0x58-byte objects) come from `[0x81054C()+0x10]`, not `T+0xC0`.
- The module still sets `[manager+0x2E8] = 4` and updates the fifth manager object
  (`0x8A284C`), which the builder does not do.
- The count is set to five before the entry is built; the builder sets it first.
- With D1 active the `0x430CEC` row hook only sees rows 0..3, so the `mk8_row_trace`
  high and invalid counters stay zero by construction; read the D1 counters.

Telemetry is the `mk8_m5a` block (offset in `state_offsets`; schema, version and
field offsets in the manifest `m5a` section, copied from the compiled
`mk8_m5a_layout` array): P1 call count, last R (`0xFFFFFFFF` if no owner) and
last N, widened-call count; P3 null-guard hits; six D1 skip counters plus the
last skipped index; layout clamp hits and last n; allocator source (0 none, 1
`T+0xD0`, 2 injected), `T+0xE9`, heap and span; from version 2 the extension
stage, the row stored, the entry, its view descriptor, the view object and the
entry heap.

## M5b race package v1 (static; not yet run in an emulator)

One new patch site aims at the race screen context for a race with five human racers
where P5 drives its own kart and has no view of its own ("5 drivers, 4 views"). Nothing
here has been run in an emulator: the build, the original-word check and
`tools/test_m5b_package.py` (pinned words, the shipped stub on the M5a interpreter and the
`0x8CF66C` call-site census) are the only evidence. Four-player behaviour is unchanged by
construction: records 0..3 replay the original compare and resume at the original `csel`.

- D2/D5 `mk8_hook_ctx_record`, a `B` replacing the native instruction at main
  `+0x7F7ED0`, in the first record loop of the race screen context builder `0x7F7D44` (x26
  is the record index r, which the loop also stores as the view slot b). r < 4 counts
  `ctx_kept`, replays the compare and resumes at the original the native instruction
  (`+0x7F7ED4`). r >= 4 writes no record and resumes at the loop tail (`+0x7F7EF8`, `add
  x26, x26, #1`): r == 4, the fifth human, counts `viewless_marked`; r >= 5, which the
  original wraps onto record 0 so that P1's record is overwritten (D5), counts
  `d5_clamps`. The record keeps its constructor default (b = -1, valid = 0; `0x7F7FDC`),
  which the view-map rebuild `0x7F8184` (`cbz valid`, `cmn b, #-1`) and the HUD loop
  `0x406600` (valid, `b < 4`, `A >= 0`) already skip. With five to eight humans cc
  (`ctx+0xCC`) is 2 (4P quadrants) with four view slots, so no view is aliased and P1's
  view keeps P1. Only x9, x10 and NZCV change (all dead at the site); no stack, no call.
- `0x7F8184` is not patched: its five clamps (b >= 4 onto view slot 0)
  are unreachable because no record with b >= 4 is written (the second loop's b is r + k
  < 4). The native "human without a view" flag (w25 in `0x7F7D44`) is not driven: it is
  set only for a human whose local controller has pad type 0xB (`[ctrl+0x73C]`, read by
  `0x87A9A0` and `0x87A944`), it drops exactly one human, and it can neither name player
  index 4 nor cover 6..8. An unwritten record is the same context content it produces.
- Getter census: `mk8_extended_get_handle` counts calls for player index 4..7 in
  `getter_calls`; the last index and descriptor stay in `module_state[7]` and `[8]`. The
  five `0x8CF66C` sites below `0x400000` are `0x3E3520` (a P1 constant) and the four
  PlayerPrefs sites `0x3FD358 0x3FD740 0x3FDBB4 0x3FDE74`; no racer or kart code calls the
  getter. No new site is rerouted. `0x3FD740` (in `0x3FD718`, which clamps its own prefs
  read `3 < p -> 0` and would store P1's value for p >= 4) and the four explicit `mov w0,
  #4` Invalid requests (`0x4B813C 0x4BBB74 0x4C1660 0x4C3B30`) stay native.

Telemetry is the `mk8_m5b` block (offset in `state_offsets`; schema, version and field
offsets in the manifest `m5b` section, copied from the compiled `mk8_m5b_layout` array):
`ctx_kept` (u64, +0x00), `viewless_marked` (u64, +0x08), `d5_clamps` (u64, +0x10) and
`getter_calls[4]` (u32 each, +0x18, player index 4..7). It is 0x28 bytes because the
module's BSS was exactly at build.py's `0x2000` limit; M5a-v2 raised the limit to `0x3000`
(see below).

These are direct-call offsets, not rtld symbol exports. No game hook is installed by
this module. `build/manifest.json` records the entry offsets, SHA-256, build ID,
and displaced instructions for the exact generated binary. The build checks the
store and replay instruction encodings. The generated `build/` files are
deliberately ignored by Git.
Use the generated manifest for patch offsets; adding code can move these functions.

## M5a-v2 guest package v1 (static; not yet run in an emulator)

Built for the five-player controller-applet re-launch loop (R4): the applet returns with
`player_count = 5, result = 0`, yet the scene re-launches it about every 0.3 s. R4 found that no
native routine ever gives local controller 4 a pad (every assignment is bounded to seats 0..3), so
`0x8CE75C` (`vt[0x80]` = state `[ctrl+0x78C]` not in {0, 1}) is false for descriptor 5. Nothing
here has been run in an emulator: the build, `verify.py` and `tools/test_m5a_v2_package.py` (pinned
words, the shipped stubs and compiled helpers on the M5a interpreter over a synthetic game world)
are the only evidence. Eight new records (178 in all); every four-player path is the original one
(R <= 4 and locals 0..3 never reach F0; the observe hook only reads).

| site | original word | stub | kind |
| --- | --- | --- | --- |
| `0x4BA894` | (from the dump) | `mk8_hook_scene_valid` | BL |
| `0x872348` | (from the dump) | `mk8_hook_applet_result` | BL |
| `0x0CB418` | (from the dump) | `mk8_hook_ctrl_tick` | B |
| `0x0C9E74 0x7DEA7C 0x7DEBA0 0x7DED64 0x7DEE78` | (from the dump) | none | word `52800102` (`mov w2, #8`) |

Register mapping at `0x4BA894` (read from the listing, `0x4BA7FC..0x4BA8E8`): `x0` = descriptor j
(`x24`, from `GetDescriptor(w23)` at `0x4BA82C`), `w1` = the single-player flag (set from
`[owner+0x1FA4] == 1`), `x19` = scene (the loop never writes it; a byte load from it follows),
`w22` = R (`; b.lt`), `w23` = j. The loop stops at the first false. The native function
preserves `x19..x28`, so the stub reads them after the call too.

- **Observe hook** `mk8_hook_scene_valid`: `mk8_valid_pre(desc, flag, scene, R, j)`, the native call
  through a BL placeholder that `build.py` resolves to main+`0x8CE75C` with the original `x0/x1`, then
  `mk8_valid_post(.., ok, ..)`, returning the native `x0` whole. Everything but F0 only reads game
  memory, through pointers that are non-NULL, 8-aligned and below 2^40; a controller that is not one of
  the pool's locals is recorded but never dereferenced; vt slots are called only when they are the
  expected getters `0xCC1C0` and `0xCBDE0`.
- **F0 direct assign**, inside the same hook and before the native call, only for R >= 5 and
  4 <= j < R: `pad = 0x6298F4(*padmgr, 0x11, j)` (`padmgr = **(main+0x12FCCB0)`; the j-th kind-0x11
  handler), `type = 0x7DF70C(pad, 0)` (one word stored at the buffer in `x8`; 0 = not connected),
  `0x7DEF50(ctrl, j, {type, j})`, the call the reseat loop makes for seats 0..3 (`0x87B0F4`,
  `0x87B104` -> `0x875980` -> `0x7DEF50` -> `vt[0xC8]` = `0xCBECC`, which sets state 4, then 7). Guards
  (each counted in `f0_skips`): pool and locals, `locals[j]`, the record leads to `locals[j]`,
  `[local+0x768] == j`, `[+0x78C] == 0` and byte `[+0x774] == 0` and `[+0x790] == 0`, pad manager and
  handler, `type != 0`, pad position in 0..6 (the pool tables hold seven entries and `0x7D5D9C` writes
  `pool98[position]` unchecked, so `j = 7` is skipped until F3), and once per scene per slot (flags
  cleared when the scene pointer changes) unless `pool98[position] != j` (a reseat cleared the claim).
  The header word `f0_disable` (offset `0x174`) is written by the host: a nonzero value turns F0 off
  and leaves the package observe-only; it is 0 (F0 on) in zeroed BSS.
- **F2** `mk8_hook_applet_result`: the original `0x7D68A4` (`|= 8` at `+0x270` and `+0x610` of locals
  0..3, no NULL checks), then the same store for locals `4..min([pool+0x50], 8)-1`. Its inverse
  `0x7D6948` (clear bit 3, locals 0..3; sole caller `0x87B650`) is not mirrored.
- **Tick counter** `mk8_hook_ctrl_tick`: counts `vt[0x30]` entries per `[x0+0x768]` in
  `mk8_vld.ticks`, replays the native instruction and resumes at `0xCB41C`.
- **Handheld ordinal**: `0x6298F4(padmgr, kind, n)` returns the n-th kind-0x11 handler. `0x7D5A78`
  builds the Npad handlers (loop bound patched to 8 at `0x7D5C44`), then the Handheld with id 8
  (`0x7D5C4C`), so the Handheld is ordinal 8 (it was 4). The array capacity is 16: `0x629764` (patched)
  feeds `0x60B930`, which stores count 0, capacity w1 and the array at `PadMgr+0x188/0x18C/0x190`.
  The five native instructions words (each after the native instruction, each before the native instruction) are exactly the
  constant-4 callers among the 21 callers of `0x6298F4` (private call table).

`mk8_vld` (`state_offsets`, schema in the manifest `vld` section, 0xE18 bytes): magic `MK8VLD01`,
`ticks[8]` at `0x10`, header counters (`calls`, `rounds`, `hook_r`, `ok_mask`, `seen_mask`,
`fail_mask`, pool/manager/pad-manager snapshot, `f0_*`, `f2_*`), `latest[8]` and write-once
`first_fail[8]` records (0xA0 bytes: id, ok, map, record, `ctrl`, `local`, `[+0x78C]` before and after,
`[+0x774]`, `[+0x790]`, `[+0x760]`, `[+0x73C]`, vt outcomes, pad position, pool tables, flags), a round
ring of 16 and the pad-manager snapshot (`pads`, `pads_first`, R >= 5 failures only).
`python tools/rsp_probe.py m5a_state --out FILE` now decodes it under `vld` when the staged manifest
has one (stage the new `module-manifest.json` first).

To read first on a live run: `header.hook_r` against `mk8_m5a.p1_last_r`; the ring's `ok_mask` and
`seen_mask` (which j fails first); `first_fail[4]`: `map`, `flags` (`ctrl_local`, `ctrl_expected`),
`st78c`, `req774`, `sel790`, `rec_40`; `f0_attempts[0]`, `f0_state[0]`, `f0_skips`; `ticks[4]`;
`padmgr_count`, `padmgr_cap`, `pads_first` (ids, types, `pool98`).

Build notes: the data + BSS budget is now `0x3000` (`mk8_vld` adds 0xE18 bytes). That is safe because
the main -> module stride (`0x1A4F000`) is `extent(main) + extent(subsdk0)` alone
(`generate_patch.extent`); a larger `subsdk1` only moves modules loaded after it (`sdk`), and no patch
or hook addresses `sdk`. `build.py` also fails if the link produces a `.got` or `.plt`: with `-fno-plt`
an extern function of default visibility is called through a GOT slot holding a link-time address that
nothing relocates (this module has no dynamic relocations); `mk8_call_pad_type` is therefore declared
hidden. The host test caught it on the interpreter.


## C6 dev scaffold: ready-count bound and auto-ready players 5..R (TEST SCAFFOLD)

**This is a TEST SCAFFOLD, not a feature.** It exists only so the race step (M5b) can be tested
before real character-select cursors for players 5..8 exist. Remove it, or write
`mk8_dev_autoready = 0`, once real cursors exist. It is static engineering plus host interpreter
tests (`tools/test_m5b_autoready.py`); nothing here has been run in an emulator.

Why two things. Measured live (2026-09-29): with five players the applet loop is fixed, all five
descriptors pass validity and the 8-panel select appears, but the scene never advances. The
per-frame check `0x4BA610` advances when the number of slots with status 7 among
`N = [scene+0x8C0]` equals `R = [owner+0x1FA4]`. (1) N stays 4: the scene constructor
(`0x4BCAE0`) ran once, early, with R = 1, and the scene object is reused, so the P1 hook at
`0x4BCB04` never sees R = 5 (`p1_calls = 1`, `p1_last_r = 1`). (2) Slot 4 has no cursor, so its
sidecar status never leaves 3.

- **Ready-count bound** (`mk8_hook_ready_bound`, a `BL` replacing the native instruction at
  `0x4BA6B0`; x19 = scene, x8 = owner): `w27 = max(N, R)` for `5 <= R <= 8` and the M4 scene class
  (vptr main+`0x1278940`); otherwise `w27 = N`. For `R <= 4` (and `R > 8`) the routine only counts
  the call and returns N. `[scene+0x8C0]` itself is deliberately **not** written: it has 30-odd
  readers (`0x4B1BA0`, `0x4B2B4C/0x4B2CFC`, sixteen in the init function `0x4B7338`,
  `0x4B8D6C/0x4B8E9C`, `0x4B9048/0x4B92B0`, `0x4B998C/0x4BA254`, `0x4BA6B0`, `0x4BAA0C`,
  `0x4BAC78..0x4BB2F4`). The init loops (page activation `0x8CF600(0x28+i)`, array restore,
  status init) will not rerun for a live scene, and the per-frame loops at `0x4BA9AC`/`0x4BAC44`/
  `0x4BA610` look pages up with `0x8CF600(0x28+i)` and dereference `[page+0x120]` with no NULL
  test (crash if page `0x88..` is missing). Widening only the one bound touches none of them.
- **Auto-ready** (inside `mk8_autoready_bound`): for `k = 4 .. R-1` it writes, only when ALL of
  `5 <= R <= 8`, the scene is the M4 class, the owner is the captured global owner,
  `mk8_dev_autoready != 0` (`.data`, initial 1), slots 0..3 all have status 7, and the slot's Chara
  page `0x88+(k-4)` exists and passes the class cast the native loop uses (registry `0x8CE1A0`,
  lookup `0x8CD5FC`, `vt[0x10](page, [main+0x1309CE0]) & 1`, guard byte behind `[main+0x1309CD8]`):
  `mk8_extra_selection[0][k-4] = [1][k-4] = character`, `[2] = body`, `[3] = tire`, `[4] = glider`,
  then the sidecar aux word `scene+0xA2C+8*(k-4) = 0` and status `scene+0xA28+8*(k-4) = 7`. It
  never writes slots 0..3, is idempotent (no write when status and all five words already match),
  and counts writes per slot. Picks are `mk8_autoready_pick[4][4]` (`.data`, `{character, body,
  tire, glider}`), host-writable before the scene runs.

Storage map (listing-verified). Statuses `[scene+0x904+8*i]` (aux word at +4; slots >= 4 live in
the sidecar `scene+0xA28+8*(i-4)`): 0 absent (`i >= N`), 1 inactive (`R <= i < N`, init
`0x4B8038`), 2 joined, 3 choosing (init `0x4B7F5C..0x4B7F9C` sets slots `0..R-1`; the cancel handlers
`0x4B93A4` and `0x4BA5C4` return to 3), 5 confirm event (`0x4BBEBC`), 6 when the page state
`[page+0x120]` is <= 2 or >= 8 (`0x4BA3E4/0x4BA570`, aux reset), 7 when the aux counter reaches 10
(`0x4BA38C/0x4BA52C`); 4 returns to 1 when `0x14A704` holds. Owner arrays (4 x u32 each):
`+0x1FB4` selected cell/character id (hover and confirm write it, `0x4BBBAC`; any of the 0x1D Mii /
0x34 Random cells is allowed here), `+0x1FC4` last valid character id (0x2C..0x33 are never written: do not use it as the pick),
`+0x1FD4` kart body, `+0x1FE4` tires, `+0x1FF4` glider (`0x4C1A90` kinds 0/1/2; `0x4B6348` resets an
invalid value to 0, or 0xE for some vehicle classes, and tires/glider to 0). The scene init
(`0x4B7338`, first loop) resets an unavailable array-0 value to 0.

Default IDs. Character ids are driver-table indices, not grid positions. Evidence: the driver name
pool at main .ro `0xEE7B02` is `Mario Luigi Peach Daisy Kinopio Kinopico Koopa DK Wario Waluigi
Rosetta MetalMario PGoldPeach Jugemu Heyho BbMario BbLuigi BbPeach BbDaisy BbRosetta Larry Lemmy
Wendy Ludwig Iggy Morton TanukiMario Link AnimalBoyA AnimalGirlA Shizue CatPeach HoneKoopa
GoldMario KoopaJr KingTeresa SplatoonGirl SplatoonBoy ...`; Yoshi, Koopa Troopa and Roy are missing
from it (string sharing). Placing them by position gives Mario 0 .. Daisy 3, Yoshi 4, Toad 5,
Toadette 6, Koopa Troopa 7, Bowser 8, DK 9, Wario 10, Waluigi 11, Rosalina 12, Metal Mario 13,
Pink Gold Peach 14, Lakitu 15, Shy Guy 16, Baby Mario..Baby Rosalina 17..21, Larry 22 .. Morton 28,
Mii 29, Tanooki Mario 30, Link 31, Villager 32/33, Isabelle 34, Cat Peach 35, Dry Bones 36, Gold
Mario 37. Five independent anchors in the selection code agree: `0xD` and `0x25` share the
unlock query (`0x4BBBAC`: Metal Mario, Gold Mario), `0x10` is Shy Guy, `0x1D` is Mii (skipped for
array 1), `0x1E..0x22` are five DLC-entitlement characters (Tanooki, Link, both Villagers, Isabelle)
and `0x23` is Cat Peach. So Rosalina = 12, Tanooki Mario = 30, Cat Peach = 35, Yoshi = 4. The
defaults are Toad 5, Toadette 6, Bowser 8 and Donkey Kong 9: distinct from each other and from a
Mario/Luigi/Peach/Daisy (0..3) first four, no colour variants (Yoshi, Shy Guy, Inkling), no DLC
entitlement or unlock query in the selection code. Confidence in the id-to-name map is high
(about 90%); that a base-roster id is unlocked on the test profile is assumed, not measured.

Parts screen. The kart-parts scene (`FUN_004c0324/004c072c/004c1a90/004c33f8`) keeps no ready array
of its own that this work found: it reads the Chara scene's statuses (`[this+0x3B8]+0x904`, shimmed
at `0x4C036C`) for `[this+0x39C]` players and records choices into owner arrays 2..4 through
`0x4C1A90` (stores `0x4C1C84/0x4C1D38/0x4C1DEC`, all shimmed). Its completion condition and the
carousel vectors `[this+0x3D0/0x3E0/0x3F0]` (bounds-checked lookups whose NULL result reaches
`0x474A84`) were NOT established statically, so the scaffold sets nothing there. A static lead that
was not confirmed in the listing: `0x4C33F8` as the completion function.

Race setup. The chosen character and parts are read from the owner arrays (the 48 shimmed sites, so
player 4 comes from the sidecar), but the writer of the RaceSettings 12-slot player table (stride
`0x1C`, clamp `0xB`) was NOT traced to completion and no shim was added. Facts from the listing:
`0x87FB60` (the settings entry of the r-th human) has exactly four callers, `0x1EE940`, `0x2FEBF4`,
`0x54B384` (inside the large function `0x54B348`) and `0x7F7EA4` (the race context builder loop,
covered by the M5b record hook). Leads from a delegated read-only pass that were checked and
rejected: the `; csel x24, x8, xzr, lo` at `0x1EE9CC` clamps a byte-flag array
(`[obj+idx+0x1FC]`) inside the four-player dispatcher `0x1EE78C..0x1EE8C4` (four calls of `0x1EE910`
for players 3..0), not a selection array; `0x7F7D54` is a prologue store, not a clamp. Still open:
the argument `0x54B348` passes to `0x87FB60` at `0x54B384`, and any reader that reaches the owner
arrays through a computed base instead of an `#0x1FB4..#0x1FF4` immediate (the 48 shimmed sites are
the immediate accesses; computed-base readers were not searched). The live run should read
RaceSettings entry 4 after the race loads.

Telemetry is `mk8_ar` (`state_offsets`; schema in the manifest `autoready` section, 0x70 bytes):
`calls`, `widened`, `last_r/last_n/last_bound`, `ready_mask` (bit i: status(i) == 7), `applied[4]`,
`skip_scene`, `skip_off`, `skip_humans`, `skip_owner`, `skip_page[4]`, `status[4]` (sidecar).
`python tools/rsp_probe.py m5a_state --out FILE` decodes it under `autoready` (with the flag and
picks under `config`). Read first on a live run: `last_r`/`last_n`/`last_bound` (expect 5/4/5),
`widened`, `ready_mask` (0x1F means the count reached R), `applied[0]`, `skip_page[0]` (page
`0x88` missing or not castable), `skip_humans`, and `status[0]`.


## C7-S0: manager entry guards, getter census and the cursor probe (static; not yet run in an emulator)

Step S0 of the P5-P8 character-select cursor plan (R6). It changes no behaviour: eight new records
(187 in all; the 179 earlier ones are byte-identical) put a B stub at the entry of seven manager
natives and of the UI input getter. A stub replays the displaced first instruction and resumes at
site + 4, so the native path is always taken; it only counts and remembers the caller. The stubs
live in `runtime/c7_hooks.S`, linked last so that no existing stub moves; the telemetry block is
`mk8_cur` (`runtime/c7_layout.h`, manifest section `cur`, decoded by `rsp_probe.py m5a_state`).

| site | original word | function | index |
| --- | --- | --- | --- |
| `0x8BF908` | (from the dump) | select (index in w1; clamps at `0x8BF988`, `0x8BF9A4`) | `w1` |
| `0x8CAD28` | (from the dump) | state reader, leaf (clamp at `0x8CAD3C`) | `w1` |
| `0x8C04B8` | (from the dump) | decide (index in w1; clamp at `0x8C04E0`) | `w1` |
| `0x8C0D9C` | (from the dump) | cursor getter (index in w1; clamp at `0x8C0DB8`) | `w1` |
| `0x8C0478` | (from the dump) | 6 -> 7 / 5 -> 4, leaf (clamp at `0x8C0484`) | `w1` |
| `0x8C0548` | (from the dump) | 7 -> 3/4, 6 -> 5, leaf (clamp at `0x8C0554`) | `w1` |
| `0x8C0004` | (from the dump) | activate row (index in w1; clamp at `0x8C005C`) | `w1` |
| `0x8CF66C` | (from the dump) | UI input getter (index in w0, copied at `0x8CF678`, then clamped) | `w0` |

Correction to the plan text: R6 wanted the guards to no-op for p >= 4. S0 does not: it records and
then takes the native path, so it is safe on a five-player run and the four-player path is untouched.

- **Guard**: `tbz w1, #2` sends every index with bit 2 clear (0..3 and others) to the replay without
  touching a register, a flag or memory. Other indices push x30/x9, call `mk8_c7_note` and pop them;
  it counts exactly 4..7: `g_calls[slot][p - 4]`, `g_last_lr[slot]`, `g_last_p[slot]` and a 16-entry
  ring of `{lr, guard, p}` (wraps; `ring_total` counts all).
- **Census** at `0x8CF66C`: the displaced store runs first, then `lsr w19, w0, #2` / `cbnz` (zero
  exactly for 0..3; x19 is reloaded from the frame either way). Indices >= 4 count into `getter_hi[p - 4]`
  (4..7) or `getter_other`, and the caller LR goes into a 32-entry `{lr, count}` histogram; when it is
  full, new LRs count in `getter_overflow`. The native value `table[p < 5 ? p : 0]` is unchanged.
- **Telemetry** `mk8_cur` (0x490 bytes of BSS; the data + BSS budget is now 0x4000): magic `MK8CUR01`
  and version are written by the first counted call, so all zero means nothing was counted.

`tools/test_c7_s0.py` runs every stub on the M5a interpreter with random caller state: 0..3 is
identical to the displaced instruction alone (registers, NZCV, memory, write log), 4..7 counts and
resumes identically, the census returns the real native words' value in the same final state, and the
ring and histogram wrap and overflow against a reference model.

### `cursor_probe`: the R6 first probe (passive, works on the current 179-record package too)

    python tools/rsp_probe.py cursor_probe --out <json> [--label <text>]

Take one read per situation, e.g. `--label "P5 idle"`, `"P5 holding D-pad right"`,
`"P5 holding A"`, `"P1 holding A"` (five players joined, 8-panel select open, `mk8_dev_autoready`
0 so the scaffold does not interfere). Like `m5a_state` it needs a confirmed halt and the live
module identity, reads memory only and resumes the guest only if it stopped it. Roots, derived as R6
did (offsets from the listing): `got = u64[main + 0x1307E78]`, `object = u64[got]`,
`registry = u64[object + 0x10]` (0x8CE1A0), `descriptor table = u64[object + 0x58]` (0x8CF5B0),
`scene` = the registry scene (vector `[registry + 0xB58]`, count `[+0xB50]`) whose vptr is
`main + 0x1278940`, else the scene pointer the validity hook stored in `mk8_vld` (both are
reported with `agree`), `manager = u64[scene + 0x1B0]`, and the cursor owner is registry lookup
0xD as 0x8CD5FC does it: `arr[0xD < [registry + 0x28] ? 0xD : 0]`, `arr = u64[registry + 0x30]`.
The JSON has `sidecar.local4` and `native_descriptor` (id `+0x08`, bits `+0x14`, 0x40-byte dump),
`manager` (count, vector, strategy, `+0xA8/+0xAC/+0xB0`, rows 0..3, each cell `+0x58/+0x78`),
`registry` (`+0xC68..+0xCA7`, scenes with `+0x190/+0x1A8/+0x120/+0x8C0`), `cursor_owner`
(`+0x1D0..+0x1F0`), `global_owner`, the `cur` counters and a `summary` for the R6 decisions.


## C8: race-binding fixes F1..F5 (static; not yet run in an emulator)

R7 found that a five-player race keeps four kind-0 entries in the race settings (`[S+0x188]` = 4) and
that the D-map builder tail writes `D[idx]` for the unbounded count of type-0 seats. Eight new records
(195 in all; the 187 earlier ones are byte-identical) fix the static causes. The code is in
`runtime/c8_hooks.S` (four stubs) and `runtime/c8_bind.c` (two guarded helpers and the `mk8_bind`
telemetry), both linked after everything else so that no existing stub moves. Every path is inert for
`R <= 4` and for player and D-map indices 0..3; F2 and F3 also need `5 <= R <= 8` and the M4 scene class
(vptr `main+0x1278940`, R read from the captured global owner as in C6).

| fix | site | original word | stub | kind |
| --- | --- | --- | --- | --- |
| F1 | `0x879314 0x8793C8 0x879B68 0x879ED0 0x87BE24` | (from the dump) | `mk8_hook_bind_dmap_store` | BL |
| F2 | `0x4BAF8C` | (from the dump) | `mk8_hook_bind_loop_bound` | BL |
| F2 | `0x4BAFB8` | (from the dump) | `mk8_hook_bind_getter` | BL |
| F3 | `0x4BAFC8` | (from the dump) | `mk8_hook_bind_setkind` | BL |

- **F1** (`x19` = manager, `x12` = manager + 4*idx, `w11` = record id at all five sites; each function
  saves x30 in its frame, listing-checked). Index 0..3 replays the store; 4..7 goes to the sidecar
  `mk8_bind.dmap_hi[idx-4]`; 8 and up is counted and dropped. P (`mgr+0x18C`, 16 words) is never
  written by a D store. The site is mid-function, so x9 x10 x13 x14 and NZCV are saved. No native reader
  indexes D by 4..7: the readers at `0x87A964` (index from `0x87A9A0`) and the fixed D[0] loads are
  bounded, and `0x87F10C` is already replaced by `mk8_extended_map_id`, which scans the records for ids
  5..8 (so the clamp at `0x87F11C` never runs); `0x8CE554` already bounds by 8. Nothing to redirect;
  the sidecar is diagnostic and the P guarantee.
- **F2** bound: `w25 = max(N, R)` (a call site, so the C helper may clobber x0..x17). The clamp at
  `0x4BAF9C/0x4BAFA0` is left alone: its result x8 only feeds the status load at `0x4BAFA8`, whose shim
  reads the raw index x21 (`status_sites.json`) and serves `scene+0xA28+8*(x21-4)` for 4..7. Getter:
  `mk8_hook_bind_getter` counts 4..7 and tail-branches to `mk8_extended_get_handle` (sidecar descriptor,
  id p+1; every other index takes `0x8CF66C`). `0x8CE550(desc)` then reaches `mk8_extended_map_id(5..8)`,
  the record whose `[rec+0x200]` is local p.
- **F3** deviates from the R7 text. The block at `0x4906E4..0x4907EC` sits in `0x4906BC` (no direct
  caller; it ends by clearing `[rec+0x208]` and `0x7DF028(local, 0)` for descriptors 0..3) and calls the
  four setters with the constant 0: it resets records 0..3, it does not commit the selection. The
  commit for p >= 4 is therefore made where the kind is set: `mk8_hook_bind_setkind` runs the four
  setters for the record first, then tail-branches to the native SetKind (so its recount already sees
  kind 0 with all ids set). Setter to record offset to sidecar row (from the parts scene `0x4C1BF0`,
  `0x4C1CA4`, `0x4C1D58` and the shimmed stores that follow them): `0x420188` `+0x21C` character
  (`mk8_extra_selection[0]`, else, when empty or a locked racer, `[1]`; `w2 = w3 = 0`, a Mii keeps the seat's), `0x420954` `+0x210` body (`[2]`), `0x420A1C`
  `+0x214` tire (`[3]`), `0x420AE4` `+0x218` glider (`[4]`). It skips (counted) when an id is still
  `0xFFFFFFFF`, the record is -1 or the scene class differs.
- **F4/F5 (static)**: record p >= 4 then has kind 0 (SetKind), ids set (F3), `[rec+0x200]` = local p (the
  seat-join path via `mk8_find_free_local`, R2) and the recount `0x87F588` in SetKind counts it, so
  `[S+0x188]` becomes R if nothing resets the settings first. Binding stays native (`A[e]`, record,
  `[rec+0x200]`, Npad p). Not proven statically: `0x879C74` keeps the seat (`vt[0x78] & 1`, `type != 2`,
  `[rec+0x50] == 0`), `[rec+0x4C]` = idx (still written for idx >= 4, readers not audited), and that no
  later reset (`0x87A048`, `0x4FAE94`) runs before the race.

Telemetry `mk8_bind` (manifest section `bind`, 0x138 bytes, decoded by `tools/m5b_bind_decode.py`; magic
`MK8BIND1` is written by the first counted event, all zero means nothing was diverted, widened or
committed). Read first on a live run: `dmap_hi_writes`, `dmap_hi`, `dmap_hi_mask` and `dmap_last_lr` (F1
ran; the LR names the site), `loop_calls`, `loop_last_r/n/bound`, `loop_widened`, `loop_skip_scene`
(F2), `getter_reroutes`, `setkind_calls`, `rec_seen` and `rec_agree/rec_disagree` (the record
`0x8CE550` returned against the sidecar D-map), `setter_calls`, the three `setter_skip_*` and
`setter_last_*` (F3). Then read `[S+0x188]` (expect R), P (`mgr+0x18C`, expect 0..R-1) and record 4's
`+0x210..+0x224`.

`tools/test_c8_binding.py` runs the stubs and the relocated original loop words on the M5a interpreter:
D-map index 0..3 equals the displaced store, a 5/6/8-seat build keeps P intact (the plain store clobbers
P[0..R-5]), a 4-seat build leaves the block zero, the loop at R = 4 makes the same native calls as the
unpatched loop, and R = 5, 6, 8 also visit index 4..R-1 with the four setters.

## V1: draw-log telemetry for the fifth and later 3D race views (`mk8_draw`)

RECORD ONLY (197 records in all; the 195 earlier ones are byte-identical). Two more B stubs answer the R3/R5 render question, which of
"reuse an idle 3D layer", "multi-pass Sub0..Sub3" and "grow the layer table" the game allows: which type ids draw through the kind-0
layer pass in a race, and with which D, camera, region, rect and target descriptor B. The code is `runtime/v1_hooks.S` (inline: no C runs
in the hooks), the block and its compiled layout words are `runtime/v1_log.c`, the offsets are `runtime/v1_layout.h`; all three are linked
after every other hook object so that no earlier stub moves. The BSS budget pins move from 0x4000 to 0x8000 for the 0x3200-byte block.

- **Draw hook** `mk8_hook_v1_draw`: one B at the entry of `0x694558`, the kind-0 layer draw (single caller: the `bl` at `0x691620` in the task
  vfunc `0x6915B8`; not a leaf). x0 = E, x1 = C, x2 = D, w3 = type id * 0x102 + 0xFFFF. The first four words (the native instruction and three `stp`;
  all PC-independent) are pinned in `verify.py` as one 16-byte original-word check, and only the first is
  patched. The trampoline pushes a 0x50-byte scratch frame below SP, saves x9..x17 and NZCV, logs, restores them, pops the frame, then replays the
  four words with SP exactly as at entry and branches to `0x694568`. x0..x30, NZCV, the SIMD registers and SP are preserved; nothing but `mk8_draw`
  (and the scratch frame below SP) is written.
- **Frame hook** `mk8_hook_v1_frame`: one B at the entry of `0x3CBFA8`, the per-frame camera rebind (single caller `0x3C46EC`; original
  the native instruction). It adds one to `mk8_draw.frame` (saving only x16/x17, no flags) and resumes at `0x3CBFAC`; every record carries the counter.
- **Guards**: a NULL, misaligned or `>= 2^40` D is skipped and counted (`null_d`, `bad_d`). Region `[D+0x70]`, E and B `[E+0x10]` are read only when
  8-byte aligned and below `2^40`; a NULL region or B is an ordinary state (not read, not counted), any other bad pointer is counted (`bad_region`,
  `bad_exec`, `bad_target`) and left unread. C and the camera pointer are recorded, never dereferenced.
- **Block** `mk8_draw` (manifest section `draw`). Header: magic `MK8DRAW1` (written last, by the first event of either hook), version, ring capacity 64,
  record size 0xC0, `frame`, `next_seq` (tickets, taken with an exclusive load/store loop), `dropped` (records overwritten, `next_seq - 64` once
  wrapped), `calls`, the guard counters, `type_calls[32]` (per type id, the whole run; ids `>= 32` only in `type_overflow` and `type_overflow_max`), then
  the ring of 64 records. A record is zeroed first and its `seq` (ticket + 1) stored last, so seq 0 means empty or being written. Fields: seq, tick, x30,
  E, C, D, w3, type id, rect `[D+0x30..0x3C]`, bounds `[D+0x50..0x60]`, valid bits, camera `[D+0x68]`, region `[D+0x70]`, aspect `[region+0xB0]`,
  dirty `[region+8]`, u16 `[D+0x78]`, `[E+0xCB0]`, `[E+8]`, B, floats `[B+8..0x1C]`, frame. Floats are copied as raw words (no FP register is touched).
  The tick is `cntpct_el0`, not the `cntvct_el0` of the plan text: it is the counter libnx `armGetSystemTick` reads and the one dynarmic's MRS decoder
  implements; both read the same 19.2 MHz counter.
- **Reading it**: module base = main base + `0x1A4F000`; do a generic memory read of `manifest['draw']['counters']['size']` bytes at base +
  `counters['offset']` (the manifest is the source of truth for the offset) and run
  `python tools/v1_drawlog_decode.py --manifest exefs/module-manifest.json --block dump.bin [--json]` (or `--hex`). The summary lists which 3D ids
  (0, 2, 3, 4, 5, 11) drew and which stayed idle, the distinct D, camera, region, rect and B per type id in the ring, the type ids per update frame, and
  the C1/C2 hints of the R5 plan. The per-type counters are cumulative: read the block in a menu and again in a race, and subtract.
  `python tools/rsp_probe.py dump_block --name draw --out dump.bin` does that read (any manifest section whose `counters` block has an offset/size:
  `draw`, `bind`, `cur`, `vld`, `m5a`, `m5b`, `autoready`), validates the live module identity, writes the exact bytes and resumes the guest it
  stopped. `--name bind` feeds `tools/m5b_bind_decode.py` the same way.

`tools/test_v1_drawlog.py` pins the words against the original main and the listing, runs both stubs on the M5a interpreter with random caller state
(registers, flags and SP preserved, the identical native frame, writes confined, ring wrap and drop count, type-id counting and overflow, NULL and bad
pointers never read, a failed exclusive store retried, frame tags) and runs the decoder on the resulting blocks.

## C7-S1: player 5..8 sidecar rows, cursors and focus (S1a, S1b, S1c)

Seven records (204 in all), stubs in `c7s1_hooks.S`, helpers and the `mk8_cs1` block in `c7s1.c`, linked after
everything else so the 197 earlier records and every earlier stub offset are unchanged (tools/test_c7_s1.py
checks this against commit 14c3e3c). Players 0..3 keep their native rows (`mgr+0x28+0x20p`), focus owners
(`registry+0xC68+8p`) and cursors (`owner+0x1D0+8p`); players 4..7 live in module sidecars: rows keyed by manager
pointer, cursors by cursor-owner pointer, focus per player. Every path needs 5 <= R <= 8 (`[global owner+0x1FA4]`),
the character-select scene class (vptr `main+0x1278940`) and a player index of 4 or more.

| Site | Original word | Hook | What it does |
|---|---|---|---|
| 0x8C05E4 | (from the dump) | B `mk8_hook_c7s1_poll_tail` | S1a: native poll for p=3 (as a call, return value kept), then `mk8_c7s1_poll_high`: a C copy of 0x8C05F4 for p=4..R-1 (the native clamps p>3 to row 0 and to P1's owner) |
| 0x4B5DE4 | (from the dump) | BL `mk8_hook_c7s1_reset` | S1a: native Chara manager reset, then the sidecar rows of that manager are reset |
| 0x49AC90 | (from the dump) | BL `mk8_hook_c7s1_build` | S1b, since C11 telemetry only: the tail of the builder of the kart-parts cursor page (`cm_L_KPSlotCursor_0N`, registry kind 14, getter `0x8CF7DC`), not of the character-select page; it records `build_calls`, `build_owner`, `build_last_r` and creates nothing (the sidecar cursors are made by `lazy_cursors`, see below) |
| 0x8C073C | (from the dump) | BL `mk8_hook_c7s1_tick` | S1c: for active sidecar rows set the snap bit `[mgr+0xB0]` bit p once, call native `0x8C074C(mgr,p)`, sync the animation phase (`0x442D84`, the character-select cursor class; `0x4435F0` is the kart-parts one) of visible cursors |
| 0x8C0798 | (from the dump) | BL `mk8_hook_c7s1_focus` | S1c redirect: the owner check reads the sidecar focus for p>=4 |
| 0x8C07E4 | (from the dump) | BL `mk8_hook_c7s1_cursor` | S1c redirect: the sidecar cursor for p>=4 (none if missing, never player 1's) |
| 0x8C0800 | (from the dump) | BL `mk8_hook_c7s1_row` | S1c redirect: row base = sidecar row - 0x28 for p>=4 (the idle null row if missing, never row 0); x8 (cell count) is live and kept |

The BL sites sit in functions that saved x30 (0x8C0774, 0x8C0704, 0x49AB84). The three redirects test `tbnz w21,#2`:
index 0..3 replays the displaced word with no register, flag or memory touched (the tests also run the real words
0x8C077C..0x8C0808 patched and unpatched); the other stubs save x0-x18 and NZCV around one C call.

Sidecar semantics. Focus: P1's owner (what the native clamp borrows), kept while the grid stays in the scene stack
(`registry+0xB50` count, `+0xB58` array) once P1 has moved to a page above it. Poll gates (as 0x8C05F4): focus ==
`mgr[8]`, `0x8CAB48(scene, p&3)`, row state not 5..7, descriptor `mk8_extended_get_handle(p)`; state 2 waits for
`[mgr+0xAC] & bits`, states 3/4 for `[mgr+0xA8] & bits` and take the neighbour from the strategy `vt[0]`. The select is
a port of the row/state transitions of 0x8BF908 (states 1..4; eligibility through native `0x8BFD90(mgr, p&3, ..)`,
cursor size from `pane[0x80]` or the anchor child's property `0xF0D467`, states 4/5/3 as the native sets them).
Deliberately NOT done (S2): the pane enter/leave events (`vt[0x58]`), the profile-table store, the input-consumed
mask `0x8CF5B0()+0x30`, the focus gain/loss notifications, the pick. A still-idle row is activated by the poll
(state 1, placement select, state 2 if it did not move on): TEST SCAFFOLD `mk8_c7s1_dev_off` (BSS, 0 = on; write 1 to
leave it to the sidecar status word being 3); `mk8_dev_autoready` stays on.

Input field. The poll reads `[desc+0x14]`, `desc = 0x8CF66C(p)` (read at 0x8C066C). 0x8CEB88 fills it every
frame (0x8CF148..0x8CF178) as `[local+0x3E0]`, `[local+0x3E8]` and `[desc+0x18]` or-ed, with `local` = `[record+0x200]` of the record
`mk8_extended_map_id(desc.id)` returns (id 5..8 for the sidecars; the guards at 0x8CEBD0, 0x8CECA8, 0x8CF0A4 bound it by 8),
gated on `[desc+0x1C] != 0` and `[desc+0x2C5] == 0`. It is a press-or-repeat word, so it reads 0 between events even while a
button is held (the level word is `[desc+0x0C]`); read `bits_or` and `bits_nz`, not one memory sample.

Telemetry: manifest section `cs1`, block `mk8_cs1` (0x3B0 bytes, magic "MK8CS101"), decoder `tools/c7s1_decode.py`
(`decode`, `summarize`). Poll: `poll_tail_calls`, `poll_gate_r`, `poll_gate_scene`, per player `poll_calls`, `gate_focus`,
`gate_scene`, `gate_state`, `no_desc`, `no_input`, `bits_last`, `bits_or`, `bits_nz`, `sel_calls`, `sel_true`, `activated`,
`row_state`, `row_sel`, `focus_hi`. Build: `build_calls`, `find_ok_mask`, `created_mask`, `alloc_fail_mask`, `cursor_ptr[4]`,
`build_dup`. Tick: `tick_calls`, `tick_native`, `tick_skip_*`, `snaps`, `hk_focus`, `hk_cursor`, `hk_row`, `cur_vis_mask`,
`target_xy` (float bits) with `target_valid_mask`. Live check at the 8-panel select with five players: `created_mask` 1
and `find_ok_mask` 1, `activated[0]` 1, `row_state[0]` 4, then `bits_nz[0]` and `sel_true[0]` rising with every D-pad
press of controller 5 and `row_sel[0]` following the grid; `hk_*[0]` and `tick_native[0]` counting; `cur_vis_mask` bit 0;
and in the screenshot a fifth cursor on the grid that moves with controller 5's D-pad while the P1..P4 cursors move only with
their own pads.

## C9: input attach for the locals 4..R-1, pool-reset rebind, lazy sidecar cursors (static; not yet run in an emulator)

Three new records (207 in all; the 204 earlier ones are byte-identical), stubs in `c9_hooks.S`, helpers and the
`mk8_c9` block in `c9_attach.c`, linked after everything else. Measured live (Tasks 8-9): with five players the
pad writer at main `+0x6361C4` fires for local 4's pad, but local 4's input block (`ctrl+0x3D8`) never updates.
The block is updated through the pad's listener list (`pad+0x160`; pad method `0x635BD0` calls vfunc `+0x20`
of every listener).

Static trace (`tools/test_c9_attach.py` pins the words and reproduces the vtable from the NSO relocations):
- The ctor `0xCB3C4` stores `GOT[0x12FCD68] + 0x10` = `0x11B8C50`. That vtable has `vt[0xA8] = 0xCBE7C`,
  `vt[0xC8] = 0xCBECC` (the assign), `vt[0xB0] = 0xCBDA8` (a bare `ret`). `0xCBE7C(ctrl, pad)` is
  `0x7D8D60(ctrl+0x38, pad)` then the tail call `0x7DE048(ctrl+0x3D8, pad)`.
- Both call `0x8DF184(obj, pad)` first: `0x7DFC44` (resets the block's transient input state: `+0x1B8..+0x23D`,
  `+0x114`), `0xA89584(obj, pad, 0)`, the pad type into `+0x348`, and the analog dead zone `0.3` on the pad's
  matching children. `0xA89584` unlinks the block from the pad it hangs on (`[obj+0x158]`, node offset
  `[pad+0x174]`, count `[pad+0x170]`) and then links it into the new pad's list: **a repeated attach is a
  detach plus attach, never a double registration.** The module still keys its own attach on (ctrl, pad, scene).
- Correction to the first trace: `0xCBECC` does call `0x7DE8F4` = SetPad(ctrl, pad), and SetPad calls `vt[0xA8]`
  (`0x7DE96C`) when `[ctrl+0x760]` or `[ctrl+0x73C]` changed. So a native assign attaches whenever it changes the
  pad or type; the attach hook below is a guaranteed repeat of that, and its telemetry (`pad_before`) says whether
  the block already hung on the pad. The pool reset `0x7D5E20` rebinds locals 0..3 only (unrolled tests
  on `[pool+0x50]`), through `0x7DE7F4` (release the claim `0x7D5DCC`, default pad `0x7D6BDC`, `vt[0xA8]`).

| Site | Original word | Hook | What it does |
|---|---|---|---|
| 0xCBF1C | (from the dump) | BL `mk8_hook_c9_setpad` | A1: local index `[ctrl+0x768]` 0..3 or R outside 5..8 tail-branches to the native (x0, x1, LR untouched); else the native SetPad as a call, then `mk8_c9_assigned`: vt slot check, pool local check, `vt[0xA8](ctrl, [ctrl+0x760])` once per (ctrl, pad, `mk8_vld.scene_changes`) |
| 0x7D5F44 | (from the dump) | B `mk8_hook_c9_reset_tail` | A2: the fall-through into the final (from the dump) (x19 = pool, x0 = locals[3]); R in 5..8: the native for local 3 as a call, then `mk8_c9_reset_extra(pool, 1)` |
| 0x7D5F50 | (from the dump) | B `mk8_hook_c9_reset_ret` | A2: the `ret` path; R in 5..8: `mk8_c9_reset_extra(pool, 0)`, resumes at 0x7D5F54 |

R comes from the captured owner (`[mk8_global_owner+0x1FA4]`); R outside 5..8 replays the displaced word with x16,
x17 and NZCV saved and restored, so the four-player path is the original one. `mk8_c9_reset_extra` calls `0x7DE7F4` for
the locals `4..min(R, [pool+0x50], 8)-1`, skipping a NULL local and, by default, a local whose state `[ctrl+0x78C]` is
not 0 or 1: the F0 assign only runs for a local in state 0, so rebinding an assigned local to the default pad would
strand it. Write `mk8_c9_rebind_assigned` (BSS, manifest `state_offsets`) to 1 to rebind those too. A rebind clears the
attach key of that local so the next assign attaches again.

Telemetry: manifest section `c9`, block `mk8_c9` (0x270 bytes, magic "MK8C9ATT"). Read first on a live run:
`set_calls[0]` (the hook ran for local 4), `attach_calls[0]`, `pad_before[0]` against `pad_after[0]` and `last_pad[0]`
(equal before and after: the native SetPad had attached it already; zero or another pad before: the attach changed
something), `lst_before[0]` / `lst_after[0]` (`[pad+0x170]`), `attach_dup[0]`, `skip_*`; then `reset_tail_calls`,
`reset_ret_calls`, `reset_last_r`, `reset_last_count`, `reset_extra_calls[]`, `reset_skip_assigned[]`, `reset_extra_mask`.

### Lazy sidecar cursors (C7-S1 fix B, corrected by C11)

Measured live: `build_last_r = 1`. The cursor builder tail runs when the character-select scene is built at boot, so the
sidecar cursors 4..7 were never created. `mk8_c7s1_poll_high` and `mk8_c7s1_tick` now call `lazy_cursors` after their
gates (5 <= R <= 8, the M4 scene class, a nonempty cell list): while `created_mask` is 0, or for a newer builder instance
without a sidecar entry, it creates the cursors with the builder's own sequence and idempotence (`make_cursors`, keyed by
the owner and `[owner+0x1D0]`). The owner is the cursor owner `0x8CF73C` (registry lookup 0xD, what the tick and the
redirects use); the owner recorded by the builder hook is the fallback and the cross-check (`lazy_owner_diff`). The native
cursors must exist (`[owner+0x1D0]` nonzero). `mk8_cs1` grows to 0x3F8 bytes (version 2; the earlier offsets are unchanged):
`lazy_calls`, `lazy_builds`, `lazy_skip_owner`, `lazy_skip_dup`, `lazy_skip_cursor0`, `lazy_owner`, `lazy_from_poll`,
`lazy_from_tick`, `lazy_last_r`, `lazy_src_builder`, `lazy_owner_diff`. Live check: `lazy_builds` 1, `created_mask` 1 and
`find_ok_mask` 1 with `build_last_r` still 1, then the C7-S1 checks above.

### C11: the cursor page is `cm_Page_Cursor`, not the builder's

Measured live (Task 10): with five players `lazy_builds` was 1 and `created_mask` 0, `find_ok_mask` 0, `alloc_fail_mask` 0,
and the object `0x8CF73C` returned differed from `build_owner`. Static result (main.text listing, Ghidra not needed):
the page table is filled at `0x403E44..` with one factory per kind; kind 0xD (13) is the factory `0x408C80`
(constructor `0x49A758`, builder `0x49A790`, panes `cm_L_BtnCursor_0N`, cursor constructor `0x442918(cursor,slot)`, slot
stored at `[cursor+0xB4]`), kind 0xE (14) is `0x408CAC` (constructor `0x49AB3C`, builder `0x49AB70`, panes
`cm_L_KPSlotCursor_0N`, the kart-parts page). `0x8CF73C` is kind 13, and the native cursor update reads
`[0x8CF73C() + 0x1D0 + 8p]` (`0x8C07D8`, `0x8C07E4`) and calls `0x443000` on it (class 13 only). So the builder hook
`0x49AC90` sits in the other page's builder, and FindPane of `cm_L_KPSlotCursor_04` on the kind-13 page could not succeed;
the lazy path had also marked the instance done before any pane was found. Since C11:

- `make_cursors` runs on the object `0x8CF73C` returns only (no fallback to the builder owner) and only if its four native
  cursors pass `owner_shape` (`[owner+0x1D0+8k]` a pointer with `[cursor+0xB4] == k`; bit 4 of `owner_shape_ok` also records
  the vptr `[GOT 0x130A0E8]+0x10`). Per slot 4..R-1: FindPane of `cm_L_BtnCursor_0N` (string `0xEEAFCD`), pane[0x58] bit 0
  set, `0x5A095C(200,4)`, `0x442918(cursor,slot)`, `0x8CC418`, `0x442B34(cursor,slot+1)`, `0x8BE5AC(cursor+0x30,1)` (S2: the flag was 0, the hide of the kart-parts builder; the kind-13 builder never hides the cursors it makes).
- An instance (owner and `[owner+0x1D0]`) is done for R only when every slot 4..R-1 has its cursor (`make_done_r = R`); a
  pass with a missing pane or a failed allocation stays open, is repeated after 30 evaluations and at most 8 times
  (`make_attempts`, `make_retry_skips`); a larger R makes only the new slots. The tick and the redirects look the cursors up
  under the same object.
- `mk8_c7s1_phase_sync` calls `0x442D84` (class 13) instead of `0x4435F0`. The C11 fields appended to `mk8_cs1` start at
  the end: `find_owner` 0x3F8, `native_owner` 0x400, `owner_shape_ok` 0x408, `make_attempts` 0x40C, `make_retry_skips` 0x410,
  `make_shape_fail` 0x414, `make_done_r` 0x418. `lazy_src_builder` stays 0 (retired).
- **CX5 allocator context.** `0x5A095C` tail-calls the allocation callback in the global slot reached through GOT
  `0x130C918`, passing the context reached through GOT `0x130C928`; the corresponding storage is main `+0x13488F0`
  and `+0x1348900` (the free-callback slot is main `+0x13488F8`). The page framework stores its allocator at
  `[page+0x98]` (`0x734764`). The outer construction path installs the UI2D tuple through `0x74A9C8`; the builder
  wrapper `0x8CB20C` also installs that page heap as sead's current heap through `0x61A634` (HeapMgr through GOT
  `0x12FAE48`), calls the virtual builder at vtable `+0x248`, then restores the previous heap. Lazy creation now
  validates the page allocator and its allocation/free vtable slots, saves both prior contexts, installs both around
  the complete `0x5A095C`/`0x442918`/`0x8CC418`/`0x442B34` sequence, then restores the sead heap through `0x61A634`
  and the callback tuple through `0x5A0934`. A missing or malformed allocator fails closed before FindPane.
  `mk8_cs1` is version 4 and 0x438 bytes;
  appended without moving earlier fields: `heap_used` 0x420, `heap_previous` 0x428, `heap_found` 0x430,
  `heap_skip_no_heap` 0x434.
- **CX9: why the allocation still failed, and the heap it uses now.** Measured (Task 17, `heap_found` 1): `0x5A095C(200, 4)`
  returned 0 under the heap read from `[page+0x98]` (`0x214F5DE020`), which lies exactly `0xE8` below the page
  (`0x214F5DE108`). Static chain (Ghidra and the listing, no emulator):
  - The page is made by `0x7369BC`, reached only through `0x8C41C4` (one call per registered page kind, `[root+0x10]` the
    heap argument). Unless that argument is already a FrameHeap (the RTTI test `vt+0x10` against GOT `0x130D2E8`, which is
    the FrameHeap's own type), it creates a FrameHeap with `0x618134(0, name, parent, 8, 1, 0)`: size 0 means all the free
    room of the parent. The page factory wrapper `0x8CD0B8` (vtable `+0x10` of the page factory table `0x8CD170`) installs
    that heap as sead's current heap and runs the kind's factory (`0x408C80`, `0x60AFEC(0x1F8)`), so the page is the first
    allocation of its own heap: the FrameHeap object is `0xE8` bytes and the first allocation starts right after it, which is
    the measured `page - 0xE8`. The page initializer `0x734764` stores that heap at `+0x98` and builds the layout and the
    native cursors inside it.
  - Right after the page is initialized `0x7369BC` calls `0x6187B0(heap)` and `vtable+0x28`, FrameHeap::adjust
    (`0x618444`): the block is shrunk to `front - start` through the parent's `resizeBack` (vtable `+0x48`) and the free span
    `[front, back)` (`+0xD8`, `+0xE0`, the debug text "head_ptr"/"tail_ptr") becomes empty. FrameHeap::tryAlloc
    (`0x6185A4`, vtable `+0x30`, which the ui2d callback `0x74A9E4` and `0x60AFEC`/`0x60B3FC` both call) needs
    `align_up(front) + size <= back`, so every size fails once the page is built: 0 is the expected answer, not a context
    problem. `FrameHeap::free` (`+0x38`, `0x61879C`) is a bare `ret`.
  - INFERRED: the pages of the kinds 13 and 14 sit back to back in their parent. The kind-14 page is `build_owner`
    `0x214F5F51B0`; if its heap is made the same way it is `0x214F5F50C8`, which is `0x170A8` above the kind-13 heap, exactly
    a trimmed block of `0x17088` bytes plus one ExpHeap block header (`0x20`). If so, the page heap cannot be grown again.
  - The parent (`[heap+0x40]`, stored by the shared base constructor `0x618FC4`) is where the page heaps are carved from. The
    expected one is the UI root's 80 MiB ExpHeap (`0x40266C`: `0x6157B4(0x5000000, ...)` stored at `[root+0x10]`; INFERRED
    that this is the `[root+0x10]` the registration passes: the telemetry tells); native UI code allocates from it after
    construction (`0x60B234(size, [root+0x10], 8)` at `0x402CB0`).
  - Destruction: the page destructor `0x7344D0` calls `vt+0x10` of every element of the lists at `page+0x38` and `page+0x48`
    (the cursors are linked into `page+0x38` by `0x8CC418`, mode 0); that virtual (`0x4336F8`) frees nothing, the deleting
    destructor `0x49AE10` frees the page through `findContainHeap` (the FrameHeap: a no-op), and a release path
    (`0x7368B4`, when bit 0 of `[page+0xE7]` is set) calls the heap's `vtable+0x20`, destroy. The sidecar cursors are in none
    of those paths as owners: they are never freed twice, and because the parent outlives the page heap, nothing the
    page still reaches (its element lists point at them) is gone. A rebuilt page would leak them in the parent (a few KiB,
    once per page instance; the pages are made once, at registration).
  - Allocation sites inside the sequence (both contexts are installed around all of it, so all are covered): `0x5A095C(200, 4)`
    (ui2d context), then in `0x8CC418` through the attach virtual `0x442B58`: `0x8BECC8` (`0x60B3FC`, 32 bytes), four times
    `0x8BED9C` (`0x60AFEC(0x30)` and `0x74A3C0` -> `0x60B3FC`), and up to six times `0x8BD66C` -> `0x742430` ->
    `0x5A095C(0x68, 4)` (ui2d context). `0x442918` and `0x442B34` allocate nothing. About 16 blocks and 1.6 KiB per cursor.
  - **The fix** (`pick_heap`): the first of the page heap and up to three ancestors that is an ExpHeap or FrameHeap (vptr
    `[GOT 0x130D2A0]+0x10` / `[GOT 0x130D2D8]+0x10`), has the allocator shape, and whose largest free block at alignment 8
    (`0x617590` for an ExpHeap, the span `back - align8(front)` for a forward FrameHeap) is at least `0x4000`. Each step up
    must land on a heap whose block contains the one below; a heap of another class ends the walk. That heap replaces
    `[page+0x98]` in the unchanged scoped install (`0x74A9C8`, `0x61A634`, sequence, restore). With none, the pass fails
    closed before FindPane and any allocation (`heap_skip_no_heap` when no heap of a known class was seen,
    `heap_skip_no_room` when one was but too small), and counts as an incomplete pass (gap 30, at most 8 per page
    instance). Nothing changes at four humans (the lazy path is gated on 5 <= R <= 8).
  - `mk8_cs1` is version 5 and 0x4A8 bytes; appended without moving earlier fields (`heap_used` is now the chosen heap,
    `heap_found` 1 when one was chosen): `page_heap` 0x438, `page_heap_front` 0x440, `page_heap_back` 0x448,
    `page_heap_size` 0x450, `parent_heap` 0x458, `heap_free_before` 0x460, `heap_free_after` 0x468, `heap_max_before` 0x470,
    `alloc_result` 0x478, `page_heap_vptr` 0x480, `parent_heap_vptr` 0x488, `page_heap_class` 0x490 (0 unknown, 1 FrameHeap,
    2 ExpHeap), `parent_heap_class` 0x494, `heap_class` 0x498, `heap_choice` 0x49C (0 none, 1 the page heap, 2 its parent,
    3 and 4 further up), `heap_skip_no_room` 0x4A0. With no heap chosen `heap_max_before` holds the largest block any
    candidate had, which tells how far short it fell. Live expectation: `page_heap_class` 1 with `page_heap_front` equal to
    `page_heap_back`, `parent_heap_class` 2, `heap_choice` 2, `heap_class` 2, `heap_used` = `parent_heap`,
    `heap_max_before` >= `0x4000`, `alloc_result` nonzero and `heap_free_after` below `heap_free_before` by at most about
    `0x650` per cursor (16 blocks),
    `alloc_fail_mask` 0, `created_mask` & 1, `cursor_ptr[0]` nonzero, `make_done_r` 5; then `cur_vis_mask` bit 0 and
    `tick_native[0]` climbing.
- Not covered: the native page initializer holds the ui2d lock (`0x62ADF4`/`0x62AE0C` on `[GOT 0x1306FF0]`) around parts of
  the build; the sidecar pass runs on the poll without it (INFERRED to guard resource loading; taking it is a follow-up if a
  crash points at concurrent ui2d state).
- Still open: that the kind-13 layout really has panes `cm_L_BtnCursor_04..07` (the builder hides them, which suggests so;
  `find_ok_mask` tells) and how the frame `slot+1` beyond 4 looks. No record changed except the branch displacement of the
  four C9/C10, three C12 and twelve S2 stubs, which are linked after the enlarged C7-S1 helpers.

## C10: un-suspend of the local controllers 4..7

One new record (208 in all; the 207 earlier ones are byte-identical): a BL-for-BL wrap of the native instruction at main
`0x87B650` inside `0x87B5D0`. The stub is `mk8_hook_c10_unsuspend` in `c10_hooks.S`; the helper `mk8_c10_unsuspend`
and the `mk8_c10` telemetry block (`calls`, `cleared_mask`, `cleared_count[4]`, 0x40 bytes) are in `c10_unsuspend.c`,
both linked last. Static engineering plus host tests only; the live effect is not measured.

Why: in a five-player race local 4's input block has `[ctrl+0x610]` = 8 (locals 0..3 = 0), and the per-frame input
update `0x7DFF74` takes its early-out on bit 3 of that word, so pad 5 cannot drive P5. The applet-result handler
calls the native setter `0x7D68A4` (`|= 8` at `+0x270` and `+0x610` of `[pool+0x58][0..3]`), the F2 mirror does the
same for the locals 4..R-1, and the native inverse `0x7D6948` (`&= ~8`, same two fields, locals 0..3 only, sole caller
`0x87B650`) was never mirrored.

What: the stub calls `0x7D6948` first with the caller's arguments (x0 = pool), keeps the native's x0, then the helper
clears bit 3 in each of the two fields that has it, for the locals `4..min([pool+0x50], 8)-1` with a usable pointer.
A field without the bit is not written, locals 0..3 are never touched, and there is no R gate (with R <= 4 the mirror
never sets the bit, so nothing is written). `tools/test_c10_unsuspend.py` runs the stub on the interpreter.

## C12: the fifth 3D view (V1 3x2 layout, V2.0/V2.0b layer 11 shows P4, V2c owner view count)

Five C12 records (225 records in the current package). V2.0b added one record to the 223-record CX7 baseline and V2c adds one to the
224-record V2.0b package (`db5ede6`); every earlier patch record and text entry keeps its offset. V2.0b's assembly/C objects are linked
after S2, V2c's after those. The original three stubs remain in `c12_hooks.S`; V2.0b is in `c12_v2b_hooks.S`/`c12_v2b.c`; V2c is in
`c12_v2c_hooks.S`/`c12_v2c.c`. Helpers and the append-only `mk8_c12` block remain rooted in `c12_view5.c` (compiled with
`-fno-vectorize -fno-slp-vectorize`; V2c only appends struct fields and layout words there, no code). Static engineering plus host
tests only; the live effect is not measured. Design: R9-view5, CX6 V2b-layer11 and CX8 owner-slots.

| Site | Original word | Hook | What it does |
|---|---|---|---|
| 0x3CBD38 | (from the dump) | BL `mk8_hook_c12_a` | hook A: `mk8_c12_geometry(RLM, 0)` first, then the native rect writer with x0..x7 as the caller left them |
| 0x3CC5FC | (from the dump) | BL `mk8_hook_c12_b` | hook B: the same with hook number 1 (the call after the BDC scale changed) |
| 0x3C46EC | (from the dump) | BL `mk8_hook_c12_frame` | hook C: the native per-frame camera bind first (C10 shape), then `mk8_c12_frame(RLM)` |
| 0x3C6BBC | (from the dump) | BL `mk8_hook_c12_owner` | V2.0b: the native selected-layer attach exactly once, then guarded `mk8_c12_owner_bind(RLM, G+0x298)`; native x0 is preserved |
| 0x3C49C4 | (from the dump) | BL `mk8_hook_c12_count` | V2c: replaces the record-count literal of the race render owner with `mk8_c12_owner_count(G, &mode)`: the human count (5..6) or the native 4 |

Guard (all hooks; anything else is a pass-through that only counts): `[RLM+0x18] == RLM`, `[RLM+0xBD8] == 2`, and the kind-0 human
count `[S+0x188]` in 5..6 (`S = [[P+0x248]+0x10]`, `P = [[[main+0x12FC388]]+0x28]`, as `0x87FCE8`/`0x7F7AA8` compute them; there was
no guest helper for it). Four humans therefore never write to the game.

- **V1 (hooks A, B; on by default, `mk8_c12_v1_off` = 0).** The geometry table at RLM+0xA38 holds 16-byte entries in the order
  (x0, y0, x1, y1) in a 1280x720 y-up base: the ctor fill `0x3C9BC0` writes entry 1 as (0, 0, W, H) and entry 4 as (0, H/2, W/2, H), and
  the rect writer `0x3CCF24` loads an entry's four floats and stores BDC times each into `D+0x30, 0x34, 0x38,
  0x3C` (aspect `(x1-x0)/(y1-y0)` into `[region+0xB0]`, dirty byte `[region+8] = 1`, then `0x675834(D, enabled)`). Layout 2 reads
  entries 4..7 for slots 0..3, so the helper stores (0, 360, 426.6667, 720), (426.6667, 360, 853.3333, 720), (853.3333, 360, 1280, 720)
  and (0, 0, 426.6667, 360) as float words (`0x43D55555`, `0x44555555`, ...) before each native call: 16 stores, each word once.
  The fifth cell (426.6667, 0, 853.3333, 360), bottom middle, is left to layer 11. The sixth, bottom right (853.3333, 0, 1280, 360),
  is kept for a race cam. This matches the Switch 2 five-player screen: a 3x2 grid of equal cells, row-major, whose sixth cell is a
  camera that cycles through the racers (seen in a 2026 capture of the Switch 2 update; the eight-player screen is a 4x2 grid).
- **V2.0 (hook C; off by default, `mk8_c12_v2_on` = 0; write 1 in a live race).** With the guard held and layer 11 (LT.array[11], `LT =
  [[main+0x12FB5E0]]`, array `[LT+0x48]`, capacity `[LT+0x40]`) passing `[D+0x84] == 11`, `[D+0x68] == RLM+0x8F8`, `[D+0x70] ==
  RLM+0x778`, and `[RLM+0x970]` (camera[3]) and `[RLM+0x990]` (projection[3]) non-null, and BDC in 2^-8..256: camera[3] words
  +8..+0x58 go to RLM+0x8F8 (never the vptr at +0; RLM+0x898 is the second record of 3D Back and is not written), region r3 (RLM+0x478)
  bytes +0x10..+0xBF go to r7 (RLM+0x778), then `[r7+0xB0]` = aspect of the scaled fifth cell (0x3F97B426 at BDC 1.0) and `[r7+8] = 1`; `D+0x30..0x3C` = BDC times the cell;
  bounds A (below); bit 2 of `[D+0xDE4]` from layer 5; then `0x6757D0(D, 1)` and `0x675834(D, 1)`. Null maps write nothing and leave
  the layer hidden. `mk8_c12_v2_on` back to 0 hides it once (`0x6757D0(D, 0)`, `0x675834(D, 0)`, only if this module showed it).
- **Why two setters.** `0x3CA6E4`/`0x3CA6F0` create layer 11 inactive (`0x6757D0(D, 0)`, bit 1 of `[D+0x78]`) and hidden (`0x675834`, bit 0),
  and the draw predicate `0x676688` (single caller `0x6777D4`) needs both bits. The native full-screen path `0x3CCD98` (called right after
  each rect writer, at `0x3CBD60` and `0x3CC604`) sets both from `[RLM+0xBE9]` for the layers in `[RLM+0x160]` and therefore hides layer 11
  again at each layout event; hook C reasserts the bits (`act_set`/`vis_set` beyond 1 mean it was hidden again).
  `mk8_c12_v2_noactive` = 1 skips `0x6757D0` (the visible-only variant).
- **V2.0b owner attachment (hook owner; always present, draw still controlled by `mk8_c12_v2_on`).** STATIC-VERIFIED:
  `0x3C6BB4` loads `x1 = [G+0x298]`, `0x3C6BB8` sets `x0 = RLM`, and `0x3C6BBC` calls selected-layer binder `0x3CCBE8`.
  The wrapper preserves those arguments, calls `0x3CCBE8` exactly once, then—only under the C12 RLM/layout/human guard, with a
  usable owner, usable layer 11, `[D11+0x84] == 11`, and `[D11+0x1020] == 0`—calls the native Extra-vector binder
  `0x3CCD18(RLM, G+0x298)`. That binder reaches `0x69DB80`, which allocates the owner slot at `D11+0x1088` and stores the owner at
  `D11+0x1020`; the module never copies layer 5's owner or slot by hand. STATIC-VERIFIED: the site runs once per invocation of scene
  setup `0x3C6B38`, after the first `0x3CCD98` refresh. Exact runtime invocation frequency is INFERRED/unmeasured. Later
  `0x3CCD98` layout refreshes only re-hide/re-activate layers and do not clear owner/slot, so the binder need not re-run; the nonzero
  owner guard also prevents unregister/re-register churn if setup is invoked again. Binding alone leaves layer 11 hidden.
- **V2c owner view count (hook count; always present, `mk8_c12_count_off` = 0).** Why (MEASURED in Task 17, STATIC-VERIFIED for the
  cause): the race's Main ModelScene, the render owner `[G+0x298]`, is created by `0x3C48E4(G, &mode, ...)` with a per-view record count
  of 4, a literal (`0x3C4914 ` for every mode, then again `0x3C49C4 ` on the default path, stored to the creation
  descriptor at `0x3C49C8`). The default path is the race (`Turbo`; modes 3, 6 and 8 name `TurboMenu`, `TurboAward` and
  `TurboTheaterMenu` and never reach `0x3C49C4`). The owner allocates `count` records of 0x3E0 bytes (`[O+0xF0]` count, `[O+0xF8]`
  array; `+0x390` of a record is the layer bound to it), every per-view array of the owner has the same length, and the slot
  indexers clamp an index at or above the count to record 0. Layers 2..5 take the records 0..3 (`0x6BB8AC` takes the first record whose
  `+0x390` is null, else answers -1, stored as the u8 slot `0xFF` at `D+0x1088` by `0x69DB80`), so the V2.0b bind of layer 11 got slot
  `0xFF`, shared record 0 with P1 and crashed the guest within about 3 s of turning V2.0 on. With the count at 5 (or 6) the engine
  allocates the record itself, registration finds it free, and the existing V2.0b bind lands layer 11 on slot 4.
  - **The hook.** `0x3C49C4` becomes `bl mk8_hook_c12_count`. The owner creation keeps G in x19 (`0x3C48FC`) and `&mode` in
    x21 (`0x3C4908`), neither rewritten before the site, and saved x30 in its prologue (`0x3C48F0`), so the BL is a call returning to
    `0x3C49C8` with the count in w8. `tools/test_c12_view5.py` machine-checks the liveness on the original main: among x0..x18 only w8
    is read before it is written in `0x3C49C8..0x3C4A20` (the callees `0x6157B4` and `0x6B959C` read x0..x5 and x0..x2; `0x6157B4` never
    reads x6 or x7), and no instruction there reads the flags. The stub (`stp x29,x30,[sp,#-16]!; mov x29,sp; mov x0,x19; mov x1,x21;
    bl mk8_c12_owner_count; mov w8,w0; ldp x29,x30,[sp],#16; ret`) therefore changes only w8 among the live state; x19..x28 and sp are the
    C helper's callee-saved state. The owner creation has one caller (`0x3C41A4`).
  - **The helper** `mk8_c12_owner_count(G, &mode)` returns the kind-0 human count when `mk8_c12_count_off` is 0 and the count is 5..6,
    else the native **4**. Four humans therefore get exactly the native value; seven and eight stay at 4 until M6. It never writes
    game memory and never dereferences G. It records `count_calls`, `count_applied`, one reason in `count_skips[]` (switch, human count
    unreadable, human count outside 5..6; the fourth is reserved), `count_last`, `count_humans` (0xFFFFFFFF if the chain is
    unreadable; still read with the switch on) and `count_mode` (u32 `[&mode]`, 0xFFFFFFFF if `&mode` is null, unaligned or out of range).
    INFERRED, not measured: that `[S+0x188]` already holds 5 when the race scene creates the owner (V2.0b read 5 at the later scene setup
    `0x3C6BBC`, and the kind-0 loop that widens it, `0x4BAF8C`, belongs to the selection/ready scene). If it does not, `count_humans`
    shows what was read and `count_skips[2]` counts it; the fallback is the static word `528000A8` at `0x3C49C4`.
  - **Switch** `mk8_c12_count_off` (0 = on, write 1 = keep 4) is read when the owner is created, so it only takes effect if written
    before a race loads. It is whitelisted in `rsp_probe module_switch`.
  - **V2.0b bind telemetry.** After the native Extra-vector bind (and on the already-owned path) the owner helper reads, never writes,
    `owner_count_f0` (u32 `[O+0xF0]`), `owner_records_f8` (u64 `[O+0xF8]`) and, only when layer 11's slot is below the count and the
    array pointer is usable, `rec_link_390` = u64 `[records + slot*0x3E0 + 0x390]` (expect D11; 0 otherwise, e.g. the old slot 0xFF). With
    four humans (or any count outside 5..6) in layout 2 the bind hook still records `owner_count_f0` and `owner_records_f8` (and nothing
    else), so a four-player run shows the native 4 records.
  - **V2.0 interlock.** Before layer 11 may be activated or shown, `[D11+0x1020]` must equal the race owner `[G+0x298]` (non-null,
    usable), where `G = [P+0x1A0]` with P the human-chain root (`0x7F7A64` returns P; the frame function `0x3C46A8` loads the RLM as
    `[G+0x420]` and its owner as `[G+0x298]`, and the `g_obj` dump of `view-5p-owner.json` measured `[G+0x298]` equal to the owner of
    layers 2..5), and the u8 slot `[D11+0x1088]` must be below `u32 [owner+0xF0]`. Otherwise the layer is left alone, `v2_skip_slot`
    counts the refusal, `v2_last_slot` keeps the slot and `d11` shows the layer; the old 0xFF crash cannot happen. The frame stub passes only the RLM, and editing
    `mk8_c12_frame` would have moved every later stub and helper, so the interlock is a link-time wrap like S2's: `--wrap=mk8_c12_frame`
    makes the unchanged stub call `mk8_c12_v2c_frame` (= `__wrap_mk8_c12_frame`), which calls the original as `__real_mk8_c12_frame`
    unless V2.0 is on, the helper's own guard (RLM self pointer, layout 2, five or six humans) holds, layer 11 is the layer 11 and the
    binding check fails. A refusal does not call the original, so the wrapper keeps `calls[2]` and `guard_pass[2]` advancing itself. V2.0
    off, four humans and every other failed check run the original unchanged.
  - **Live reads (expectations, not measured).** Four players: `count_last` 4, `owner_count_f0` 4, `count_applied` 0. Five players with
    V2.0 off: `count_applied` 1, `count_last` 5, `owner_count_f0` 5, layer 11 `+0x1088` = 4 and `rec_link_390` = D11, no fault for
    60 s. Then V2.0 on: type-11 draws rise, `v2_skip_slot` stays 0, no fault for 60 s, and the bottom-middle cell shows 3D (P4's camera
    until V2.1).
- **Bounds A.** `0x694558` passes `D+0x48` to `0x62E790`, which reads `D+0x50, 0x54, 0x58, 0x5C` (x0, y0, x1, y1) and `D+0x60` (rotation
  code). The layer update `0x6758E4` (called by the manager loop at `0x677688` only for layers with bit 1 of `[D+0x78]`, i.e. not for
  layer 11 until it is active) derives them at `0x6765AC..0x6765C8` as a plain copy of the rect (`D+0x30..0x3C`) with `[D+0x60] =
  [D+0x40]`, and, when `[D+0x7E] != 0`, a scaled variant at `0x6765D4..0x676634`. The helper writes A the same way after the rect when
  `[D+0x7E] == 0` (else `a_skip_mode`); the native update recomputes the same values once the layer is active. It calls no native to derive A.

Switches (module BSS, 4 bytes, 0 at load; module base = main base + 0x1A4F000; manifest `c12.switches` and `state_offsets`):
`mk8_c12_v1_off` +0x13210 (0 = V1 on), `mk8_c12_v2_on` +0x13214 (0 = off, write 1), `mk8_c12_v2_noactive` +0x13468 (0 = also activate),
`mk8_c12_count_off` +0x13950 (0 = the owner gets the human count, write 1 before a race loads to keep 4).

Telemetry: manifest section `c12`, block `mk8_c12` (0x250 bytes at +0x13218, version 3, magic "MK8C12V5"): `python tools/rsp_probe.py dump_block
--name c12 --out c12.bin`, decoded by `tools/c12_decode.py`. Read first on a live run: `calls[0..2]` (hooks A, B, C), `guard_pass[]`,
`guard_fail[]` (rlm, layout, root, humans; `last_reason`, `last_humans`, `last_layout`), `bdc_bits`, `v1_applied` with `v1_entries[16]`;
then, with V2.0 on, `v2_calls`, `v2_copies`, `v2_skip_map_null` (`map_null_mask`), `v2_skip_bdc`, `l11_ok`/`l11_fail`
(`l11_fail_mask`), `d11`, `shown_d11`, `vis_set`/`vis_hide`, `act_set`/`act_clear`, `d11_flags78` (bit 0 visible, bit 1 active),
`last_rect`, `last_a`, `aspect_bits`, `cam_vptr_native`/`cam_vptr_extra`/`cam_vptr_diff`, `de4_copies`, `a_skip_mode`.
V2.0b appends (and does not shift any earlier field): `owner_bind_calls` +0x190; `owner_bind_skips[8]` +0x198 in reason order
`rlm, layout, root, humans, owner, layer11, type_id, already_owned`; `d11_owner` +0x1D8; `d11_slot` +0x1E0; and
`owner_expected` +0x1E8. `view_probe` also reports `owner_1020` and `owner_slot_1088` for each captured layer plus
`owner_expected_g298`.
V2c appends (again without shifting anything): `count_calls` +0x1F0; `count_applied` +0x1F8; `count_skips[4]` +0x200 in reason order
`switch, humans_unreadable, humans_out_of_range, reserved`; `count_last` +0x220; `count_humans` +0x224; `count_mode` +0x228;
`owner_count_f0` +0x22C; `owner_records_f8` +0x230; `rec_link_390` +0x238; `v2_skip_slot` +0x240; `v2_last_slot` +0x248. The decoder
groups them as `owner_count`, `owner_records` and `interlock`.
`tools/stage_test.ps1 -Players four` strips only its three M5a records, so the C12 records (the V2c count hook among them) stay in the
four-player variant (222 records) as a tested pass-through.

## S2: player 5 picks and confirms its own character natively (static; not yet run in an emulator)

Twelve new records (223 in all; the 211 earlier ones are byte-identical to `71e3ebb`, and so is every earlier stub and helper offset).
Stubs in `s2_hooks.S`, helpers, switches and the `mk8_s2` block in `s2_pick.c`, both linked last; `tools/test_s2_pick.py` runs them on
the M5a interpreter. Goal: with `mk8_dev_autoready` at its default the C6 scaffold no longer picks for local 4; P5 hovers, presses A and
is ready through the native status machine, and the scaffold is only the fallback that makes a live run reach the race.

| Site | Original word | Stub | p is in | What it does |
|---|---|---|---|---|
| 0x8C46A8 | (from the dump) | `mk8_hook_s2_desc_hk` | w0 (from w20 at 0x8C46A4; x19 = the Hotkey) | Hotkey::Update: p 4..7 gets the sidecar descriptor (`mk8_extended_get_handle`); records the bits it tests ([desc+0x10], or [desc+0x14] when the byte [this+0x2C] is set) |
| 0x8C472C | (from the dump) | `mk8_hook_s2_isel` | w1 (from w20 at 0x8C4728; x0 = the pane) | IsSelected for p 4..7 from the sidecar row (state >= 3 and selected == [pane+0x68]); the native clamps p to row 0 |
| 0x8C527C | (from the dump) | `mk8_hook_s2_desc_btn` | w0 (from w20 at 0x8C5278; x19 = the Button) | Button::Update descriptor (no null test after it: the sidecar descriptor is never NULL) |
| 0x8C4AA0, 0x8C4DF0 | (from the dump) | `mk8_hook_s2_desc_btn` | w0 (from w1; x19 = the Button) | the touch helpers 0x8C4A74 and 0x8C4DC4 |
| 0x4BBC7C | (from the dump) | `mk8_hook_s2_desc_ev` | w0 ((from the dump) at 0x4BBC78; x19 = the event, x20 = the scene) | scene handler 0x4BBBAC: taps every event (mode [ev+0x28], player [ev+0x2C]) into `ev_hist`, then the sidecar descriptor |
| 0x4BC4DC | (from the dump) | `mk8_hook_s2_push` | [x19+0x2C] (x19 = the event unless the record is scene+0x248, tested first) | special-character page push: skipped and counted for p >= 4 when the record is player 1's (scene+0x660..0x700) |
| 0x4BC124 | (from the dump) | `mk8_hook_s2_guard_420274` | w0 ((from the dump) at 0x4BC114) | record setter: skipped and counted for p >= 4 |
| 0x4BC554, 0x4BC574 | (from the dump) / `0x13D2BC` | `mk8_hook_s2_guard_13d234`, `_13d2bc` | w1 ((from the dump) at 0x4BC54C / 0x4BC564) | 3D preview writes that index a four-entry table: skipped and counted for p >= 4 |
| 0x8CC970 | (from the dump) | `mk8_hook_s2_poll` | (x0 = the manager) | the poll wrapper in the scene tick: R outside 5..8 is a tail branch; otherwise the native runs, then `mk8_s2_post_poll` sends the hover events |
| 0x8C074C | (from the dump) | `mk8_hook_s2_curtick` | w1 | the entry of the cursor update: p < 4 replays the word and resumes at 0x8C0750; p >= 4 may skip the native body (`mk8_s2_tick_native_off`) |

Every BL site is inside a function that saved x30. BL-for-BL stubs tail-branch to the native for p < 4 (and p > 7, R <= 4, another scene, `mk8_s2_off`) with x0, LR and the frame as the caller left them. Trigger sites gated on "the scene on top of the registry stack is
the M4 scene" (S2-D replaced that with the object's own scene, see below: the test was never true in character select), the 0x4BBBAC sites on x20 = the scene; both need 5 <= R <= 8 and p < R. `mk8_get_ui_page` needs nothing new: 0x4BC1CC and
0x4BC43C return to 0x4BC1D0 and 0x4BC440, both in its Chara caller list (page 0x2C + p becomes 0x88 + p - 4).

- **Hover events.** The C7-S1 poll moves the sidecar row but emitted no events. `mk8_s2_post_poll` reads the row from the C7-S1 mirror
  (`mk8_cs1.row_state/row_sel/bits_last`, valid when `poll_last_mgr` is this manager) and, per change, builds the events 0x8BF908 builds
  (`0x8C4484(ev)`, then +0x20 manager, +0x28 mode, +0x2C player, +0x30 bits, +0x34 toggle) and calls `pane->vt[0x58]`: a first placement is an
  enter with toggle 1; a move is a leave (mode 1) on the old cell, an enter (mode 0) on the new one and `[0x8CF5B0() + 0x30] |= 1 << p`. The
  enter reaches 0x4BBBAC, whose owner-array stores the C8/M5a shims put into `mk8_extra_selection` for p >= 4 (that is the pick). Not done: the
  cursor notification `0x8BDEC4` of 0x8BF908 and the profile-table store.
- **Ready machine (S2b).** `mk8_hi_status_step(scene)` ports the cases 4, 5 and 6 of the status loop 0x4B985C for `scene+0xA28+8k`: 4 -> 1 when
  `0x14A704(p)`; 5 -> 6 (aux 0, `0x14B27C(p)`) when `[page(0x88+k)+0x120]` is <= 2 or >= 8 (a missing or uncastable page is counted, never
  dereferenced); 6: aux counts to 10 (ten aux frames), then 7. Gates: M4 scene, 5 <= R <= 8, `[scene+0x120]` in {4, 6}. It runs from the C6 ready hook
  at 0x4BA6B0 without touching that record: `build.py` links with `--wrap=mk8_autoready_bound`, so the unchanged stub calls `mk8_s2_ready_bound`,
  which runs the step, then the C6 function with `mk8_dev_autoready` held at 0 (put back right after; it still widens the bound and keeps its counters).
- **Timed fallback.** `humans_ready_frames` counts consecutive ready hooks with players 1..4 all at status 7. A slot still short of 7 after 600 of them
  gets the C6 auto-ready writes (`mk8_autoready_pick`, aux 0, status 7): `scaffold_fallbacks[k]`. The master `mk8_dev_autoready` (default 1) keeps its
  meaning: 0 means no fallback either (`fb_skip_master`). `mk8_s2_off` = 1 makes the wrapper the C6 function and nothing else, the scaffold acting at once.
- **Cursor.** The C11 `make_cursors` call `0x8BE5AC(cursor+0x30, 0)` hid the sidecar cursor. Deleting it shrinks `c7s1.o` and moves every later stub (the
  C9/C10/C12 records and five helper offsets, all pinned by their tests), so the call keeps its place and its size and the flag is 1: measured with clang,
  every function of `c7s1.o` keeps its offset and size, the only changed word is `mov w1, wzr` -> `mov w1, #1`. S2's first post-poll also shows each sidecar
  cursor once (`unhide_calls`), a no-op after that change.
- **Switches** (BSS words, 0 at load; module base = main base + 0x1A4F000): `mk8_s2_off`, `mk8_s2_emit_off`, `mk8_s2_tick_native_off` (offsets in the manifest
  `state_offsets` and `s2.switches`). `tick_native_off` = 1 skips the native 0x8C074C for p >= 4 (the module tick keeps its state): a bisection knob for the
  live crash of Task 14 (the C7-S1 tick calls the native update for player 4 once C11 has made the cursor).

What Button::Update, Hotkey::Update and 0x8C074C do with p = 4 (listing only): the descriptor getter is the only source of a per-player object; the sentinel and
the sidecar descriptor both hold zero at `[+0x1E]`, `[+0x118]` and `[+0x1F]` (constructor 0x8CE338 and the refresh 0x8CEB88), so the touch paths (0x8C4A74,
0x8C4DC4) end early and Button::Update stays in state 0 for pad-only players. No `blr` or `br` loads its target from the descriptor or from a per-player slot:
the `blr`s are the sink `[this+0x10]->vt[0x2D0]` / `[this+0x18]->vt[0x58]` (Hotkey, Button), the jump table of Button::Update (its state slot `[this+0x20+4*(p<5?p:0)]`
is bounded by `cmp #5`), and in 0x8C074C `pane->vt[0x60]`, `vt[0x68]` and `vt[0x70](pane, p)` (0x8C0CFC, 0x8C0D34) with the pane from the row's selected cell. The crash
is therefore not localized by this reading; the reroutes remove the sentinel from every trigger path and the switch isolates the native update.

Telemetry: manifest section `s2`, block `mk8_s2` (0x470 bytes, magic `MK8S2001`): `python tools/rsp_probe.py dump_block --name s2 --out s2.bin`, decoded by
`tools/s2_decode.py`. Index k of the [4] arrays is player 4 + k. Fields: `ev_hist[3][8]` (0x10), `ev_other`, `tap_gate_fail`, `hk_desc_calls` (0x78), `btn_desc_calls`,
`ev_desc_calls`, `hk_bits_or` (0xD8), `hk_bits_last`, `hk_isel_calls` (0xF8), `hk_isel_true`, `emit_enter` (0x138), `emit_leave`, `emit_first`, `emit_skip`, `decide_seen` (0x1B8),
`push_calls` (0x1D8), `push_skipped`, `guard_skip_420274` (0x218), `guard_skip_13d`, `pick_char` (0x258), `status_after` (0x268), `bit1a8_after` (0x278), `st_calls` (0x288),
`st_hist[4][8]` (0x290), `st_aux` (0x310), `st_case5_state`, `st_page_missing` (0x330), `st_14a704`, `ready_mask` (0x370), `humans_ready_frames`, `native_ready` (0x378),
`scaffold_fallbacks` (0x398), `fb_skip_master`, `tick_native_calls` (0x3D8), `tick_native_skipped` (0x3F8), `rb_calls` (0x418), `rb_gate`, `last_r`, `emit_last_sel` (0x434),
`unhide_calls` (0x448), `unhide_mask`.

Live checks (five players, 8-panel select, `mk8_dev_autoready` at its default 1, dump `s2` and `cs1`): pad 5 D-pad right for about a second:
`emit_first[0]` 1 and `emit_enter[0]` and `emit_leave[0]` rising with each move, `ev_hist[0][4]` rising with them, `pick_char[0]` = the cell's character id, `cs1.row_sel[0]` moving,
`hk_desc_calls[0]` counting. Pad 5 A alone: `ev_hist[2][4]` 1 and `decide_seen[0]` 1 (the decide event reached 0x4BBBAC), `hk_bits_or[0]` naming the decide bit, then
`st_hist[0]` showing 5, 6 (aux 0..10) and 7, `native_ready[0]` 1, `scaffold_fallbacks[0]` 0, `bit1a8_after[0]` 0. Players 1..4: statuses and rows unchanged; `push_skipped[0]` 0
for an ordinary character. Failure readings: `hk_desc_calls` all 0 means Hotkey::Update is never called with p >= 4 (the decide needs another route); `ev_hist[2][4]` 0
with `hk_desc_calls[0]` > 0 means the pad bit does not fire the hotkey; `st_page_missing[0]` > 0 means page 0x88 is missing; `scaffold_fallbacks[0]` 1 with `native_ready[0]` 0 means the
native ready machine did not finish within 600 frames of players 1..4 being ready; `tap_gate_fail` > 0 means an event of p >= 4 arrived while the gate was closed.

## S2-D: players 5..8 press A to choose a character (static; not yet run in an emulator)

Two new records (227 in all; 224 in the four-player staging, which strips only the three M5a records), a C fix inside S2 and one new C7-S1
export. The stubs are at the end of `s2_hooks.S`, the helpers at the end of `s2_pick.c`, `mk8_c7s1_lock` at the end of `c7s1.c`: every function of
`c7s1.o` keeps its offset, the C9, C10 and C12 stubs and helpers linked after it move by one exact delta (`0x15C`), the S2 helpers and the V2.0b/V2c
entries after them move with them (`tools/test_s2_pick.py` pins this against `77ad2bd`, the package this card started from). `mk8_s2` grows from 0x470 to
0x4F0 bytes (version 2): seven fields are appended, none moves.

Task 20 measured that P5 hovers (CX9) but A never selects. Statically, in the listing: two gates and a side effect.

| Site | Original word | Stub | What it does |
|---|---|---|---|
| 0x8C4660 | (from the dump) | `mk8_hook_s2d_gate` | the p = 4 pane gate of Hotkey::UpdateAll 0x8C454C (x0 = the pane `[hk + 0x18]`, w1 = 4, x19 = the Hotkey, the bit-0 test at 0x8C4664, tail branch to 0x8C4688 = Update(hk, 4) at 0x8C4678): serves the cell panes of the M4 scene, see G1 |
| 0x435A84 | (from the dump) | `mk8_hook_s2d_lock` | the row lock of Cell::Decide 0x435A34 (x0 = `[cell + 0x90]`, w1 = p = `[event + 0x2C]`, x19 = the event, x20 = the cell): locks the sidecar row for p = 4..7, see G5 |

Both are BL-for-BL and tail-branch to the native with x0, w1, LR and sp as the caller left them whenever they do not serve. After 0x8C4660 only
w0 (the `tbz`), x19 and the stack are live (the true path reloads w1 and x0 before the tail `b`); after 0x435A84 only x19, x20 and the stack.
The gate stub tests R (`[mk8_global_owner + 0x1FA4]`) in assembly first: R outside 5..8 is a three-instruction tail branch that touches nothing of S2.

- **G1, the cell mask.** Every cell pane is built with the player mask `0x8000000F` (0x8BDDE8), so the native gate `0x8BE5E4(pane, 4)` (`[pane + 0x78]`,
  bit 31 and bit p of `[pane + 0x58]`, then the tail call `0x8CAB48([pane + 0x20], p)`) is false for every cell: `Hotkey::Update(hk, 4)` never ran and
  the S2 reroutes were never reached (`hk_desc_calls[0]` 0 live); p = 5..7 are not dispatched by 0x8C454C at all. `mk8_s2d_gate(pane, hk)` serves when
  S2 is on, 5 <= R <= 8, `[pane]` is the cell pane vptr (main + 0x12688E8, `[GOT 0x1309530] + 0x128` of the ctor 0x43AAF8) and `[pane + 0x20]` is the M4
  scene: for p = 5..R-1 it calls `Hotkey::Update 0x8C4688(hk, p)` when `gate(p)`, then answers `gate(4)` (the native tail runs Update(hk, 4)).
  `gate(p)` = `u8 [pane + 0x78]` and bit 31 of `[pane + 0x58]` and bit `(p & 3)` of `[pane + 0x58]` (players 5..8 borrow the bit of players 1..4) and
  `0x8CAB48([pane + 0x20], p)` (the scene bits 4..R-1 of `[scene + 0x1A8]` are already set natively at 0x4B7FA8).
- **G2, the S2 top-page test.** `top_is_m4()` asked whether the M4 scene is the last page of the registry list, which is sorted by priority (M4 4, the Chara
  pages 7, the cursor page 12): never true in character select, so every S2 Hotkey, Button and IsSelected reroute was inert. `mk8_s2_desc` now asks the
  trigger's own scene (`[obj + 0x10]`, else `[[obj + 0x18] + 0x20]`; Hotkey and Button share that layout), `mk8_s2_isel` the pane's (`[pane + 0x20]`); both
  still need the M4 scene vptr, 5 <= R <= 8 and p < R. The old answer is counted as `top_is_m4_false`, telemetry only (it stays 0 when M4 is on top).
- **G5, the row lock.** With G1 and G2 fixed Cell::Decide calls `0x8C04B8(mgr, p)`, which clamps p >= 4 to row 0 (`; csel`) and would lock
  player 1's row. `mk8_s2d_lock(mgr, p, cell)` serves p = 4..7 when S2 is on, 5 <= R <= 8 and `[cell + 0x50]` is the M4 scene: `mk8_c7s1_lock(mgr, p)`
  works on the sidecar row k = p - 4 as the native does on row p (a row at state 4 or 5 with a valid sidecar cursor plays `0x442DF0(cursor, 1)` then
  `0x4431B4(cursor)`; the state becomes 6 when it was 5, else 7) and the native is skipped; an idle row, a manager without sidecar rows and a manager
  without cells are left alone. Player 1's row, and every native row, is never touched for p >= 4. Anything else calls the native (`lock_native`).
- **Order.** Hotkey::UpdateAll serves players 1..4 natively first; the gate then serves p = 5..R-1 and releases p = 4 last (the native tail is the
  call for p = 4). Two players pressing A on one cell in the same frame are arbitrated by the cell's cooldown (`[cell + 0x160]`, set by the first
  decide): players 1..4 win over 6..8, and 6..8 over 5. That tie is the only difference from a native order.

Telemetry, appended to `mk8_s2` (version 2): `gate_calls` (0x470), `gate_serve` (0x478), `gate_true[4]` (0x480), `hi_updates[4]` (0x4A0), `lock_calls[4]` (0x4C0),
`lock_native` (0x4E0), `top_is_m4_false` (0x4E8); index k is player 4 + k. `gate_true[k]` counts the served gate(4 + k) evaluations that were true;
`hi_updates[k]` the Hotkey::Update(hk, 4 + k) calls the gate caused (k >= 1 called by the helper, k = 0 released by its true answer, so it equals
`gate_true[0]`). `tools/s2_decode.py` reports them under `decide` (per player and overall) and still decodes a version 1 block.

Live expectations (`hold 5 A` on a hovered cell, dump `s2` and `cs1`): `hk_desc_calls[0]` climbing and `gate_true[0]`; `decide_seen[0]` 1 and `ev_hist[2][4]` 1;
`lock_calls[0]` 1 with `cs1.row_state[0]` 7; `st_hist[0]` walking 5, 6, 7 and `native_ready[0]` 1; `top_is_m4_false` > 0 while the top-page test stays false;
player 1 still free to move (its native row untouched). Failure readings: `gate_calls` 0 means the hook is not reached (R, the stub); `gate_serve` 0 with `gate_calls` > 0
means the pane is not the cell pane or its scene is not the M4 scene; `gate_true[0]` 0 means the mask, the flag or `0x8CAB48(scene, 4)` (bit 4 of `[scene + 0x1A8]`,
phase 4, the consumed bit) said no; `lock_native` > 0 with `lock_calls` 0 means the cell's scene or R failed the lock gate.
Not done (G9): P5 cannot cancel (0x8C0548 is clamped the same way), and P5's 3D preview and the kart-parts page are separate cards.

## C12 V2.1: the view directors Z of the race camera director M (static; not yet run in an emulator)

Two new records (229 in all; 226 in the four-player staging). Stubs in `c12_v21_hooks.S`, helpers, switches and the `mk8_v21` block in
`c12_v21.c` (built with `-mgeneral-regs-only`), constants in `c12_v21_layout.h`, all linked after V2c: no record, text entry or earlier text
word moves or changes except the data-page displacement of adr/adrp. The V2.1 code pushes the page-aligned rodata start over a page boundary, so
rodata, data and BSS move by one uniform 0x1000 (every state symbol keeps its place relative to the others; tools use the manifest offsets).
`tools/test_c12_v21.py` pins all of this against `31266da` and runs the real words of both sites patched and unpatched.

The race cameras are the view directors Z of a camera director M (count `[M+0x38]`, capacity `[M+0x3C]`, array `[M+0x40]`; Z: `+0x08` k,
`+0x20` its camera at `Z+0x30`, `+0xE8` mode, `+0xF0` target racer, `+0xF4` spectator). M is `[[X+0x1B0]+0x228]`, X = `[[R+0x20]+8]` with
bit 2 of `[X+0x180]` (`0x7F7AC0`), R = `[[main+0x12FC388]]`; vptrs main+0x11B8DB0 (M) and main+0x11B8D50 (Z) are checked.

| Site | Original word | Stub | What it does |
|---|---|---|---|
| 0xCEE50 | (from the dump) | BL `mk8_hook_v21_count` | the capacity of M's view-director array in the M init 0xCEDC4 (one Z per unit): `w1 = mk8_v21_zcount(M)`, 6 with `mk8_v21_on` and 5..6 kind-0 humans, else 4; x0, x2..x29, sp and NZCV kept (x30 is dead there) |
| 0x7F843C | (from the dump) | B `mk8_hook_v21_ctxflip` | the ctx record flipper's entry, whose clamp sends k >= 5 to record 0 (P1's view would become a spectator): k >= 5 (unsigned) returns at once, k < 5 replays the word and resumes at 0x7F8440; every register and NZCV kept on both paths, entries counted by k |

The frame helper `mk8_v21_frame` is the last link of the frame-hook chain: build.py renames c12_v2c.o's one reference to the V2.0 helper
(`__real_mk8_c12_frame`, the interlock's tail call) to `mk8_v21_frame`, which calls `__real_mk8_c12_frame` (= `mk8_c12_frame` under the existing
`--wrap`) and then works when `mk8_v21_on`, RLM self pointer, layout 2, exactly five kind-0 humans and M with six or more directors whose Z_4/Z_5
pass their checks: (a) once per M (the M init hook clears the key) `0x7E5320(M, 5)`, Z_5 the race cam; Z_4 (P5's chase cam, target racer 4) is
recorded, never changed; `0x7E528C` is never called; (b) `mk8_v21_src` 1/2: Z_4's/Z_5's camera data words +8..+0x58 into `RLM+0x8F8` over V2.0's
copy of P4, only on frames V2.0 made its pass and only if the two camera vptrs agree; (c) record 4's LOD scale `[rec+0x3A8]` from record 3 when the
race owner has five or more records; (d) bisect E1, `mk8_v21_novisible`: after V2.0's pass, `0x675834(D11, 0)` so only the active bit stays.
A frame the V2c interlock refuses reaches neither V2.0 nor V2.1.

Switches (module BSS, 0 at load, all whitelisted in `rsp_probe module_switch`): `mk8_v21_on` (write 1 before a race loads; the M init reads it
once), `mk8_v21_src` (0 = V2.0's P4 copy, 1 = Z_4, 2 = Z_5; the only switch that takes 2), `mk8_v21_novisible`. With all three at 0 every hook is
native. Telemetry: manifest section `v21`, block `mk8_v21` (0x300 bytes, version 1, magic "MK8V21ZC"), `python tools/rsp_probe.py dump_block
--name v21 --out v21.bin`, decoded by `tools/v21_decode.py` (per-frame Z_4/Z_5 k, mode, target, spectator, cut and the camera words at
`Z+0x68..0x8B` with a change count, so a probe sees whether they update every frame; chain and skip reasons; ctxflip entries by k).
