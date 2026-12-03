/* SPDX-License-Identifier: MIT */
/* V3-preview stub (runtime/v3_preview.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x4BC124  the scene handler 0x4BBBAC's native instruction (the record setter of a hover, w0 = p, x1 = &chara, x20 = the
 *             scene), re-pointed from S2's guard stub mk8_hook_s2_guard_420274. Players 0..3 (and above 7) branch to that
 *             stub unchanged, which runs the native for them. For 4..7 mk8_v3_preview_rec(p, scene, &chara) decides:
 *             0 also branches to S2's stub (the setter skipped, as before); 1 runs the native setter with the player's own
 *             descriptor. The prologue of 0x420274 is replayed word for word, mk8_extended_get_handle(p) takes the place of
 *             the native instruction at 0x420290 (the Invalid descriptor for p = 4), and the body resumes at 0x420294 with x0 =
 *             the descriptor. The frame is the native one, so the native epilogue returns to the scene handler. Entered by
 *             BL at a call site: x16, x17 and the flags are dead. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3_preview_rec
.type mk8_hook_v3_preview_rec,%function
mk8_hook_v3_preview_rec:
    sub w16, w0, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    mov x2, x1
    mov x1, x20
    bl mk8_v3_preview_rec
    mov w16, w0
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
    cbnz w16, 2f
1:
    b mk8_hook_s2_guard_420274
2:                                 /* the native prologue of 0x420274, seven words read from the dump */
    .inst MK8_ORIG_420274
    .inst MK8_ORIG_420278
    .inst MK8_ORIG_42027C
    .inst MK8_ORIG_420280
    .inst MK8_ORIG_420284
    .inst MK8_ORIG_420288
    .inst MK8_ORIG_42028C
    bl mk8_extended_get_handle
.global mk8_hook_v3_preview_rec_resume
mk8_hook_v3_preview_rec_resume:
    .word 0x14000000
.size mk8_hook_v3_preview_rec, . - mk8_hook_v3_preview_rec
