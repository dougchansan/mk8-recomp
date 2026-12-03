/* SPDX-License-Identifier: MIT */
/* C9 (local-controller input attach, pool-reset rebind): three main records whose stubs reach the C
 * helpers of c9_attach.c.
 *
 *   0xCBF1C  BL the native instruction (SetPad(ctrl, pad)) inside the controller assign virtual vt[0xC8] = 0xCBECC
 *              (x30 saved at 0xCBED4; x0 = ctrl, x1 = pad). mk8_hook_c9_setpad: index [ctrl+0x768] 0..3, or R
 *              (= [mk8_global_owner + 0x1FA4]) outside 5..8, is a plain tail branch to the native, so the
 *              four-player path runs the original call with x0, x1 and LR untouched. Otherwise the native
 *              runs as a call and mk8_c9_assigned attaches the input block through vt[0xA8].
 *   0x7D5F44 B the native instruction and 0x7D5F50 B (the same word): the two exits of the pool reset
 *              0x7D5E20 (x19 = pool, frame still built). The first is the fall-through into the final
 *              the native instruction of the unrolled local 0..3 loop (x0 = locals[3]); the second is the `ret` path.
 *              With R outside 5..8 both replay the displaced word and continue exactly as the native does
 *              (x16, x17 and NZCV are saved and restored around the test). With R in 5..8 the tail exit calls
 *              the native for local 3 instead of branching to it, and both exits then call
 *              mk8_c9_reset_extra(pool, exit) for the locals 4..R-1.
 *
 * Every BL site is inside a function that saved x30. The R test uses only x16/x17 (IP0/IP1) and NZCV.
 * This object is linked after every other hook object so that no existing stub moves. */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* 0xCBF1C: x0 = ctrl, x1 = pad. R in 5..8 and index >= 4: the native SetPad as a call, then the attach.
 * build.py resolves the `bl` placeholder and the `b` placeholder to main+0x7DE8F4. */
.balign 4
.global mk8_hook_c9_setpad
.type mk8_hook_c9_setpad,%function
mk8_hook_c9_setpad:
    ldr w16, [x0, #0x768]
    lsr w16, w16, #2
    cbz w16, 1f
    adr x17, mk8_global_owner
    ldr x17, [x17]
    cbz x17, 1f
    ldr w17, [x17, #0x1fa4]
    sub w17, w17, #5
    cmp w17, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x19, [sp, #16]
    mov x19, x0
.global mk8_hook_c9_setpad_native_bl
mk8_hook_c9_setpad_native_bl:
    .word 0x94000000
    mov x0, x19
    bl mk8_c9_assigned
    ldr x19, [sp, #16]
    ldp x29, x30, [sp], #32
    ret
1:
.global mk8_hook_c9_setpad_native_b
mk8_hook_c9_setpad_native_b:
    .word 0x14000000
.size mk8_hook_c9_setpad, . - mk8_hook_c9_setpad

/* 0x7D5F44: x19 = pool, x0 = locals[3] (non-NULL), the frame of 0x7D5E20 built. The `bl` placeholder is
 * main+0x7DE7F4 (local 3 as a call), the `b` placeholder the original tail branch to it. */
.balign 4
.global mk8_hook_c9_reset_tail
.type mk8_hook_c9_reset_tail,%function
mk8_hook_c9_reset_tail:
    stp x16, x17, [sp, #-32]!
    mrs x17, nzcv
    str x17, [sp, #16]
    adr x16, mk8_global_owner
    ldr x16, [x16]
    cbz x16, 1f
    ldr w16, [x16, #0x1fa4]
    sub w16, w16, #5
    cmp w16, #3
    b.hi 1f
    add sp, sp, #32
.global mk8_hook_c9_reset_tail_native_bl
mk8_hook_c9_reset_tail_native_bl:
    .word 0x94000000
    mov x0, x19
    mov w1, #1
    bl mk8_c9_reset_extra
    .inst MK8_ORIG_7D5F44
    .inst MK8_ORIG_7D5F48
    ret
1:
    ldr x17, [sp, #16]
    msr nzcv, x17
    ldp x16, x17, [sp], #32
    .inst MK8_ORIG_7D5F44
    .inst MK8_ORIG_7D5F48
.global mk8_hook_c9_reset_tail_native_b
mk8_hook_c9_reset_tail_native_b:
    .word 0x14000000
.size mk8_hook_c9_reset_tail, . - mk8_hook_c9_reset_tail

/* 0x7D5F50: x19 = pool, the frame of 0x7D5E20 built. x0 (whatever the native leaves there) survives the helper.
 * The `b` placeholder resumes at 0x7D5F54 (the native epilogue). */
.balign 4
.global mk8_hook_c9_reset_ret
.type mk8_hook_c9_reset_ret,%function
mk8_hook_c9_reset_ret:
    stp x16, x17, [sp, #-32]!
    mrs x17, nzcv
    str x17, [sp, #16]
    adr x16, mk8_global_owner
    ldr x16, [x16]
    cbz x16, 1f
    ldr w16, [x16, #0x1fa4]
    sub w16, w16, #5
    cmp w16, #3
    b.hi 1f
    str x0, [sp, #24]
    mov x0, x19
    mov w1, wzr
    bl mk8_c9_reset_extra
    ldr x0, [sp, #24]
1:
    ldr x17, [sp, #16]
    msr nzcv, x17
    ldp x16, x17, [sp], #32
    .inst MK8_ORIG_7D5F50
.global mk8_hook_c9_reset_ret_resume
mk8_hook_c9_reset_ret_resume:
    .word 0x14000000
.size mk8_hook_c9_reset_ret, . - mk8_hook_c9_reset_ret
