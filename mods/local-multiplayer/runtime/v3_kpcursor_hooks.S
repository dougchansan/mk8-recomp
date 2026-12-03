/* SPDX-License-Identifier: MIT */
/* V3-kart cursor stubs (runtime/v3_kpcursor.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x44342C  the native instruction in the KPSlotCursor Calc 0x4433F0 (x8 = the parts cursor manager, x9 = the cursor's
 *             slot clamped to 0..3, x19 = the cursor): the row whose selected cell the cursor follows. A cursor of slot 4..7
 *             asks mk8_v3k_row(mgr, slot, scene, native) for its player's parts row; slots 0..3 take the native row at once.
 *   0x4C2E34  the native instruction in the parts decide 0x4C2D00 (x0 = the KPSlotCursor page, x21 = p clamped, w20 = p)
 *   0x4C2A38  the native instruction in the parts cancel 0x4C29D4 (x22 = p clamped, w19 = p): the base whose + 0x1D0 holds
 *             the cursor that plays the decide (Out) or cancel (In) animation. For p = 4..7 mk8_v3k_anim_base answers.
 *   0x49ADD8  the native instruction, the glow phase store at the end of the page update 0x49AD24 (x19 = the page): the
 *             store is replayed, then mk8_v3k_phase gives the visible sidecar cursors that phase. The epilogue follows, so
 *             only callee-saved registers are live.
 * mk8_v3k_phase_sync(page, cursor) calls 0x4435F0(cursor) with s0 = the page's phase (the C side has no FP registers).
 * The row and animation stubs save the flags and every caller-saved general register around their call. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.macro SAVE_CALLER
    stp x0, x1, [sp, #-0xa0]!
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x30, [sp, #0x80]
.endm

.macro RESTORE_CALLER
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
.endm

.balign 4
.global mk8_hook_v3k_row
.type mk8_hook_v3k_row,%function
mk8_hook_v3k_row:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    add x17, x8, x9, lsl #5
    ldr w16, [x19, #0xc0]
    sub w16, w16, #4
    cmp w16, #3
    b.hi 1f
    SAVE_CALLER
    mov x0, x8
    ldr w1, [x19, #0xc0]
    ldr x2, [x19, #0xb8]
    mov x3, x17
    bl mk8_v3k_row
    mov x17, x0
    RESTORE_CALLER
1:
    mov x9, x17
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size mk8_hook_v3k_row, . - mk8_hook_v3k_row

.macro ANIM_BASE name, idx, p
.balign 4
.global \name
.type \name,%function
\name:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    add x17, x0, \idx, lsl #3
    sub w16, \p, #4
    cmp w16, #3
    b.hi 1f
    SAVE_CALLER
    mov w1, \p
    mov x2, x17
    bl mk8_v3k_anim_base
    mov x17, x0
    RESTORE_CALLER
1:
    mov x8, x17
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size \name, . - \name
.endm

ANIM_BASE mk8_hook_v3k_confirm, x21, w20
ANIM_BASE mk8_hook_v3k_cancel, x22, w19

.balign 4
.global mk8_hook_v3k_phase
.type mk8_hook_v3k_phase,%function
mk8_hook_v3k_phase:
    .inst MK8_ORIG_49ADD8
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x0, x19
    bl mk8_v3k_phase
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3k_phase, . - mk8_hook_v3k_phase

.balign 4
.global mk8_v3k_phase_sync
.type mk8_v3k_phase_sync,%function
mk8_v3k_phase_sync:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    ldr s0, [x0, #0x1f0]
    mov x0, x1
.global mk8_v3k_phase_native_call
mk8_v3k_phase_native_call:
    .word 0x94000000
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_v3k_phase_sync, . - mk8_v3k_phase_sync
