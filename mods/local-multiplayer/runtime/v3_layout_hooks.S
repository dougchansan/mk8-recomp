/* SPDX-License-Identifier: MIT */
/* V3-layout stub (runtime/v3_layout.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x148040  0x147FD8's native instruction (x0 = the preview object X): mk8_v3_stand_place(X) runs first, then the stub
 *             tail-branches to 0x14805C with x0 and x30 as the BL left them. A call boundary, so the helper may use the
 *             caller-saved registers, FP included. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_stand_place
.type mk8_hook_v3_stand_place,%function
mk8_hook_v3_stand_place:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    bl mk8_v3_stand_place
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
.global mk8_hook_v3_stand_place_resume
mk8_hook_v3_stand_place_resume:
    .word 0x14000000
.size mk8_hook_v3_stand_place, . - mk8_hook_v3_stand_place
