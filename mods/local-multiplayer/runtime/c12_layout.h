/* SPDX-License-Identifier: MIT */
/* C12 (fifth 3D view: V1 3x2 layout, V2.0 layer 11 shows P4's camera) telemetry constants, shared by c12_view5.c and
 * (through build.py's C12_SPECS) the manifest.
 *
 * The C12 assembly stubs (c12_hooks.S) do not touch the counters: every counter lives in the C helpers of
 * c12_view5.c, which static-asserts each offset against `mk8_c12_block` and publishes the compiled field offsets as
 * `mk8_c12_layout`. build.py compares those words with its own table and copies them into the manifest under
 * "c12", so a drift fails the build. */
#ifndef MK8_C12_LAYOUT_H
#define MK8_C12_LAYOUT_H

#define MK8_C12_VERSION 3
#define MK8_C12_BLOCK_SIZE 0x250
#define MK8_C12_LAYOUT_WORDS 56  /* version, size, then one offset per C12_SPECS entry (54) */

/* V2.0b owner-bind telemetry appended after every V1/V2.0 field. */
#define MK8_C12_OWNER_BIND_CALLS_OFFSET 0x190
#define MK8_C12_OWNER_BIND_SKIPS_OFFSET 0x198
#define MK8_C12_OWNER_BIND_SKIP_COUNT 8
#define MK8_C12_D11_OWNER_OFFSET 0x1D8
#define MK8_C12_D11_SLOT_OFFSET 0x1E0
#define MK8_C12_OWNER_EXPECTED_OFFSET 0x1E8

/* owner_bind_skips[]: the four shared guard failures, then owner, layer, type and dedupe. */
#define MK8_C12_OBS_RLM 0
#define MK8_C12_OBS_LAYOUT 1
#define MK8_C12_OBS_ROOT 2
#define MK8_C12_OBS_HUMANS 3
#define MK8_C12_OBS_OWNER 4
#define MK8_C12_OBS_LAYER 5
#define MK8_C12_OBS_TYPE 6
#define MK8_C12_OBS_ALREADY_OWNED 7

/* V2c telemetry appended after the V2.0b fields (the block grows from 0x1F0 to 0x250; nothing earlier moves). The owner
 * count helper (hook 0x3C49C4), the owner-record reads taken after the V2.0b bind and the V2.0 interlock write these. */
#define MK8_C12_COUNT_CALLS_OFFSET 0x1F0
#define MK8_C12_COUNT_APPLIED_OFFSET 0x1F8
#define MK8_C12_COUNT_SKIPS_OFFSET 0x200
#define MK8_C12_COUNT_SKIP_COUNT 4
#define MK8_C12_COUNT_LAST_OFFSET 0x220
#define MK8_C12_COUNT_HUMANS_OFFSET 0x224
#define MK8_C12_COUNT_MODE_OFFSET 0x228
#define MK8_C12_OWNER_COUNT_F0_OFFSET 0x22C
#define MK8_C12_OWNER_RECORDS_F8_OFFSET 0x230
#define MK8_C12_REC_LINK_390_OFFSET 0x238
#define MK8_C12_V2_SKIP_SLOT_OFFSET 0x240
#define MK8_C12_V2_LAST_SLOT_OFFSET 0x248

/* count_skips[]: why the helper returned the native 4 (one reason per call, first match in this order). */
#define MK8_C12_CNS_SWITCH 0      /* mk8_c12_count_off != 0 */
#define MK8_C12_CNS_UNREADABLE 1  /* the kind-0 human count could not be read (a link of the chain is null or unusable) */
#define MK8_C12_CNS_RANGE 2       /* the human count was read but is not 5..6 (four humans, or seven and eight until M6) */
#define MK8_C12_CNS_RESERVED 3    /* unused */

/* Offsets of the older fields that the V2c objects touch (asserted against the struct in c12_view5.c). */
#define MK8_C12_CALLS_OFFSET 0x010        /* calls[3]: hooks A, B, C */
#define MK8_C12_GUARD_PASS_OFFSET 0x028   /* guard_pass[3] */
#define MK8_C12_D11_LATEST_OFFSET 0x0F8   /* d11: LT.array[11] at the latest check */

#endif
