/* SPDX-License-Identifier: MIT */
/* C10 (un-suspend of the local controllers 4..7) telemetry constants, shared by c10_unsuspend.c and (through
 * build.py's C10_SPECS) the manifest.
 *
 * The C10 assembly stub (c10_hooks.S) does not touch the counters: every counter lives in the C helper of
 * c10_unsuspend.c, which static-asserts each offset against `mk8_c10_block` and publishes the compiled field
 * offsets as `mk8_c10_layout`. build.py compares those words with its own table and copies them into the
 * manifest under "c10", so a drift fails the build. */
#ifndef MK8_C10_LAYOUT_H
#define MK8_C10_LAYOUT_H

#define MK8_C10_VERSION 1
#define MK8_C10_BLOCK_SIZE 0x40
#define MK8_C10_LAYOUT_WORDS 7  /* version, size, then one offset per C10_SPECS entry (5) */

#endif
