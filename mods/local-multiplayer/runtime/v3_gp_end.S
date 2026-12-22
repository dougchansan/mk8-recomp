/* SPDX-License-Identifier: MIT */
/* V3-GP-end stubs (runtime/v3_gp_end.c holds the block, the switch and the replay-voice check), linked after every other
 * object so that no earlier text entry, data or BSS symbol moves. Static research gpend58 (private notes); the end-of-cup
 * limits of package 431 (runtime/v3_voice_guard.S) are lifted here as Switch 2 does, and the four records of that file that
 * are changed are re-pointed at the stubs below (its own stubs stay in place, unreferenced, so nothing before them moves).
 *
 * Every path is inert at 1..4 humans: the award evaluators then never see an index >= 4 (the count they loop to is the human
 * count, at most 4), and the replay-voice and view-target paths are gated on mk8_v3pg[0] (the human count V3-pause-page
 * captured at race load: 5..8, or 0 for 1..4 humans and battle), exactly as the 431 voice guard was. mk8_v3ge_off = 1 puts
 * back the 431 behaviour: count capped at 4, replay voice skipped for 5..8 humans, view target without the count bound.
 *
 * (a) Award grade counts humans 5..8 (Switch 2 0x612A00: the human map and the evaluator's status array are 8 wide).
 *   0x5519E4  mk8_hook_v3ge_count (BL; x0 = the menu player manager): replays the human-count read, caps it at 8 (4 when
 *             switched off) and counts. x16, x17 and NZCV only (the setup's next flag user sets them again).
 *   seven D[i] reads, one per evaluator loop (BL; the next instruction sets the flags again; x16, x17 free in 0x5519A0..
 *             0x553B48): index < 4 replays the native read; 4..11 read A[i] at [mgr + 0x1CC + 4i] (the racer entry -> seat
 *             map 0x8B0160 also uses for player i); a negative A[i] or an index >= 12 gives D[0] (player 1's seat). The
 *             base register already holds mgr + 4i, so mgr = base - 4i.
 *   eight status-slot addresses (BL; four writers in the setup, four readers in the evaluators): index 4..7 points at the
 *             module shadow mk8_v3ge.status[i - 4] (minus the native +0x10 the code adds), any other index replays the native
 *             word (index >= 8 then gets the native clamp, slot 0). The index test uses no flags, so NZCV are kept.
 *   The tier-loop REPLACEMENTS of package 427 are dropped: the native loop runs to the count.
 * (b) Replay voice for 5..8 humans: event count, voice-object chain and view-slot checks instead of the blanket skip.
 *   0x3A8484  mk8_hook_v3ge_voice (B, function entry): 1..4 humans: replay and continue natively. Switched off: return (the
 *             431 skip). Else the frame's event count [x1 + [x0 + 0x1D4]] must not exceed the recorder's capacity
 *             [x0 + 0x278]; a larger (stale) count returns at once.
 *   0x3A8528  mk8_hook_v3ge_voice_d (BL in place of the call 0x142574, x0 = the view slot, x8 = KD + 8 idx, x9 = idx): 1..4
 *             humans tail-branch to 0x142574; else mk8_v3ge_voice_d returns the sound object D or 0.
 *   0x3A8538  mk8_hook_v3ge_voice_play (BL in place of the call 0xB135C): D == 0 (5..8 only) skips the event (its result is
 *             unused); else a tail branch to 0xB135C.
 * (c) Award camera: 0xD0CD8 mk8_hook_v3ge_view (BL): the 431 fallback to slot 0 for a null slot or a vt+0x150 outside main
 *   text, plus, for 5..8 humans, a fallback when idx >= the native slot count [KD + 0xC0]. x0 = the current sequence X at this
 *   site (read only); x8, x9, x16, x17 and NZCV are dead after it. Counters, the last idx and the sequence type [X + 0x184].
 * (d) Replay seats: 0x87A628 mk8_hook_v3ge_replay_seat (BL; x8 = seat i, x24 = i, x19 = the player manager, x21 = the
 *   recording's setup). The replay loader 0x87A4E8 gives the recorded racers the 16 seats that no local human holds, so with
 *   5..8 humans only 11..8 of 12 racers get one; the scene is built without the last ones while the recording still moves
 *   their items and cameras (measured on 449b, 8p cup end: racer table count 8, item of racer 11, null slot, PC 4). Switch 2
 *   has 20 seats there (0xAD7920). The stub answers "not local" (1) for the last local seats, exactly as many as the racers
 *   still need, so they take racers in seat order, which is the order 0x879F28 rebuilds the entries in. The loader has already
 *   saved the seat and the native restore 0x87A7D0 puts all 16 back. Nothing is lent while 16 - humans >= racers, so never
 *   at 1..4 humans. w9 is the answer; x10..x14 and NZCV are dead there (a call returned just before).
 * The `.word 0x14000000` placeholders are resolved by build.py (M5A_RESUMES). */

