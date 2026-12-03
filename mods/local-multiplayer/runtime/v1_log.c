/* SPDX-License-Identifier: MIT */
/* V1 (draw-log telemetry): the mk8_draw block and its compiled layout words. Data only: v1_hooks.S
 * fills the block inline and no C runs inside the hooks, so nothing here can touch a caller register.
 * Separate object, linked last, so that no existing symbol moves. */
#include <stddef.h>
#include <stdint.h>
#include "v1_layout.h"

#define EXPORT __attribute__((visibility("default"), used))

typedef struct {
    uint64_t seq;            /* 0x00 ticket + 1, stored last; 0 = empty or being written */
    uint64_t tick;           /* 0x08 cntpct_el0 */
    uint64_t lr;             /* 0x10 x30 at entry (0x691624 for the single stock caller) */
    uint64_t exec;           /* 0x18 E, executor / pass context (x0) */
    uint64_t ctx;            /* 0x20 C, command context (x1) */
    uint64_t layer;          /* 0x28 D, layer draw object (x2) */
    uint32_t key;            /* 0x30 w3 = type id * 0x102 + 0xFFFF */
    uint32_t type_id;        /* 0x34 [D+0x84] */
    uint32_t rect[4];        /* 0x38 [D+0x30..0x3C], raw float bits */
    uint32_t bounds[5];      /* 0x48 [D+0x50..0x60] */
    uint32_t valid;          /* 0x5C MK8_DRAW_VALID_* */
    uint64_t camera;         /* 0x60 [D+0x68] */
    uint64_t region;         /* 0x68 [D+0x70] */
    uint32_t aspect;         /* 0x70 [region+0xB0], raw float bits */
    uint8_t dirty;           /* 0x74 [region+8] */
    uint8_t reserved0;       /* 0x75 */
    uint16_t d78;            /* 0x76 [D+0x78] */
    uint32_t exec_flags;     /* 0x78 [E+0xCB0] */
    uint8_t exec_byte8;      /* 0x7C [E+8] */
    uint8_t reserved1[3];    /* 0x7D */
    uint64_t target;         /* 0x80 B = [E+0x10] */
    uint32_t tgt[6];         /* 0x88 [B+8..B+0x1C], raw float bits */
    uint32_t frame;          /* 0xA0 update frames at log time */
    uint32_t reserved2[7];   /* 0xA4 */
} mk8_draw_rec;

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t ring_cap;            /* 0x00C */
    uint32_t rec_size;            /* 0x010 */
    uint32_t frame;               /* 0x014 */
    uint64_t next_seq;            /* 0x018 */
    uint64_t dropped;             /* 0x020 */
    uint64_t calls;               /* 0x028 */
    uint64_t null_d;              /* 0x030 */
    uint64_t bad_d;               /* 0x038 */
    uint64_t bad_exec;            /* 0x040 */
    uint64_t bad_region;          /* 0x048 */
    uint64_t bad_target;          /* 0x050 */
    uint64_t type_overflow;       /* 0x058 */
    uint32_t type_overflow_max;   /* 0x060 */
    uint32_t reserved0;           /* 0x064 */
    uint64_t reserved1[19];       /* 0x068 */
    uint64_t type_calls[MK8_DRAW_TYPES];   /* 0x100 */
    mk8_draw_rec ring[MK8_DRAW_RING_CAP];  /* 0x200 */
} mk8_draw_block;

