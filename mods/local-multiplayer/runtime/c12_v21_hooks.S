/* SPDX-License-Identifier: MIT */
/* C12 V2.1: two records, both inert while mk8_v21_on == 0 and with four humans.
 *
 *   0xCEE50   the native instruction in the M init 0xCEDC4: the capacity of M's view-director array, passed to 0x60B930(M + 0x38,
 *             w1, 0, 8); the loop at 0xCEE6C makes one Z per unit of capacity. BL mk8_hook_v21_count: w1 = mk8_v21_zcount(M)
 *             (6 or the native 4). x0, x2..x18 and NZCV are kept in the stub's frame, x19..x28 and sp are the C helper's
 *             callee-saved state, x29 comes back from the frame and the BL leaves x30 = 0xCEE54, which is dead there (the BL
 *             at 0xCEE5C writes it before any read; the epilogue at 0xCEEB8 reloads it). The helper is compiled with
 *             -mgeneral-regs-only, so the SIMD registers are untouched as well: only w1 changes (upper half 0, as `mov w1`).
 *   0x7F843C  the entry of 0x7F843C(ctx, k): flips ctx record k to kind 2 (spectator), its
 *             clamp (0x7F8444 the native instruction, 0x7F8448 the native instruction) sends k >= 5 to record 0. View director 5 in mode
 *             4 would turn P1's view into a spectator. B mk8_hook_v21_ctxflip: the entry is counted by k; k >= 5 (unsigned,
 *             exactly what the clamp sends to record 0) returns to the caller without writing anything; below 5 the
 *             displaced word is replayed and the native resumes at 0x7F8440. Both paths keep x0..x30 and NZCV (x16, x17 and
 *             NZCV live in a 32-byte scratch frame, popped before the replay), so k < 5 is the native function.
 *
 * Linked after every other object so that no existing stub or helper moves. build.py resolves the `.word 0x14000000`
 * placeholder to its main-relative target. */
#include "c12_v21_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v21_count
.type mk8_hook_v21_count,%function
mk8_hook_v21_count:
    stp x29, x30, [sp, #-0xb0]!
    mov x29, sp
    stp x0, x2, [sp, #0x10]
    stp x3, x4, [sp, #0x20]
    stp x5, x6, [sp, #0x30]
    stp x7, x8, [sp, #0x40]
    stp x9, x10, [sp, #0x50]
    stp x11, x12, [sp, #0x60]
    stp x13, x14, [sp, #0x70]
    stp x15, x16, [sp, #0x80]
    stp x17, x18, [sp, #0x90]
    mrs x9, nzcv
    str x9, [sp, #0xa0]
    mov x0, x19
    bl mk8_v21_zcount
    mov w1, w0
    ldr x9, [sp, #0xa0]
    msr nzcv, x9
    ldp x0, x2, [sp, #0x10]
    ldp x3, x4, [sp, #0x20]
    ldp x5, x6, [sp, #0x30]
    ldp x7, x8, [sp, #0x40]
    ldp x9, x10, [sp, #0x50]
    ldp x11, x12, [sp, #0x60]
    ldp x13, x14, [sp, #0x70]
    ldp x15, x16, [sp, #0x80]
    ldp x17, x18, [sp, #0x90]
    ldp x29, x30, [sp], #0xb0
    ret
.size mk8_hook_v21_count, . - mk8_hook_v21_count

.balign 4
.global mk8_hook_v21_ctxflip
.type mk8_hook_v21_ctxflip,%function
mk8_hook_v21_ctxflip:
    stp x16, x17, [sp, #-0x20]!
    mrs x17, nzcv
    str x17, [sp, #0x10]
    adr x16, mk8_v21
    str x30, [x16, #MK8_V21_CTXFLIP_LAST_LR_OFFSET]
    str w1, [x16, #MK8_V21_CTXFLIP_LAST_K_OFFSET]
    cmp w1, #8
    b.hs 1f
    add x16, x16, w1, uxtw #3
    ldr x17, [x16, #MK8_V21_CTXFLIP_CALLS_OFFSET]
    add x17, x17, #1
    str x17, [x16, #MK8_V21_CTXFLIP_CALLS_OFFSET]
    b 2f
1:
    ldr x17, [x16, #MK8_V21_CTXFLIP_OTHER_OFFSET]
    add x17, x17, #1
    str x17, [x16, #MK8_V21_CTXFLIP_OTHER_OFFSET]
2:
    cmp w1, #5
    b.hs 3f
    ldr x17, [sp, #0x10]
    msr nzcv, x17
    ldp x16, x17, [sp], #0x20
    .inst MK8_ORIG_7F843C
.global mk8_hook_v21_ctxflip_resume
mk8_hook_v21_ctxflip_resume:
    .word 0x14000000
3:
    adr x16, mk8_v21
    ldr x17, [x16, #MK8_V21_CTXFLIP_SKIPPED_OFFSET]
    add x17, x17, #1
    str x17, [x16, #MK8_V21_CTXFLIP_SKIPPED_OFFSET]
    ldr x17, [sp, #0x10]
    msr nzcv, x17
    ldp x16, x17, [sp], #0x20
    ret
.size mk8_hook_v21_ctxflip, . - mk8_hook_v21_ctxflip
