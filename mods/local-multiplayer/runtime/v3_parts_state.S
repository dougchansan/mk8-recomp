/* SPDX-License-Identifier: MIT */
/* V3-parts state: players 5..8 get their own kart-parts state, cursor row and pane slot in the six/eight-player parts
 * scene, as Switch 2's eight-wide parts class has them. Linked after every other object so no earlier text entry moves.
 *
 * The parts class keeps a {u32 state, u32 counter} per player at +0x460 + 8 p, four wide, and every access clamps p >= 4
 * to slot 0, so player 5 read and wrote player 1's state (m5-v48: P1 and P5 never reached Ready). Switch 2 grew the class
 * (0x56E720: eight slots). The module's PartsM6/M8 objects (vptr &mk8_scm_parts_vt[2]) are 0x20 bytes longer than the
 * native fields at +0x480..+0x49F, and +0x4A0..+0x4BF is reserved for exactly four more slots: player p (4..7) uses
 * +0x4A0 + 8 (p - 4), i.e. the base obj + 8 (p + 4) with the native +0x460 / +0x464 displacements.
 *
 *   PARTS_BASE  BL in place of the base `add dst, obj, idx, lsl #3` (or `add dst, obj, idx` when idx is already shifted)
 *               at each clamp/access pair. Players 1..4, any p outside 4..7 and any object without the module vptr take
 *               the displaced add unchanged. The flags and x16/x17 are saved and restored.
 *   PAGE27      BL in place of the native instruction, the per-player pane slot of the native page 0x27 (four wide,
 *               i >= 4 clamped to slot 0): the store is skipped for i >= 4 so player 5 no longer overwrites player 1's.
 *               x11 holds i + 1 here and the flags are live (a b.ne follows), so the test is a tbz on a scratch copy.
 *   ROW_BASE    BL in place of `add dst, mgr, idx, lsl #5`, the cursor row of player p in the parts cursor manager
 *               ([obj + 0x1B0], row p at +0x28 + 0x20 p, its selected cell at +0x30): players 5..8 read their own parts
 *               row (mk8_v3_parts_row in v3_parts_row.c returns row - 0x28, a null row when none was placed).
 * Every host function saves x30 in its prologue. The saved flags sit at [sp, #0x18], not at the status shims'
 * [sp, #0x10], so build.py's scan for the last status shim's single epilogue does not match these stubs. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

/* x16 = 1 when obj carries the module PartsM6/M8 vptr; uses x16, x17. */
.macro IS_MODULE_PARTS obj
    ldr x17, [\obj]
    adrp x16, mk8_scm_parts_vt
    add x16, x16, :lo12:mk8_scm_parts_vt
    add x16, x16, #0x10
    cmp x17, x16
    cset x16, eq
.endm

.macro PARTS_BASE name, dst, p, obj, pbias, orig
.balign 4
.global \name
.type \name,%function
\name:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    sub x16, \p, #(4 + \pbias)
    cmp x16, #3
    b.hi 1f
    IS_MODULE_PARTS \obj
    cbz x16, 1f
    sub x16, \p, #\pbias
    add x16, x16, #4
    add \dst, \obj, x16, lsl #3
    b 2f
1:
    .inst \orig                   /* the displaced base add */
2:
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size \name, . - \name
.endm