#define CHK(type, field, macro) _Static_assert(offsetof(type, field) == (macro), #field)
_Static_assert(sizeof(mk8_draw_rec) == MK8_DRAW_REC_SIZE, "draw record size");
_Static_assert(MK8_DRAW_REC_SIZE == 3 * 64, "the hook computes slot * 3 << 6");
_Static_assert((MK8_DRAW_RING_CAP & (MK8_DRAW_RING_CAP - 1)) == 0, "the hook masks the ticket");
_Static_assert(sizeof(mk8_draw_block) == MK8_DRAW_BLOCK_SIZE, "draw block size");
CHK(mk8_draw_block, magic, MK8_DRAW_MAGIC);
CHK(mk8_draw_block, version, MK8_DRAW_VERSION_OFF);
CHK(mk8_draw_block, ring_cap, MK8_DRAW_RING_CAP_OFF);
CHK(mk8_draw_block, rec_size, MK8_DRAW_REC_SIZE_OFF);
CHK(mk8_draw_block, frame, MK8_DRAW_FRAME);
CHK(mk8_draw_block, next_seq, MK8_DRAW_NEXT_SEQ);
CHK(mk8_draw_block, dropped, MK8_DRAW_DROPPED);
CHK(mk8_draw_block, calls, MK8_DRAW_CALLS);
CHK(mk8_draw_block, null_d, MK8_DRAW_NULL_D);
CHK(mk8_draw_block, bad_d, MK8_DRAW_BAD_D);
CHK(mk8_draw_block, bad_exec, MK8_DRAW_BAD_EXEC);
CHK(mk8_draw_block, bad_region, MK8_DRAW_BAD_REGION);
CHK(mk8_draw_block, bad_target, MK8_DRAW_BAD_TARGET);
CHK(mk8_draw_block, type_overflow, MK8_DRAW_TYPE_OVERFLOW);
CHK(mk8_draw_block, type_overflow_max, MK8_DRAW_TYPE_OVERFLOW_MAX);
CHK(mk8_draw_block, type_calls, MK8_DRAW_TYPE_CALLS);
CHK(mk8_draw_block, ring, MK8_DRAW_RING);
CHK(mk8_draw_rec, seq, MK8_DRAWREC_SEQ);
CHK(mk8_draw_rec, tick, MK8_DRAWREC_TICK);
CHK(mk8_draw_rec, lr, MK8_DRAWREC_LR);
CHK(mk8_draw_rec, exec, MK8_DRAWREC_EXEC);
CHK(mk8_draw_rec, ctx, MK8_DRAWREC_CTX);
CHK(mk8_draw_rec, layer, MK8_DRAWREC_LAYER);
CHK(mk8_draw_rec, key, MK8_DRAWREC_KEY);
CHK(mk8_draw_rec, type_id, MK8_DRAWREC_TYPE);
CHK(mk8_draw_rec, rect, MK8_DRAWREC_RECT);
CHK(mk8_draw_rec, bounds, MK8_DRAWREC_BOUNDS);
CHK(mk8_draw_rec, valid, MK8_DRAWREC_VALID);
CHK(mk8_draw_rec, camera, MK8_DRAWREC_CAMERA);
CHK(mk8_draw_rec, region, MK8_DRAWREC_REGION);
CHK(mk8_draw_rec, aspect, MK8_DRAWREC_ASPECT);
CHK(mk8_draw_rec, dirty, MK8_DRAWREC_DIRTY);
CHK(mk8_draw_rec, d78, MK8_DRAWREC_D78);
CHK(mk8_draw_rec, exec_flags, MK8_DRAWREC_EXEC_FLAGS);
CHK(mk8_draw_rec, exec_byte8, MK8_DRAWREC_EXEC_BYTE8);
CHK(mk8_draw_rec, target, MK8_DRAWREC_TARGET);
CHK(mk8_draw_rec, tgt, MK8_DRAWREC_TGT);
CHK(mk8_draw_rec, frame, MK8_DRAWREC_FRAME);

EXPORT mk8_draw_block mk8_draw;

/* The compiled schema: version, block size, the header field offsets in build.py's DRAW_SPECS order,
 * the record field offsets in DRAW_REC_SPECS order, then ring capacity, record size and type slots. */
#define HF(f) (uint32_t)offsetof(mk8_draw_block, f)
#define RF(f) (uint32_t)offsetof(mk8_draw_rec, f)
EXPORT const uint32_t mk8_draw_layout[MK8_DRAW_LAYOUT_WORDS] = {
    MK8_DRAW_VERSION, (uint32_t)sizeof(mk8_draw_block),
    HF(magic), HF(version), HF(ring_cap), HF(rec_size), HF(frame), HF(next_seq), HF(dropped),
    HF(calls), HF(null_d), HF(bad_d), HF(bad_exec), HF(bad_region), HF(bad_target),
    HF(type_overflow), HF(type_overflow_max), HF(type_calls), HF(ring),
    RF(seq), RF(tick), RF(lr), RF(exec), RF(ctx), RF(layer), RF(key), RF(type_id), RF(rect),
    RF(bounds), RF(valid), RF(camera), RF(region), RF(aspect), RF(dirty), RF(d78), RF(exec_flags),
    RF(exec_byte8), RF(target), RF(tgt), RF(frame),
    MK8_DRAW_RING_CAP, MK8_DRAW_REC_SIZE, MK8_DRAW_TYPES,
};