#include "orig_words.h"

#define GE_LAST_COUNT 0x0c
#define GE_SETUPS 0x10
#define GE_CAPPED 0x14
#define GE_EXT_LOADS 0x18
#define GE_EXT_FALLBACKS 0x1c
#define GE_SHADOW_WRITES 0x20
#define GE_SHADOW_READS 0x24
#define GE_LAST_SEAT 0x28
#define GE_VOICE_ENTRIES 0x50
#define GE_VOICE_SKIP_COUNT 0x54
#define GE_VOICE_LAST_COUNT 0x74
#define GE_VIEW_FB_BAD 0x78
#define GE_VIEW_FB_COUNT 0x7c
#define GE_VIEW_LAST_K 0x80
#define GE_VIEW_LAST_TYPE 0x84
#define GE_VIEW_KD_COUNT 0x88
#define GE_REPLAY_SEATS 0x8c

.section .text.hooks,"ax",%progbits

.macro GE_BUMP base, field, scratch
    ldr \scratch, [\base, #\field]
    add \scratch, \scratch, #1
    str \scratch, [\base, #\field]
.endm

/* ---- (a) ---------------------------------------------------------------------------------------------------------- */
.balign 4
.global mk8_hook_v3ge_count
.type mk8_hook_v3ge_count,%function
mk8_hook_v3ge_count:
    .inst MK8_ORIG_5519E4               /* w8 = the human count */
    adrp x16, mk8_v3ge
    add x16, x16, :lo12:mk8_v3ge
    movz x17, #0x4531
    movk x17, #0x3347, lsl #16
    movk x17, #0x3856, lsl #32
    movk x17, #0x4d4b, lsl #48          /* "MK8V3GE1" */
    str x17, [x16]
    mov w17, #1
    str w17, [x16, #8]                  /* version */
    str w8, [x16, #GE_LAST_COUNT]
    GE_BUMP x16, GE_SETUPS, w17
    adrp x17, mk8_v3ge_off
    ldr w17, [x17, :lo12:mk8_v3ge_off]
    cbnz w17, 4f
    cmp w8, #8
    b.ls 9f
    mov w8, #8
    b 8f
4:  cmp w8, #4                          /* switched off: the 431 cap */
    b.ls 9f
    mov w8, #4
8:  GE_BUMP x16, GE_CAPPED, w17
9:  ret
.size mk8_hook_v3ge_count, .-mk8_hook_v3ge_count

/* D[i] read: \dst <- the seat of human \idx; \base = mgr + 4 * \idx. */
.macro GE_SEAT site, orig, dst, base, idx
.balign 4
.global mk8_hook_v3ge_seat_\site
.type mk8_hook_v3ge_seat_\site,%function
mk8_hook_v3ge_seat_\site:
    lsr x16, \idx, #2
    cbnz x16, 1f
    .inst \orig                         /* index 0..3: the native read */
    ret
1:  adrp x17, mk8_v3ge
    add x17, x17, :lo12:mk8_v3ge
    cmp \idx, #12
    b.hs 2f
    ldrsw x16, [\base, #0x1cc]          /* A[i] */
    tbnz x16, #63, 2f
    mov \dst, x16
    str w16, [x17, #GE_LAST_SEAT]
    GE_BUMP x17, GE_EXT_LOADS, w16
    ret
2:  sub x16, \base, \idx, lsl #2        /* mgr */
    ldrsw \dst, [x16, #0x17c]           /* D[0] */
    GE_BUMP x17, GE_EXT_FALLBACKS, w16
    ret
.size mk8_hook_v3ge_seat_\site, .-mk8_hook_v3ge_seat_\site
.endm

GE_SEAT 551A08, MK8_ORIG_551A08, x8, x8, x21
GE_SEAT 551BA0, MK8_ORIG_551BA0, x9, x9, x26
GE_SEAT 552088, MK8_ORIG_552088, x8, x8, x28
GE_SEAT 552E9C, MK8_ORIG_552E9C, x8, x8, x21
GE_SEAT 553158, MK8_ORIG_553158, x8, x8, x26
GE_SEAT 5534D8, MK8_ORIG_5534D8, x8, x8, x22
GE_SEAT 553AA4, MK8_ORIG_553AA4, x8, x8, x21

/* Status-slot address: \dst <- &status[\idx] - 0x10 (the code then adds 0x10). Flags untouched. */
.macro GE_SLOT site, orig, dst, idx, counter
.balign 4
.global mk8_hook_v3ge_slot_\site
.type mk8_hook_v3ge_slot_\site,%function
mk8_hook_v3ge_slot_\site:
    lsr x16, \idx, #2
    sub x16, x16, #1
    cbnz x16, 1f                        /* not 4..7 */
    adrp x17, mk8_v3ge
    add x17, x17, :lo12:mk8_v3ge
    GE_BUMP x17, \counter, w16
    add \dst, x17, \idx, lsl #3         /* status[i - 4] lives at block + 0x30 + 8 (i - 4) = block + 0x10 + 8 i */
    ret
1:  .inst \orig
    ret
.size mk8_hook_v3ge_slot_\site, .-mk8_hook_v3ge_slot_\site
.endm

GE_SLOT 551A44, MK8_ORIG_551A44, x9, x21, GE_SHADOW_WRITES
GE_SLOT 551A70, MK8_ORIG_551A70, x9, x21, GE_SHADOW_WRITES
GE_SLOT 551A8C, MK8_ORIG_551A8C, x9, x21, GE_SHADOW_WRITES
GE_SLOT 551AA4, MK8_ORIG_551AA4, x8, x21, GE_SHADOW_WRITES
GE_SLOT 551BE0, MK8_ORIG_551BE0, x22, x26, GE_SHADOW_READS
GE_SLOT 552110, MK8_ORIG_552110, x27, x28, GE_SHADOW_READS
GE_SLOT 552F24, MK8_ORIG_552F24, x11, x21, GE_SHADOW_READS
GE_SLOT 553034, MK8_ORIG_553034, x22, x20, GE_SHADOW_READS

/* ---- (b) ---------------------------------------------------------------------------------------------------------- */
.balign 4
.global mk8_hook_v3ge_voice
.type mk8_hook_v3ge_voice,%function
mk8_hook_v3ge_voice:                    /* function entry: x16/x17 and NZCV are free */
    adrp x17, mk8_v3pg
    ldr w17, [x17, :lo12:mk8_v3pg]
    cmp w17, #5
    b.lo 8f                             /* 1..4 humans: native */
    adrp x17, mk8_v3ge_off
    ldr w17, [x17, :lo12:mk8_v3ge_off]
    cbnz w17, 9f                        /* switched off: no replay voice (431) */
    ldrsw x16, [x0, #0x1d4]
    ldr w16, [x1, x16]                  /* this frame's event count */
    ldr w17, [x0, #0x278]               /* the recorder's capacity */
    cmp w16, w17
    adrp x17, mk8_v3ge
    add x17, x17, :lo12:mk8_v3ge
    str w16, [x17, #GE_VOICE_LAST_COUNT]
    b.gt 7f
    GE_BUMP x17, GE_VOICE_ENTRIES, w16
8:  .inst MK8_ORIG_3A8484
.global mk8_hook_v3ge_voice_resume
mk8_hook_v3ge_voice_resume:
    .word 0x14000000                    /* build.py: b main+0x3A8488 */
7:  GE_BUMP x17, GE_VOICE_SKIP_COUNT, w16
9:  ret
.size mk8_hook_v3ge_voice, .-mk8_hook_v3ge_voice

.balign 4
.global mk8_hook_v3ge_voice_d
.type mk8_hook_v3ge_voice_d,%function
mk8_hook_v3ge_voice_d:                  /* replaces a call: x0..x18 and NZCV are the callee's */
    adrp x16, mk8_v3pg
    ldr w16, [x16, :lo12:mk8_v3pg]
    cmp w16, #5
    b.lo 1f
    adrp x16, mk8_v3ge_off
    ldr w16, [x16, :lo12:mk8_v3ge_off]
    cbnz w16, 1f
    mov x2, x9
    mov x1, x8
    b mk8_v3ge_voice_d                  /* returns D or 0 to the caller */
1:
.global mk8_hook_v3ge_voice_d_native
mk8_hook_v3ge_voice_d_native:
    .word 0x14000000                    /* build.py: b main+0x142574 */
.size mk8_hook_v3ge_voice_d, .-mk8_hook_v3ge_voice_d

.balign 4
.global mk8_hook_v3ge_voice_play
.type mk8_hook_v3ge_voice_play,%function
mk8_hook_v3ge_voice_play:               /* replaces a call whose result is unused */
    adrp x16, mk8_v3pg
    ldr w16, [x16, :lo12:mk8_v3pg]
    cmp w16, #5
    b.lo 1f
    cbz x0, 2f                          /* 5..8: no valid sound object, skip the event */
1:
.global mk8_hook_v3ge_voice_play_native
mk8_hook_v3ge_voice_play_native:
    .word 0x14000000                    /* build.py: b main+0xB135C */
2:  ret
.size mk8_hook_v3ge_voice_play, .-mk8_hook_v3ge_voice_play

/* ---- (c) ---------------------------------------------------------------------------------------------------------- */
.balign 4
.global mk8_hook_v3ge_view
.type mk8_hook_v3ge_view,%function
mk8_hook_v3ge_view:
    .inst MK8_ORIG_D0CD8                /* the replaced instruction: x21 = the view slot */
    cbz x21, 5f
    ldr x16, [x21]                      /* vtable */
    cbz x16, 5f
    ldr x16, [x16, #0x150]
    adr x17, _start
    sub x16, x16, x17
    mov x17, #0xf000
    movk x17, #0x1a4, lsl #16           /* module base - main = 0x1A4F000 */
    add x16, x16, x17                   /* vt+0x150 - main */
    mov x17, #0x5750
    movk x17, #0xb5, lsl #16            /* main text size 0xB55750 */
    cmp x16, x17
    b.hs 5f
    adrp x16, mk8_v3pg
    ldr w16, [x16, :lo12:mk8_v3pg]
    cmp w16, #5
    b.lo 9f                             /* 1..4 humans: no count bound */
    adrp x16, mk8_v3ge_off
    ldr w16, [x16, :lo12:mk8_v3ge_off]
    cbnz w16, 9f
    sub x16, x8, x9, lsl #3             /* KD */
    ldr w16, [x16, #0xc0]               /* its slot count */
    cmp x9, x16
    b.lo 9f
    adrp x17, mk8_v3ge
    add x17, x17, :lo12:mk8_v3ge
    str w16, [x17, #GE_VIEW_KD_COUNT]
    GE_BUMP x17, GE_VIEW_FB_COUNT, w16
    b 6f
5:  adrp x17, mk8_v3ge
    add x17, x17, :lo12:mk8_v3ge
    GE_BUMP x17, GE_VIEW_FB_BAD, w16
6:  str w9, [x17, #GE_VIEW_LAST_K]
    mov w16, #-1
    cbz x0, 7f
    ldr w16, [x0, #0x184]               /* the current sequence's type (4 = Race, 6 = Award) */
7:  str w16, [x17, #GE_VIEW_LAST_TYPE]
    sub x8, x8, x9, lsl #3              /* KD */
    .inst MK8_ORIG_D0CD8                /* slot 0 */
9:  ret
.size mk8_hook_v3ge_view, .-mk8_hook_v3ge_view

/* ---- (d) ---------------------------------------------------------------------------------------------------------- */
.balign 4
.global mk8_hook_v3ge_replay_seat
.type mk8_hook_v3ge_replay_seat,%function
mk8_hook_v3ge_replay_seat:
    .inst MK8_ORIG_87A628               /* w9 = the seat's type (0 = local human) */
    cbnz w9, 9f
    adrp x10, mk8_v3ge_off
    ldr w10, [x10, :lo12:mk8_v3ge_off]
    cbnz w10, 9f
    ldr x10, [x19, #0x58]               /* the 16 seats */
    mov x11, #0
    mov w12, #0                         /* local seats */
    mov w13, #0                         /* ... from this one on */
1:  add x14, x10, x11, lsl #3
    ldr x14, [x14]
    ldr w14, [x14, #0x44]
    cbnz w14, 2f
    add w12, w12, #1
    cmp x11, x24
    b.lo 2f
    add w13, w13, #1
2:  add x11, x11, #1
    cmp x11, #16
    b.ne 1b
    ldr w14, [x21, #0x180]              /* recorded racers */
    add w14, w14, w12
    cmp w14, #16
    b.ls 9f                             /* the other seats are enough */
    sub w14, w14, #16                   /* seats to borrow: the last ones */
    cmp w13, w14
    b.hi 9f
    adrp x10, mk8_v3ge
    add x10, x10, :lo12:mk8_v3ge
    GE_BUMP x10, GE_REPLAY_SEATS, w11
    mov w9, #1
9:  ret
.size mk8_hook_v3ge_replay_seat, .-mk8_hook_v3ge_replay_seat
