/* SPDX-License-Identifier: MIT */
/* C12 V2c: the race render owner's view count.
 *
 * 0x3C49C4 is the native instruction, the count literal of the default (race) path of the owner
 * creation 0x3C48E4(G, &mode, ...); 0x3C49C8 stores w8 to the creation descriptor and the native
 * factory 0x6B959C then sizes every per-view array of the ModelScene by it. The owner creation keeps G in x19 (0x3C48FC)
 * and &mode in x21 (0x3C4908), neither rewritten before this site, and saved x30 in its prologue (0x3C48F0), so the
 * `bl` that replaces the literal is a call that returns to 0x3C49C8 with the count in w8.
 *
 * Live state at the site is only w8 (the result), x19..x22, x29 and sp. x0..x7 and x9..x18 are all written before they
 * are read in 0x3C49CC..0x3C4A1C (0x6157B4 reads x0..x5 only; 0x6B959C reads x0..x2) and no condition flag is read before
 * the next flag-setting instruction, so the stub may use x0..x18 and the flags. x19..x28 and sp are the C helper's
 * AAPCS callee-saved state and come back unchanged; x29/x30 are restored from the stub's own frame.
 *
 * Linked after V2.0b (its own hooks and helper objects) so that every earlier hook and helper text offset stays put. */
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_c12_count
.type mk8_hook_c12_count,%function
mk8_hook_c12_count:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x0, x19
    mov x1, x21
    bl mk8_c12_owner_count
    mov w8, w0
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_c12_count, . - mk8_hook_c12_count
