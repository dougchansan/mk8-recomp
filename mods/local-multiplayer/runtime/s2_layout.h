/* SPDX-License-Identifier: MIT */
/* S2 (P5 picks and confirms its own character with its own cursor) constants, shared by s2_pick.c and (through
 * build.py's S2_SPECS) the manifest.
 *
 * The S2 assembly stubs (s2_hooks.S) do not touch the counters: every counter lives in the C helpers of s2_pick.c, which
 * static-asserts each offset against `mk8_s2_block` and publishes the compiled field offsets as `mk8_s2_layout`. build.py
 * compares those words with its own table and copies them into the manifest under "s2", so a drift fails the build. */
#ifndef MK8_S2_LAYOUT_H
#define MK8_S2_LAYOUT_H

#define MK8_S2_VERSION 2        /* 2: S2-D appended gate_calls .. top_is_m4_false (0x470..0x4F0); nothing moved */
#define MK8_S2_BLOCK_SIZE 0x4F0
#define MK8_S2_LAYOUT_WORDS 53  /* version, size, then one offset per S2_SPECS entry (51) */

/* Offsets inside the C7-S1 block mk8_cs1 that S2 reads (build.py asserts them against CS1_SPECS). */
#define MK8_S2_CS1_POLL_LAST_MGR 0x028
#define MK8_S2_CS1_ACTIVATED 0x150
#define MK8_S2_CS1_BITS_LAST 0x1B0
#define MK8_S2_CS1_ROW_STATE 0x1D0
#define MK8_S2_CS1_ROW_SEL 0x1E0
#define MK8_S2_CS1_CURSOR_PTR 0x238

#endif
