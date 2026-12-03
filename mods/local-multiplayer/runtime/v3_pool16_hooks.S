/* SPDX-License-Identifier: MIT */
/* V3-pool16 stubs (runtime/v3_pool16.c), linked after every other object so that no earlier text entry moves. Each saves
 * every caller-saved register it does not answer in (x18 too), so the native code around the site sees only its own
 * results. Pool index: 0 the character pool (loader + 0x5060), 1 loader + 0x77F8, 2 loader + 0x8458.
 *
 * Provider slot entry: a BL in place of the native instruction (x0 = the loader, x8 = the slot index, x20 = the provider). Answers
 * x8 for the native entry load, x9 / x10 as the skipped instructions would, and returns past them:
 *   pool 0  0x89EB30 → 0x89EB50 (the entry load; lr + 0x1C); x9 = the clamped sub, x10 = 0xC0
 *   pool 1  0x89F9E8 → 0x89FA08 (the entry load; lr + 0x1C); x9 = the clamped sub, x10 = 0xC8
 *   pool 2  0x8A07A4 → 0x8A07C8 (the entry load; lr + 0x20); x9 = 0x8478,          x10 = 0xC8
 * Release reference count: a BL in place of the native instruction (x0 = the loader, x8 = the slot index). Answers x8 = the
 * count's address and returns to the count load 0x14 bytes on: pool 0 0x89EF3C, pool 1 0x89FE28, pool 2 0x8A0BE8.
 * Key search (0x3DBD80): a BL in place of the instruction after the pool's loop (x0 = the loader, w20 / w21 [/ w22] = the
 * key). Marks slots 12..15, then does the replaced instruction:
 *   pool 0  0x3DBDF8 the native instruction (the caller's sp, after this frame is popped)
 *   pool 1  0x3DBEB8 the native instruction
 *   pool 2  0x3DBF78 the native instruction
 *   pool 3  0x3DBE4C the native instruction             (loader + 0x59F8; key w20 / w21)
 *   pool 4  0x3DBF10 the native instruction    (loader + 0x62C0; key w20 / w21)
 * Pool 5 (loader + 0x90B8): entry 0x8A0D6C → 0x8A0D90 (the entry load, x9 = 0x90D8; lr + 0x20); count
 * 0x8A1210 → 0x8A1228 (lr + 0x14); key search exit 0x3DC098 the native instruction (w20 / w21 / w22 the key words, w19 the byte,
 * w23 = 1 for the long key).
 * Release exit (pools 3 and 4): a BL in place of the native instruction (x19 = the provider) at 0x89F904 / 0x8A06C8:
 * slots 12..15 with the provider's key get their count decremented, then the replaced store. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* save / restore x0..x7 and x11..x18 in a 0xA0 frame (x8..x10 are the stubs' answers) */
