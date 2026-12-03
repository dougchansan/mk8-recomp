/* SPDX-License-Identifier: MIT */
/* CS2 (5..8 player character select laid out as the Switch 2 build does it) telemetry constants, shared by cs2_chara.c, the
 * stubs of cs2_hooks.S and, through build.py's CS2_SPECS, the manifest section "cs2". cs2_chara.c static-asserts every offset
 * against `mk8_cs2_block` and publishes the compiled field offsets as `mk8_cs2_layout`; build.py compares those words with its
 * own table, so a drift fails the build. Append-only: a later step adds fields after the last one and raises the version. */
#ifndef MK8_CS2_LAYOUT_H
#define MK8_CS2_LAYOUT_H

#define MK8_CS2_VERSION 1
#define MK8_CS2_BLOCK_SIZE 0xE0
#define MK8_CS2_LAYOUT_WORDS 31  /* version, size, then one offset per CS2_SPECS entry (29) */

/* The BtnCursor colour frame of cursor slot s (0..7): P1..P4 use 1..4 and P5..P8 7..10, the frames the Switch 2 cursor
 * builder 0x53EF80 passes (0x4D7AB0(cursor, 7..10) for cm_L_BtnCursor_04..07). The C7-S1 sidecar (c7s1.c make_cursors, slots
 * 4..7) and the cs2 block's cursor_frame[] both use this one definition. */
#define MK8_CS2_CURSOR_FRAME(s) ((s) < 4u ? (s) + 1u : (s) + 3u)

/* pick_layout[] / pick_last_layout: what the layout-name picker 0x4BE6E8 answered. */
#define MK8_CS2_PICK_NATIVE 0    /* the native table (Single/WiFi/Multi) or null */
#define MK8_CS2_PICK_6PL 1       /* mn_Page_Lyt_CharaParts_6pl (Multi scene, R 5..6) */
#define MK8_CS2_PICK_8PL 2       /* mn_Page_Lyt_CharaParts_8pl (Multi scene, R 7..8) */
#define MK8_CS2_PICK_COUNT 3

#endif
