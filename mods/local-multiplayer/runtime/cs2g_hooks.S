/* SPDX-License-Identifier: MIT */
/* CS2-G: one record at the entry of the character-select scene's per-player name setter 0x4B4248(scene, p, sel, arg), whose
 * tail hands 0x4BE204 the L_Name child [[[scene + 0x728] + 0x1F0] + 8p], or 0 when p >= [page + 0x1E8] (see cs2g_guard.c).
 *
 *   0x4B4248  B, the entry the native instruction. mk8_hook_cs2g_lname: p = w1 < 4 replays the displaced word and
 *             resumes at 0x4B424C with every register as at the entry (nothing else is touched; the flags are dead at a
 *             function entry). For p >= 4 it calls mk8_cs2g_lname(x0, w1, x2) with x0..x3 kept in a 0x30-byte frame; 1 returns
 *             to the caller at once (0x4B4248 returns nothing), 0 restores x0..x3, x29 and x30 and runs the native as for
 *             p < 4. The helper is C (AAPCS64: x19..x28 kept) built with -mgeneral-regs-only.
 *
 * Linked after every other object so that no existing stub or helper moves. build.py resolves the `.word 0x14000000`
 * placeholder to its main-relative target. */
#include "cs2g_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* 0x4B4248 (B): x0 = the scene, w1 = p, x2 = sel, w3 = arg. */
.balign 4
.global mk8_hook_cs2g_lname
.type mk8_hook_cs2g_lname,%function
mk8_hook_cs2g_lname:
    cmp w1, #4
    b.lo 1f
    stp x29, x30, [sp, #-0x30]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    stp x2, x3, [sp, #0x20]
    bl mk8_cs2g_lname
    cbnz w0, 2f
    ldp x2, x3, [sp, #0x20]
    ldp x0, x1, [sp, #0x10]
    ldp x29, x30, [sp], #0x30
1:
    .inst MK8_ORIG_4B4248
.global mk8_hook_cs2g_lname_resume
mk8_hook_cs2g_lname_resume:
    .word 0x14000000
2:
    ldp x29, x30, [sp], #0x30
    ret
.size mk8_hook_cs2g_lname, . - mk8_hook_cs2g_lname