.macro SAVE_A
    stp x29, x30, [sp, #-0xa0]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x11, x12, [sp, #0x50]
    stp x13, x14, [sp, #0x60]
    stp x15, x16, [sp, #0x70]
    stp x17, x18, [sp, #0x80]
.endm
.macro RESTORE_A
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x11, x12, [sp, #0x50]
    ldp x13, x14, [sp, #0x60]
    ldp x15, x16, [sp, #0x70]
    ldp x17, x18, [sp, #0x80]
    ldp x29, x30, [sp], #0xa0
.endm
/* save / restore x0..x18 in a 0xB0 frame */
.macro SAVE_B
    stp x29, x30, [sp, #-0xb0]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x8, x9, [sp, #0x50]
    stp x10, x11, [sp, #0x60]
    stp x12, x13, [sp, #0x70]
    stp x14, x15, [sp, #0x80]
    stp x16, x17, [sp, #0x90]
    str x18, [sp, #0xa0]
.endm
.macro RESTORE_B
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x8, x9, [sp, #0x50]
    ldp x10, x11, [sp, #0x60]
    ldp x12, x13, [sp, #0x70]
    ldp x14, x15, [sp, #0x80]
    ldp x16, x17, [sp, #0x90]
    ldr x18, [sp, #0xa0]
    ldp x29, x30, [sp], #0xb0
.endm

/* entry: x8 = mk8_v3z_entry(x0 loader, x8 index, x20 provider, pool) */
.macro ENTRY name, pool, slot, back, x9entry, ldrsw, cmp, csel, slotword
.balign 4
.global \name
.type \name,%function
\name:
    SAVE_A
    mov x1, x8
    mov x2, x20
    mov w3, #\pool
    bl mk8_v3z_entry
    mov x8, x0
.if \x9entry
    mov x9, #\x9entry
.else
    .inst \ldrsw                  /* the skipped native clamp of the sub index, read from the dump */
    .inst \cmp
    .inst \csel
.endif
.ifb \slotword
    mov w10, #\slot
.else
    .inst \slotword               /* the skipped native slot size, read from the dump */
.endif
    RESTORE_A
    add x30, x30, #\back
    ret
.size \name, . - \name
.endm

/* name               pool slot back x9entry  native ldrsw / cmp / csel (site + 4, + 0x10, + 0x18), slot size word (+ 8) */
ENTRY mk8_hook_v3z_entry, 0, 0xc0, 0x1c, 0, MK8_ORIG_89EB34, MK8_ORIG_89EB40, MK8_ORIG_89EB48
ENTRY mk8_hook_v3z_entry_p4, 1, 0xc8, 0x1c, 0, MK8_ORIG_89F9EC, MK8_ORIG_89F9F8, MK8_ORIG_89FA00, MK8_ORIG_89F9F0
ENTRY mk8_hook_v3z_entry_p5, 2, 0xc8, 0x20, 0x8478, 0, 0, 0, MK8_ORIG_8A07AC
ENTRY mk8_hook_v3z_entry_p6, 5, 0xc0, 0x20, 0x90d8

/* reference count: x8 = mk8_v3z_refcount(x0 loader, x8 index, pool), return lr + 0x14 */
.macro REFCOUNT name, pool
.balign 4
.global \name
.type \name,%function
\name:
    SAVE_B
    mov x1, x8
    mov w2, #\pool
    bl mk8_v3z_refcount
    str x0, [sp, #0x50]
    RESTORE_B
    add x30, x30, #0x14
    ret
.size \name, . - \name
.endm

REFCOUNT mk8_hook_v3z_refcount, 0
REFCOUNT mk8_hook_v3z_refcount_p4, 1
REFCOUNT mk8_hook_v3z_refcount_p5, 2
REFCOUNT mk8_hook_v3z_refcount_p6, 5

/* mark: mk8_v3z_mark(x0 loader, w20, w21, w22 / 0, pool), then the replaced instruction */
.balign 4
.global mk8_hook_v3z_mark
.type mk8_hook_v3z_mark,%function
mk8_hook_v3z_mark:
    SAVE_B
    mov w1, w20
    mov w2, w21
    mov w3, wzr
    mov w4, #0
    mov w5, wzr
    bl mk8_v3z_mark
    RESTORE_B
    .inst MK8_ORIG_3DBDF8
    ret
.size mk8_hook_v3z_mark, . - mk8_hook_v3z_mark

.balign 4
.global mk8_hook_v3z_mark_p4
.type mk8_hook_v3z_mark_p4,%function
mk8_hook_v3z_mark_p4:
    SAVE_B
    mov w1, w20
    mov w2, w21
    mov w3, w22
    mov w4, #1
    mov w5, wzr
    bl mk8_v3z_mark
    RESTORE_B
    .inst MK8_ORIG_3DBEB8
    ret
.size mk8_hook_v3z_mark_p4, . - mk8_hook_v3z_mark_p4

.balign 4
.global mk8_hook_v3z_mark_p5
.type mk8_hook_v3z_mark_p5,%function
mk8_hook_v3z_mark_p5:
    SAVE_B
    mov w1, w20
    mov w2, w21
    mov w3, w22
    mov w4, #2
    mov w5, wzr
    bl mk8_v3z_mark
    RESTORE_B
    .inst MK8_ORIG_3DBF78
    ret
.size mk8_hook_v3z_mark_p5, . - mk8_hook_v3z_mark_p5

/* mark for the two-word pools 3 and 4 (key w20 / w21) */
.macro MARK2 name, pool
.balign 4
.global \name
.type \name,%function
\name:
    SAVE_B
    mov w1, w20
    mov w2, w21
    mov w3, wzr
    mov w4, #\pool
    mov w5, wzr
    bl mk8_v3z_mark
    RESTORE_B
.endm

MARK2 mk8_hook_v3z_mark_p2, 3
    .inst MK8_ORIG_3DBE4C
    ret
.size mk8_hook_v3z_mark_p2, . - mk8_hook_v3z_mark_p2

MARK2 mk8_hook_v3z_mark_p3, 4
    .inst MK8_ORIG_3DBF10
    ret
.size mk8_hook_v3z_mark_p3, . - mk8_hook_v3z_mark_p3

/* release exit: mk8_v3z_release(x19 provider, pool), then the replaced the native instruction */
.macro RELEASE name, pool, orig
.balign 4
.global \name
.type \name,%function
\name:
    SAVE_B
    mov x0, x19
    mov w1, #\pool
    bl mk8_v3z_release
    RESTORE_B
    .inst \orig
    ret
.size \name, . - \name
.endm

RELEASE mk8_hook_v3z_release_p2, 3, MK8_ORIG_89F904
RELEASE mk8_hook_v3z_release_p3, 4, MK8_ORIG_8A06C8

/* pool 5's key search exit: mark with the long key when w23 = 1 (halfword 0x100 | w19), else the short one; then
 * the native instruction from the caller's sp */
.balign 4
.global mk8_hook_v3z_mark_p6
.type mk8_hook_v3z_mark_p6,%function
mk8_hook_v3z_mark_p6:
    SAVE_B
    mov w1, w20
    mov w2, w21
    mov w3, w22
    mov w4, #5
    and w5, w19, #0xff
    orr w5, w5, #0x100
    cmp w23, #1
    csel w5, w5, wzr, eq
    bl mk8_v3z_mark
    RESTORE_B
    .inst MK8_ORIG_3DC098
    ret
.size mk8_hook_v3z_mark_p6, . - mk8_hook_v3z_mark_p6
