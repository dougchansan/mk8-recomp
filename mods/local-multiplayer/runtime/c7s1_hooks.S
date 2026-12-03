/* SPDX-License-Identifier: MIT */
/* C7-S1 (P5-P8 character-select cursors, steps S1a..S1c): the stubs that reach the C helpers of
 * c7s1.c. Seven main records:
 *
 *   0x8C05E4  B  the tail the native instruction of the poll wrapper 0x8C0598 (frame already popped, x0 = mgr,
 *                w1 = 3, x30 = the wrapper's caller): mk8_hook_c7s1_poll_tail runs the native poll for
 *                p = 3 and then the sidecar polls for p = 4..R-1.
 *   0x4B5DE4  BL the native instruction (Chara manager reset): mk8_hook_c7s1_reset runs it, then resets the
 *                sidecar rows of that manager.
 *   0x49AC90  BL the native instruction (tail of the non-leaf cursor builder 0x49AB70 of the kart-parts page,
 *                x19 = that page; C11: it only records itself, the character-select cursors are made lazily).
 *   0x8C073C  BL the native instruction (tail of the non-leaf tick 0x8C0700, x19 = mgr).
 *   0x8C0798  BL the native instruction, 0x8C07E4 BL the native instruction and 0x8C0800 BL
 *                the native instruction, inside the non-leaf cursor update 0x8C074C (x19 = mgr,
 *                w21 = the player index, x22 = the clamped index).
 *
 * Every BL site is inside a function that saved x30 in its prologue, so a BL clobbering LR is safe.
 * For the three redirects and the tick/build stubs the player index test is `tbnz w21, #2` (p in
 * 4..7 and 12..15): index 0..3 replays the displaced instruction with no register, flag or memory
 * touched; anything else saves x0-x18 and NZCV, calls the C helper (which returns the displaced
 * instruction's own value for every index outside 4..7), stores the result into the destination
 * register and restores the rest. This object is linked after every other hook object so that no
 * existing stub moves. */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* A 176-byte frame: x29/x30, x0-x17 at +16.., then x18 and NZCV at +160. */
