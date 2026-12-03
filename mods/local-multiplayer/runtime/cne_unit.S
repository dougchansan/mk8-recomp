/* SPDX-License-Identifier: MIT */
/* CNE-units: the KartUnit update 0x150A90 made safe under the GDB stub for the units of players 5-8.
 *
 * The eager menu table builds units for players 5-8, and every frame the update looks each one up in the scene's per-seat
 * list: x8 = [[scene + 0x1B0] + 0x240] at 0x150D08, the count [x8 + 0xE0] at 0x150D14, and the unit's record
 * [[x8 + 0xE8] + 8 * racer] at 0x150D24, or null at 0x150D2C when the racer is past the count. Before the scene exists x8 is
 * null; units 4..7 always get a null record, and 0x438B8 / 0x432D4 then read [record + 0x58] and [[record + 0x58] + 0x9C].
 * Without a debugger the emulator answers each of those unmapped reads with 0 and the menu runs (m5-v42); with the GDB stub
 * on, the first one stops the core (m5-v39). These stubs hand the same code mapped memory holding the same zeros, so every
 * value the update computes is the one the emulator produced, and nothing faults:
 *  - 0x150CD0 (the native instruction, the scene without a view manager) is re-targeted at 0x150D08, so both null paths meet here;
 *  - 0x150D08, BL: a null view manager or a null list becomes mk8_cne_empty_list (count 0 at +0xE0, so the record is null);
 *  - 0x150D2C, BL in place of the native instruction: the null record becomes mk8_cne_zero_record, all zeros except [+0x58], which
 *    points back at the record. 0x438B8 then answers 0 (byte +0x41 is 0) and 0x432D4 stores 0 (word +0x9C is 0), exactly as
 *    with the unmapped reads, and x21 is used for nothing else in the function.
 * Both sites are BL records: x30 is saved by the update's prologue and holds the resume address (0x150D0C, 0x150D30) here, so
 * each stub returns with a plain ret. Linked after cne_boot.o so that every earlier text entry keeps its module offset. */

#include "orig_words.h"
.section .text.hooks,"ax",%progbits

.balign 4
.global mk8_hook_cne_unit_view
.type mk8_hook_cne_unit_view,%function
mk8_hook_cne_unit_view:
    cbz x8, 1f
    .inst MK8_ORIG_150D08
    cbnz x8, 2f
1:
    adrp x8, mk8_cne_empty_list
    add x8, x8, :lo12:mk8_cne_empty_list
2:
    ret
.size mk8_hook_cne_unit_view, . - mk8_hook_cne_unit_view

.balign 4
.global mk8_hook_cne_unit_record
.type mk8_hook_cne_unit_record,%function
mk8_hook_cne_unit_record:
    adrp x21, mk8_cne_zero_record
    add x21, x21, :lo12:mk8_cne_zero_record
    str x21, [x21, #0x58]
    ret
.size mk8_hook_cne_unit_record, . - mk8_hook_cne_unit_record

.section .bss.cne_unit,"aw",%nobits
.balign 16
.global mk8_cne_empty_list
.type mk8_cne_empty_list,%object
mk8_cne_empty_list:
    .zero 0xF0
.size mk8_cne_empty_list, . - mk8_cne_empty_list
.global mk8_cne_zero_record
.type mk8_cne_zero_record,%object
mk8_cne_zero_record:
    .zero 0xA0
.size mk8_cne_zero_record, . - mk8_cne_zero_record
