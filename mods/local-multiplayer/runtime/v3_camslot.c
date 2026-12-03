/* SPDX-License-Identifier: MIT */
/* V3-camslot: the render engine's per-view camera slots take eight views, as Switch 2's do. Linked after every other
 * object so that no earlier text entry moves.
 *
 * Why (static, m5-v88 trace). The render engine G keeps one 0x40-byte camera slot per view of the race render owner
 * [G + 0x298] at G + 0x570 + 0x40 k: a 3x4 matrix (+0x00..+0x2F) and two projection floats (+0x30, +0x34; +0x38 zero).
 *  - The per-frame writer 0x3C7230 fills slot k from record k's layer camera and projection, with k clamped by
 *    `; ` (0x3C72D4, 0x3C735C), so records 4..7 all write slot 0 and P1's slot ends
 *    each frame holding the last of them (P8's camera).
 *  - The reader 0x3C5D38 (once, after the owner is created, from 0x3C4178) gives record k's uniform holder a pointer
 *    to slot k through 0x6BB7FC(owner, k, j, slot, 0x40), with the same clamp (0x3C5E64), so views 4..7 upload slot 0.
 * So P1 and P5..P8 shade with one camera (the user saw tinted, blurred and black-floored cells, P1's among them).
 * Switch 2's writer 0x42F2C0 has eight slots.
 *
 * What it does: slots 4..7 live in a side block from the race heap (0x60AFEC), made by the reader for that owner and
 * tagged with it. Both stubs give x8 the base that the native `+ 0x570..+ 0x5A8` offsets address:
 *   k < 4        G + 0x40 k                      (native)
 *   k >= 4       side + 0x10 + 0x40 (k - 4) - 0x570, when side's tag is the current owner [G + 0x298]
 *   otherwise    G                               (native clamp: slot 0)
 *   0x3C72D8 the native instruction / 0x3C72DC the native instruction: bl mk8_hook_v3c_slot / nop  (writer, matrix)
 *   0x3C7374 the native instruction: bl mk8_hook_v3c_slot                                         (writer, floats)
 *   0x3C5E68 the native instruction / 0x3C5E6C the native instruction: bl mk8_hook_v3c_read / nop  (reader)
 * After a race the side block's memory goes back to the race heap and mk8_v3c_side keeps pointing at it: the writer stub
 * then reads a stale tag, which does not match the next owner, so it falls back to slot 0 until the reader makes a new
 * block (accepted: the heap is never unmapped, and there is no BSS left for a clearing hook).
 * Integer code only. BSS: mk8_v3c_side (the latest side block). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define SIDE_SLOTS 4u

typedef struct {
    uint64_t owner;              /* 0x00 the render owner [G + 0x298] the slots belong to */
    uint64_t reserved;           /* 0x08 */
    uint8_t slot[SIDE_SLOTS][0x40]; /* 0x10 views 4..7 */
} side_block;

EXPORT uintptr_t mk8_v3c_side;

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

/* The reader's slot base for view k of G (x8 at 0x3C5E6C). For k >= 4 it first makes the side block for this owner, its
 * slots copies of slot 0 as the reader has just initialised it (identity matrix and projection defaults). */
EXPORT uintptr_t mk8_v3c_read(uintptr_t g, uint64_t k) {
    side_block *s = (side_block *)mk8_v3c_side;
    uintptr_t owner;
    uint32_t i, j;
    if (k < SIDE_SLOTS) {
        return g + 0x40 * k;
    }
    owner = *(const volatile uintptr_t *)(g + 0x298);
    if (!ok(owner) || k >= 2 * SIDE_SLOTS) {
        return g;
    }
    if (!ok((uintptr_t)s) || s->owner != owner) {
        s = (side_block *)((uintptr_t (*)(uint64_t))(main_base() + UINT64_C(0x60afec)))(sizeof(side_block));
        if (!ok((uintptr_t)s)) {
            mk8_v3c_side = 0;
            return g;
        }
        for (i = 0; i < SIDE_SLOTS; ++i) {
            for (j = 0; j < 0x40; j += 8) {
                *(volatile uint64_t *)&s->slot[i][j] = *(const volatile uint64_t *)(g + 0x570 + j);
            }
        }
        s->owner = owner;
        s->reserved = 0;
        mk8_v3c_side = (uintptr_t)s;
    }
    return (uintptr_t)&s->slot[k - SIDE_SLOTS][0] - 0x570;
}
