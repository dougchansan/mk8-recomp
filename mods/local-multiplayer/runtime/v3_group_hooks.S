/* SPDX-License-Identifier: MIT */
/* V3-group stub (runtime/v3_group.c), linked after every other object so that no earlier text entry moves.
 *
 *   0xAC1B4  BL in place of the native instruction at the start of the group registration in 0xAC0FC (x19 = the racer
 *            object). mk8_v3x_register(x19): 0 → x8 = [x19 + 0x60] as replaced and back to 0xAC1B8 (the native path);
 *            1 → handled, back to 0xAC214 (lr + 0x5C), past the native block. Every caller-saved register but x8 is kept. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3x_register
.type mk8_hook_v3x_register,%function
mk8_hook_v3x_register:
    stp x29, x30, [sp, #-0xb0]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x9, x10, [sp, #0x50]
    stp x11, x12, [sp, #0x60]
    stp x13, x14, [sp, #0x70]
    stp x15, x16, [sp, #0x80]
    stp x17, x18, [sp, #0x90]
    mov x0, x19
    bl mk8_v3x_register
    mov w8, w0
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x9, x10, [sp, #0x50]
    ldp x11, x12, [sp, #0x60]
    ldp x13, x14, [sp, #0x70]
    ldp x15, x16, [sp, #0x80]
    ldp x17, x18, [sp, #0x90]
    ldp x29, x30, [sp], #0xb0
    cbnz w8, 1f
    .inst MK8_ORIG_AC1B4
    ret
1:
    add x30, x30, #0x5c
    ret
.size mk8_hook_v3x_register, . - mk8_hook_v3x_register
