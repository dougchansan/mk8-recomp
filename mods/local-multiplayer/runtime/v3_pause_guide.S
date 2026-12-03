/* SPDX-License-Identifier: MIT */
/* Pause guide Stage B: one help panel per player for 5..8 players on the Ounce pause page.
 * Every hook is a BL that replaces one instruction, replays it, and acts only when
 * mk8_v3pg[0] (set by v3_pause_page.c when it chose the Ounce page) is non-zero.
 * Each preserves NZCV and every register it touches except the BL's own x30
 * (the hooked functions saved LR in their prologues and never use x16/x17/x30).
 *
 *  0x53D1E4  guide count -> the human count
 *  0x53D210  guide part name -> L_SwitchBtns8pl_0N (create path)
 *  0x53D4E8  same, hide path (players >= count)
 *  0x53D504  loop bound -> 8
 *  0x51BAD4  SingleMultiChange frame -> 2 (5..6 players, 3x2) or 3 (7..8, 4x2)
 *  0x51C200  guide child ownership mask: 1<<player for players 4..7
 *  0x53E27C  after the pause init's player loop (players 0..3): in multiplayer
 *                                 ([page+0x51D]) set page+0x1A8 bits 4..n-1, the scene gate of
 *                                 0x8CAB48, as the loop does for players who did not pause; and
 *                                 record the page (mk8_v3pg[14..15], also set by the count hook)
 * mk8_v3pg[0] is cleared when the selector returns any page but Sg (v3_pause_page.c). It is not cleared at
 * the selector's entry (the pause page calls that virtual again mid-race through its tbnz path) nor in
 * mk8_v3w_close (that walk runs during the race too); both were measured to drop the flag before the first
 * pause. Instead the count hook records the Ounce page (mk8_v3pg[14..15]) and the mask, gate and descriptor
 * hooks act only on children of that page, so a flag left over from an earlier race touches nothing else.
 */
#include "orig_words.h"
.section .rodata.v3pg,"a",%progbits
.balign 32
mk8_v3pg_names:
    .asciz "L_SwitchBtns8pl_00"
    .balign 32
    .asciz "L_SwitchBtns8pl_01"
    .balign 32
    .asciz "L_SwitchBtns8pl_02"
    .balign 32
    .asciz "L_SwitchBtns8pl_03"
    .balign 32
    .asciz "L_SwitchBtns8pl_04"
    .balign 32
    .asciz "L_SwitchBtns8pl_05"
    .balign 32
    .asciz "L_SwitchBtns8pl_06"
    .balign 32
    .asciz "L_SwitchBtns8pl_07"

.section .text.hooks,"ax",%progbits

.macro V3PG_LOAD_N        /* x16 = &mk8_v3pg, w17 = mk8_v3pg[0]; flags untouched */
    adrp x16, mk8_v3pg
    add x16, x16, :lo12:mk8_v3pg
    ldr w17, [x16]
.endm


