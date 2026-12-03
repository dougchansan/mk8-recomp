/* SPDX-License-Identifier: MIT */
/* V1 draw-log telemetry (R5 draw_log_hook): two B stubs. RECORD ONLY, the native path always runs.
 *
 * mk8_hook_v1_draw sits at the entry of the kind-0 layer draw 0x694558 (single caller: the `bl` at
 * 0x691620 in the task vfunc 0x6915B8; not a leaf). Entry registers: x0 = E (executor), x1 = C (command
 * context), x2 = D (layer draw object), w3 = type id * 0x102 + 0xFFFF, x30 = the caller. The entry is
 * patched with one B, so the first four words of the function are displaced: the native instruction and
 * three `stp` (all PC-independent). The trampoline is inline (no call, no return, x0..x8 and x18..x30
 * never written):
 *   1. push a 0x50-byte scratch frame below SP and save x9..x17 and NZCV in it;
 *   2. log (below);
 *   3. restore x9..x17 and NZCV and pop the frame, so SP is exactly the entry SP again;
 *   4. replay the four displaced words, which build the native frame from that SP, and branch to
 *      0x694568 (build.py resolves the `.word 0x14000000` placeholder).
 * The logger writes only mk8_draw, the module's own block, plus the scratch frame. Nothing in guest
 * memory is written.
 *
 * Log: count the call; skip (counted) a D that is NULL, misaligned or >= 2^40, since nothing may be
 * read through it. Count the type id in the per-run array (ids >= 32 only in type_overflow). Take a
 * ticket with an exclusive load/store loop (threads may draw concurrently), zero the record, fill it
 * and store its seq last. Every pointer read through (region [D+0x70], E, B [E+0x10]) is checked first:
 * NULL region and NULL B are ordinary states and are simply not read; a non-NULL pointer that is
 * misaligned or >= 2^40 is counted and not read. Floats are copied as raw words: no FP register is
 * touched. The timestamp is cntpct_el0, the counter libnx armGetSystemTick reads and the one dynarmic
 * implements (the plan text says cntvct_el0; the two read the same 19.2 MHz counter).
 *
 * mk8_hook_v1_frame sits at the entry of the per-frame camera rebind 0x3CBFA8 (single caller 0x3C46EC)
 * and adds one to mk8_draw.frame, which every record carries. It saves x16/x17 below SP, changes no
 * flags, replays the native instruction and branches to 0x3CBFAC.
 *
 * This object is linked after every other hook object so that no existing stub moves. */
#include "v1_layout.h"
#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* Publish the block header on the first event: version and ring geometry, then the magic last, so a
 * reader that sees the magic sees the whole header. blk and t are register numbers. */
