/* SPDX-License-Identifier: MIT */
/* C12 V2.0b: attach 3D Extra (layer 11) to the ordinary race render owner.
 *
 * 0x3C6BBC is the native instruction during race-scene setup. The caller has already loaded
 * x0 = RLM and x1 = G+0x298. Preserve both, call the displaced selected-layer attach
 * exactly once, preserve its x0 return, then let the guarded C helper bind the Extra
 * vector through native 0x3CCD18 when layer 11 is still unowned.
 *
 * This object is linked after S2 so every earlier hook/helper text offset stays put. */
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_c12_owner
.type mk8_hook_c12_owner,%function
mk8_hook_c12_owner:
    stp x29, x30, [sp, #-0x30]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
.global mk8_hook_c12_owner_native_bl
mk8_hook_c12_owner_native_bl:
    .word 0x94000000
    str x0, [sp, #0x20]
    ldp x0, x1, [sp, #0x10]
    bl mk8_c12_owner_bind
    ldr x0, [sp, #0x20]
    ldp x29, x30, [sp], #0x30
    ret
.size mk8_hook_c12_owner, . - mk8_hook_c12_owner
