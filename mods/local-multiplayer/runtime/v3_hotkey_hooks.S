/* SPDX-License-Identifier: MIT */
/* V3-hotkey stub (runtime/v3_hotkey.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x8C4648  the native instruction, player 5's gate in Hotkey::UpdateAll 0x8C454C (x0 = the Hotkey's scene [hk + 0x10], w1 = 4,
 *             x19 = the Hotkey). The stub adds the Hotkey as a third argument; mk8_v3h_gate dispatches players 6..R and
 *             answers player 5's gate. UpdateAll then reads only w0 and its callee-saved x19. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3h_gate
.type mk8_hook_v3h_gate,%function
mk8_hook_v3h_gate:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x2, x19
    bl mk8_v3h_gate
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3h_gate, . - mk8_hook_v3h_gate
