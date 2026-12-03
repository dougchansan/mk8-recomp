/* SPDX-License-Identifier: MIT */
/* P8 (the player table extended for players 5..8) telemetry constants, shared by p8_table.c, the stub of p8_hooks.S (it
 * counts the w1 histogram and the helpers' answers itself) and, through build.py's P8_SPECS, the manifest section "p8".
 * p8_table.c static-asserts every offset against `mk8_p8_block` and publishes the compiled field offsets as `mk8_p8_layout`;
 * build.py compares those words with its own table, so a drift fails the build. Append-only. Per-index arrays have four
 * slots, [index - 4] for index 4..7. */
#ifndef MK8_P8_LAYOUT_H
#define MK8_P8_LAYOUT_H

#define MK8_P8_VERSION 1
#define MK8_P8_BLOCK_SIZE 0x1C0
#define MK8_P8_LAYOUT_WORDS 21  /* version, size, then one offset per P8_SPECS entry (19) */

/* The fields the stub (assembly) writes. */
#define MK8_P8_HIST_OFFSET 0x010       /* u64[9]: entries of 0x13D234 by w1 (0..7; [8] any other value, unsigned) */
#define MK8_P8_EXT_CALLS_OFFSET 0x058  /* u64[4]: helper calls by index 4..7 (index 4: mk8_extend_player_table) */
#define MK8_P8_EXT_OK_OFFSET 0x078     /* u64[4]: the helper answered 1 (built now or already built) */
#define MK8_P8_EXT_FAIL_OFFSET 0x098   /* u64[4]: the helper answered 0 */

/* gate_skips[]: why mk8_p8_extend left an index 5..7 alone before touching the table. */
#define MK8_P8_GATE_NO_OWNER 0   /* no captured owner: R unknown */
#define MK8_P8_GATE_INDEX 1      /* index >= R */
#define MK8_P8_GATE_R_HIGH 2     /* R > 8 */
#define MK8_P8_GATE_RESERVED 3
#define MK8_P8_GATE_COUNT 4

/* fail_reason[]: the latest failure of an index (the codes of mk8_extend_player_table's module_state[22]). */
#define MK8_P8_FAIL_COUNT 1      /* the table count is not the index (entries are built in order) or no entry array */
#define MK8_P8_FAIL_MANAGER 3    /* 0x8BD358 returned no manager */
#define MK8_P8_FAIL_NO_ARENA 6   /* no injected allocator and no heap at table + 0xD0 */
#define MK8_P8_FAIL_SPAN 7       /* the heap at table + 0xD0 does not have the KartWork span */
#define MK8_P8_FAIL_NO_VIEW 8    /* the entry has no view descriptor: the table was put back */
#define MK8_P8_FAIL_ALLOC 9      /* the 0x60-byte view object could not be allocated */
#define MK8_P8_FAIL_TABLE 10     /* null table */

#endif
