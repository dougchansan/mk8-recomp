/* SPDX-License-Identifier: MIT */
/* V3-cursor stub (runtime/v3_cursor.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x8BEB6C  the native instruction in the cell virtual 0x8BEB3C(cell, p), which gives the player's cursor its cell's
 *             transform (x0 = the cursor page 0x8CF73C, x8 = page + 8 * (p < 4 ? p : 0), w20 = p, x19 = the cell). The stub
 *             replays the load and asks mk8_v3_cell_cursor(page, p, native) for the cursor; x8 = its answer (0: none, and
 *             0x8BEB3C returns). Nothing after the site reads x0..x7 or x9..x18 before writing them. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_cell_cursor
.type mk8_hook_v3_cell_cursor,%function
mk8_hook_v3_cell_cursor:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    ldr x2, [x8, #0x1d0]
    mov w1, w20
    bl mk8_v3_cell_cursor
    mov x8, x0
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_hook_v3_cell_cursor, . - mk8_hook_v3_cell_cursor
