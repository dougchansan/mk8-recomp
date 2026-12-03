/* SPDX-License-Identifier: MIT */
/* S2 (P5 picks and confirms its own character): twelve records whose stubs reach the C helpers of s2_pick.c, and S2-D's two
 * records (the decide, at the end of the file).
 *
 * Getter reroutes (BL-for-BL wraps of the native instruction, w0 = the player index p, the getter's only argument):
 *   0x8C46A8  Hotkey::Update (x19 = the Hotkey, w20 = p)              mk8_hook_s2_desc_hk
 *   0x8C527C  Button::Update (x19 = the Button, w20 = p)              mk8_hook_s2_desc_btn
 *   0x8C4AA0  touch helper 0x8C4A74 (x19 = the Button, w0 = w1 = p)   mk8_hook_s2_desc_btn
 *   0x8C4DF0  touch helper 0x8C4DC4 (x19 = the Button, w0 = w1 = p)   mk8_hook_s2_desc_btn
 *   0x4BBC7C  scene handler 0x4BBBAC (w0 = [ev + 0x2C], x19 = the event, x20 = the scene)   mk8_hook_s2_desc_ev
 * p outside 4..7 tail-branches to the native getter with x0, x30 and the frame as the caller left them (the trigger sites at
 * once, in three instructions; the handler site calls the tap first because every event is counted). For 4..7 the helper
 * returns the sidecar descriptor or 0, and 0 restores w0 and tail-branches to the native as well.
 *
 * 0x8C472C  the native instruction (IsSelected(pane, p), x0 = the pane, w1 = p)      mk8_hook_s2_isel: the sidecar row answers for 4..7.
 * 0x4BC4DC  the native instruction (x0 = scene, x1 = the record, x19 = the event)     mk8_hook_s2_push: skipped for p >= 4 when the
 *           record is player 1's (scene + 0x660..0x700); the record scene + 0x248 and p < 4 tail-branch to the native.
 * 0x4BC124  the native instruction (w0 = p), 0x4BC554 the native instruction and 0x4BC574 the native instruction (w1 = p): mk8_hook_s2_guard_*, skipped
 *           and counted for p >= 4 (x20 = the scene of 0x4BBBAC), tail-branch to the native otherwise.
 * 0x8CC970  the native instruction (the poll wrapper, x0 = the manager)   mk8_hook_s2_poll: R outside 5..8 tail-branches to the native
 *           untouched; otherwise the native runs as a call, then mk8_s2_post_poll(manager) sends the hover events.
 * 0x8C074C  the entry of the cursor update the native instruction (x0 = the manager, w1 = p)   mk8_hook_s2_curtick: p < 4
 *           replays the displaced word and resumes at 0x8C0750; p >= 4 asks mk8_s2_curtick whether to skip the native body.
 * S2-D, the decide (BL-for-BL, both tail-branch to the native whenever the helper does not serve):
 * 0x8C4660  the native instruction (the p = 4 pane gate of Hotkey::UpdateAll, x0 = the pane, w1 = 4, x19 = the Hotkey)   mk8_hook_s2d_gate
 * 0x435A84  the native instruction (the row lock of Cell::Decide, x0 = the manager, w1 = p, x20 = the cell)               mk8_hook_s2d_lock
 *
 * Every BL site is inside a function that saved x30 in its prologue (0x8C4688, 0x8C525C, 0x8C4A74, 0x8C4DC4, 0x4BBBAC and 0x8CC8A0
 * store it), the original BL clobbers x0..x18 and the flags anyway, and the stubs use x16 and x17 only before their frame. The
 * `.word 0x14000000` (b) and `.word 0x94000000` (bl) placeholders are resolved by build.py to their main-relative targets.
 * This object is linked after every other hook object so that no existing stub moves. */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* w0 = p, x19 = the object (Hotkey or Button): x1 = x19, w2 = the site number. */
.macro MK8_S2_DESC name, site
.balign 4
.global \name
.type \name,%function
\name:
    sub w16, w0, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x19
    mov w2, #\site
    bl mk8_s2_desc
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global \name\()_native_b
\name\()_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size \name, . - \name
.endm

MK8_S2_DESC mk8_hook_s2_desc_hk, 0
MK8_S2_DESC mk8_hook_s2_desc_btn, 1

