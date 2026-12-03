/* SPDX-License-Identifier: MIT */
/* V3-parts stubs (runtime/v3_parts.c), linked after every other object so that every earlier text entry keeps its offset.
 *
 *   0x4695E4  BL in place of the native instruction in 0x469390, the Lyt page kind for the player count:
 *             x9 = the kind table main+0xF20078 ({20, 21, -1, 22} for 1..4 players), w8 = count - 1. The compare before
 *             it (0x4695D4) is re-pointed from #3 to #7, as Switch 2's 0x500A10 has it, so counts 5..8 reach the stub:
 *             w8 0..3 replays the native load, 4..5 answer the module's Lyt M6 page 0x8C and 6..7 its Lyt M8 page 0x8D
 *             (Switch 2's table gives counts 6 and 8 its Lyt M6/M8 ids). The flags and x30 are dead here (0x469390
 *             saves x30; the next use of the flags is a fresh compare). */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_lyt_kind
.type mk8_hook_v3_lyt_kind,%function
mk8_hook_v3_lyt_kind:
    .inst MK8_ORIG_4695D4
    b.hi 1f
    .inst MK8_ORIG_4695E4
    ret
1:
    cmp w8, #5
    mov w8, #0x8c
    b.ls 2f
    mov w8, #0x8d
2:
    ret
.size mk8_hook_v3_lyt_kind, . - mk8_hook_v3_lyt_kind
