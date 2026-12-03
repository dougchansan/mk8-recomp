/* SPDX-License-Identifier: MIT */
/* V3-camslot stubs (runtime/v3_camslot.c), linked after every other object so that no earlier text entry moves.
 *
 *   mk8_hook_v3c_slot  0x3C72D8 and 0x3C7374 (BL), the writer 0x3C7230: x19 = G, x24 = view k. Sets x8 to the slot base
 *                      only; x9 and x10 are dead at both sites and are the only other registers touched (no vector
 *                      registers: q0 / s0 / s8 are live).
 *   mk8_hook_v3c_read  0x3C5E68 (BL), the reader 0x3C5D38: x19 = G, x20 = view k. Calls mk8_v3c_read, keeping every
 *                      caller-saved general register but x8; the reader holds nothing in vector registers there. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3c_slot
.type mk8_hook_v3c_slot,%function
mk8_hook_v3c_slot:
    cmp x24, #4
    b.hs 1f
    add x8, x19, x24, lsl #6            /* native: G + 0x40 k */
    ret
1:
    mov x8, x19                         /* fallback: the native clamp to slot 0 */
    cmp x24, #8
    b.hs 2f
    adr x9, mk8_v3c_side
    ldr x9, [x9]
    cbz x9, 2f
    ldr x10, [x19, #0x298]              /* the current owner */
    ldr x8, [x9]                        /* the side block's owner tag */
    cmp x8, x10
    mov x8, x19
    b.ne 2f
    sub x10, x24, #4
    add x8, x9, x10, lsl #6
    sub x8, x8, #0x560                  /* side + 0x10 + 0x40 (k - 4) - 0x570 */
2:
    ret
.size mk8_hook_v3c_slot, . - mk8_hook_v3c_slot

.balign 4
.global mk8_hook_v3c_read
.type mk8_hook_v3c_read,%function
mk8_hook_v3c_read:
    stp x29, x30, [sp, #-0xa0]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    stp x9, x10, [sp, #0x50]
    stp x11, x12, [sp, #0x60]
    stp x13, x14, [sp, #0x70]
    stp x15, x16, [sp, #0x80]
    stp x17, x18, [sp, #0x90]
    mov x0, x19
    mov x1, x20
    bl mk8_v3c_read
    mov x8, x0
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
    ldp x9, x10, [sp, #0x50]
    ldp x11, x12, [sp, #0x60]
    ldp x13, x14, [sp, #0x70]
    ldp x15, x16, [sp, #0x80]
    ldp x17, x18, [sp, #0x90]
    ldp x29, x30, [sp], #0xa0
    ret
.size mk8_hook_v3c_read, . - mk8_hook_v3c_read