/* 0x4BBC7C: w0 = p, x19 = the event, x20 = the scene. Every event goes through the tap. */
.balign 4
.global mk8_hook_s2_desc_ev
.type mk8_hook_s2_desc_ev,%function
mk8_hook_s2_desc_ev:
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
    mov x1, x19
    mov x2, x20
    bl mk8_s2_desc_ev
    cbnz x0, 2f
    ldr x0, [sp, #16]
    ldp x29, x30, [sp], #32
.global mk8_hook_s2_desc_ev_native_b
mk8_hook_s2_desc_ev_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_s2_desc_ev, . - mk8_hook_s2_desc_ev

/* 0x8C472C: x0 = the pane, w1 = p. mk8_s2_isel returns 0 (native), 1 (false) or 2 (true). */
.balign 4
.global mk8_hook_s2_isel
.type mk8_hook_s2_isel,%function
mk8_hook_s2_isel:
    sub w16, w1, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    bl mk8_s2_isel
    cbz w0, 3f
    sub w0, w0, #1
    ldp x29, x30, [sp], #32
    ret
3:
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_s2_isel_native_b
mk8_hook_s2_isel_native_b:
    .word 0x14000000
.size mk8_hook_s2_isel, . - mk8_hook_s2_isel

/* 0x4BC4DC: x0 = the scene, x1 = the record, x19 = the event (valid unless the record is scene + 0x248, tested first). */
.balign 4
.global mk8_hook_s2_push
.type mk8_hook_s2_push,%function
mk8_hook_s2_push:
    add x16, x0, #0x248
    cmp x1, x16
    b.eq 1f
    ldr w16, [x19, #0x2c]
    sub w16, w16, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    mov x2, x19
    bl mk8_s2_push
    cbnz w0, 2f
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_s2_push_native_b
mk8_hook_s2_push_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_s2_push, . - mk8_hook_s2_push

/* The three guards: `preg` holds p; x0..x2 are kept for the native call; x20 = the scene of 0x4BBBAC. */
.macro MK8_S2_GUARD name, preg, which
.balign 4
.global \name
.type \name,%function
\name:
    sub w16, \preg, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-48]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    str x2, [sp, #32]
    mov w3, \preg
    mov w0, w3
    mov x1, x20
    mov w2, #\which
    bl mk8_s2_guard
    cbnz w0, 2f
    ldp x0, x1, [sp, #16]
    ldr x2, [sp, #32]
    ldp x29, x30, [sp], #48
1:
.global \name\()_native_b
\name\()_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #48
    ret
.size \name, . - \name
.endm

MK8_S2_GUARD mk8_hook_s2_guard_420274, w0, 0
MK8_S2_GUARD mk8_hook_s2_guard_13d234, w1, 1
MK8_S2_GUARD mk8_hook_s2_guard_13d2bc, w1, 1

/* 0x8CC970: x0 = the manager. R (= [mk8_global_owner + 0x1FA4]) outside 5..8 is a plain tail branch to the native. */
.balign 4
.global mk8_hook_s2_poll
.type mk8_hook_s2_poll,%function
mk8_hook_s2_poll:
    adr x16, mk8_global_owner
    ldr x16, [x16]
    cbz x16, 1f
    ldr w16, [x16, #0x1fa4]
    sub w16, w16, #5
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    str x0, [sp, #16]
.global mk8_hook_s2_poll_native_bl
mk8_hook_s2_poll_native_bl:
    .word 0x94000000
    ldr x0, [sp, #16]
    bl mk8_s2_post_poll
    ldp x29, x30, [sp], #32
    ret
1:
.global mk8_hook_s2_poll_native_b
mk8_hook_s2_poll_native_b:
    .word 0x14000000
.size mk8_hook_s2_poll, . - mk8_hook_s2_poll

/* 0x8C074C, the entry: x0 = the manager, w1 = p. p < 4 replays the displaced the native instruction and resumes at 0x8C0750
 * with nothing else touched (the flags are dead at a function entry). */
.balign 4
.global mk8_hook_s2_curtick
.type mk8_hook_s2_curtick,%function
mk8_hook_s2_curtick:
    cmp w1, #4
    b.lo 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    bl mk8_s2_curtick
    cbnz w0, 2f
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
1:
    .inst MK8_ORIG_8C074C
.global mk8_hook_s2_curtick_resume
mk8_hook_s2_curtick_resume:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_s2_curtick, . - mk8_hook_s2_curtick

/* S2-D, 0x8C4660 inside Hotkey::UpdateAll 0x8C454C: x0 = the pane [hk + 0x18], w1 = 4, x19 = the Hotkey, LR = 0x8C4664 (`tbz w0, #0,
 * 0x8C467C`). After the site only x19 (and x29, x30 and sp, restored from the frame of 0x8C454C) are live: the true path pops the
 * frame and branches to Hotkey::Update(hk, 4) with x0, w1 and x19 set again, the false path returns. R (= [mk8_global_owner + 0x1FA4])
 * outside 5..8 is a plain tail branch to the native (four humans: nothing of S2 is touched). mk8_s2d_gate returns 0 (not served: x0 and
 * w1 back, tail branch to the native 0x8BE5E4), 1 (served, false) or 2 (served, true); w0 is 0 or 1 on return, for the `tbz`. */
.balign 4
.global mk8_hook_s2d_gate
.type mk8_hook_s2d_gate,%function
mk8_hook_s2d_gate:
    adr x16, mk8_global_owner
    ldr x16, [x16]
    cbz x16, 1f
    ldr w16, [x16, #0x1fa4]
    sub w16, w16, #5
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    mov x1, x19
    bl mk8_s2d_gate
    cbz w0, 3f
    sub w0, w0, #1
    ldp x29, x30, [sp], #32
    ret
3:
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_s2d_gate_native_b
mk8_hook_s2d_gate_native_b:
    .word 0x14000000
.size mk8_hook_s2d_gate, . - mk8_hook_s2d_gate

/* S2-D, 0x435A84 inside Cell::Decide 0x435A34: x0 = the manager [cell + 0x90] (not null), w1 = p (not -1), x19 = the source event, x20 =
 * the cell, LR = 0x435A88. After the site only x19, x20 (and x29, x30 and sp) are live. p outside 4..7 is a plain tail branch to the
 * native 0x8C04B8. Otherwise mk8_s2d_lock(mgr, p, cell) returns 1 (the sidecar row was locked: return to 0x435A88, w0 is dead) or 0
 * (x0 and w1 back, tail branch to the native). */
.balign 4
.global mk8_hook_s2d_lock
.type mk8_hook_s2d_lock,%function
mk8_hook_s2d_lock:
    sub w16, w1, #4
    cmp w16, #3
    b.hi 1f
    stp x29, x30, [sp, #-32]!
    mov x29, sp
    stp x0, x1, [sp, #16]
    mov x2, x20
    bl mk8_s2d_lock
    cbnz w0, 2f
    ldp x0, x1, [sp, #16]
    ldp x29, x30, [sp], #32
1:
.global mk8_hook_s2d_lock_native_b
mk8_hook_s2d_lock_native_b:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #32
    ret
.size mk8_hook_s2d_lock, . - mk8_hook_s2d_lock
