/* SPDX-License-Identifier: MIT */
/* V3-view5 stub (runtime/v3_view5.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x3C46F0  the native instruction in 0x3C46A8, right after the native instruction (the frame hook): every caller-saved register,
 *             FP included, and the flags are dead there. The stub runs mk8_v3f_camera(x20 = RLM, x19 = G), then replays the
 *             load. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3f_camera
.type mk8_hook_v3f_camera,%function
mk8_hook_v3f_camera:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x0, x20
    mov x1, x19
    bl mk8_v3f_camera
    ldp x29, x30, [sp], #0x10
    .inst MK8_ORIG_3C46F0
    ret
.size mk8_hook_v3f_camera, . - mk8_hook_v3f_camera
