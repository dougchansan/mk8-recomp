/* SPDX-License-Identifier: MIT */
#include "m5a_layout.h"
#include "m5b_layout.h"
#include "vld_layout.h"
#include "orig_words.h"
.section .text.hooks,"ax",%progbits
.balign 4
.global mk8_hook_global_init
.type mk8_hook_global_init,%function
mk8_hook_global_init:
    stp x9, x10, [sp, #-16]!
    movn x9, #0
    add x10, x20, #0x2000
    add x10, x10, #0x460
    stp x9, x9, [x10, #0]
    stp x9, x9, [x10, #16]
    stp x9, x9, [x10, #32]
    stp x9, x9, [x10, #48]
    stp x9, x9, [x10, #64]
    stp x9, x9, [x10, #80]
    stp x9, x9, [x10, #96]
    stp x9, x9, [x10, #112]
    stp x9, x9, [x10, #128]
    stp x9, x9, [x10, #144]
    ldp x9, x10, [sp], #16
    mov x0, x22
    ret
.size mk8_hook_global_init, . - mk8_hook_global_init

.balign 4
.global mk8_hook_chara_init
.type mk8_hook_chara_init,%function
mk8_hook_chara_init:
    str x9, [sp, #-16]!
    add x9, x19, #0xa28
    stp xzr, xzr, [x9, #0]
    stp xzr, xzr, [x9, #16]
    stp xzr, xzr, [x9, #32]
    stp xzr, xzr, [x9, #48]
    ldr x9, [sp], #16
    .inst MK8_ORIG_4BC7FC
    ret
.size mk8_hook_chara_init, . - mk8_hook_chara_init

.balign 4
.global mk8_hook_pool_append
.type mk8_hook_pool_append,%function
mk8_hook_pool_append:
    stp x0, x30, [sp, #-16]!
    mov x0, x19
    bl mk8_append_local_pool
    ldp x0, x30, [sp], #16
    /* Full displaced epilogue from main+0xCA504 onward. */
    .inst MK8_ORIG_CA504
    .inst MK8_ORIG_CA508
    .inst MK8_ORIG_CA50C
    ret
.size mk8_hook_pool_append, . - mk8_hook_pool_append

.balign 4
.global mk8_hook_row_lookup
.type mk8_hook_row_lookup,%function
mk8_hook_row_lookup:
    /* Entry telemetry: classify the observed input index for every call so an
     * ordinary index 0..3 is a positive control for a live hook, a high index
     * 4..7 opens the helper record, and any other (including 0xFFFFFFFF) opens
     * an invalid record. Preserves x0/x1/x2/x30; x3..x18 are caller-saved. */
    stp x0, x1, [sp, #-48]!
    stp x19, x30, [sp, #16]
    add x2, sp, #48
    mov x3, x30
    ldr x4, [sp, #16]
    bl mk8_row_trace_enter
    ldp x19, x30, [sp, #16]
    ldp x0, x1, [sp], #48

    cmp w1, #4
    b.lo 1f
    cmp w1, #7
    b.hi 2f
    /* High index: allocate/return a backing, then correlate the raw return,
     * the post-remap index, and the actual returned x0 on one record. */
    stp x0, x1, [sp, #-48]!
    str x30, [sp, #16]
    bl mk8_high_race_backing
    str x0, [sp, #24]
    cbnz x0, 3f
    /* Null raw return: native resume keeps the original backing and index. */
    ldp x0, x1, [sp]
    str x0, [sp, #32]
    str x1, [sp, #40]
    b 4f
3:
    ldr x1, [sp, #8]
    sub w1, w1, #4
    str x0, [sp, #32]
    str x1, [sp, #40]
4:
    ldr x0, [sp, #24]
    ldr w1, [sp, #40]
    ldr x2, [sp, #32]
    bl mk8_row_trace_return
    /* The telemetry BL clobbers x30; reload the caller's saved original LR so
     * the native resume returns correctly for both null and non-null paths. */
    ldr x30, [sp, #16]
    ldr x0, [sp, #32]
    ldr x1, [sp, #40]
    add sp, sp, #48
    b 1f
2:
    /* Invalid/other index: the helper is not called. Record the outgoing x0/w1
     * (unchanged entry values) as HELPER_NOT_CALLED, then resume natively. */
    stp x0, x1, [sp, #-32]!
    str x30, [sp, #16]
    bl mk8_row_trace_invalid
    ldr x30, [sp, #16]
    ldp x0, x1, [sp], #32
1:
    .inst MK8_ORIG_430CEC
.global mk8_hook_row_lookup_resume
mk8_hook_row_lookup_resume:
    .word 0x14000000
.size mk8_hook_row_lookup, . - mk8_hook_row_lookup

.balign 4
.global mk8_hook_player_table
.type mk8_hook_player_table,%function
mk8_hook_player_table:
    cmp w1, #4
    b.ne 1f
    stp x0, x1, [sp, #-32]!
    stp x2, x30, [sp, #16]
    bl mk8_extend_player_table
    ldp x2, x30, [sp, #16]
    ldp x0, x1, [sp], #32
1:
    .inst MK8_ORIG_13D234
.global mk8_hook_player_table_resume
mk8_hook_player_table_resume:
    .word 0x14000000
.size mk8_hook_player_table, . - mk8_hook_player_table


.balign 4
.global mk8_hook_capture_global
.type mk8_hook_capture_global,%function
mk8_hook_capture_global:
    stp x9, x10, [sp, #-16]!
    adr x9, mk8_global_owner
    str x20, [x9]
    adr x10, mk8_extra_prefs
    stp xzr, xzr, [x10, #0]
    stp xzr, xzr, [x10, #16]
    stp xzr, xzr, [x10, #32]
    movn x9, #0
    adr x10, mk8_extra_selection
    stp x9, x9, [x10, #0]
    stp x9, x9, [x10, #16]
    stp x9, x9, [x10, #32]
    stp x9, x9, [x10, #48]
    stp x9, x9, [x10, #64]
    ldp x9, x10, [sp], #16
    .inst MK8_ORIG_402C24
    ret
.size mk8_hook_capture_global, . - mk8_hook_capture_global

.balign 4
.global mk8_hook_multimode
.type mk8_hook_multimode,%function
mk8_hook_multimode:
    stp x9, x10, [sp, #-16]!
    adr x9, mk8_global_owner
    ldr x9, [x9]
    cbz x9, 1f
    mov w10, #3
    str w10, [x9, #0x1fa8]
1:
    ldp x9, x10, [sp], #16
    mov w22, w21
    ret
.size mk8_hook_multimode, . - mk8_hook_multimode

.balign 4
.global mk8_hook_pref_read
.type mk8_hook_pref_read,%function
mk8_hook_pref_read:
    stp x10, x11, [sp, #-32]!
    mrs x10, nzcv
    str x10, [sp, #16]
    .inst MK8_ORIG_3FDBE0
    cmp w20, #4
    b.lo 1f
    cmp w20, #8
    b.hs 2f
    adr x10, mk8_extra_prefs
    sub w11, w20, #4
    add x10, x10, w11, uxtw #2
    ldr w8, [x10]
    ldr w28, [x10, #16]
    ldr w27, [x10, #32]
    b 3f
1:
    .inst MK8_ORIG_3FDBE4
    .inst MK8_ORIG_3FDBE8
    .inst MK8_ORIG_3FDBEC
    b 3f
2:
    mov w8, wzr
    mov w28, wzr
    mov w27, wzr
3:
    ldr x10, [sp, #16]
    msr nzcv, x10
    ldp x10, x11, [sp], #32
    ret
.size mk8_hook_pref_read, . - mk8_hook_pref_read

.balign 4
.global mk8_hook_pref_write
.type mk8_hook_pref_write,%function
mk8_hook_pref_write:
    stp x9, x10, [sp, #-32]!
    mrs x9, nzcv
    str x9, [sp, #16]
    .inst MK8_ORIG_3FDEF8
    cmp w20, #4
    b.lo 1f
    cmp w20, #8
    b.hs 2f
    adr x9, mk8_extra_prefs
    sub w10, w20, #4
    add x9, x9, w10, uxtw #2
    str w22, [x9]
    str w28, [x9, #16]
    str w27, [x9, #32]
    b 2f
1:
    .inst MK8_ORIG_3FDEFC
    .inst MK8_ORIG_3FDF00
    .inst MK8_ORIG_3FDF04
2:
    ldr x9, [sp, #16]
    msr nzcv, x9
    ldp x9, x10, [sp], #32
    ret
.size mk8_hook_pref_write, . - mk8_hook_pref_write

.balign 4
.global mk8_hook_ui_registry_capacity
.type mk8_hook_ui_registry_capacity,%function
mk8_hook_ui_registry_capacity:
    sub sp, sp, #32
    stp x9, x10, [sp]
    str x11, [sp, #16]
    mrs x9, nzcv
    str x9, [sp, #24]
    adr x9, mk8_ui_state
    ldr x10, [x9]
    add x10, x10, #1
    str x10, [x9]
    ldr x9, [x20]
    adr x10, _start
    movn x11, #0x9a5f
    movk x11, #0xff88, lsl #16
    add x10, x10, x11
    cmp x9, x10
    b.ne 1f
    adr x9, mk8_ui_state
    ldr x10, [x9, #8]
    add x10, x10, #1
    str x10, [x9, #8]
    cmp w0, #151
    b.hs 1f
    mov w0, #151
1:
    adr x9, mk8_ui_state
    str x0, [x9, #16]
    ldr x9, [sp, #24]
    msr nzcv, x9
    ldr x11, [sp, #16]
    ldp x9, x10, [sp]
    add sp, sp, #32
    .inst MK8_ORIG_7365E4
    ret
.size mk8_hook_ui_registry_capacity, . - mk8_hook_ui_registry_capacity

.balign 4
.global mk8_hook_ui_factory_select
.type mk8_hook_ui_factory_select,%function
mk8_hook_ui_factory_select:
    stp x9, x10, [sp, #-32]!
    mrs x9, nzcv
    str x9, [sp, #16]
    adr x9, mk8_ui_state
    ldr x10, [x9, #32]
    add x10, x10, #1
    str x10, [x9, #32]
    cmp w19, #0x88
    b.lo 1f
    cmp w19, #0x94
    b.hs 1f
    adr x9, mk8_fake_ui_table
    sub w10, w19, #0x88
    add x9, x9, w10, uxtw #3
    ldr x10, [x9, #8]
    cbz x10, 1f
    mov x22, x9
    adr x10, mk8_ui_state
    str x19, [x10, #40]
    b 2f
1:
    .inst MK8_ORIG_8CD100
2:
    ldr x9, [sp, #16]
    msr nzcv, x9
    ldp x9, x10, [sp], #32
    ret
.size mk8_hook_ui_factory_select, . - mk8_hook_ui_factory_select

.balign 4
.global mk8_hook_register_extra_chara
.type mk8_hook_register_extra_chara,%function
mk8_hook_register_extra_chara:
    str x30, [sp, #-16]!
    mov x0, x19
    mov w1, w20
    bl mk8_register_extra_chara
    ldr x30, [sp], #16
    ret
.size mk8_hook_register_extra_chara, . - mk8_hook_register_extra_chara

.balign 4
.global mk8_hook_chara_id_decode
.type mk8_hook_chara_id_decode,%function
mk8_hook_chara_id_decode:
    stp x9, x10, [sp, #-16]!
    mrs x9, nzcv
    cmp w8, #0x88
    b.lo 1f
    cmp w8, #0x8c
    b.hs 1f
    sub w8, w8, #0x84
    b 2f
1:
    .inst MK8_ORIG_4B2768
2:
    msr nzcv, x9
    ldp x9, x10, [sp], #16
    ret
.size mk8_hook_chara_id_decode, . - mk8_hook_chara_id_decode

.balign 4
.global mk8_hook_cursor_builder_offset
.type mk8_hook_cursor_builder_offset,%function
mk8_hook_cursor_builder_offset:
    lsl x26, x22, #3
    add x26, x26, #0x28
    ret
.size mk8_hook_cursor_builder_offset, . - mk8_hook_cursor_builder_offset

/* ---- M5a guest package v1 -------------------------------------------------
 * Every stub below updates the mk8_m5a counters block through the offsets in
 * m5a_layout.h. Branches back into main use `.word 0x14000000` placeholders
 * that build.py resolves, exactly like mk8_hook_row_lookup_resume. */

/* P1: BL replacing the native instruction at main+0x4BCB04, inside the
 * scene constructor 0x4BCAE0 (LR is saved at 0x4BCAE4). Returns N in w8:
 * R = [captured owner + 0x1FA4] when 5 <= R <= 8, else 4, so R <= 4 and a
 * missing owner keep the original constant. Preserves every register except
 * w8 and x30, and NZCV. */
.balign 4
.global mk8_hook_scene_count
.type mk8_hook_scene_count,%function
mk8_hook_scene_count:
    sub sp, sp, #32
    stp x9, x10, [sp]
    str x11, [sp, #16]
    mrs x11, nzcv
    str x11, [sp, #24]
    adr x9, mk8_m5a
    ldr x10, [x9, #MK8_M5A_P1_CALLS]
    add x10, x10, #1
    str x10, [x9, #MK8_M5A_P1_CALLS]
    mov w8, #4
    movn w11, #0
    adr x10, mk8_global_owner
    ldr x10, [x10]
    cbz x10, 1f
    ldr w11, [x10, #0x1fa4]
    sub w10, w11, #5
    cmp w10, #3
    b.hi 1f
    mov w8, w11
    ldr x10, [x9, #MK8_M5A_P1_WIDENED]
    add x10, x10, #1
    str x10, [x9, #MK8_M5A_P1_WIDENED]
1:
    str w11, [x9, #MK8_M5A_P1_LAST_R]
    str w8, [x9, #MK8_M5A_P1_LAST_N]
    ldr x11, [sp, #24]
    msr nzcv, x11
    ldr x11, [sp, #16]
    ldp x9, x10, [sp]
    add sp, sp, #32
    ret
.size mk8_hook_scene_count, . - mk8_hook_scene_count

/* P3: BL replacing the native instruction at main+0x875504 in the
 * seat-join handler. Main+0x7DF028 only stores one byte to
 * [x0 + 0x394] and returns, so a NULL local controller (no free local) skips the
 * store; the caller re-tests [rec+0x200] at 0x875508 and takes its own failure
 * path. A non-NULL x0 tail-branches with all arguments and LR intact. The NULL
 * path preserves all registers and NZCV. */
.balign 4
.global mk8_hook_null_local
.type mk8_hook_null_local,%function
mk8_hook_null_local:
    cbz x0, 1f
.global mk8_hook_null_local_resume
mk8_hook_null_local_resume:
    .word 0x14000000
1:
    stp x9, x10, [sp, #-16]!
    adr x9, mk8_m5a
    ldr x10, [x9, #MK8_M5A_P3_NULL_HITS]
    add x10, x10, #1
    str x10, [x9, #MK8_M5A_P3_NULL_HITS]
    ldp x9, x10, [sp], #16
    ret
.size mk8_hook_null_local, . - mk8_hook_null_local

/* D1: B replacing the native instruction owner load of each of
 * six row-owner thunks. w1 is the row index the accessor multiplies by 0x138.
 * Rows 0..3 replay the load and resume at the thunk's next instruction, which
 * is the original path. Any other row (unsigned above 3, so 4..7 and the
 * constructor default 0xFFFFFFFF) never reaches the accessor: the stub counts
 * the skip and returns to the thunk's caller with x0 = 0. No caller consumes a
 * return value (see runtime/README.md). The thunks are entered by BL or by a
 * tail-branch, so RET is correct either way; flags are dead at a call entry. */
.macro MK8_ROW_SKIP name, slot, orig
.balign 4
.global \name
.type \name,%function
\name:
    cmp w1, #3
    b.hi 1f
    .inst \orig                   /* the displaced owner load */
.global \name\()_resume
\name\()_resume:
    .word 0x14000000
1:
    stp x9, x10, [sp, #-16]!
    adr x9, mk8_m5a
    ldr x10, [x9, #(MK8_M5A_D1_SKIPS + 8 * \slot)]
    add x10, x10, #1
    str x10, [x9, #(MK8_M5A_D1_SKIPS + 8 * \slot)]
    str w1, [x9, #MK8_M5A_D1_LAST_INDEX]
    ldp x9, x10, [sp], #16
    mov x0, xzr
.endm

MK8_ROW_SKIP mk8_hook_row_skip_4274dc, 0, MK8_ORIG_4274DC
    ret
.size mk8_hook_row_skip_4274dc, . - mk8_hook_row_skip_4274dc

MK8_ROW_SKIP mk8_hook_row_skip_4274e8, 1, MK8_ORIG_4274E8
    ret
.size mk8_hook_row_skip_4274e8, . - mk8_hook_row_skip_4274e8

MK8_ROW_SKIP mk8_hook_row_skip_4274f0, 2, MK8_ORIG_4274F0
    ret
.size mk8_hook_row_skip_4274f0, . - mk8_hook_row_skip_4274f0

MK8_ROW_SKIP mk8_hook_row_skip_4274f8, 3, MK8_ORIG_4274F8
    ret
.size mk8_hook_row_skip_4274f8, . - mk8_hook_row_skip_4274f8

/* The 0x42750C load sits after the prologue of wrapper 0x427500
 * (a 0x20-byte frame, x29 and x30 at +0x10), so its
 * skip path replays the wrapper's epilogue from 0x427520 before returning. */
MK8_ROW_SKIP mk8_hook_row_skip_42750c, 4, MK8_ORIG_42750C
    .inst MK8_ORIG_427520
    .inst MK8_ORIG_427524
    ret
.size mk8_hook_row_skip_42750c, . - mk8_hook_row_skip_42750c

MK8_ROW_SKIP mk8_hook_row_skip_42752c, 5, MK8_ORIG_42752C
    ret
.size mk8_hook_row_skip_42752c, . - mk8_hook_row_skip_42752c

/* Layout kind: BL replacing the native instruction at main+0x13E40C in
 * 0x13E3AC. w21 is the layout count n; the next instruction sign-extends w8 as
 * the index into the 4-entry kind table {0,1,2,2} at 0x1320310+0x1C, which
 * every setter call at 0x13E424/0x13E464/0x13E4A4/0x13E4E4 re-reads. For
 * n <= 4 (signed, so n <= 0 as well) w8 is the original n-1. For n >= 5 it is
 * clamped to 3, kind 2 (quad), instead of reading past the table. Preserves
 * every register except w8 and x30, and NZCV. */
.balign 4
.global mk8_hook_layout_kind
.type mk8_hook_layout_kind,%function
mk8_hook_layout_kind:
    sub sp, sp, #32
    stp x9, x10, [sp]
    str x11, [sp, #16]
    mrs x11, nzcv
    .inst MK8_ORIG_13E40C
    cmp w8, #3
    b.le 1f
    adr x9, mk8_m5a
    ldr x10, [x9, #MK8_M5A_LAYOUT_HITS]
    add x10, x10, #1
    str x10, [x9, #MK8_M5A_LAYOUT_HITS]
    str w21, [x9, #MK8_M5A_LAYOUT_LAST_N]
    mov w8, #3
1:
    msr nzcv, x11
    ldr x11, [sp, #16]
    ldp x9, x10, [sp]
    add sp, sp, #32
    ret
.size mk8_hook_layout_kind, . - mk8_hook_layout_kind

/* ---- M5b race package ------------------------------------------------------
 * D2/D5: B replacing the native instruction at main+0x7F7ED0, in the first
 * record loop of the race screen context builder 0x7F7D44. x26 is the record
 * index r, which the loop also stores as the view slot b.
 *
 * r < 4 replays the compare and resumes at the original the native instruction
 * (0x7F7ED4), so up to four humans take the original path.
 *
 * r >= 4 is a human that has no view: r == 4 is the fifth human, and r >= 5 would
 * wrap onto record 0 (`; `) and overwrite P1's
 * record. Neither is written. The record keeps its constructor default (valid = 0,
 * b = -1), which 0x7F8184 and the HUD loop 0x406600 already skip, exactly as
 * they do for the one human the native flag `w25` leaves out of the loop. The
 * stub resumes at the loop tail (0x7F7EF8, the increment), so the loop and
 * the human count are unchanged.
 *
 * Registers: x9 and x10 and NZCV change. All three are dead at the site (x9 and
 * x10 are rewritten by the next two instructions, and the compare result is only
 * read by the csel). No stack, no call. */
.balign 4
.global mk8_hook_ctx_record
.type mk8_hook_ctx_record,%function
mk8_hook_ctx_record:
    adr x9, mk8_m5b
    cmp x26, #4
    b.hs 1f
    ldr x10, [x9, #MK8_M5B_CTX_KEPT]
    add x10, x10, #1
    str x10, [x9, #MK8_M5B_CTX_KEPT]
    .inst MK8_ORIG_7F7ED0
.global mk8_hook_ctx_record_resume
mk8_hook_ctx_record_resume:
    .word 0x14000000
1:
    b.ne 2f
    ldr x10, [x9, #MK8_M5B_VIEWLESS]
    add x10, x10, #1
    str x10, [x9, #MK8_M5B_VIEWLESS]
.global mk8_hook_ctx_record_skip
mk8_hook_ctx_record_skip:
    .word 0x14000000
2:
    ldr x10, [x9, #MK8_M5B_D5_CLAMPS]
    add x10, x10, #1
    str x10, [x9, #MK8_M5B_D5_CLAMPS]
    b mk8_hook_ctx_record_skip
.size mk8_hook_ctx_record, . - mk8_hook_ctx_record

/* ---- M5a-v2 package ---------------------------------------------------------
 * mk8_call_pad_type(pad, function): calls `function(pad, 0)` with the result buffer in
 * x8, the convention of main+0x7DF70C (it stores one word, the pad's connected type,
 * at [x8]), and returns that word. */
.balign 4
.global mk8_call_pad_type
.type mk8_call_pad_type,%function
mk8_call_pad_type:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    str wzr, [sp, #0x10]
    add x8, sp, #0x10
    mov x9, x1
    mov w1, wzr
    blr x9
    ldr w0, [sp, #0x10]
    ldp x29, x30, [sp], #0x20
    ret
.size mk8_call_pad_type, . - mk8_call_pad_type

/* Observe hook: BL replacing the native instruction at main+0x4BA894 in the
 * scene's per-player loop (0x4BA81C..0x4BA8A4). At the site x0 = descriptor j (x24),
 * w1 = the "single player" flag, x19 = scene, w22 = R, w23 = j; the native function
 * preserves x19..x28, so those are still valid after it. The stub runs
 * mk8_valid_pre (telemetry and F0), calls the native function with the original x0/x1
 * through the BL placeholder that build.py resolves, records the result in
 * mk8_valid_post and returns the native x0 untouched. Only x30 and the caller-saved
 * registers change, as for the original call. */
.balign 4
.global mk8_hook_scene_valid
.type mk8_hook_scene_valid,%function
mk8_hook_scene_valid:
    stp x29, x30, [sp, #-0x30]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    mov x2, x19
    mov w3, w22
    mov w4, w23
    bl mk8_valid_pre
    ldp x0, x1, [sp, #0x10]
.global mk8_hook_scene_valid_call
mk8_hook_scene_valid_call:
    .word 0x94000000
    str x0, [sp, #0x20]
    mov w2, w0
    ldp x0, x1, [sp, #0x10]
    mov x3, x19
    mov w4, w22
    mov w5, w23
    bl mk8_valid_post
    ldr x0, [sp, #0x20]
    ldp x29, x30, [sp], #0x30
    ret
.size mk8_hook_scene_valid, . - mk8_hook_scene_valid

/* F2: BL replacing the native instruction at main+0x872348 in the applet-result
 * handler 0x872330 (x0 = the player pool). Runs the original, then mk8_applet_mirror. */
.balign 4
.global mk8_hook_applet_result
.type mk8_hook_applet_result,%function
mk8_hook_applet_result:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    str x0, [sp, #0x10]
.global mk8_hook_applet_result_call
mk8_hook_applet_result_call:
    .word 0x94000000
    ldr x0, [sp, #0x10]
    bl mk8_applet_mirror
    ldr x0, [sp, #0x10]
    ldp x29, x30, [sp], #0x20
    ret
.size mk8_hook_applet_result, . - mk8_hook_applet_result

/* Tick counter: B replacing the native instruction, the first word of the
 * local controller's vt[0x30] state machine at main+0xCB418 (x0 = the controller). It
 * counts entries per local index [x0+0x768] (< 8) in mk8_vld.ticks, replays the
 * displaced instruction and resumes at 0xCB41C, so ticking itself is unchanged. x9..x11
 * and the flags are call-clobbered at a function entry. */
.balign 4
.global mk8_hook_ctrl_tick
.type mk8_hook_ctrl_tick,%function
mk8_hook_ctrl_tick:
    ldr w9, [x0, #0x768]
    cmp w9, #8
    b.hs 1f
    adr x10, mk8_vld
    add x10, x10, x9, lsl #2
    ldr w11, [x10, #MK8_VLD_TICKS]
    add w11, w11, #1
    str w11, [x10, #MK8_VLD_TICKS]
1:
    .inst MK8_ORIG_CB418
.global mk8_hook_ctrl_tick_resume
mk8_hook_ctrl_tick_resume:
    .word 0x14000000
.size mk8_hook_ctrl_tick, . - mk8_hook_ctrl_tick

/* ---- C6 dev scaffold (TEST SCAFFOLD) ---------------------------------------------------------
 * BL replacing the native instruction at main+0x4BA6B0 in the character-select
 * per-frame check 0x4BA610: x19 = scene, x8 = owner ([x8+0x1FA4] = R is the next-but-one load).
 * The stub calls mk8_autoready_bound(scene, owner, N) and returns its loop bound in w27. Every
 * register except w27 (and x30, saved by the prologue of 0x4BA610, and the flags, which the next
 * compare rewrites) is preserved; the owner in x8 is live after the site and is reloaded.
 * For R <= 4 the C routine returns N unchanged and only counts the call. */
.balign 4
.global mk8_hook_ready_bound
.type mk8_hook_ready_bound,%function
mk8_hook_ready_bound:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    str x8, [sp, #0x10]
    ldr w2, [x19, #0x8c0]
    mov x0, x19
    mov x1, x8
    bl mk8_autoready_bound
    mov w27, w0
    ldr x8, [sp, #0x10]
    ldp x29, x30, [sp], #0x20
    ret
.size mk8_hook_ready_bound, . - mk8_hook_ready_bound
