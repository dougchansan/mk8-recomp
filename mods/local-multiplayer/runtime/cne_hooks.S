/* SPDX-License-Identifier: MIT */
/* CNE: the menu's player table built with eight entries at boot (see cne_boot.c). Three BL records inside the native table
 * builder 0x13D588, whose prologue saves x30 (0x13D5B0), so x30 is dead at every site.
 *
 *   0x13D5C8  the native instruction (x19 = the table, x20 = the setup; w0 = 0x10 is live for the call at 0x13D5E0): a
 *             0xB0-byte frame keeps x0..x18, x29, x30 and NZCV around w8 = mk8_cne_count(table, setup, [setup + 0x180]),
 *             written as the replaced 32-bit load would (upper half zero).
 *   0x13D8CC  the native instruction (x0 = the manager, w1 = i, x19 = the table): replaces the call itself, so the caller-saved
 *             registers are dead after it, as after the native call. mk8_cne_prepare(manager, i, table) makes the native call;
 *             when it answers 1 (no seat for entry i, the count set to i) the stub branches to the loop exit 0x13D970 instead
 *             of returning (the builder reloads x30 from its frame; x19, x20 are what the exit reads).
 *   0x8B0194  the native instruction in 0x8B0160 (x0 = the seat record or null, w19 = the seat index): a record goes straight on
 *             (B 0x875EE0, x30 = 0x8B0198 from the record's BL); a null one goes through mk8_cne_seat(w19) first. Only x0
 *             is an argument of 0x875EE0, and the caller-saved registers are dead across the call.
 *   0x13D960  the native instruction at the end of the loop pass (w21 = i): mk8_cne_entry(table, i), then the displaced
 *             load. Only x19..x28 are live there (the next pass starts with a call; the loop exit reloads what it reads)
 *             and NZCV is written by the `cmp` that follows; the stub keeps x0..x18 anyway.
 *
 * Linked after CHN so that no existing stub or helper moves. */
#include "cne_layout.h"

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.macro CNE_SAVE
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

.macro CNE_RESTORE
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

/* 0x13D5C8 */
.balign 4
.global mk8_hook_cne_count
.type mk8_hook_cne_count,%function
mk8_hook_cne_count:
    CNE_SAVE
    mov x0, x19
    mov x1, x20
    ldr w2, [x20, #0x180]
    bl mk8_cne_count
    mov w0, w0
    str x0, [sp, #0x50]
    CNE_RESTORE
    ret
.size mk8_hook_cne_count, . - mk8_hook_cne_count

/* 0x13D8CC */
.balign 4
.global mk8_hook_cne_prepare
.type mk8_hook_cne_prepare,%function
mk8_hook_cne_prepare:
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov x2, x19
    bl mk8_cne_prepare
    ldp x29, x30, [sp], #0x10
    cbnz w0, 1f
    ret
1:
.global mk8_hook_cne_prepare_exit
mk8_hook_cne_prepare_exit:
    .word 0x14000000
.size mk8_hook_cne_prepare, . - mk8_hook_cne_prepare

/* 0x58848: the native instruction in 0x5876C (x20 = the setup): the same frame as the count stub, w8 =
 * mk8_cne_elements(setup, [setup + 0x180]). x30 is saved by 0x5876C's prologue. */
.balign 4
.global mk8_hook_cne_elements
.type mk8_hook_cne_elements,%function
mk8_hook_cne_elements:
    CNE_SAVE
    mov x0, x20
    ldr w1, [x20, #0x180]
    bl mk8_cne_elements
    mov w0, w0
    str x0, [sp, #0x50]
    CNE_RESTORE
    ret
.size mk8_hook_cne_elements, . - mk8_hook_cne_elements

/* 0x4DD70: the entry of the director create tree, reached by B. The stub keeps x0 / x1 (the
 * only arguments) around mk8_cne_tree_enter, runs the native body as a subroutine (the displaced word, then B 0x4DD74; the
 * body's tail call through slot 0x78 returns here too, as x30 is ours), then mk8_cne_tree_leave, and returns to the
 * caller (x30 kept in the frame). At a function entry x2..x18 and NZCV are dead. */
.balign 4
.global mk8_hook_cne_tree
.type mk8_hook_cne_tree,%function
mk8_hook_cne_tree:
    stp x29, x30, [sp, #-0x20]!
    mov x29, sp
    stp x0, x1, [sp, #0x10]
    bl mk8_cne_tree_enter
    ldp x0, x1, [sp, #0x10]
    bl 1f
    bl mk8_cne_tree_leave
    ldp x29, x30, [sp], #0x20
    ret
1:
    .inst MK8_ORIG_4DD70
.global mk8_hook_cne_tree_resume
mk8_hook_cne_tree_resume:
    .word 0x14000000
.size mk8_hook_cne_tree, . - mk8_hook_cne_tree

/* 0x8B0194 */
.balign 4
.global mk8_hook_cne_seat
.type mk8_hook_cne_seat,%function
mk8_hook_cne_seat:
    cbnz x0, 1f
    stp x29, x30, [sp, #-0x10]!
    mov x29, sp
    mov w0, w19
    bl mk8_cne_seat
    ldp x29, x30, [sp], #0x10
1:
.global mk8_hook_cne_seat_native
mk8_hook_cne_seat_native:
    .word 0x14000000
.size mk8_hook_cne_seat, . - mk8_hook_cne_seat

/* 0x13D960 */
.balign 4
.global mk8_hook_cne_entry
.type mk8_hook_cne_entry,%function
mk8_hook_cne_entry:
    CNE_SAVE
    mov x0, x19
    mov w1, w21
    bl mk8_cne_entry
    CNE_RESTORE
    .inst MK8_ORIG_13D960
    ret
.size mk8_hook_cne_entry, . - mk8_hook_cne_entry
