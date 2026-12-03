/* SPDX-License-Identifier: MIT */
/* CNE (the menu's player table built with eight entries at boot, as the Switch 2 build builds it) telemetry constants,
 * shared by cne_boot.c and, through build.py's CNE_SPECS, the manifest section "cne". cne_boot.c static-asserts every offset
 * against `mk8_cne_block` and publishes the compiled field offsets as `mk8_cne_layout`; build.py compares those words with
 * its own table, so a drift fails the build. Append-only. Arrays of eight are by entry index; arrays of four are [i - 4]. */
#ifndef MK8_CNE_LAYOUT_H
#define MK8_CNE_LAYOUT_H

#define MK8_CNE_VERSION 5        /* 2: seat, stop (0x158); 3: boot heap (0x188); 4: view list (0x1B8); 5: director trees (0x1C8) */
#define MK8_CNE_BLOCK_SIZE 0x1E0
#define MK8_CNE_LAYOUT_WORDS 53  /* version, size, then one offset per CNE_SPECS entry (51) */

#define MK8_CNE_COUNT 8u         /* the menu table's count when built eagerly (Switch 2's KartWork arena holds eight) */
#define MK8_CNE_NATIVE_COUNT 4u  /* the v4.0.0 menu count ([setup + 0x180]) that is raised */

#endif
