/* SPDX-License-Identifier: MIT */
/* main+53C6BC BL replaces the native instruction. Replay CSEL before any flag
 * changes. Save caller-volatile GPRs and NZCV; C is general-registers-only.
 * BL's LR is53C6C0: return there, whose native epilogue restores callerFP/LR. */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits
.balign 4
.global mk8_hook_v3_pause_page
.type mk8_hook_v3_pause_page,%function
mk8_hook_v3_pause_page:
    .inst MK8_ORIG_53C6BC
    stp x1, x2, [sp, #-0xa0]!
    stp x3, x4, [sp, #0x10]
    stp x5, x6, [sp, #0x20]
    stp x7, x8, [sp, #0x30]
    stp x9, x10, [sp, #0x40]
    stp x11, x12, [sp, #0x50]
    stp x13, x14, [sp, #0x60]
    stp x15, x16, [sp, #0x70]
    stp x17, x18, [sp, #0x80]
    str x30, [sp, #0x90]
    mrs x16, nzcv
    str x16, [sp, #0x98]
    adr x1, _start
    mov x2, #0xf000
    movk x2, #0x1a4, lsl #16
    sub x1, x1, x2
    bl mk8_v3_pause_page
    ldr x16, [sp, #0x98]
    msr nzcv, x16
    ldr x30, [sp, #0x90]
    ldp x17, x18, [sp, #0x80]
    ldp x15, x16, [sp, #0x70]
    ldp x13, x14, [sp, #0x60]
    ldp x11, x12, [sp, #0x50]
    ldp x9, x10, [sp, #0x40]
    ldp x7, x8, [sp, #0x30]
    ldp x5, x6, [sp, #0x20]
    ldp x3, x4, [sp, #0x10]
    ldp x1, x2, [sp], #0xa0
    ret
.size mk8_hook_v3_pause_page, .-mk8_hook_v3_pause_page
