/* SPDX-License-Identifier: MIT */
/* CS2-G (the L_Name guard of the character-select scene for players 5..8) telemetry constants, shared by cs2g_guard.c, the
 * stub of cs2g_hooks.S and, through build.py's CS2G_SPECS, the manifest section "cs2g". cs2g_guard.c static-asserts every
 * offset against `mk8_cs2g_block` and publishes the compiled field offsets as `mk8_cs2g_layout`; build.py compares those words
 * with its own table, so a drift fails the build. Append-only: a later step adds fields after the last one and raises the
 * version. */
#ifndef MK8_CS2G_LAYOUT_H
#define MK8_CS2G_LAYOUT_H

#define MK8_CS2G_VERSION 1
#define MK8_CS2G_BLOCK_SIZE 0x60
#define MK8_CS2G_LAYOUT_WORDS 14  /* version, size, then one offset per CS2G_SPECS entry (12) */

/* last_reason: why the latest guarded call of 0x4B4248 (player p >= 4) was skipped; 0 = it ran natively. */
#define MK8_CS2G_RAN 0
#define MK8_CS2G_SKIP_PAGE 1      /* the scene or its L_Name page [scene + 0x728] is unusable */
#define MK8_CS2G_SKIP_SHORT 2     /* [page + 0x1E8] <= p: the page has no L_Name child p (the four-child Multi layout) */
#define MK8_CS2G_SKIP_ENTRY 3     /* the array [page + 0x1F0] or its entry p is null or unusable */

#endif
