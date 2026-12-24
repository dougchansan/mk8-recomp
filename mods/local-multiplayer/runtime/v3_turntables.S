/* SPDX-License-Identifier: MIT */
/* V3-turntables stubs (runtime/v3_turntables.c), linked after every other object so that no earlier text entry moves.
 *
 * The six row-owner thunks of the menu's 3D scene (0x4274DC, 0x4274E8, 0x4274F0, 0x4274F8, 0x42750C, 0x42752C) load the row
 * owner from [x0 + 0x70] and hand it, with the row index in w1, to an accessor that adds index * 0x138. D1 (hooks.S) let rows
 * 0..3 through and skipped the rest. Each B record now goes to a stub here first: rows 4..7 with the gate open and the
 * recorded owner get x0 = mk8_v3tt.view_base, a base at which the accessor's own arithmetic lands on extra row w1 - 4, and
 * resume at the thunk's next instruction. The last one (the ticket hide, 0x42752C) would branch to 0x430CEC, whose record hands
 * rows 4..7 to the race backing (mk8_hook_row_lookup, hooks.S), which has no business with these rows: its redirect replays that
 * function's first instruction and resumes behind the record instead. Everything else tail-branches to the unchanged D1 stub with every register but
 * x16, x17 and the flags as it was, so rows 0..3, a closed gate and a foreign owner behave exactly as before.
 *
 * x16 and x17 are the intra-procedure-call registers, dead at a call entry; the sixth site 0x42750C sits after the
 * prologue of its wrapper, which holds nothing in them. The flags are dead at all six. s0 (the yaw argument) is not touched.
 * The `.word 0x14000000` placeholders are resolved by build.py to site + 4, the last to 0x430CF0. */

#include "orig_words.h"

.section .text.hooks,"ax",%progbits

/* mk8_v3tt fields (v3_turntables.c, checked there by static assertions) */
.equ V3TT_GATE, 0x0C
.equ V3TT_OWNER, 0x10
.equ V3TT_VIEW_BASE, 0x18
.equ V3TT_REDIRECTS, 0x20

.macro V3TT_ROW site, slot, replay=0
.balign 4
.global mk8_hook_v3tt_row_\site
.type mk8_hook_v3tt_row_\site,%function
mk8_hook_v3tt_row_\site:
    sub w16, w1, #4
    cmp w16, #3
    b.ls 1f
0:
    b mk8_hook_row_skip_\site
1:
    adr x16, mk8_v3tt
    ldr w17, [x16, #V3TT_GATE]
    cbz w17, 0b
    ldr x17, [x16, #V3TT_OWNER]
    ldr x16, [x0, #0x70]
    cmp x16, x17
    b.ne 0b
    adr x16, mk8_v3tt
    ldr x17, [x16, #(V3TT_REDIRECTS + 8 * \slot)]
    add x17, x17, #1
    str x17, [x16, #(V3TT_REDIRECTS + 8 * \slot)]
    ldr x0, [x16, #V3TT_VIEW_BASE]
.if \replay
    .inst \replay
.endif
.global mk8_hook_v3tt_row_\site\()_resume
mk8_hook_v3tt_row_\site\()_resume:
    .word 0x14000000
.size mk8_hook_v3tt_row_\site, . - mk8_hook_v3tt_row_\site
.endm

V3TT_ROW 4274dc, 0
V3TT_ROW 4274e8, 1
V3TT_ROW 4274f0, 2
V3TT_ROW 4274f8, 3
V3TT_ROW 42750c, 4
V3TT_ROW 42752c, 5, MK8_ORIG_430CEC
