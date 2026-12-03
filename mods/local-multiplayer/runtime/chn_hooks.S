/* SPDX-License-Identifier: MIT */
/* CHN: the player-table guards and the per-player preview queues for character select with N = 6 / 8 (see chn_chara.c).
 * Every record is a B; each stub ends in a resolved `B site + 4` (or the native targets named below) or a `ret` of the
 * replaced function.
 *
 *   0x13D238  the native instruction in the entry writer 0x13D234(table, p, flag), reached through the P8 stub's resume
 *             (x0 = the table, w1 = p, x9 = [table + 0xC8], x30 = the writer's caller). At this point x10, x16, x17 and NZCV are
 *             dead (0x13D240 and 0x13D244 write them before any read). 4 <= w1 <= 7 with w1 >= [x0 + 0xC0]:
 *             counted, `ret` (the writer is void; its callers ignore x0). Otherwise the displaced load, counted for 4..7, and
 *             B 0x13D23C.
 *   0x13D2BC  the native instruction, the entry of the model setter 0x13D2BC(table, p, &chara): 4 <= w1 <= 7 keeps x0..x2
 *             and x30 around mk8_chn_bc(table, p) (x3..x18 and NZCV are dead at a function entry) and returns when it answers
 *             0, else B 0x13D2C0 (p >= 0). Any other w1 replays the tbnz: B 0x13D2DC when negative, B 0x13D2C0 otherwise.
 *   queues    the five clamps `csel xD, xS, xzr, lo` (flags of `cmp p, #4`): a 0xB0-byte frame keeps x0..x18, x29, x30 and NZCV
 *             around mk8_chn_qindex(p, scene, site), whose answer is written to xD (64 bits, upper half zero), then B site + 4.
 *             0x4B4D9C is a leaf (x30 live), so every queue record is a B, not a BL.
 *
 * Linked after SCM so that no existing stub or helper moves. build.py resolves each `.word 0x14000000` placeholder. */
#include "chn_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.macro CHN_SAVE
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

.macro CHN_RESTORE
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

/* wD/xD of the site from the frame (x0..x18) or directly (x19..x28), into w0 / x1. */
.macro CHN_GETW0 n
.if \n < 19
    ldr w0, [sp, #(0x10 + 8 * \n)]
.else
    mov w0, w\n
.endif
.endm

.macro CHN_GETX1 n
.if \n < 19
    ldr x1, [sp, #(0x10 + 8 * \n)]
.else
    mov x1, x\n
.endif
.endm

/* xD = w0 (zero-extended): into the frame for x0..x18 (restored below), directly for x19..x28 (not restored). */
.macro CHN_PUTX n
.if \n < 19
    mov w0, w0
    str x0, [sp, #(0x10 + 8 * \n)]
.else
    mov w\n, w0
.endif
.endm

.macro CHN_QUEUE name, rd, rp, rscene, site
.balign 4
.global \name
.type \name,%function
\name:
    CHN_SAVE
    CHN_GETX1 \rscene
    CHN_GETW0 \rp
    mov w2, #\site
    bl mk8_chn_qindex
    CHN_PUTX \rd
    CHN_RESTORE
.global \name\()_resume
\name\()_resume:
    .word 0x14000000
.size \name, . - \name
.endm

/* 0x13D238 */
.balign 4
.global mk8_hook_chn_tbl
.type mk8_hook_chn_tbl,%function
mk8_hook_chn_tbl:
    sub w10, w1, #4
    cmp w10, #3
    b.hi 1f
    adr x17, mk8_chn
    add x17, x17, w10, uxtw #3
    ldr w16, [x0, #0xc0]
    cmp w1, w16
    b.ge 2f
    .inst MK8_ORIG_13D238
    str x9, [x17, #MK8_CHN_TBL_ENTRY_OFFSET]
    ldr x16, [x17, #MK8_CHN_TBL_PASS_OFFSET]
    add x16, x16, #1
    str x16, [x17, #MK8_CHN_TBL_PASS_OFFSET]
    b 3f
2:
    ldr x16, [x17, #MK8_CHN_TBL_SKIP_OFFSET]
    add x16, x16, #1
    str x16, [x17, #MK8_CHN_TBL_SKIP_OFFSET]
    ret
1:
    .inst MK8_ORIG_13D238
3:
.global mk8_hook_chn_tbl_resume
mk8_hook_chn_tbl_resume:
    .word 0x14000000
.size mk8_hook_chn_tbl, . - mk8_hook_chn_tbl

/* 0x13D2BC */
.balign 4
.global mk8_hook_chn_bc
.type mk8_hook_chn_bc,%function
mk8_hook_chn_bc:
    sub w16, w1, #4
    cmp w16, #3
    b.hi 2f
    stp x29, x30, [sp, #-0x30]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    str x2, [sp, #0x20]
    bl mk8_chn_bc
    mov w16, w0
    ldr x2, [sp, #0x20]
    ldp x0, x1, [sp, #0x10]
    ldp x29, x30, [sp], #0x30
    cbz w16, 3f
    b 1f
2:
    tbnz w1, #0x1f, 4f
1:
.global mk8_hook_chn_bc_resume
mk8_hook_chn_bc_resume:
    .word 0x14000000
4:
.global mk8_hook_chn_bc_negative
mk8_hook_chn_bc_negative:
    .word 0x14000000
3:
    ret
.size mk8_hook_chn_bc, . - mk8_hook_chn_bc

CHN_QUEUE mk8_hook_chn_q_push, 8, 1, 0, MK8_CHN_Q_PUSH          /* 0x4B4DA4 (p = w1, scene x0) */
CHN_QUEUE mk8_hook_chn_q_reset, 8, 8, 20, MK8_CHN_Q_RESET       /* 0x4BC388 (p = w8, scene x20) */
CHN_QUEUE mk8_hook_chn_q_consume, 27, 20, 19, MK8_CHN_Q_CONSUME /* 0x4B907C (p = x20, scene x19) */
CHN_QUEUE mk8_hook_chn_q_cell, 9, 9, 8, MK8_CHN_Q_CELL          /* 0x4B5260 (p = w9, scene x8) */
CHN_QUEUE mk8_hook_chn_q_any, 11, 9, 19, MK8_CHN_Q_ANY          /* 0x4BB124 (p = x9, scene x19) */
