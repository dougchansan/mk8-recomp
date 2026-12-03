/* SPDX-License-Identifier: MIT */
/* C12 (fifth 3D view, steps V1 and V2.0): three records, all BL-for-BL wraps of a native call.
 *
 *   hook A  0x3CBD38  the native instruction (x0 = RLM in x19, w1 = 0): the render-layer manager's rect writer, called at the end
 *                     of the layout selection.
 *   hook B  0x3CC5FC  the native instruction (x0 = RLM, w1 = 1): the same writer after the BDC scale changed.
 *   hook C  0x3C46EC  the native instruction (x0 = RLM in x20): the per-frame camera bind, the only caller.
 *
 * A and B run mk8_c12_geometry(RLM, hook) FIRST (it stores geometry entries 4..7 when the guard holds), then call the
 * native with x0..x7 as the caller left them (the frame keeps them; the native reads only x0 and w1). C calls the native
 * first, as the C10 record at 0x87B650 does, and then mk8_c12_frame(RLM), which copies P4's camera into the Extra layer.
 * Every path returns to the caller through the saved x30 with x19..x29 and sp as they were (the natives and the helpers
 * are AAPCS functions); x8..x18 and the flags are call-clobbered by the original BL as well. With four humans (or any
 * guard failure) the helpers only count and write nothing to game memory.
 *
 * Linked after every other hook object so that no existing stub moves. build.py resolves each `bl` placeholder
 * (`.word 0x94000000`) to its main-relative target. */
.section .text.hooks,"ax",%progbits

/* 0x3CBD38: x0 = RLM, w1 = 0. */
.balign 4
.global mk8_hook_c12_a
.type mk8_hook_c12_a,%function
mk8_hook_c12_a:
    stp x29, x30, [sp, #-0x50]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    mov w1, wzr
    bl mk8_c12_geometry
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
.global mk8_hook_c12_a_native_bl
mk8_hook_c12_a_native_bl:
    .word 0x94000000
    ldp x29, x30, [sp], #0x50
    ret
.size mk8_hook_c12_a, . - mk8_hook_c12_a

/* 0x3CC5FC: x0 = RLM, w1 = 1 (the helper is told the hook number in w1). */
.balign 4
.global mk8_hook_c12_b
.type mk8_hook_c12_b,%function
mk8_hook_c12_b:
    stp x29, x30, [sp, #-0x50]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    stp x4, x5, [sp, #0x30]
    stp x6, x7, [sp, #0x40]
    mov w1, #1
    bl mk8_c12_geometry
    ldp x0, x1, [sp, #0x10]
    ldp x2, x3, [sp, #0x20]
    ldp x4, x5, [sp, #0x30]
    ldp x6, x7, [sp, #0x40]
.global mk8_hook_c12_b_native_bl
mk8_hook_c12_b_native_bl:
    .word 0x94000000
    ldp x29, x30, [sp], #0x50
    ret
.size mk8_hook_c12_b, . - mk8_hook_c12_b

/* 0x3C46EC: x0 = RLM. The frame keeps the RLM at [sp + 0x10] and the native's x0 at [sp + 0x18]. */
.balign 4
.global mk8_hook_c12_frame
.type mk8_hook_c12_frame,%function
mk8_hook_c12_frame:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    str x0, [sp, #0x10]
.global mk8_hook_c12_frame_native_bl
mk8_hook_c12_frame_native_bl:
    .word 0x94000000
    str x0, [sp, #0x18]
    ldr x0, [sp, #0x10]
    bl mk8_c12_frame
    ldr x0, [sp, #0x18]
    ldp x29, x30, [sp], #0x20
    ret
.size mk8_hook_c12_frame, . - mk8_hook_c12_frame
