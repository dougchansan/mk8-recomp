/* SPDX-License-Identifier: MIT */
/* V3-preview-pad: the menu's preview karts of players 5..8 read no pad, as those of players 1..4 do. Linked after
 * v3_mii_seat.c, before v3_mii_pick.c.
 *
 * Why (MEASURED in the native build). A kart reads its player's race controls each step: 0x179750 asks 0x8BD4A0 for the pad of the
 * kart's index and copies the held buttons. On the character select the race controls of players 1..4 stay empty, because their
 * pads feed the menu there. C9 keeps those of players 5..8 attached, so L reached the horn of player 5's preview kart. The horn
 * update 0x12FF08 then writes to the kart's driver (0xB0C90) without the test it makes a few instructions earlier, and a preview
 * kart has none: the game stopped.
 *
 * What it does. The call at 0x179770 is re-pointed here. For a preview kart (the kart table's menu byte +0xE9, the test 0x16CB24
 * makes) of index 4..7 the answer is -1, "no pad": the caller then reads no buttons. Every other call gets the native answer.
 *
 * Integer code only (-mgeneral-regs-only). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

/* The scene's kart table [[root + 0x1B0] + 0x238] holds preview karts. */
static int menu_karts(void) {
    uintptr_t root = NATIVE(uintptr_t (*)(void), 0x7f7ac0u)(), sequence = ok(root) ? ptr_at(root, 0x1b0) : 0;
    uintptr_t table = ok(sequence) ? ptr_at(sequence, 0x238) : 0;
    return ok(table) && *(const volatile uint8_t *)(table + 0xe9);
}

EXPORT int32_t mk8_v3_preview_pad(uint32_t index) {
    if (index - 4u <= 3u && menu_karts()) {
        return -1;
    }
    return NATIVE(int32_t (*)(uint32_t), 0x8bd4a0u)(index);
}
