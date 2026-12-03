/* SPDX-License-Identifier: MIT */
/* V3-buffers stub (runtime/v3_buffers.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x8951B0  0x8950EC's native instruction: player i's kind in the race setup (x8 = setup + 0x1C i, x22 = i, x19 = the
 *             menu player manager), which gates player i's two double-buffered model holders. The stub replays the load; a
 *             non-zero kind goes to mk8_v3_buffers_kind(kind, i, manager), whose answer replaces it. Past this point
 *             0x8950EC keeps nothing in x0..x18 but w8, so the call clobbers only dead registers, and it has no literal
 *             constants (no rodata). */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_buffers
.type mk8_hook_v3_buffers,%function
mk8_hook_v3_buffers:
    .inst MK8_ORIG_8951B0
    cbz w8, 1f
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    mov w0, w8
    mov w1, w22
    mov x2, x19
    bl mk8_v3_buffers_kind
    mov w8, w0
    ldp x29, x30, [sp], #16
1:
    ret
.size mk8_hook_v3_buffers, . - mk8_hook_v3_buffers
