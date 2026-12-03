/* SPDX-License-Identifier: MIT */
/* C12 V2.2: one record, inert while mk8_v22_on == 0 and for every human count but five and six.
 *
 *   0x87CF9C  the native instruction in case 1 of the race-state handler 0x87CB78, right after 0x87CF98
 *             the native instruction (the human count; x0 = 0x87FCD0()) and before the branch at 0x87CFA0 to 0x87CFF4, whose fall-through
 *             (three humans) tail-calls 0x7E5320(M, 3). BL mk8_hook_v22_race: a 0xB0-byte frame keeps x29, x30, x0..x18 and
 *             NZCV around mk8_v22_race(w8), then everything comes back and the displaced the native instruction sets the flags the
 *             native b.ne reads. x30 = 0x87CFA0 after the BL is dead there (the handler saved it in its prologue; the BL
 *             0x7F7AC0 at 0x87CFA4 or the epilogue at 0x87CFF4 writes it before any read), and the stub reloads it from its
 *             frame anyway. x19..x28 and sp are the C helper's callee-saved state. So the stub changes nothing but NZCV,
 *             exactly as the native instruction does: the three-human path and every other count stay the native ones.
 *
 * Linked after every other object so that no existing stub or helper moves. */
#include "c12_v22_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v22_race
.type mk8_hook_v22_race,%function
mk8_hook_v22_race:
    stp x29, x30, [sp, #-0xb0]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x8, x9, [sp, #0x50]
    stp x10, x11, [sp, #0x60]
    stp x12, x13, [sp, #0x70]
    stp x14, x15, [sp, #0x80]
    stp x16, x17, [sp, #0x90]
    mrs x9, nzcv
    stp x18, x9, [sp, #0xa0]
    mov w0, w8
    bl mk8_v22_race
    ldp x18, x9, [sp, #0xa0]
    msr nzcv, x9
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x8, x9, [sp, #0x50]
    ldp x10, x11, [sp, #0x60]
    ldp x12, x13, [sp, #0x70]
    ldp x14, x15, [sp, #0x80]
    ldp x16, x17, [sp, #0x90]
    ldp x29, x30, [sp], #0xb0
    .inst MK8_ORIG_87CF9C
    ret
.size mk8_hook_v22_race, . - mk8_hook_v22_race

/* A spare director is rendered directly from its own camera. Skip the
 * four-slot sink publication, otherwise replay the original entry word. */
.balign 4
.global mk8_hook_spare_publish
.type mk8_hook_spare_publish,%function
mk8_hook_spare_publish:
    stp x0, x30, [sp, #-0x10]!
    bl mk8_v3_is_spare_director
    mov w8, w0
    ldp x0, x30, [sp], #0x10
    cbnz w8, 1f
    .inst MK8_ORIG_CE0AC
.global mk8_spare_publish_resume
mk8_spare_publish_resume:
    .word 0x14000000
1:
    ret
.size mk8_hook_spare_publish, . - mk8_hook_spare_publish

/* Keep the director mode reset and its private cleanup. Only the sink
 * withdrawal and aliased renderer flag belong to a player slot. */
.balign 4
.global mk8_hook_spare_withdraw
.type mk8_hook_spare_withdraw,%function
mk8_hook_spare_withdraw:
    stp x0, x1, [sp, #-0x20]!
    stp x2, x30, [sp, #0x10]
    mov x0, x19
    bl mk8_v3_is_spare_director
    mov w8, w0
    ldp x2, x30, [sp, #0x10]
    ldp x0, x1, [sp], #0x20
    cbnz w8, 1f
.global mk8_spare_withdraw_native
mk8_spare_withdraw_native:
    .word 0x14000000
1:
    .inst MK8_ORIG_CE1C0
.global mk8_spare_withdraw_cleanup
mk8_spare_withdraw_cleanup:
    .word 0x14000000
.size mk8_hook_spare_withdraw, . - mk8_hook_spare_withdraw
