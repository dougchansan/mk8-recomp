/* SPDX-License-Identifier: MIT */
/* CS2: the 5..8 player character select laid out as the Switch 2 build does it. Five records in the layout-name picker
 * 0x4BE6E8 and the layout loader 0x4BE764 of the character-select parts page; each stub reaches a C helper of cs2_chara.c and
 * returns exactly the native value when R = [mk8_global_owner + 0x1FA4] <= 4 (or the owner is missing, or R > 8).
 *
 *   0x4BE6E8  B, the picker entry the native instruction. mk8_hook_cs2_pick: x0 = mk8_cs2_pick(scene) is a module
 *             string (mn_Page_Lyt_CharaParts_6pl / _8pl) for the Multi scene (id 0x16) with R 5..6 / 7..8, returned at once;
 *             otherwise 0 and the native runs (the displaced word, then 0x4BE6EC) with x0..x18, x29, x30 and NZCV as at the
 *             entry. The picker is a leaf (no frame, x30 is the caller's).
 *   0x4BE8EC  BL, the native instruction on the Multi branch of the loader: w20 = mk8_cs2_count(scene) (4, 6 or 8), the
 *             per-player child count N that sizes the L_Entry/L_Name arrays (0x60B930(.., N, 0, 8)) and drives every loop.
 *   0x4BEBC0  BL, the native instruction of the L_Name facing toggle (natively only n == 2 or 4): w8 = mk8_cs2_name(scene,
 *             N) is the native `N & 7` for N <= 4; for N 6/8 the helper alternates 1.0/0 over all N L_Name children itself (as
 *             the Switch 2 loader 0x568E20 does with 0xB301E0) and returns 0, so the native block is skipped.
 *   0x4BECE4  BL, the native instruction of the L_CameraPlay loop guard (`id - 0x14 < 3`): w8 = mk8_cs2_camera(w8, N)
 *             is the native id - 0x14 for N <= 4 and 3 (the loop is skipped) for N > 4: the 6pl/8pl layouts have no
 *             L_CameraPlay panes, so FindPane would hand 0x8BE388 a null pane.
 *   0x4BED74  BL, the native instruction of the child mask [scene + 0x1A8]: w8 = mk8_cs2_mask(w8, N) is the native
 *             w8 | 0xF for N <= 4 and w8 | (1 << N) - 1 for N > 4.
 *
 * The loader 0x4BE764 saves x30 in its prologue (0x4BE780) and every BL site is followed by a BL or the epilogue before x30
 * is read, so x30 = site + 4 is dead there. Every stub keeps x0..x18 (except the one result register), x19..x29, sp and
 * NZCV: a 0xB0-byte frame holds x29, x30, x0..x18 and NZCV around the helper. The helpers are built with
 * -mgeneral-regs-only. The name helper's N > 4 path calls the native 0x8BD8D8 through mk8_cs2_name_call (s0 = 1.0 or 0, as
 * the native toggle block does at this point, where no caller-saved SIMD register is live).
 *
 * Linked after every other object so that no existing stub or helper moves. build.py resolves the `.word 0x14000000`
 * placeholder to its main-relative target. */
#include "cs2_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.macro CS2_SAVE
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
.endm

.macro CS2_RESTORE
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
.endm

/* 0x4BE6E8 (B): x0 = the scene. */
.balign 4
.global mk8_hook_cs2_pick
.type mk8_hook_cs2_pick,%function
mk8_hook_cs2_pick:
    CS2_SAVE
    bl mk8_cs2_pick
    cbz x0, 1f
    str x0, [sp, #0x10]
    CS2_RESTORE
    ret
1:
    CS2_RESTORE
    .inst MK8_ORIG_4BE6E8
.global mk8_hook_cs2_pick_resume
mk8_hook_cs2_pick_resume:
    .word 0x14000000
.size mk8_hook_cs2_pick, . - mk8_hook_cs2_pick

/* 0x4BE8EC (BL): x19 = the scene; w20 = N. */
.balign 4
.global mk8_hook_cs2_count
.type mk8_hook_cs2_count,%function
mk8_hook_cs2_count:
    CS2_SAVE
    mov x0, x19
    bl mk8_cs2_count
    mov w20, w0
    CS2_RESTORE
    ret
.size mk8_hook_cs2_count, . - mk8_hook_cs2_count

/* 0x4BEBC0 (BL): x19 = the scene, w20 = N; w8 = the toggle selector. */
.balign 4
.global mk8_hook_cs2_name
.type mk8_hook_cs2_name,%function
mk8_hook_cs2_name:
    CS2_SAVE
    mov x0, x19
    mov w1, w20
    bl mk8_cs2_name
    mov w0, w0
    str x0, [sp, #0x50]
    CS2_RESTORE
    ret
.size mk8_hook_cs2_name, . - mk8_hook_cs2_name

/* 0x4BECE4 (BL): w8 = the scene id, w20 = N; w8 = the loop guard value. */
.balign 4
.global mk8_hook_cs2_camera
.type mk8_hook_cs2_camera,%function
mk8_hook_cs2_camera:
    CS2_SAVE
    mov w0, w8
    mov w1, w20
    bl mk8_cs2_camera
    mov w0, w0
    str x0, [sp, #0x50]
    CS2_RESTORE
    ret
.size mk8_hook_cs2_camera, . - mk8_hook_cs2_camera

/* 0x4BED74 (BL): w8 = the mask so far, w20 = N; w8 = the mask with the N child bits. */
.balign 4
.global mk8_hook_cs2_mask
.type mk8_hook_cs2_mask,%function
mk8_hook_cs2_mask:
    CS2_SAVE
    mov w0, w8
    mov w1, w20
    bl mk8_cs2_mask
    mov w0, w0
    str x0, [sp, #0x50]
    CS2_RESTORE
    ret
.size mk8_hook_cs2_mask, . - mk8_hook_cs2_mask

/* mk8_cs2_name_call(pane, on, function): function(pane, 0) with s0 = 1.0 (on) or 0.0, the float argument of 0x8BD8D8. */
.balign 4
.global mk8_cs2_name_call
.type mk8_cs2_name_call,%function
mk8_cs2_name_call:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    fmov s0, wzr
    cbz w1, 1f
    fmov s0, #1.0
1:
    mov w1, wzr
    blr x2
    ldp x29, x30, [sp], #0x10
    ret
.size mk8_cs2_name_call, . - mk8_cs2_name_call
