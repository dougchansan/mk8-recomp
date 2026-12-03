/* SPDX-License-Identifier: MIT */
/* C7-S0 (P5-P8 character-select cursors, step S0): entry guards and a getter census. RECORD ONLY.
 *
 * Seven B stubs sit at the entry of the character-select manager natives (0x8BF908, 0x8CAD28,
 * 0x8C04B8, 0x8C0D9C, 0x8C0478, 0x8C0548, 0x8C0004; the player index is w1 in all seven) and one
 * at the UI input getter 0x8CF66C (index in w0). Every stub replays the displaced first
 * instruction and branches back to site + 4, so the native path is always taken; the stubs only
 * count. build.py resolves each `.word 0x14000000` to the main-relative resume address.
 *
 * Guard: `tbz w1, #2` sends every index with bit 2 clear (0..3, and others) straight to the
 * replay without touching a register, a flag or memory. Any other index pushes x30/x9, calls
 * mk8_c7_note (which saves the rest it uses, and NZCV) and pops them again; mk8_c7_note counts
 * exactly the indices 4..7. A B leaves LR intact, so the leaf natives are safe: the caller LR is
 * saved here, recorded, and reloaded before the replay.
 *
 * Getter: the displaced the native instruction runs first, which frees x19 as a scratch until
 * it is reloaded from the frame; `lsr w19, w0, #2` is zero exactly for the indices 0..3. Indices
 * >= 4 (unsigned) are counted by mk8_c7_note_getter and their caller LR goes into a 32-entry
 * histogram. The native routine then returns table[p < 5 ? p : 0] as before.
 *
 * This object is linked after every other hook object so that no existing stub moves. */
