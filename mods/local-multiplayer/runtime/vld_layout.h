/* SPDX-License-Identifier: MIT */
/* M5a-v2 validity telemetry layout, shared by guest.c and hooks.S.
 *
 * Only preprocessor constants live here so that the assembly stubs can reach the
 * counters without importing C structure offsets by hand. guest.c static-asserts
 * MK8_VLD_TICKS against `mk8_vld_block`, and build.py copies the compiled layout
 * words (mk8_vld_layout) into the manifest under "vld", so a drift fails the
 * build.
 *
 * mk8_vld is module-owned BSS. It is written by the observe hook at main+0x4BA894
 * (the BL to the validity function 0x8CE75C in the scene's per-player loop), the
 * F0 direct assign inside that hook, the F2 applet-result mirror at main+0x872348
 * and the vt[0x30] entry counter at main+0xCB418. */
#ifndef MK8_VLD_LAYOUT_H
#define MK8_VLD_LAYOUT_H

#define MK8_VLD_VERSION 1
/* Descriptor slots j = 0..7 (descriptor id j for j <= 3, j + 1 above). */
#define MK8_VLD_SLOTS 8
/* Round history ring and pad-manager snapshot capacities. */
#define MK8_VLD_ROUNDS 16
#define MK8_VLD_PADS 12
/* Offset of ticks[8] (u32 each, indexed by [ctrl+0x768]) in mk8_vld. It sits right
 * after the 16-byte magic/version/capacity prefix so that the vt[0x30] stub reaches
 * it with a single scaled immediate. */
#define MK8_VLD_TICKS 0x10

/* F0 skip reasons: indices into mk8_vld.f0_skips. Counted only for a descriptor
 * j >= 4 with R >= 5 (the only case F0 may act on). */
#define MK8_VLD_SKIP_POOL 0     /* no pool, no locals array, or j >= local count */
#define MK8_VLD_SKIP_LOCAL 1    /* locals[j] is NULL */
#define MK8_VLD_SKIP_LINK 2     /* the record's controller is not locals[j] */
#define MK8_VLD_SKIP_INDEX 3    /* [local+0x768] != j */
#define MK8_VLD_SKIP_BUSY 4     /* [+0x78C] != 0, or a request/pad already pending */
#define MK8_VLD_SKIP_PADMGR 5   /* no pad manager or fewer than j+1 handlers */
#define MK8_VLD_SKIP_PAD 6      /* GetPad(0x11, j) found no handler */
#define MK8_VLD_SKIP_TYPE 7     /* the handler's connected type is 0 */
#define MK8_VLD_SKIP_POS 8      /* pad position outside the 7-entry pool tables */
#define MK8_VLD_SKIP_DONE 9     /* already assigned this scene and still claimed */
#define MK8_VLD_SKIP_COUNT 10

/* mk8_vld_rec.flags bits. */
#define MK8_VLD_FLAG_HAS_REC 0x001       /* the mapped manager record exists */
#define MK8_VLD_FLAG_CTRL_LOCAL 0x002    /* [rec+0x200] is one of the pool's locals */
#define MK8_VLD_FLAG_CTRL_EXPECTED 0x004 /* ... and it is locals[j] */
#define MK8_VLD_FLAG_PAD_OOB 0x008       /* pad position outside 0..6 (pool tables) */
#define MK8_VLD_FLAG_POOL_TABLES 0x010   /* pool98/A0/A8 were read at the position */
#define MK8_VLD_FLAG_VT_CALLED 0x020     /* vt[0x80] and vt[0xA0] were called */
#define MK8_VLD_FLAG_VT_MISMATCH 0x040   /* vtable slots are not the expected getters */
#define MK8_VLD_FLAG_VT80_EXPECT 0x080   /* decode: [+0x78C] is neither 0 nor 1 */
#define MK8_VLD_FLAG_VTA0_EXPECT 0x100   /* decode: [+0x73C] == 2 and pad id == 8 */
#define MK8_VLD_FLAG_F0 0x200            /* F0 called the native assign on this call */
#define MK8_VLD_FLAG_PAD_FOUND 0x400     /* the pad is in its manager's handler array */

#endif
