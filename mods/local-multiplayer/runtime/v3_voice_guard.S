/* SPDX-License-Identifier: MIT */
/* End-of-Grand-Prix crashes at 5..8 humans (claude-campaign-20261202); 4 players end the cup normally.
 * Assembly only and small.
 *
 * Since V3-GP-end (runtime/v3_gp_end.S) the records of stubs 1, 2 and 4 below point at its stubs, which keep their native
 * and fallback paths and lift the limits (award count 8, checked replay voice, slot-count bound); the tier-loop
 * REPLACEMENTS are gone. Those three stubs stay here, unreferenced, so that no later text entry moves. Stub 3 is live.
 *
 * 1. mk8_hook_v3_voice_skip: B at main+0x3A8484, the first instruction of the replay's
 *    RecorderVoice playback. After the last race it walks stale voice events and racer sound objects (measured:
 *    a jump to null through a sound object's cached view [D + 0x258]; with those calls skipped, a loop over a
 *    stale event count that never ended). If mk8_v3pg[0] (the human count the pause-page selector captured at
 *    race load: 5..8, or 0 for 1..4 humans and battle) is 5..8 it returns at once (x30 is still the caller's):
 *    the replay plays without voice lines. Otherwise it replays the `sub` and continues at 0x3A8488. The live
 *    human-count reader is not used: at the end of a cup it reads race structures that are being torn down.
 *
 * 2. mk8_hook_v3_award_count: BL at main+0x5519E4 in the award evaluator setup 0x5519A0, the
 *    only writer of the evaluator's player count [obj + 0x30] (obj = GP state + 0x2420). Every award evaluator in
 *    0x551A00..0x553B44 loops i < [obj + 0x30] over the menu player manager's 4-entry human-to-seat map
 *    [mgr + 0x17C + 4i]; with 5..8 humans i = 4.. read past it and faulted (measured: 0x553AEC in 0x553A5C, 0x5531A0
 *    in 0x5530C0). Native code already clamps its own per-player arrays there (`; csel`). The count is
 *    capped at 4, so humans 5..8 do not count toward the cup's award grade. x0 = mgr; flags are dead (str, strb, cbz
 *    follow); x30 was saved by the setup's prologue.
 *
 * 3. mk8_hook_v3_item_owner: BL at main+0x17A98 in the Keep/Throw item step 0x17A28, with
 *    0x17A9C replaced by `b 0x17AAC`. Native code reads the holder's ItemOwner [[[Y + 0x240] + 0xE8] + 8 * idx] + 0x11C
 *    (idx = the item's owner racer [x19 + 0x5C], Y = the current scene) with no bound against the owner count
 *    [ItemDirector + 0xE0], unlike its other lookups (0x36710 bounds it and returns null). At the end of a 5..8-human
 *    cup the Award load crashed there (measured, 427 and 429: PC 0x17BC0 <- 0x17A74, 8 humans). This returns w8 = the
 *    owner's byte, or 0 when Y, the director, the array or the owner is null or idx >= the count; the native
 *    the native instruction then skips the step. Uses x8..x10 only (x9 is reloaded at 0x17AEC, x10 first set at 0x17B9C).
 *
 * 4. mk8_hook_v3_view_target: BL at main+0xD0CD8 in the racer-position helper 0xD0C68, which
 *    calls vt+0x150 of the racer view slot [KD + 0x50 + 8 * idx] of the current scene. At a 5..8-human cup end the Award
 *    camera reached a slot holding a stale object (measured, 430, 5p Banana Cup: PC 4 from 0xD0CEC, i.e. vt+0x150 = 4).
 *    If the slot is null or its vt+0x150 does not point into main's text, the helper uses slot 0 (player 1's view)
 *    instead. x8 = KD + 8 * idx and x9 = idx (clamped < 12) on entry; x8, x9, x16, x17 and the flags are dead after.
 *
 * The other end-of-GP fix: the Award's camera director keeps the native four view directors (mk8_v21_zcount,
 * runtime/c12_v21.c). (Until V3-GP-end the tier loop 0x553A5C also stopped at four humans through REPLACEMENTS.)
 */
#include "orig_words.h"
.section .text.hooks,"ax",%progbits
.balign 4
.global mk8_hook_v3_voice_skip
.type mk8_hook_v3_voice_skip,%function
mk8_hook_v3_voice_skip:            /* function entry: x16/x17 and NZCV are free */
    adrp x17, mk8_v3pg
    ldr w17, [x17, :lo12:mk8_v3pg]   /* humans 5..8, or 0 */
    cmp w17, #5                      /* the selector stores only 0 or 5..8 */
    b.hs 1f
    .inst MK8_ORIG_3A8484                /* the replaced instruction */
.global mk8_hook_v3_voice_skip_resume
mk8_hook_v3_voice_skip_resume:
    .word 0x14000000                 /* build.py: b main+0x3A8488 (RecorderVoice continues) */
1:  ret                              /* 5..8 humans: no replay voice */
.size mk8_hook_v3_voice_skip, .-mk8_hook_v3_voice_skip

.balign 4
.global mk8_hook_v3_award_count
.type mk8_hook_v3_award_count,%function
mk8_hook_v3_award_count:
    .inst MK8_ORIG_5519E4             /* the replaced instruction: the human count */
    cmp w8, #4
    b.ls 1f
    mov w8, #4
1:  ret
.size mk8_hook_v3_award_count, .-mk8_hook_v3_award_count

.balign 4
.global mk8_hook_v3_item_owner
.type mk8_hook_v3_item_owner,%function
mk8_hook_v3_item_owner:              /* x8 = Y or 0 (from 0x17A94 / 0x17A8C) */
    cbz x8, 9f
    .inst MK8_ORIG_17A98             /* the replaced instruction: ItemDirector */
    cbz x8, 9f
    ldr w10, [x8, #0xe0]             /* ItemOwner count */
    .inst MK8_ORIG_17AA0           /* owner racer index */
    cmp x9, x10
    b.hs 9f                          /* idx < 0 (unsigned) or idx >= count */
    .inst MK8_ORIG_17A9C
    cbz x8, 9f
    .inst MK8_ORIG_17AA4
    cbz x8, 9f
    .inst MK8_ORIG_17AA8
    ret
9:  mov w8, #0
    ret
.size mk8_hook_v3_item_owner, .-mk8_hook_v3_item_owner

.balign 4
.global mk8_hook_v3_view_target
.type mk8_hook_v3_view_target,%function
mk8_hook_v3_view_target:
    .inst MK8_ORIG_D0CD8             /* the replaced instruction: the view slot */
    cbz x21, 1f
    ldr x16, [x21]                   /* vtable */
    cbz x16, 1f
    ldr x16, [x16, #0x150]
    adr x17, _start
    sub x16, x16, x17
    mov x17, #0xf000
    movk x17, #0x1a4, lsl #16        /* module base - main = 0x1A4F000 */
    add x16, x16, x17                /* vt+0x150 - main */
    mov x17, #0x5750
    movk x17, #0xb5, lsl #16         /* main text size 0xB55750 */
    cmp x16, x17
    b.hs 1f
    ret
1:  sub x8, x8, x9, lsl #3           /* KD */
    .inst MK8_ORIG_D0CD8             /* slot 0 */
    ret
.size mk8_hook_v3_view_target, .-mk8_hook_v3_view_target
