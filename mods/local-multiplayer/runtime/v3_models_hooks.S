/* SPDX-License-Identifier: MIT */
/* V3-models stub (runtime/v3_models.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x69EE64  the native instruction in the model holder constructor 0x69ED94 (x19 = the holder, w20 = its view count):
 *             the stub stores mk8_v3m_holder_views(w20) there instead. x8, loaded at 0x69EE60, is live across the site, so
 *             the stub keeps every caller-saved register; no flag is live (the next flag reader is past a call). */

.macro SAVE_CALLER
    stp x0, x1, [sp, #-0xa0]!
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x30, [sp, #0x80]
.endm

.macro RESTORE_CALLER
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
.endm

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3m_holder
.type mk8_hook_v3m_holder,%function
mk8_hook_v3m_holder:
    SAVE_CALLER
    mov w0, w20
    bl mk8_v3m_holder_views
    strb w0, [x19, #0x9a]
    RESTORE_CALLER
    ret
.size mk8_hook_v3m_holder, . - mk8_hook_v3m_holder
