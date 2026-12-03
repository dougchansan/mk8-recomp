/* SPDX-License-Identifier: MIT */
/* V3-hudp stubs (runtime/v3_hudp.c), linked after every other object so that no earlier text entry moves.
 *
 *   0x406B6C  BL in place of the native instruction after the HUD page creation loop of 0x406600 (x19 = the page owner). The helper
 *             registers P5..P8's RaceView pages and returns 0x87FCD0()'s answer, which the caller reads next.
 *   0x547BD4  BL in place of the native instruction in the RaceView init 0x547B98 (w8 = the page id): w20 = the cell, also
 *             for the module's pages 0x92..0x95 (cells 4..7). The flags are dead here (a BL follows before any read).
 *   0x547C6C  BL in place of the native instruction (w0 = the cell; x21 = the Race page): the helper answers the HUD-data index.
 *   0x547D30  BL in place of the native instruction (x0 = the layout root, x1 = the (2, 2) scale; x19 = the page): the helper sets
 *             the scale, and for the module's pages the scale and position of their cell.
 *   0x5357BC  BL in place of the native instruction in the pause walk 0x535748 (x0 = &0x65; w19 = the flag): the helper pauses the
 *             module's pages with the same flag, then answers the native lookup.
 *   0x5327EC  BL in place of the native instruction after the Race page built its five HUD-data records (x19 = the Race page):
 *             the helper adds records 5..n-1; every general register but w8 (then 0x19) is kept, the flags too. The SIMD
 *             registers are not saved: no caller-saved one is live here, right after the fifth record's BLs.
 *   0x8CD100  BL in place of the native instruction in the registry's factory select 0x8CD0B8 (x21 = the factory
 *             table, w19 = the page id), the site of the earlier mk8_hook_ui_factory_select: ids 0x92..0x95 take native
 *             slot 0x65 (the RaceView factory and the race page owner, written by the creation loop); every other id goes
 *             on to mk8_hook_ui_factory_select, which this stub reaches with a tail branch, so it behaves as before. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_v3w_register
.type mk8_hook_v3w_register,%function
mk8_hook_v3w_register:
    mov x0, x19
    b mk8_v3w_register
.size mk8_hook_v3w_register, . - mk8_hook_v3w_register

.balign 4
.global mk8_hook_v3w_cell
.type mk8_hook_v3w_cell,%function
mk8_hook_v3w_cell:
    .inst MK8_ORIG_547BD4
    cmp w8, #0x92
    b.lo 1f
    cmp w8, #0x95
    b.hi 1f
    sub w20, w8, #0x8e
1:
    ret
.size mk8_hook_v3w_cell, . - mk8_hook_v3w_cell

.balign 4
.global mk8_hook_v3w_player
.type mk8_hook_v3w_player,%function
mk8_hook_v3w_player:
    mov x1, x21
    b mk8_v3w_player
.size mk8_hook_v3w_player, . - mk8_hook_v3w_player

.balign 4
.global mk8_hook_v3w_scale
.type mk8_hook_v3w_scale,%function
mk8_hook_v3w_scale:
    mov x2, x19
    b mk8_v3w_scale
.size mk8_hook_v3w_scale, . - mk8_hook_v3w_scale

.balign 4
.global mk8_hook_v3w_pause
.type mk8_hook_v3w_pause,%function
mk8_hook_v3w_pause:
    mov x1, x19
    b mk8_v3w_pause
.size mk8_hook_v3w_pause, . - mk8_hook_v3w_pause

.balign 4
.global mk8_hook_v3w_records
.type mk8_hook_v3w_records,%function
mk8_hook_v3w_records:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    stp x0, x1, [sp, #-0xa0]!
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x30, [sp, #0x80]
    mov x0, x19
    bl mk8_v3w_records
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    .inst MK8_ORIG_5327EC
    ret
.size mk8_hook_v3w_records, . - mk8_hook_v3w_records

.balign 4
.global mk8_hook_v3w_select
.type mk8_hook_v3w_select,%function
mk8_hook_v3w_select:
    sub w22, w19, #0x92
    cmp w22, #3
    b.hi 1f
    add x22, x21, #0x328
    ret
1:
    b mk8_hook_ui_factory_select
.size mk8_hook_v3w_select, . - mk8_hook_v3w_select

/* Player colours for pads 4..7, as Switch 2 has them (m5-v85; the lap/coin panel, rank and the third part of P5..P8 took
 * the red pattern 5).
 *
 *   0x87AC1C  `b` at the entry of the pad -> colour index function (w0 = the pad, x8 = the answer's address; callers include
 *             0x875E30). v4.0.0 answers its table {0, 1, 2, 3} for pads 0..3 and 4 for every other pad; Switch 2's 0xAD82E0
 *             answers {0, 1, 2, 3, 5, 6, 7, 8} for pads 0..7 and 4 for the rest. This stub answers Switch 2's.
 *   0x420C24  BL in place of the native instruction in 0x420BAC (w8 = the colour index): the HUD colour pattern. v4.0.0 answers
 *             index + 1; Switch 2's 0x4B1620 answers its table {1, 2, 3, 4, 5, 7, 8, 9, 10} for indexes 0..8 and 1 for the
 *             rest. This stub answers Switch 2's: index + 1 for 0..4, index + 2 for 5..8, else 1. */
.balign 4
.global mk8_hook_v3w_padcolour
.type mk8_hook_v3w_padcolour,%function
mk8_hook_v3w_padcolour:
    cmp w0, #4
    b.lo 1f
    cmp w0, #8
    b.hs 2f
    add w9, w0, #1
    str w9, [x8]
    ret
1:
    str w0, [x8]
    ret
2:
    mov w9, #4
    str w9, [x8]
    ret
.size mk8_hook_v3w_padcolour, . - mk8_hook_v3w_padcolour

.balign 4
.global mk8_hook_v3w_hudcolour
.type mk8_hook_v3w_hudcolour,%function
mk8_hook_v3w_hudcolour:
    cmp w8, #5
    b.lo 1f
    cmp w8, #9
    b.hs 2f
    add w0, w8, #2
    ret
1:
    .inst MK8_ORIG_420C24
    ret
2:
    mov w0, #1
    ret
.size mk8_hook_v3w_hudcolour, . - mk8_hook_v3w_hudcolour

/* 0x534838 / 0x534F34: BL in place of the record-4 the native instruction (start) / the native instruction (update) of the Race page's
 * update (x0 = record 4, x19 = the Race page): records 5..count-1 too (mk8_v3w_start / mk8_v3w_update). */
.balign 4
.global mk8_hook_v3w_start
.type mk8_hook_v3w_start,%function
mk8_hook_v3w_start:
    mov x1, x19
    b mk8_v3w_start
.size mk8_hook_v3w_start, . - mk8_hook_v3w_start

.balign 4
.global mk8_hook_v3w_update
.type mk8_hook_v3w_update,%function
mk8_hook_v3w_update:
    mov x1, x19
    b mk8_v3w_update
.size mk8_hook_v3w_update, . - mk8_hook_v3w_update
