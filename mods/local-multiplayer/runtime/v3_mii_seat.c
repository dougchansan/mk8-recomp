/* SPDX-License-Identifier: MIT */
/* V3-mii-seat: a menu entry that shows player 1's racer also takes player 1's Mii. Linked after every other object so that no
 * earlier text entry moves.
 *
 * Why (MEASURED, Linux suyu, package 466, 4 and 8 players). CNE builds the menu's player table with eight entries, and an entry
 * whose player has no seat (A[i] = [players + 0x1CC + 4 i] = -1) is built from player 1's racer. When player 1 raced as a Mii,
 * the driver's constructor 0xD4E0C sees racer 0x1D (or 0x34) and asks for the Mii itself, but through A[i] again: the seat is
 * null, the 0x5C-byte Mii record is copied from address 0, and the face is drawn from a model that was never made. Every way
 * back to the menu ended in a black screen. The unmodified game builds four entries, which always have a seat.
 *
 * What it does. The constructor's three calls of 0x87EDF8 (player i -> seat index) come here. A seat with a Mii record keeps
 * the native answer, which covers every player and every race. Otherwise the answer is player 1's seat, if that has a record.
 *
 * Integer code only (-mgeneral-regs-only). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define PLAYERS 0x8bd33cu   /* () -> the player list: the seat records at [+0x58], count +0x50 */
#define SEAT_OF 0x87edf8u   /* (i) -> A[i], or -1 */
#define MII_STATE 0x23cu    /* the seat record's Mii state: 1 = the record at +0x240 is filled */

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static int has_mii(uint32_t seat) {
    uintptr_t players = NATIVE(uintptr_t (*)(void), PLAYERS)(), records, record;
    if (!players || seat >= *(const volatile uint32_t *)(players + 0x50)) {
        return 0;
    }
    records = *(const volatile uintptr_t *)(players + 0x58);
    record = records ? *(const volatile uintptr_t *)(records + 8 * (uintptr_t)seat) : 0;
    return record && *(const volatile uint32_t *)(record + MII_STATE) == 1;
}

EXPORT uint32_t mk8_v3_mii_seat(uint32_t player) {
    uint32_t seat = NATIVE(uint32_t (*)(uint32_t), SEAT_OF)(player), first;
    if (has_mii(seat)) {
        return seat;
    }
    first = NATIVE(uint32_t (*)(uint32_t), SEAT_OF)(0);
    return has_mii(first) ? first : seat;
}
