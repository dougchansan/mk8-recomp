/* SPDX-License-Identifier: MIT */
/* M5b race package telemetry layout, shared by guest.c and hooks.S.
 *
 * Only preprocessor constants live here so that the assembly stub can update the
 * counters without importing C structure offsets by hand. guest.c static-asserts
 * every offset against `mk8_m5b_block`, and build.py copies the compiled layout
 * words into the manifest under "m5b", so a drift fails the build.
 *
 * The module's BSS is exactly at build.py's 0x2000 limit with this 40-byte block
 * (any more would move the module extent to the next page), so it holds only the
 * counters the first M5b run needs. */
#ifndef MK8_M5B_LAYOUT_H
#define MK8_M5B_LAYOUT_H

#define MK8_M5B_VERSION 1

/* Race screen context record loop at main+0x7F7ED0. */
#define MK8_M5B_CTX_KEPT 0x00      /* records 0..3 replayed (positive control) */
#define MK8_M5B_VIEWLESS 0x08      /* record 4 skipped: the fifth human has no view */
#define MK8_M5B_D5_CLAMPS 0x10     /* records 5.. skipped: they would wrap onto record 0 */
/* Descriptor getter mk8_extended_get_handle (C side only). */
#define MK8_M5B_GETTER_CALLS 0x18  /* four u32: calls for player index 4..7 */
#define MK8_M5B_BLOCK_SIZE 0x28

#endif
