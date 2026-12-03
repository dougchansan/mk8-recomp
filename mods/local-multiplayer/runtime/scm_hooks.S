/* SPDX-License-Identifier: MIT */
/* SCM: the 5..8 player character-select scenes registered, initialised and selected as the Switch 2 build does it (see
 * scm_scenes.c). Every stub is reached by a BL that replaces one instruction; each site's function saves x30 in its prologue
 * and x30 is dead at the site (the next read is the epilogue's reload or a later BL). Apart from the two registration stubs,
 * which replace a call (the native instruction, so the caller-saved registers and NZCV are dead there) and return its x0, every stub
 * keeps x0..x18 (except its one result register), x19..x29, sp and NZCV in a 0xB0-byte frame around a C helper (AAPCS64,
 * -mgeneral-regs-only), and writes the result exactly as the replaced 32-bit instruction would (upper half zero).
 *
 *   0x404C04, 0x404DE4  the native instruction after CharaList3 / Parts M4 in the bulk registrar 0x4044FC (x19 = owner, w20 = seq):
 *                       x0 = mk8_scm_register_a / _b(owner, seq).
 *   0x4BCB2C            the native instruction in the CharaM4 init 0x4BCB18 (x19 = the scene): w8 = mk8_scm_chara_lyt(x19).
 *   selectors           the native instruction (w8 = 0x2D, flags of `cmp mode, #2`) at 0x4B0F38, 0x4CBA08, 0x4CBB6C;
 *                       the native instruction at 0x4CCC5C; the native instruction at 0x495BD0, 0x4B89C0, 0x4CDEC4:
 *                       w8 = mk8_scm_select(native answer, site).
 *   id ranges           `sub wD, wS, #base` at fourteen sites: wD = mk8_scm_range(wS, base, site); the native instruction at
 *                       0x4BE78C (the Lyt loader's self id): w8 = mk8_scm_range([x19 + 0xE8], 0, 14).
 *
 * Linked after every other object so that no existing stub or helper moves. */
#include "scm_layout.h"

.section .text.hooks,"ax",%progbits

.macro SCM_SAVE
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

.macro SCM_RESTORE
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

