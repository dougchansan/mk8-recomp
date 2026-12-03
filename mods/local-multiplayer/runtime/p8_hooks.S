/* SPDX-License-Identifier: MIT */
/* P8: the existing record at 0x13D234 (the native instruction, the entry of the per-index entry writer
 * 0x13D234(table, index, flag)) is re-pointed from mk8_hook_player_table (hooks.S, now unreached) to mk8_hook_p8_table, a B.
 *
 *   - every entry is counted by w1 (0..7, any other value in [8]; x9, x10 in a 16-byte scratch frame);
 *   - w1 == 4: x0, x1, x2, x30 saved, mk8_extend_player_table(table, 4) exactly as the old stub called it;
 *   - 5 <= w1 <= 7: the same frame around mk8_p8_extend(table, index) (p8_table.c);
 *   - after either helper its answer is counted by index and x0, x1, x2, x30 come back;
 *   - then (every path) the displaced the native instruction and B 0x13D238.
 * At the entry of 0x13D234 x3..x18 and NZCV are dead (the old stub's helper call already clobbered them): the native writes
 * x9 at once, x10 at 0x13D244 and the flags at 0x13D240 before any read. So w1 < 4 (four players) and every value outside
 * 4..7 reach the native with x0..x2 and x30 unchanged, and index 4 is the old path.
 *
 * Linked after every other object so that no existing stub or helper moves. build.py resolves the `.word 0x14000000`
 * placeholder to 0x13D238. */
#include "p8_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_p8_table
.type mk8_hook_p8_table,%function
mk8_hook_p8_table:
    stp x9, x10, [sp, #-16]!
    adr x9, mk8_p8
    mov w10, #8
    cmp w1, #8
    csel w10, w1, w10, lo
    add x9, x9, w10, uxtw #3
    ldr x10, [x9, #MK8_P8_HIST_OFFSET]
    add x10, x10, #1
    str x10, [x9, #MK8_P8_HIST_OFFSET]
    ldp x9, x10, [sp], #16
    cmp w1, #4
    b.eq 2f
    sub w9, w1, #5
    cmp w9, #2
    b.hi 1f
    stp x0, x1, [sp, #-32]!
    stp x2, x30, [sp, #16]
    bl mk8_p8_extend
    b 3f
2:
    stp x0, x1, [sp, #-32]!
    stp x2, x30, [sp, #16]
    bl mk8_extend_player_table
3:
    ldr x1, [sp, #8]
    adr x9, mk8_p8
    sub w10, w1, #4
    add x9, x9, w10, uxtw #3
    ldr x10, [x9, #MK8_P8_EXT_CALLS_OFFSET]
    add x10, x10, #1
    str x10, [x9, #MK8_P8_EXT_CALLS_OFFSET]
    cbz w0, 4f
    ldr x10, [x9, #MK8_P8_EXT_OK_OFFSET]
    add x10, x10, #1
    str x10, [x9, #MK8_P8_EXT_OK_OFFSET]
    b 5f
4:
    ldr x10, [x9, #MK8_P8_EXT_FAIL_OFFSET]
    add x10, x10, #1
    str x10, [x9, #MK8_P8_EXT_FAIL_OFFSET]
5:
    ldp x2, x30, [sp, #16]
    ldp x0, x1, [sp], #32
1:
    .inst MK8_ORIG_13D234
.global mk8_hook_p8_table_resume
mk8_hook_p8_table_resume:
    .word 0x14000000
.size mk8_hook_p8_table, . - mk8_hook_p8_table