.macro MK8_CS1_SAVE
    stp x29, x30, [sp, #-176]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    stp x2, x3, [sp, #32]
    stp x4, x5, [sp, #48]
    stp x6, x7, [sp, #64]
    stp x8, x9, [sp, #80]
    stp x10, x11, [sp, #96]
    stp x12, x13, [sp, #112]
    stp x14, x15, [sp, #128]
    stp x16, x17, [sp, #144]
    mrs x9, nzcv
    stp x18, x9, [sp, #160]
.endm

.macro MK8_CS1_LOAD
    ldp x18, x9, [sp, #160]
    msr nzcv, x9
    ldp x16, x17, [sp, #144]
    ldp x14, x15, [sp, #128]
    ldp x12, x13, [sp, #112]
    ldp x10, x11, [sp, #96]
    ldp x8, x9, [sp, #80]
    ldp x6, x7, [sp, #64]
    ldp x4, x5, [sp, #48]
    ldp x2, x3, [sp, #32]
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #176
.endm

/* 0x8C0798: x8 = registry + 8 * idx, w21 = p, x19 = mgr. Out: x8 = the focus owner. */
.balign 4
.global mk8_hook_c7s1_focus
.type mk8_hook_c7s1_focus,%function
mk8_hook_c7s1_focus:
    tbnz w21, #2, 2f
1:
    .inst MK8_ORIG_8C0798
    ret
2:
    MK8_CS1_SAVE
    mov x0, x19
    mov w1, w21
    ldr x2, [x8, #0xc68]
    bl mk8_c7s1_focus
    str x0, [sp, #80]
    MK8_CS1_LOAD
    ret
.size mk8_hook_c7s1_focus, . - mk8_hook_c7s1_focus

/* 0x8C07E4: x0 = the cursor owner, x8 = owner + 8 * idx, w21 = p, x19 = mgr. Out: x20 = the cursor. */
.balign 4
.global mk8_hook_c7s1_cursor
.type mk8_hook_c7s1_cursor,%function
mk8_hook_c7s1_cursor:
    tbnz w21, #2, 2f
1:
    .inst MK8_ORIG_8C07E4
    ret
2:
    MK8_CS1_SAVE
    mov x1, x19
    mov w2, w21
    ldr x3, [x8, #0x1d0]
    bl mk8_c7s1_cursor
    mov x20, x0
    MK8_CS1_LOAD
    ret
.size mk8_hook_c7s1_cursor, . - mk8_hook_c7s1_cursor

/* 0x8C0800: x19 = mgr, x22 = idx, w21 = p; x8 (the cell count) is live and is restored. Out: x25. */
.balign 4
.global mk8_hook_c7s1_row
.type mk8_hook_c7s1_row,%function
mk8_hook_c7s1_row:
    tbnz w21, #2, 2f
1:
    .inst MK8_ORIG_8C0800
    ret
2:
    MK8_CS1_SAVE
    mov x0, x19
    mov w1, w21
    add x2, x19, x22, lsl #5
    bl mk8_c7s1_row
    mov x25, x0
    MK8_CS1_LOAD
    ret
.size mk8_hook_c7s1_row, . - mk8_hook_c7s1_row

/* 0x8C073C: x19 = mgr. The sidecar cursors are ticked, then the displaced store runs. */
.balign 4
.global mk8_hook_c7s1_tick
.type mk8_hook_c7s1_tick,%function
mk8_hook_c7s1_tick:
    MK8_CS1_SAVE
    mov x0, x19
    bl mk8_c7s1_tick
    MK8_CS1_LOAD
    .inst MK8_ORIG_8C073C
    ret
.size mk8_hook_c7s1_tick, . - mk8_hook_c7s1_tick

/* 0x49AC90: x19 = the kart-parts cursor page. It is recorded (C11), then the displaced store runs. */
.balign 4
.global mk8_hook_c7s1_build
.type mk8_hook_c7s1_build,%function
mk8_hook_c7s1_build:
    MK8_CS1_SAVE
    mov x0, x19
    bl mk8_c7s1_build
    MK8_CS1_LOAD
    .inst MK8_ORIG_49AC90
    ret
.size mk8_hook_c7s1_build, . - mk8_hook_c7s1_build

/* 0x8C05E4: x0 = mgr, w1 = 3, x30 = the caller of the wrapper, the wrapper's frame already popped. The
 * native poll runs for p = 3 exactly as before (a call instead of the tail branch; its return value
 * is kept), then the sidecar polls for p = 4..R-1. build.py resolves the `bl` placeholder to main+0x8C05F4. */
.balign 4
.global mk8_hook_c7s1_poll_tail
.type mk8_hook_c7s1_poll_tail,%function
mk8_hook_c7s1_poll_tail:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x19, x20, [sp, #16]
    mov x19, x0
.global mk8_hook_c7s1_poll_native_call
mk8_hook_c7s1_poll_native_call:
    .word 0x94000000
    mov x20, x0
    mov x0, x19
    bl mk8_c7s1_poll_high
    mov x0, x20
    ldp x19, x20, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_c7s1_poll_tail, . - mk8_hook_c7s1_poll_tail

/* 0x4B5DE4: x0 = mgr. The native reset runs first (its `bl` placeholder is resolved to main+0x8BF81C),
 * then the sidecar rows of that manager are reset; x0 = mgr is returned, as the native leaves it. */
.balign 4
.global mk8_hook_c7s1_reset
.type mk8_hook_c7s1_reset,%function
mk8_hook_c7s1_reset:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x19, [sp, #16]
    mov x19, x0
.global mk8_hook_c7s1_reset_native_call
mk8_hook_c7s1_reset_native_call:
    .word 0x94000000
    mov x0, x19
    bl mk8_c7s1_reset
    mov x0, x19
    ldr x19, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_c7s1_reset, . - mk8_hook_c7s1_reset

/* x0 = cursor owner, x1 = cursor: the native animation-phase sync of one visible cursor, as
 * 0x49A8B0 does it for the character-select cursor class (`ldr s0, [owner, #0x1f0]; mov x0, cursor;
 * bl 0x442D84`; the 0x4435F0 of the kart-parts class is not this one). */
.balign 4
.global mk8_c7s1_phase_sync
.type mk8_c7s1_phase_sync,%function
mk8_c7s1_phase_sync:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    ldr s0, [x0, #0x1f0]
    mov x0, x1
.global mk8_c7s1_phase_native_call
mk8_c7s1_phase_native_call:
    .word 0x94000000
    ldp x29, x30, [sp], #16
    ret
.size mk8_c7s1_phase_sync, . - mk8_c7s1_phase_sync
