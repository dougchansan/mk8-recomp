/* SPDX-License-Identifier: MIT */
/* C10 (un-suspend of the local controllers 4..7): one record, a BL-for-BL wrap.
 *
 *   0x87B650  the native instruction inside the function 0x87B5D0 (x30 saved at 0x87B5D4; x0 = the pool, the result of
 *             the getter the native instruction at 0x87B64C; the caller continues at 0x87B654 with the native instruction).
 *             0x7D6948 is the inverse of the applet-result setter 0x7D68A4: unrolled over [pool + 0x58][0..3] it
 *             clears bit 3 (`&= ~8`) at +0x270 and +0x610 of the locals 0..3 only, and this is its sole caller.
 *             mk8_hook_c10_unsuspend calls the native first, with x0..x7 as the caller left them, then
 *             mk8_c10_unsuspend(pool) clears the same bit on the locals 4..min([pool + 0x50], 8)-1 that the F2
 *             mirror (mk8_applet_mirror) suspended.
 *
 * The frame keeps the pool at [sp + 0x10] and the native's x0 at [sp + 0x18]. The caller gets back the native's
 * x0, x19..x29 (the native and the helper are AAPCS functions) and sp, and returns to 0x87B654 through x30; x1..x18
 * and the flags are call-clobbered by the original BL as well. Linked after every other hook object so that no
 * existing stub moves. */
.section .text.hooks,"ax",%progbits

/* 0x87B650: x0 = pool. build.py resolves the `bl` placeholder to main+0x7D6948. */
.balign 4
.global mk8_hook_c10_unsuspend
.type mk8_hook_c10_unsuspend,%function
mk8_hook_c10_unsuspend:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    str x0, [sp, #0x10]
.global mk8_hook_c10_unsuspend_native_bl
mk8_hook_c10_unsuspend_native_bl:
    .word 0x94000000
    str x0, [sp, #0x18]
    ldr x0, [sp, #0x10]
    bl mk8_c10_unsuspend
    ldr x0, [sp, #0x18]
    ldp x29, x30, [sp], #0x20
    ret
.size mk8_hook_c10_unsuspend, . - mk8_hook_c10_unsuspend
