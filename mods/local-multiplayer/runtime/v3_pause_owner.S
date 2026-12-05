/* SPDX-License-Identifier: MIT */
/* V3-pause-owner stubs (runtime/v3_pause_owner.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x53E06C  owner decrement of the pause page open 0x53DF34 (x19 = the pause page, x20 = the race page, w10 = owner after
 *             the replayed instruction; x8 is dead until 0x53E084 reloads it). mk8_hook_v3po_owner: owner 4..7 with both
 *             switches clear records the real owner, the page, its vptr and the race page in mk8_v3po, sets the proxy and
 *             hands the menu to slot k = owner & 3 (w10 = k); any other owner, or a switch set, clears the proxy. Uses x15,
 *             x16 and x17 only, all saved, and keeps NZCV.
 *   0x8C0660  descriptor read of the cursor poll 0x8C05F4 (w0 = p, x20 = the manager, x21 = its scene). mk8_hook_v3po_poll:
 *             with the proxy clear it tail-branches to the native getter at once; else mk8_v3po_poll may answer, and 0
 *             restores w0 and tail-branches to the native getter.
 *   0x8C46A8  Hotkey::Update's descriptor read (x19 = the Hotkey, w0 = p), re-pointed from S2's mk8_hook_s2_desc_hk.
 *             mk8_hook_v3po_desc_hk asks mk8_v3po_desc for p = 4..7 always (Stage 1 B) and for p = 0..3 while the proxy is
 *             active (Stage 2); every other call, and every 0 answer, branches to S2's stub with w0, x19, x30 and sp as the
 *             caller left them.
 *   0x8C527C, 0x8C4AA0, 0x8C4DF0  the Button reads (x19 = the Button), re-pointed from S2's mk8_hook_s2_desc_btn.
 *             mk8_hook_v3po_desc_btn asks mk8_v3po_desc for p = 0..3 only while the proxy is active, else S2's stub.
 *   0x49DE38  the B cancel descriptor read of the dialog page's input virtual (x19 = the dialog, w0 = its owner [dlg + 0x1E4]).
 *             mk8_hook_v3po_dlgb: with the proxy clear it tail-branches to the native getter at once; else mk8_v3po_dlgb may
 *             answer for the pause page's Quit dialog, and 0 restores w0 and tail-branches to the native getter.
 * Every BL site replaces a call, so x0..x18 and the flags are the callee's; the hooked functions saved x30 in their
 * prologues. The `.word 0x14000000` placeholders are resolved by build.py to the native getter. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3po_owner
.type mk8_hook_v3po_owner,%function
mk8_hook_v3po_owner:
    .inst MK8_ORIG_53E06C
    stp x16, x17, [sp, #-32]!
    str x15, [sp, #16]
    mrs x15, nzcv
    adrp x16, mk8_v3po_off
    ldr w17, [x16, :lo12:mk8_v3po_off]
    cbnz w17, 9f
    adrp x16, mk8_v3w_off
    ldr w17, [x16, :lo12:mk8_v3w_off]
    cbnz w17, 9f
    adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    and w17, w10, #0xff
    str w17, [x16, #0x40]       /* last_owner */
    sub w17, w17, #4
    cmp w17, #3
    b.ls 7f                     /* owner 4..7: proxy */
    str wzr, [x16, #0x0c]       /* owner 0..3 (or anything else): no proxy */
    ldr w17, [x16, #0x34]
    add w17, w17, #1
    str w17, [x16, #0x34]       /* opens_native */
    b 1f
7:  add w17, w17, #4
    str w17, [x16, #0x28]       /* real owner 4..7 */
    and w17, w17, #3
    str w17, [x16, #0x2c]       /* proxy slot k */
    str x19, [x16, #0x10]       /* the pause page */
    ldr x17, [x19]
    str x17, [x16, #0x18]       /* its vptr */
    str x20, [x16, #0x20]       /* the race page */
    ldr w17, [x16, #0x30]
    add w17, w17, #1
    str w17, [x16, #0x30]       /* opens_proxy */
    mov w17, #1
    str w17, [x16, #0x0c]       /* active */
    and w10, w10, #3            /* the menu belongs to slot k */
    b 1f
9:  adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    str wzr, [x16, #0x0c]
    mov w17, #-1
    str w17, [x16, #0x40]
1:  msr nzcv, x15
    ldr x15, [sp, #16]
    ldp x16, x17, [sp], #32
    ret
.size mk8_hook_v3po_owner, .-mk8_hook_v3po_owner

.balign 4
.global mk8_hook_v3po_poll
.type mk8_hook_v3po_poll,%function
mk8_hook_v3po_poll:
    adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    ldr w17, [x16, #0x0c]
    cbz w17, 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x20
    mov x2, x21
    bl mk8_v3po_poll
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_v3po_poll_native_b
mk8_hook_v3po_poll_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_v3po_poll, .-mk8_hook_v3po_poll

.balign 4
.global mk8_hook_v3po_desc_hk
.type mk8_hook_v3po_desc_hk,%function
mk8_hook_v3po_desc_hk:
    sub w16, w0, #4
    cmp w16, #3
    b.ls 3f                     /* p = 4..7: the race page's Hotkey (Stage 1 B) */
    adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    ldr w17, [x16, #0x0c]
    cbz w17, 1f
3:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x19
    mov w2, #0
    bl mk8_v3po_desc
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
1:
    b mk8_hook_s2_desc_hk
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_v3po_desc_hk, .-mk8_hook_v3po_desc_hk

.balign 4
.global mk8_hook_v3po_desc_btn
.type mk8_hook_v3po_desc_btn,%function
mk8_hook_v3po_desc_btn:
    tst w0, #0xfffffffc
    b.ne 1f                     /* p >= 4: S2's stub */
    adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    ldr w17, [x16, #0x0c]
    cbz w17, 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x19
    mov w2, #1
    bl mk8_v3po_desc
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
1:
    b mk8_hook_s2_desc_btn
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_v3po_desc_btn, .-mk8_hook_v3po_desc_btn

.balign 4
.global mk8_hook_v3po_dlgb
.type mk8_hook_v3po_dlgb,%function
mk8_hook_v3po_dlgb:
    adrp x16, mk8_v3po
    add x16, x16, :lo12:mk8_v3po
    ldr w17, [x16, #0x0c]
    cbz w17, 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x19
    bl mk8_v3po_dlgb
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_v3po_dlgb_native_b
mk8_hook_v3po_dlgb_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_v3po_dlgb, .-mk8_hook_v3po_dlgb