.macro MK8_V1_PUBLISH blk, t
    ldr  x\t, [x\blk, #MK8_DRAW_MAGIC]
    cbnz x\t, 9f
    mov  w\t, #MK8_DRAW_VERSION
    str  w\t, [x\blk, #MK8_DRAW_VERSION_OFF]
    mov  w\t, #MK8_DRAW_RING_CAP
    str  w\t, [x\blk, #MK8_DRAW_RING_CAP_OFF]
    mov  w\t, #MK8_DRAW_REC_SIZE
    str  w\t, [x\blk, #MK8_DRAW_REC_SIZE_OFF]
    mov  x\t, #0x5731
    movk x\t, #0x5241, lsl #16
    movk x\t, #0x3844, lsl #32
    movk x\t, #0x4d4b, lsl #48
    str  x\t, [x\blk, #MK8_DRAW_MAGIC]
9:
.endm

/* Branch to bad when the pointer in x\p is misaligned or not below 2^40 (a NULL test comes first). */
.macro MK8_V1_PTR_BAD p, t, bad
    tst  x\p, #7
    b.ne \bad
    lsr  x\t, x\p, #40
    cbnz x\t, \bad
.endm

/* [x\addr] += 1, atomically. Clobbers x\t and w\s. */
.macro MK8_V1_ATOMIC_INC addr, t, s
8:
    ldxr x\t, [x\addr]
    add  x\t, x\t, #1
    stxr w\s, x\t, [x\addr]
    cbnz w\s, 8b
.endm

/* u64 at blk + off += 1 (plain: only used for rare guard counters). Clobbers x\t. */
.macro MK8_V1_COUNT off, blk, t
    ldr  x\t, [x\blk, #\off]
    add  x\t, x\t, #1
    str  x\t, [x\blk, #\off]
.endm

/* Register plan: x9 = block, x10 = record, x12 = ticket, x13 = type id, x14 = seq (ticket + 1),
 * x17 = valid bits, x11/x15/x16 = scratch. x0 = E, x1 = C, x2 = D, w3 and x30 are only read. */
.balign 4
.global mk8_hook_v1_draw
.type mk8_hook_v1_draw,%function
mk8_hook_v1_draw:
    sub  sp, sp, #0x50
    stp  x9, x10, [sp]
    stp  x11, x12, [sp, #0x10]
    stp  x13, x14, [sp, #0x20]
    stp  x15, x16, [sp, #0x30]
    mrs  x16, nzcv
    stp  x17, x16, [sp, #0x40]
    adr  x9, mk8_draw
    MK8_V1_PUBLISH 9, 10
    MK8_V1_COUNT MK8_DRAW_CALLS, 9, 10
    cbz  x2, .Lv1_null_d
    MK8_V1_PTR_BAD 2, 10, .Lv1_bad_d
    ldr  w13, [x2, #MK8_SRC_TYPE]
    cmp  w13, #MK8_DRAW_TYPES
    b.hs .Lv1_type_over
    add  x11, x9, #MK8_DRAW_TYPE_CALLS
    add  x11, x11, x13, lsl #3
    MK8_V1_ATOMIC_INC 11, 10, 12
    b    .Lv1_ticket
.Lv1_type_over:
    MK8_V1_COUNT MK8_DRAW_TYPE_OVERFLOW, 9, 10
    ldr  w10, [x9, #MK8_DRAW_TYPE_OVERFLOW_MAX]
    cmp  w13, w10
    csel w10, w13, w10, hi
    str  w10, [x9, #MK8_DRAW_TYPE_OVERFLOW_MAX]
.Lv1_ticket:
    add  x11, x9, #MK8_DRAW_NEXT_SEQ
7:
    ldxr x12, [x11]
    add  x14, x12, #1
    stxr w15, x14, [x11]
    cbnz w15, 7b
    cmp  x12, #(MK8_DRAW_RING_CAP - 1)
    b.ls .Lv1_slot
    sub  x10, x12, #(MK8_DRAW_RING_CAP - 1)
    str  x10, [x9, #MK8_DRAW_DROPPED]
.Lv1_slot:
    and  x10, x12, #(MK8_DRAW_RING_CAP - 1)
    add  x10, x10, x10, lsl #1
    lsl  x10, x10, #6
    add  x10, x10, x9
    add  x10, x10, #MK8_DRAW_RING
    stp  xzr, xzr, [x10]
    stp  xzr, xzr, [x10, #0x10]
    stp  xzr, xzr, [x10, #0x20]
    stp  xzr, xzr, [x10, #0x30]
    stp  xzr, xzr, [x10, #0x40]
    stp  xzr, xzr, [x10, #0x50]
    stp  xzr, xzr, [x10, #0x60]
    stp  xzr, xzr, [x10, #0x70]
    stp  xzr, xzr, [x10, #0x80]
    stp  xzr, xzr, [x10, #0x90]
    stp  xzr, xzr, [x10, #0xa0]
    stp  xzr, xzr, [x10, #0xb0]
    mrs  x15, cntpct_el0
    str  x15, [x10, #MK8_DRAWREC_TICK]
    str  x30, [x10, #MK8_DRAWREC_LR]
    stp  x0, x1, [x10, #MK8_DRAWREC_EXEC]
    str  x2, [x10, #MK8_DRAWREC_LAYER]
    stp  w3, w13, [x10, #MK8_DRAWREC_KEY]
    ldp  w15, w16, [x2, #MK8_SRC_RECT]
    stp  w15, w16, [x10, #MK8_DRAWREC_RECT]
    ldp  w15, w16, [x2, #(MK8_SRC_RECT + 8)]
    stp  w15, w16, [x10, #(MK8_DRAWREC_RECT + 8)]
    ldp  w15, w16, [x2, #MK8_SRC_BOUNDS]
    stp  w15, w16, [x10, #MK8_DRAWREC_BOUNDS]
    ldp  w15, w16, [x2, #(MK8_SRC_BOUNDS + 8)]
    stp  w15, w16, [x10, #(MK8_DRAWREC_BOUNDS + 8)]
    ldr  w15, [x2, #(MK8_SRC_BOUNDS + 16)]
    str  w15, [x10, #(MK8_DRAWREC_BOUNDS + 16)]
    ldp  x15, x16, [x2, #MK8_SRC_CAMERA]
    stp  x15, x16, [x10, #MK8_DRAWREC_CAMERA]
    ldrh w15, [x2, #MK8_SRC_D78]
    strh w15, [x10, #MK8_DRAWREC_D78]
    mov  w17, wzr
    cbz  x16, .Lv1_region_done
    MK8_V1_PTR_BAD 16, 11, .Lv1_bad_region
    ldr  w11, [x16, #MK8_SRC_REGION_ASPECT]
    str  w11, [x10, #MK8_DRAWREC_ASPECT]
    ldrb w11, [x16, #MK8_SRC_REGION_DIRTY]
    strb w11, [x10, #MK8_DRAWREC_DIRTY]
    orr  w17, w17, #MK8_DRAW_VALID_REGION
    b    .Lv1_region_done
.Lv1_bad_region:
    MK8_V1_COUNT MK8_DRAW_BAD_REGION, 9, 11
.Lv1_region_done:
    cbz  x0, .Lv1_bad_exec
    MK8_V1_PTR_BAD 0, 11, .Lv1_bad_exec
    ldr  w11, [x0, #MK8_SRC_EXEC_FLAGS]
    str  w11, [x10, #MK8_DRAWREC_EXEC_FLAGS]
    ldrb w11, [x0, #MK8_SRC_EXEC_BYTE8]
    strb w11, [x10, #MK8_DRAWREC_EXEC_BYTE8]
    ldr  x15, [x0, #MK8_SRC_EXEC_TARGET]
    str  x15, [x10, #MK8_DRAWREC_TARGET]
    orr  w17, w17, #MK8_DRAW_VALID_EXEC
    cbz  x15, .Lv1_finish
    MK8_V1_PTR_BAD 15, 11, .Lv1_bad_target
    ldp  w11, w12, [x15, #MK8_SRC_TARGET_FLOATS]
    stp  w11, w12, [x10, #MK8_DRAWREC_TGT]
    ldp  w11, w12, [x15, #(MK8_SRC_TARGET_FLOATS + 8)]
    stp  w11, w12, [x10, #(MK8_DRAWREC_TGT + 8)]
    ldp  w11, w12, [x15, #(MK8_SRC_TARGET_FLOATS + 16)]
    stp  w11, w12, [x10, #(MK8_DRAWREC_TGT + 16)]
    orr  w17, w17, #MK8_DRAW_VALID_TARGET
    b    .Lv1_finish
.Lv1_bad_target:
    MK8_V1_COUNT MK8_DRAW_BAD_TARGET, 9, 11
    b    .Lv1_finish
.Lv1_bad_exec:
    MK8_V1_COUNT MK8_DRAW_BAD_EXEC, 9, 11
.Lv1_finish:
    str  w17, [x10, #MK8_DRAWREC_VALID]
    ldr  w11, [x9, #MK8_DRAW_FRAME]
    str  w11, [x10, #MK8_DRAWREC_FRAME]
    str  x14, [x10, #MK8_DRAWREC_SEQ]
    b    .Lv1_exit
.Lv1_null_d:
    MK8_V1_COUNT MK8_DRAW_NULL_D, 9, 10
    b    .Lv1_exit
.Lv1_bad_d:
    MK8_V1_COUNT MK8_DRAW_BAD_D, 9, 10
.Lv1_exit:
    ldp  x17, x16, [sp, #0x40]
    msr  nzcv, x16
    ldp  x15, x16, [sp, #0x30]
    ldp  x13, x14, [sp, #0x20]
    ldp  x11, x12, [sp, #0x10]
    ldp  x9, x10, [sp]
    add  sp, sp, #0x50
    .inst MK8_ORIG_694558
    .inst MK8_ORIG_69455C
    .inst MK8_ORIG_694560
    .inst MK8_ORIG_694564
.global mk8_hook_v1_draw_resume
mk8_hook_v1_draw_resume:
    .word 0x14000000
.size mk8_hook_v1_draw, . - mk8_hook_v1_draw

.balign 4
.global mk8_hook_v1_frame
.type mk8_hook_v1_frame,%function
mk8_hook_v1_frame:
    stp  x16, x17, [sp, #-16]!
    adr  x16, mk8_draw
    MK8_V1_PUBLISH 16, 17
    ldr  w17, [x16, #MK8_DRAW_FRAME]
    add  w17, w17, #1
    str  w17, [x16, #MK8_DRAW_FRAME]
    ldp  x16, x17, [sp], #16
    .inst MK8_ORIG_3CBFA8
.global mk8_hook_v1_frame_resume
mk8_hook_v1_frame_resume:
    .word 0x14000000
.size mk8_hook_v1_frame, . - mk8_hook_v1_frame
