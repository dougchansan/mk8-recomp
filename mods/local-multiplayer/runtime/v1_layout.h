/* SPDX-License-Identifier: MIT */
/* V1 (draw-log telemetry for the fifth and later 3D race views) layout, shared by v1_log.c and
 * v1_hooks.S. RECORD ONLY.
 *
 * The block `mk8_draw` is module-owned BSS. Its magic, version and ring geometry are written by the
 * first event of either hook (the module has no startup writes), the magic last, so an all-zero block
 * means neither the kind-0 layer draw nor the update-frame hook has run. v1_log.c static-asserts every
 * offset named here against the C structs, and build.py copies the compiled layout words
 * (mk8_draw_layout) into the manifest under "draw" after comparing them with its own tables, so a drift
 * fails the build.
 *
 * Ring: MK8_DRAW_RING_CAP records of MK8_DRAW_REC_SIZE bytes. A hook takes ticket t = next_seq++ (an
 * exclusive load/store loop) and writes slot t & (cap - 1). The record is zeroed first and its seq
 * (t + 1) is stored LAST, so a slot with seq 0 is empty or being written. The oldest record is
 * overwritten once t >= cap, and `dropped` then counts the overwritten records (t - cap + 1). */
#ifndef MK8_V1_LAYOUT_H
#define MK8_V1_LAYOUT_H

#define MK8_DRAW_VERSION 1
#define MK8_DRAW_LAYOUT_WORDS 43   /* version, size, one offset per field of build.py DRAW_SPECS and DRAW_REC_SPECS, ring_cap, rec_size, types */
#define MK8_DRAW_BLOCK_SIZE 0x3200
#define MK8_DRAW_RING_CAP 64       /* a power of two: the slot is ticket & (cap - 1) */
#define MK8_DRAW_REC_SIZE 0xC0     /* the slot offset is slot * 3 << 6 */
#define MK8_DRAW_TYPES 32          /* per-type-id call counters: ids 0..31 exact, larger ids counted apart */

/* Block header. */
#define MK8_DRAW_MAGIC 0x000             /* u64 "MK8DRAW1" */
#define MK8_DRAW_VERSION_OFF 0x008       /* u32 */
#define MK8_DRAW_RING_CAP_OFF 0x00C      /* u32 */
#define MK8_DRAW_REC_SIZE_OFF 0x010      /* u32 */
#define MK8_DRAW_FRAME 0x014             /* u32: update frames, +1 per entry of 0x3CBFA8 */
#define MK8_DRAW_NEXT_SEQ 0x018          /* u64: tickets handed out = records started */
#define MK8_DRAW_DROPPED 0x020           /* u64: records overwritten before a read (ticket - cap + 1) */
#define MK8_DRAW_CALLS 0x028             /* u64: entries of the kind-0 layer draw hook */
#define MK8_DRAW_NULL_D 0x030            /* u64: calls skipped, D was NULL */
#define MK8_DRAW_BAD_D 0x038             /* u64: calls skipped, D misaligned or >= 2^40 */
#define MK8_DRAW_BAD_EXEC 0x040          /* u64: records logged without the executor fields (E NULL or bad) */
#define MK8_DRAW_BAD_REGION 0x048        /* u64: region pointer non-NULL but misaligned or >= 2^40 (not read) */
#define MK8_DRAW_BAD_TARGET 0x050        /* u64: target pointer non-NULL but misaligned or >= 2^40 (not read) */
#define MK8_DRAW_TYPE_OVERFLOW 0x058     /* u64: calls with a type id >= MK8_DRAW_TYPES (not in the array) */
#define MK8_DRAW_TYPE_OVERFLOW_MAX 0x060 /* u32: the largest such type id */
#define MK8_DRAW_TYPE_CALLS 0x100        /* u64 [32]: calls per type id for the whole run */
#define MK8_DRAW_RING 0x200              /* record [64] */

/* Record fields (offsets inside one record). */
#define MK8_DRAWREC_SEQ 0x00         /* u64: ticket + 1, stored last */
#define MK8_DRAWREC_TICK 0x08        /* u64: cntpct_el0 */
#define MK8_DRAWREC_LR 0x10          /* u64: x30 at entry */
#define MK8_DRAWREC_EXEC 0x18        /* u64: E = x0 */
#define MK8_DRAWREC_CTX 0x20         /* u64: C = x1 */
#define MK8_DRAWREC_LAYER 0x28       /* u64: D = x2 */
#define MK8_DRAWREC_KEY 0x30         /* u32: w3 */
#define MK8_DRAWREC_TYPE 0x34        /* u32: [D+0x84] */
#define MK8_DRAWREC_RECT 0x38        /* u32 [4]: [D+0x30..0x3C] */
#define MK8_DRAWREC_BOUNDS 0x48      /* u32 [5]: [D+0x50..0x60] */
#define MK8_DRAWREC_VALID 0x5C       /* u32: MK8_DRAW_VALID_* bits */
#define MK8_DRAWREC_CAMERA 0x60      /* u64: [D+0x68] */
#define MK8_DRAWREC_REGION 0x68      /* u64: [D+0x70] */
#define MK8_DRAWREC_ASPECT 0x70      /* u32: [region+0xB0] */
#define MK8_DRAWREC_DIRTY 0x74       /* u8: [region+8] */
#define MK8_DRAWREC_D78 0x76         /* u16: [D+0x78] */
#define MK8_DRAWREC_EXEC_FLAGS 0x78  /* u32: [E+0xCB0] */
#define MK8_DRAWREC_EXEC_BYTE8 0x7C  /* u8: [E+8] */
#define MK8_DRAWREC_TARGET 0x80      /* u64: B = [E+0x10] */
#define MK8_DRAWREC_TGT 0x88         /* u32 [6]: [B+8..B+0x1C] */
#define MK8_DRAWREC_FRAME 0xA0       /* u32: MK8_DRAW_FRAME at log time */

#define MK8_DRAW_VALID_REGION 1      /* aspect and dirty were read through a usable region pointer */
#define MK8_DRAW_VALID_TARGET 2      /* tgt was read through a usable target pointer */
#define MK8_DRAW_VALID_EXEC 4        /* exec_flags, exec_byte8 and target were read through a usable E */

/* Where the hook reads (guest object offsets; listing-checked in tools/test_v1_drawlog.py). */
#define MK8_SRC_RECT 0x30            /* D: four float words */
#define MK8_SRC_BOUNDS 0x50          /* D: five words */
#define MK8_SRC_CAMERA 0x68          /* D: camera pointer, then the region pointer at 0x70 */
#define MK8_SRC_D78 0x78             /* D: u16 */
#define MK8_SRC_TYPE 0x84            /* D: type id */
#define MK8_SRC_REGION_DIRTY 0x08    /* region: u8 */
#define MK8_SRC_REGION_ASPECT 0xB0   /* region: float word */
#define MK8_SRC_EXEC_BYTE8 0x08      /* E: u8 */
#define MK8_SRC_EXEC_TARGET 0x10     /* E: B, the target descriptor pointer */
#define MK8_SRC_EXEC_FLAGS 0xCB0     /* E: u32 */
#define MK8_SRC_TARGET_FLOATS 0x08   /* B: six float words, 0x08..0x1C */

#endif
