/* SPDX-License-Identifier: MIT */
/* V3-names stubs (runtime/v3_names.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x4B8738  0x4B7338's native instruction, the character page's name pass when it opens, and
 *   0x4B1C1C  0x4B1760's native instruction, the same pass when the page comes back (x0 = the scene, w1 = p, x2 = the caller's
 *             character word, w3 = -1): mk8_v3_name_init(scene, p, sel) may rewrite *sel, then mk8_hook_v3_name_init
 *             tail-branches to 0x4B4248 with x0..x3 and x30 as the BL left them.
 *   0x4B72EC  0x4B70AC's native instruction, each player's profile load when the page opens (x2 = p): mk8_hook_v3_guest_parts
 *             calls the native, then mk8_v3_guest_parts(p), and returns. All three are call boundaries. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_name_init
.type mk8_hook_v3_name_init,%function
mk8_hook_v3_name_init:
    stp x29, x30, [sp, #-48]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    stp x2, x3, [sp, #32]
    bl mk8_v3_name_init
    ldp x2, x3, [sp, #32]
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #48
.global mk8_hook_v3_name_init_resume
mk8_hook_v3_name_init_resume:
    .word 0x14000000
.size mk8_hook_v3_name_init, . - mk8_hook_v3_name_init

.balign 4
.global mk8_hook_v3_guest_parts
.type mk8_hook_v3_guest_parts,%function
mk8_hook_v3_guest_parts:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x2, [sp, #16]
.global mk8_hook_v3_guest_parts_call
mk8_hook_v3_guest_parts_call:
    .word 0x94000000
    ldr x0, [sp, #16]
    bl mk8_v3_guest_parts
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_v3_guest_parts, . - mk8_hook_v3_guest_parts
