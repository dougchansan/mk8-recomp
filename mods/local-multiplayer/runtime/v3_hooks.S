/* SPDX-License-Identifier: MIT */
/* V3 stubs (runtime/v3_views.c), linked after every other object so that every earlier text entry keeps its module offset.
 *
 *   0x890C18, 0x890CE8  BL in place of the native instruction, the view count the model-holder helpers 0x890BD8 / 0x890CBC store at
 *                       holder-arg + 4: w8 = mk8_v3_model_views(). The holder-arg ctor 0x69EB94 was called just before,
 *                       and x0..x7, x9 and the flags are all redefined before their next use, so the C call clobbers
 *                       nothing live; x30 is saved by both functions' prologues (0x890BE4, 0x890CC8).
 *   0x821428            The same stub for the Mii face model, which 0x82131C builds without a holder (create argument + 8).
 *                       w8 is the count there too; x0..x2 and w8 are redefined before their next use and x30 is saved by
 *                       the prologue.
 *   0x442BDC  BL in place of the native instruction, the tail of BtnCursor::Out 0x442B60 (x19 = the cursor).
 *   0x442C68  BL in place of the native instruction, the tail of the handler's Out 0x442BF0 (x19 = cursor + 0x30).
 *             Both tails only restore callee-saved registers and return, so the call clobbers nothing live either. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_views
.type mk8_hook_v3_views,%function
mk8_hook_v3_views:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    bl mk8_v3_model_views
    mov w8, w0
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3_views, . - mk8_hook_v3_views

.balign 4
.global mk8_hook_v3_out
.type mk8_hook_v3_out,%function
mk8_hook_v3_out:
    .inst MK8_ORIG_442BDC
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x0, x19
    bl mk8_v3_cursor_out
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3_out, . - mk8_hook_v3_out

.balign 4
.global mk8_hook_v3_out_handler
.type mk8_hook_v3_out_handler,%function
mk8_hook_v3_out_handler:
    .inst MK8_ORIG_442C68
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    sub x0, x19, #0x30
    bl mk8_v3_cursor_out
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3_out_handler, . - mk8_hook_v3_out_handler
