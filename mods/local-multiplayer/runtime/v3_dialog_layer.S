/* SPDX-License-Identifier: MIT */
/* V3-dialog-layer stub (runtime/v3_dialog_layer.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x49D418  the dialog page open 0x49D404 calls a getter here whose result it does not use (x19 = x0 = the page being
 *             opened). mk8_hook_v3dl_open passes x19 to mk8_v3dl_open, which may move a dialog to layer 18 or back to 12,
 *             then tail-branches to the native getter (it takes no argument), so the caller sees the native call's result.
 * The BL site replaces a call, so x0..x18 and the flags are the callee's; the open saved x30 in its prologue. The
 * `.word 0x14000000` placeholder is resolved by build.py to the native getter. */

.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3dl_open
.type mk8_hook_v3dl_open,%function
mk8_hook_v3dl_open:
    stp x29, x30, [sp, #-16]!
    mov x29, sp
    mov x0, x19
    bl mk8_v3dl_open
    ldp x29, x30, [sp], #16
.global mk8_hook_v3dl_open_native_b
mk8_hook_v3dl_open_native_b:
    .word 0x14000000
.size mk8_hook_v3dl_open, .-mk8_hook_v3dl_open
