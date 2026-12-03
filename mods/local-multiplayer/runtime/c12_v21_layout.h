/* SPDX-License-Identifier: MIT */
/* C12 V2.1 (the view directors Z of the race camera director M) telemetry constants, shared by c12_v21.c, the assembly
 * stubs of c12_v21_hooks.S (the 0x7F843C stub counts its entries itself) and, through build.py's V21_SPECS, the manifest
 * section "v21". c12_v21.c static-asserts every offset against `mk8_v21_block` and publishes the compiled field offsets as
 * `mk8_v21_layout`; build.py compares those words with its own table, so a drift fails the build. Append-only: a later
 * step adds fields after the last one and raises the version, nothing moves. */
#ifndef MK8_V21_LAYOUT_H
#define MK8_V21_LAYOUT_H

#define MK8_V21_VERSION 1
#define MK8_V21_BLOCK_SIZE 0x300
#define MK8_V21_LAYOUT_WORDS 68  /* version, size, then one offset per V21_SPECS entry (66) */

/* The fields the 0x7F843C stub (assembly) writes. */
#define MK8_V21_CTXFLIP_CALLS_OFFSET 0x058    /* u64[8]: entries by k = w1 for k < 8 */
#define MK8_V21_CTXFLIP_OTHER_OFFSET 0x098    /* u64: entries with w1 >= 8 (unsigned) */
#define MK8_V21_CTXFLIP_SKIPPED_OFFSET 0x0A0  /* u64: entries with w1 >= 5 (unsigned) that returned without writing */
#define MK8_V21_CTXFLIP_LAST_LR_OFFSET 0x0A8  /* u64: x30 at the latest entry (the caller) */
#define MK8_V21_CTXFLIP_LAST_K_OFFSET 0x0B0   /* u32: w1 at the latest entry */

/* The mk8_c12 fields V2.1 reads (build.py asserts them against C12_SPECS). */
#define MK8_V21_C12_V2_COPIES_OFFSET 0x0C8    /* u64 v2_copies: one per full V2.0 pass */
#define MK8_V21_C12_SHOWN_D11_OFFSET 0x100    /* u64 shown_d11: the layer 11 V2.0 made visible */

/* zcount_skips[]: why the 0xCEE50 helper returned the native 4 (one reason per call, first match in this order). */
#define MK8_V21_ZS_SWITCH 0      /* mk8_v21_on == 0 */
#define MK8_V21_ZS_UNREADABLE 1  /* the kind-0 human count could not be read */
#define MK8_V21_ZS_RANGE 2       /* the human count is not 5..6 */
#define MK8_V21_ZS_SEQUENCE 3   /* the current sequence (0x7F7AC0) is readable and not a Race ([X + 0x184] != 4), e.g. the end-of-cup Award */
#define MK8_V21_ZS_COUNT 4

/* frame_skips[]: why a frame did no V2.1 work (one reason per frame, first match in this order). */
#define MK8_V21_FS_OFF 0         /* mk8_v21_on == 0 */
#define MK8_V21_FS_RLM 1         /* the RLM pointer is unusable or [RLM + 0x18] != RLM */
#define MK8_V21_FS_LAYOUT 2      /* [RLM + 0xBD8] != 2 */
#define MK8_V21_FS_ROOT 3        /* the kind-0 human count chain is unreadable */
#define MK8_V21_FS_HUMANS 4      /* the kind-0 human count is not 5 */
#define MK8_V21_FS_CHAIN 5       /* the camera director chain failed (chain_fail[] says where) */
#define MK8_V21_FS_SHAPE 6       /* M's view-director array is implausible: count > capacity, capacity > 16, data unusable */
#define MK8_V21_FS_COUNT 7       /* M has fewer than six view directors */
#define MK8_V21_FS_Z 8           /* Z_4 or Z_5 failed a check (z_fail_mask says which) */
#define MK8_V21_FS_RESERVED 9
#define MK8_V21_FS_COUNT_SLOTS 10

/* chain_fail[]: the link of R -> X -> Y -> M that failed (0x7F7AC0 computes X, 0x87CFAC..0x87D0D4 Y and M). R = [[main +
 * 0x12FC388]] is the root the human-count guard has already resolved (an unusable root is frame skip "root"). */
#define MK8_V21_CF_R20 0         /* [R + 0x20] unusable */
#define MK8_V21_CF_X 1           /* X = [[R + 0x20] + 8] unusable */
#define MK8_V21_CF_XFLAG 2       /* bit 2 of u8 [X + 0x180] clear: 0x7F7AC0 answers null */
#define MK8_V21_CF_Y 3           /* Y = [X + 0x1B0] unusable */
#define MK8_V21_CF_M 4           /* M = [Y + 0x228] unusable */
#define MK8_V21_CF_MVPTR 5       /* [M] != main + 0x11B8DB0 (the vtable whose slot 4 is the M init 0xCEDC4) */
#define MK8_V21_CF_RESERVED6 6
#define MK8_V21_CF_RESERVED7 7
#define MK8_V21_CF_COUNT 8

/* z_fail_mask bits */
#define MK8_V21_ZF_Z4_POINTER 0x01
#define MK8_V21_ZF_Z4_VPTR 0x02   /* [Z] != main + 0x11B8D50 (the vptr the Z ctor 0xCC644 stores) */
#define MK8_V21_ZF_Z4_INDEX 0x04  /* u32 [Z + 8] != 4 */
#define MK8_V21_ZF_Z5_POINTER 0x08
#define MK8_V21_ZF_Z5_VPTR 0x10
#define MK8_V21_ZF_Z5_INDEX 0x20

/* lod_skips[] */
#define MK8_V21_LS_G 0           /* P or G = [P + 0x1A0] unusable */
#define MK8_V21_LS_G_RLM 1       /* [G + 0x420] is not the RLM of this frame */
#define MK8_V21_LS_OWNER 2       /* the owner [G + 0x298] or its record array [owner + 0xF8] unusable */
#define MK8_V21_LS_RECORDS 3     /* the owner has fewer than five records (u32 [owner + 0xF0]) */
#define MK8_V21_LS_COUNT 4

#endif