#include "c7_layout.h"
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.macro MK8_C7_HEAD name, slot
.balign 4
.global \name
.type \name,%function
\name:
    tbz w1, #2, 1f
    stp x30, x9, [sp, #-16]!
    mov w9, #\slot
    bl mk8_c7_note
    ldp x30, x9, [sp], #16
1:
.endm

.macro MK8_C7_TAIL name
.global \name\()_resume
\name\()_resume:
    .word 0x14000000
.size \name, . - \name
.endm

MK8_C7_HEAD mk8_hook_c7_8bf908, 0
    .inst MK8_ORIG_8BF908
MK8_C7_TAIL mk8_hook_c7_8bf908

MK8_C7_HEAD mk8_hook_c7_8cad28, 1
    .inst MK8_ORIG_8CAD28
MK8_C7_TAIL mk8_hook_c7_8cad28

MK8_C7_HEAD mk8_hook_c7_8c04b8, 2
    .inst MK8_ORIG_8C04B8
MK8_C7_TAIL mk8_hook_c7_8c04b8

MK8_C7_HEAD mk8_hook_c7_8c0d9c, 3
    .inst MK8_ORIG_8C0D9C
MK8_C7_TAIL mk8_hook_c7_8c0d9c

MK8_C7_HEAD mk8_hook_c7_8c0478, 4
    .inst MK8_ORIG_8C0478
MK8_C7_TAIL mk8_hook_c7_8c0478

MK8_C7_HEAD mk8_hook_c7_8c0548, 5
    .inst MK8_ORIG_8C0548
MK8_C7_TAIL mk8_hook_c7_8c0548

MK8_C7_HEAD mk8_hook_c7_8c0004, 6
    .inst MK8_ORIG_8C0004
MK8_C7_TAIL mk8_hook_c7_8c0004

.balign 4
.global mk8_hook_c7_getter
.type mk8_hook_c7_getter,%function
mk8_hook_c7_getter:
    .inst MK8_ORIG_8CF66C
    lsr w19, w0, #2
    cbnz w19, 2f
1:
    ldr x19, [sp]
.global mk8_hook_c7_getter_resume
mk8_hook_c7_getter_resume:
    .word 0x14000000
2:
    stp x30, x9, [sp, #-16]!
    bl mk8_c7_note_getter
    ldp x30, x9, [sp], #16
    b 1b
.size mk8_hook_c7_getter, . - mk8_hook_c7_getter

/* Guard bookkeeping. In: w9 = guard slot, w1 = player index, [sp] = the native caller's LR (the
 * stub pushed x30/x9 as a pair). Preserves every register except x9's role as input (the stub
 * restores it) and NZCV. Counts only w1 in 4..7. */
.balign 4
.global mk8_c7_note
.type mk8_c7_note,%function
mk8_c7_note:
    stp x10, x11, [sp, #-64]!
    stp x12, x13, [sp, #16]
    stp x14, x15, [sp, #32]
    mrs x15, nzcv
    str x15, [sp, #48]
    sub w10, w1, #4
    cmp w10, #4
    b.hs 9f
    adr x11, mk8_cur
    ldr x12, [x11, #MK8_CUR_MAGIC]
    cbnz x12, 1f
    mov x12, #0x3031
    movk x12, #0x5552, lsl #16
    movk x12, #0x3843, lsl #32
    movk x12, #0x4d4b, lsl #48
    str x12, [x11, #MK8_CUR_MAGIC]
    mov w12, #MK8_CUR_VERSION
    str w12, [x11, #MK8_CUR_VERSION_OFF]
1:
    add x12, x11, x9, lsl #5
    add x12, x12, x10, lsl #3
    ldr x13, [x12, #MK8_CUR_G_CALLS]
    add x13, x13, #1
    str x13, [x12, #MK8_CUR_G_CALLS]
    ldr x13, [sp, #64]
    add x12, x11, x9, lsl #3
    str x13, [x12, #MK8_CUR_G_LAST_LR]
    add x12, x11, x9, lsl #2
    str w1, [x12, #MK8_CUR_G_LAST_P]
    ldr w12, [x11, #MK8_CUR_RING_POS]
    add x14, x11, x12, lsl #4
    str x13, [x14, #MK8_CUR_RING]
    str w9, [x14, #(MK8_CUR_RING + 8)]
    str w1, [x14, #(MK8_CUR_RING + 12)]
    add w12, w12, #1
    cmp w12, #MK8_CUR_RING_CAP
    b.ne 2f
    mov w12, wzr
2:
    str w12, [x11, #MK8_CUR_RING_POS]
    ldr x12, [x11, #MK8_CUR_RING_TOTAL]
    add x12, x12, #1
    str x12, [x11, #MK8_CUR_RING_TOTAL]
9:
    ldr x15, [sp, #48]
    msr nzcv, x15
    ldp x14, x15, [sp, #32]
    ldp x12, x13, [sp, #16]
    ldp x10, x11, [sp], #64
    ret
.size mk8_c7_note, . - mk8_c7_note

/* Getter census. In: w0 = player index (>= 4), [sp] = the native caller's LR. Counts the index
 * (4..7 per index, anything above in getter_other) and puts the LR into the histogram: a known LR
 * counts up, a new one takes the next entry, and once 32 are in use new LRs only count overflow. */
.balign 4
.global mk8_c7_note_getter
.type mk8_c7_note_getter,%function
mk8_c7_note_getter:
    stp x10, x11, [sp, #-64]!
    stp x12, x13, [sp, #16]
    stp x14, x15, [sp, #32]
    mrs x15, nzcv
    str x15, [sp, #48]
    adr x11, mk8_cur
    ldr x12, [x11, #MK8_CUR_MAGIC]
    cbnz x12, 1f
    mov x12, #0x3031
    movk x12, #0x5552, lsl #16
    movk x12, #0x3843, lsl #32
    movk x12, #0x4d4b, lsl #48
    str x12, [x11, #MK8_CUR_MAGIC]
    mov w12, #MK8_CUR_VERSION
    str w12, [x11, #MK8_CUR_VERSION_OFF]
1:
    ldr x13, [sp, #64]
    sub w10, w0, #4
    cmp w10, #4
    b.hs 3f
    add x12, x11, x10, lsl #3
    ldr x14, [x12, #MK8_CUR_GETTER_HI]
    add x14, x14, #1
    str x14, [x12, #MK8_CUR_GETTER_HI]
    b 4f
3:
    ldr x14, [x11, #MK8_CUR_GETTER_OTHER]
    add x14, x14, #1
    str x14, [x11, #MK8_CUR_GETTER_OTHER]
4:
    ldr w12, [x11, #MK8_CUR_GETTER_N]
    add x14, x11, #MK8_CUR_GETTER_HIST
5:
    cbz w12, 7f
    ldr x10, [x14]
    cmp x10, x13
    b.eq 6f
    add x14, x14, #16
    sub w12, w12, #1
    b 5b
6:
    ldr x10, [x14, #8]
    add x10, x10, #1
    str x10, [x14, #8]
    b 9f
7:
    ldr w12, [x11, #MK8_CUR_GETTER_N]
    cmp w12, #MK8_CUR_HIST_CAP
    b.hs 8f
    add x14, x11, x12, lsl #4
    add x14, x14, #MK8_CUR_GETTER_HIST
    str x13, [x14]
    mov x10, #1
    str x10, [x14, #8]
    add w12, w12, #1
    str w12, [x11, #MK8_CUR_GETTER_N]
    b 9f
8:
    ldr x10, [x11, #MK8_CUR_GETTER_OVERFLOW]
    add x10, x10, #1
    str x10, [x11, #MK8_CUR_GETTER_OVERFLOW]
9:
    ldr x15, [sp, #48]
    msr nzcv, x15
    ldp x14, x15, [sp, #32]
    ldp x12, x13, [sp, #16]
    ldp x10, x11, [sp], #64
    ret
.size mk8_c7_note_getter, . - mk8_c7_note_getter
