/* SPDX-License-Identifier: MIT */
/* C7-S1 cursor telemetry constants, shared by c7s1.c and (through build.py's CS1_SPECS) the manifest.
 *
 * The C7-S1 assembly stubs (c7s1_hooks.S) do not touch the counters: every counter lives in the C
 * helpers of c7s1.c, which static-asserts each offset against `mk8_cs1_block` and publishes the
 * compiled field offsets as `mk8_cs1_layout`. build.py compares those words with its own table
 * (CS1_SPECS) and copies them into the manifest under "cs1", so a drift fails the build. */
#ifndef MK8_C7S1_LAYOUT_H
#define MK8_C7S1_LAYOUT_H

#define MK8_CS1_VERSION 5
#define MK8_CS1_BLOCK_SIZE 0x4A8
#define MK8_CS1_LAYOUT_WORDS 87  /* version, size, then one offset per CS1_SPECS entry (85) */

#endif
