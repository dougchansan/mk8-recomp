/* SPDX-License-Identifier: MIT */
/* V3-view78 stub (runtime/v3_view78.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x3CBA4C  BL in place of the native instruction in the RLM init 0x3CA1DC (x0 = the new ThumbnailHeap, x20 = RLM,
 *             x19 = RenderLayerManager::LayerHeap, x21 = the layer table, x26 = [GOT 0x12FAE28], the SafeString vtable
 *             base the init names its layers with). The store is made first, then the helper builds the two extra race
 *             view layers while LayerHeap is still open (its adjust follows at 0x3CBAEC). Every register is kept, the
 *             flags too; 0x3CA1DC saves x30 in its prologue. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3e_layers
.type mk8_hook_v3e_layers,%function
mk8_hook_v3e_layers:
    .inst MK8_ORIG_3CBA4C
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
    mov x0, x20
    mov x1, x19
    mov x2, x21
    mov x3, x26
    bl mk8_v3e_layers
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size mk8_hook_v3e_layers, . - mk8_hook_v3e_layers
