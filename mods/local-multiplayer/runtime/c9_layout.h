/* SPDX-License-Identifier: MIT */
/* C9 (local-controller input attach, pool-reset rebind) telemetry constants, shared by c9_attach.c and
 * (through build.py's C9_SPECS) the manifest.
 *
 * The C9 assembly stubs (c9_hooks.S) do not touch the counters: every counter lives in the C helpers of
 * c9_attach.c, which static-asserts each offset against `mk8_c9_block` and publishes the compiled field
 * offsets as `mk8_c9_layout`. build.py compares those words with its own table and copies them into the
 * manifest under "c9", so a drift fails the build. */
#ifndef MK8_C9_LAYOUT_H
#define MK8_C9_LAYOUT_H

#define MK8_C9_VERSION 1
#define MK8_C9_BLOCK_SIZE 0x270
#define MK8_C9_LAYOUT_WORDS 30  /* version, size, then one offset per C9_SPECS entry (28) */
/* Offset of `scene_changes` (u32, bumped by the validity hook when the scene pointer changes) in mk8_vld;
 * build.py checks it against the compiled mk8_vld layout. It keys "once per local per scene". */
#define MK8_C9_VLD_SCENE_CHANGES 0xdc

#endif
