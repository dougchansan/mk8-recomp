/* SPDX-License-Identifier: MIT */
/* V3-stands stub (runtime/v3_stands.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x147544  BL in place of the native instruction in the row writer 0x147488 (x19 = X = entry + 0x30, x8 = the preset
 *             index, x9 = 0x74, x22 = the preset table 0x1320450; the preset is then read from x8 + 0x38). The helper
 *             answers the module's two-column preset - 0x38, or 0 for the native madd. Every register but x8 is kept,
 *             the flags too (saved at [sp, #0x18], not at the status shims' [sp, #0x10]); 0x147488 saves x30. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_stand_preset
.type mk8_hook_v3_stand_preset,%function
mk8_hook_v3_stand_preset:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    stp x0, x1, [sp, #-0xa0]!
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x30, [sp, #0x80]
    mov x0, x19
    bl mk8_v3_stand_preset
    mov x16, x0
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
    cbz x16, 1f
    mov x8, x16
    b 2f
1:
    .inst MK8_ORIG_147544
2:
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size mk8_hook_v3_stand_preset, . - mk8_hook_v3_stand_preset