/* w0 = wN as it was at the site: x0..x18 from the frame (x9 holds NZCV by now), x19..x28 directly. */
.macro SCM_GETW n
.if \n < 19
    ldr w0, [sp, #(0x10 + 8 * \n)]
.else
    mov w0, w\n
.endif
.endm

/* wN = w0 as a 32-bit write: into the frame for x0..x18 (restored below), directly for x19..x28 (not restored). */
.macro SCM_PUTW n
.if \n < 19
    mov w0, w0
    str x0, [sp, #(0x10 + 8 * \n)]
.else
    mov w\n, w0
.endif
.endm

.macro SCM_REG name, helper
.balign 4
.global \name
.type \name,%function
\name:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x0, x19
    mov w1, w20
    bl \helper
    ldp x29, x30, [sp], #0x10
    ret
.size \name, . - \name
.endm

/* cinc form: w8 = 0x2D at the site and the flags are those of `cmp mode, #2`; the native answer is cinc(w8, ne). */
.macro SCM_SEL_CINC name, site
.balign 4
.global \name
.type \name,%function
\name:
    SCM_SAVE
    SCM_GETW 8
    cinc w0, w0, ne
    mov w1, #\site
    bl mk8_scm_select
    SCM_PUTW 8
    SCM_RESTORE
    ret
.size \name, . - \name
.endm

/* mov form: the native answer is the literal. */
.macro SCM_SEL_MOV name, id, site
.balign 4
.global \name
.type \name,%function
\name:
    SCM_SAVE
    mov w0, #\id
    mov w1, #\site
    bl mk8_scm_select
    SCM_PUTW 8
    SCM_RESTORE
    ret
.size \name, . - \name
.endm

.macro SCM_RANGE name, rd, rs, base, site
.balign 4
.global \name
.type \name,%function
\name:
    SCM_SAVE
    SCM_GETW \rs
    mov w1, #\base
    mov w2, #\site
    bl mk8_scm_range
    SCM_PUTW \rd
    SCM_RESTORE
    ret
.size \name, . - \name
.endm

SCM_REG mk8_hook_scm_reg_a, mk8_scm_register_a
SCM_REG mk8_hook_scm_reg_b, mk8_scm_register_b

/* 0x4BCB2C: x19 = the CharaM4-class scene being initialised. */
.balign 4
.global mk8_hook_scm_chara_lyt
.type mk8_hook_scm_chara_lyt,%function
mk8_hook_scm_chara_lyt:
    SCM_SAVE
    mov x0, x19
    bl mk8_scm_chara_lyt
    SCM_PUTW 8
    SCM_RESTORE
    ret
.size mk8_hook_scm_chara_lyt, . - mk8_hook_scm_chara_lyt

SCM_SEL_CINC mk8_hook_scm_sel_0, 0      /* 0x4B0F38 (Chara, fn 0x4B0CB4, read at 0x4B0F2C) */
SCM_SEL_CINC mk8_hook_scm_sel_1, 1      /* 0x4CBA08 (Chara, fn 0x4CB754, read at 0x4CB9F8) */
SCM_SEL_CINC mk8_hook_scm_sel_2, 2      /* 0x4CBB6C (Chara, fn 0x4CB754, read at 0x4CBB5C) */
SCM_SEL_MOV mk8_hook_scm_sel_3, 0x2e, 3 /* 0x4CCC5C (Chara, fn 0x4CCB78, read at 0x4CCC34) */
SCM_SEL_MOV mk8_hook_scm_sel_4, 0x31, 4 /* 0x495BD0 (Parts, fn 0x49575C, read at 0x495B0C) */
SCM_SEL_MOV mk8_hook_scm_sel_5, 0x31, 5 /* 0x4B89C0 (Parts, fn 0x4B7338, read at 0x4B8990) */
SCM_SEL_MOV mk8_hook_scm_sel_6, 0x31, 6 /* 0x4CDEC4 (Parts, fn 0x4CDDDC, read at 0x4CDE9C) */

SCM_RANGE mk8_hook_scm_range_0, 8, 8, 0x2f, 0      /* 0x4B70DC */
SCM_RANGE mk8_hook_scm_range_1, 8, 8, 0x2f, 1      /* 0x4B73E8 */
SCM_RANGE mk8_hook_scm_range_2, 9, 8, 0x2f, 2      /* 0x4B8D00 */
SCM_RANGE mk8_hook_scm_range_3, 9, 9, 0x2f, 3      /* 0x4BA9DC */
SCM_RANGE mk8_hook_scm_range_4, 21, 23, 0x2f, 4    /* 0x4BADF0 */
SCM_RANGE mk8_hook_scm_range_5, 21, 8, 0x2f, 5     /* 0x4BB3C0 */
SCM_RANGE mk8_hook_scm_range_6, 8, 8, 0x2f, 6      /* 0x4BB564 */
SCM_RANGE mk8_hook_scm_range_7, 8, 21, 0x2c, 7     /* 0x4C07DC */
SCM_RANGE mk8_hook_scm_range_8, 8, 8, 0x2c, 8      /* 0x4C2324 */
SCM_RANGE mk8_hook_scm_range_9, 21, 8, 0x2c, 9     /* 0x4C2F10 */
SCM_RANGE mk8_hook_scm_range_10, 8, 8, 0x2c, 10    /* 0x4C3194 */
SCM_RANGE mk8_hook_scm_range_11, 20, 8, 0x2c, 11   /* 0x4C3218 */
SCM_RANGE mk8_hook_scm_range_12, 8, 8, 0x2c, 12    /* 0x4C3378 */
SCM_RANGE mk8_hook_scm_range_13, 22, 8, 0x2c, 13   /* 0x4C3428 */

/* 0x4BE78C: the native instruction, the Lyt loader's self id (stored at [sp + 0x4C] and read by every id test of 0x4BE764). */
.balign 4
.global mk8_hook_scm_lyt_self
.type mk8_hook_scm_lyt_self,%function
mk8_hook_scm_lyt_self:
    SCM_SAVE
    ldr w0, [x19, #0xe8]
    mov w1, #0
    mov w2, #14
    bl mk8_scm_range
    SCM_PUTW 8
    SCM_RESTORE
    ret
.size mk8_hook_scm_lyt_self, . - mk8_hook_scm_lyt_self