/* site                           dst  p    obj  pbias  displaced add (dst = obj + idx << 3; 0x4C13F4: idx pre-shifted) */
PARTS_BASE mk8_hook_v3_ps_4c13f4, x11, x9,  x19, 1, MK8_ORIG_4C13F4   /* x9 = p + 1 here; x11 = idx << 3 */
PARTS_BASE mk8_hook_v3_ps_4c27e4, x9,  x20, x19, 0, MK8_ORIG_4C27E4
PARTS_BASE mk8_hook_v3_ps_4c28bc, x11, x9,  x19, 0, MK8_ORIG_4C28BC
PARTS_BASE mk8_hook_v3_ps_4c2948, x11, x9,  x19, 0, MK8_ORIG_4C2948
PARTS_BASE mk8_hook_v3_ps_4c2ea4, x11, x9,  x19, 0, MK8_ORIG_4C2EA4
PARTS_BASE mk8_hook_v3_ps_4c2a0c, x9,  x8,  x21, 0, MK8_ORIG_4C2A0C
PARTS_BASE mk8_hook_v3_ps_4c2dbc, x9,  x8,  x19, 0, MK8_ORIG_4C2DBC
PARTS_BASE mk8_hook_v3_ps_4c3c20, x11, x9,  x19, 0, MK8_ORIG_4C3C20
PARTS_BASE mk8_hook_v3_ps_4c3d7c, x11, x9,  x19, 0, MK8_ORIG_4C3D7C
PARTS_BASE mk8_hook_v3_ps_4c3e88, x8,  x1,  x19, 0, MK8_ORIG_4C3E88

.balign 4
.global mk8_hook_v3_page27
.type mk8_hook_v3_page27,%function
mk8_hook_v3_page27:
    str x16, [sp, #-0x10]!
    sub x16, x11, #5
    tbz x16, #63, 1f
    .inst MK8_ORIG_4C2500
1:
    ldr x16, [sp], #0x10
    ret
.size mk8_hook_v3_page27, . - mk8_hook_v3_page27

.macro ROW_BASE name, dst, p, mgr, obj, orig
.balign 4
.global \name
.type \name,%function
\name:
    stp x16, x17, [sp, #-0x20]!
    mrs x16, nzcv
    str x16, [sp, #0x18]
    sub x16, \p, #4
    cmp x16, #3
    b.hi 1f
    IS_MODULE_PARTS \obj
    cbz x16, 1f
    stp x0, x1, [sp, #-0xa0]!
    stp x2, x3, [sp, #0x10]
    stp x4, x5, [sp, #0x20]
    stp x6, x7, [sp, #0x30]
    stp x8, x9, [sp, #0x40]
    stp x10, x11, [sp, #0x50]
    stp x12, x13, [sp, #0x60]
    stp x14, x15, [sp, #0x70]
    stp x18, x30, [sp, #0x80]
    mov x0, \mgr
    mov x1, \p
    mov x2, xzr
    bl mk8_v3_parts_row
    mov x16, x0
    ldp x2, x3, [sp, #0x10]
    ldp x4, x5, [sp, #0x20]
    ldp x6, x7, [sp, #0x30]
    ldp x8, x9, [sp, #0x40]
    ldp x10, x11, [sp, #0x50]
    ldp x12, x13, [sp, #0x60]
    ldp x14, x15, [sp, #0x70]
    ldp x18, x30, [sp, #0x80]
    ldp x0, x1, [sp], #0xa0
    mov \dst, x16
    b 2f
1:
    .inst \orig                   /* the displaced row add */
2:
    ldr x16, [sp, #0x18]
    msr nzcv, x16
    ldp x16, x17, [sp], #0x20
    ret
.size \name, . - \name
.endm

/* site                         dst  p   mgr obj  displaced add (dst = mgr + idx << 5) */
ROW_BASE mk8_hook_v3_row_4c3c60, x10, x8, x9, x19, MK8_ORIG_4C3C60
ROW_BASE mk8_hook_v3_row_4c3cdc, x9,  x1, x8, x19, MK8_ORIG_4C3CDC
/* The cancel 0x4C29D4 opens the glider again only when the player's own row is on the glider cell. */
ROW_BASE mk8_hook_v3_row_4c2a68, x9, x19, x8, x21, MK8_ORIG_4C2A68

/* The entry's preview and name updates must use the same player's row. */
ROW_BASE mk8_hook_v3_entry_row_4c17bc, x8, x20, x8, x19, MK8_ORIG_4C17BC
ROW_BASE mk8_hook_v3_entry_row_4c1998, x8, x20, x9, x19, MK8_ORIG_4C1998