.balign 4
.global mk8_hook_v3pg_count
.type mk8_hook_v3pg_count,%function
mk8_hook_v3pg_count:
    .inst MK8_ORIG_53D1E4
    stp x16, x17, [sp, #-16]!
    V3PG_LOAD_N
    str w27, [x16, #8]
    cbz w17, 1f
    mov w27, w17
    str x19, [x16, #56]         /* mk8_v3pg[14..15] = this Ounce pause page (x19 in 0x53D120..0x53D50C) */
1:  ldp x16, x17, [sp], #16
    ret
.size mk8_hook_v3pg_count, .-mk8_hook_v3pg_count

.balign 4
.global mk8_hook_v3pg_name
.type mk8_hook_v3pg_name,%function
mk8_hook_v3pg_name:
    .inst MK8_ORIG_53D210          /* the caller's sp: BL does not move it */
    stp x16, x17, [sp, #-16]!
    V3PG_LOAD_N
    cbz w17, 1f
    ldr w17, [x16, #12]
    add w17, w17, #1
    str w17, [x16, #12]
    adrp x16, mk8_v3pg_names
    add x16, x16, :lo12:mk8_v3pg_names
    and w17, w23, #7            /* w23 = player 0..7; and/add leave NZCV alone */
    add x8, x16, x17, lsl #5
1:  ldp x16, x17, [sp], #16
    ret
.size mk8_hook_v3pg_name, .-mk8_hook_v3pg_name

.balign 4
.global mk8_hook_v3pg_loop
.type mk8_hook_v3pg_loop,%function
mk8_hook_v3pg_loop:             /* sets the flags for the native b.ne */
    stp x16, x17, [sp, #-16]!
    V3PG_LOAD_N
    mov w16, #4
    cbz w17, 1f
    mov w16, #8
1:  cmp w23, w16
    ldp x16, x17, [sp], #16
    ret
.size mk8_hook_v3pg_loop, .-mk8_hook_v3pg_loop

.balign 4
.global mk8_hook_v3pg_frame
.type mk8_hook_v3pg_frame,%function
mk8_hook_v3pg_frame:
    .inst MK8_ORIG_51BAD4
    stp x16, x17, [sp, #-32]!
    mrs x17, nzcv
    str x17, [sp, #16]
    V3PG_LOAD_N
    cbz w17, 1f
    fmov s0, #2.0
    cmp w17, #6
    b.ls 2f
    fmov s0, #3.0
2:  ldr w17, [x16, #16]
    add w17, w17, #1
    str w17, [x16, #16]
1:  ldr x17, [sp, #16]
    msr nzcv, x17
    ldp x16, x17, [sp], #32
    ret
.size mk8_hook_v3pg_frame, .-mk8_hook_v3pg_frame

.balign 4
.global mk8_hook_v3pg_mask
.type mk8_hook_v3pg_mask,%function
mk8_hook_v3pg_mask:             /* x19 = guide child: +0xC8 player, +0x88 ownership mask */
    .inst MK8_ORIG_51C200
    stp x16, x17, [sp, #-32]!
    str x15, [sp, #16]
    mrs x15, nzcv
    V3PG_LOAD_N
    cbz w17, 1f
    ldr x17, [x16, #56]         /* only children of the recorded Ounce pause page: */
    ldr x16, [x19, #0x50]       /* the child's scene (its pane +0x20), as 0x8BE5E4 reads it */
    cmp x16, x17
    b.ne 1f
    ldr w17, [x19, #0xc8]
    sub w17, w17, #4
    cmp w17, #3
    b.hi 1f                     /* players 0..3 keep the native bits */
    add w17, w17, #4
    mov w16, #1
    lsl w16, w16, w17           /* 1 << player */
    ldr w17, [x19, #0x88]
    and w17, w17, #0xffffff00
    orr w17, w17, w16
    str w17, [x19, #0x88]
    adrp x16, mk8_v3pg
    add x16, x16, :lo12:mk8_v3pg
    ldr w17, [x16, #20]
    add w17, w17, #1
    str w17, [x16, #20]
1:  msr nzcv, x15
    ldr x15, [sp, #16]
    ldp x16, x17, [sp], #32
    ret
.size mk8_hook_v3pg_mask, .-mk8_hook_v3pg_mask

.balign 4
.global mk8_hook_v3pg_bits
.type mk8_hook_v3pg_bits,%function
mk8_hook_v3pg_bits:             /* x19 = the pause page; w8 is set below, as the replaced mov did */
    stp x16, x17, [sp, #-32]!
    str x15, [sp, #16]
    mrs x15, nzcv
    V3PG_LOAD_N
    cbz w17, 1f
    ldrb w8, [x19, #0x51d]
    cbz w8, 1f
    mov w8, #1
    lsl w8, w8, w17             /* 1 << n */
    sub w8, w8, #0x10           /* bits 4..n-1 */
    ldr w17, [x19, #0x1a8]
    orr w17, w17, w8
    str w17, [x19, #0x1a8]
    str w17, [x16, #36]
    str x19, [x16, #56]         /* mk8_v3pg[14..15] = this pause page (the guide panes' scene) */
    ldr w17, [x16, #32]
    add w17, w17, #1
    str w17, [x16, #32]
1:  mov w8, #3
    msr nzcv, x15
    ldr x15, [sp, #16]
    ldp x16, x17, [sp], #32
    ret
.size mk8_hook_v3pg_bits, .-mk8_hook_v3pg_bits
