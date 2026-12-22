/* SPDX-License-Identifier: MIT */
/* V3-pads (F3): the pad pool's three per-position tables hold 16 entries instead of 7, so the eighth player's pad (position
 * 7) and the handheld (position 8, since the Npad list has nine ids) have entries. Linked after every other object so that
 * no earlier text entry moves.
 *
 * Why (ARCHITECTURE "Pad tables", m5a era; the eight-player applet loop since). The pool built by 0x7D6414 allocates
 * pool + 0x98 (int local index per pad position, 0x1C bytes), + 0xA0 (byte, 7) and + 0xA8 (int, 0x1C) and fills entries
 * 0..6 (-1, 0, 0). Every user indexes them by pad position with no bound. Seven players use positions 0..6; P8's pad is
 * at position 7, past the end, so F0 (guest.c, the direct assignment of pads to locals 4..R-1) has to skip it, P8's
 * descriptor never becomes valid, and character select re-shows the controller applet for ever.
 *
 * What it does: the three native instructions of 0x7D6414 (0x7D6450, 0x7D6460, 0x7D646C) call these instead, which allocate the
 * 16-entry size from the same allocator and fill all 16 entries as the native init fills 0..6 (it then rewrites 0..6
 * with the same values). guest.c's F0 and its validity telemetry now accept positions 0..7.
 *
 * The game's pool resets (0x7D5E20, 0x7D5F5C) clear positions 0..6 only, so P8's entry 7 outlives its bind. In the second
 * eight-player character select of a boot the scene object is the same one, F0's done bit is still set and entry 7 still
 * names local 7, so F0 took P8 for assigned and the controller applet came back after every OK (MEASURED 2026-12-12:
 * local 7 unbound, entry 7 = 7 / 1 / 15, entries 0..6 clear; clearing it by hand let the select go on). The wrapper of
 * mk8_valid_pre (--wrap) clears such an entry as those resets clear 0..6, before F0 looks at it.
 *
 * Integer code only; reached only through BLs on call boundaries. No switch: the tables are always 16 long. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3Q_MAGIC UINT64_C(0x4d4b385633504144) /* "MK8V3PAD" */
#define ENTRIES 16u
#define NATIVE_ENTRIES 7u       /* positions the game's own pool code allocates and clears */
#define P8 7u                   /* local index of the eighth player */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t last_size;      /* 0x0C the native size of the latest call */
    uint64_t allocs[3];      /* 0x10 calls per table (+0x98, +0xA0, +0xA8) */
    uint64_t tables[3];      /* 0x28 the latest tables */
    uint64_t fails;          /* 0x40 allocations that returned null */
} mk8_v3q_block;
_Static_assert(sizeof(mk8_v3q_block) == 0x48, "mk8_v3q size");

EXPORT mk8_v3q_block mk8_v3q;

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3q_block *block(void) {
    mk8_v3q_block *b = &mk8_v3q;
    if (b->magic != V3Q_MAGIC) {
        b->magic = V3Q_MAGIC;
        b->version = 1;
    }
    return b;
}

/* 0x60B04C(size), then every entry set to fill (width 4 or 1). */
static uintptr_t table(uint32_t k, uint32_t size, uint32_t width, uint32_t fill) {
    mk8_v3q_block *b = block();
    uintptr_t t = ((uintptr_t (*)(uint32_t))(main_base() + UINT64_C(0x60b04c)))(width * ENTRIES);
    uint32_t i;
    b->last_size = size;
    b->allocs[k]++;
    b->tables[k] = t;
    if (!t) {
        b->fails++;
        return 0;
    }
    for (i = 0; i < ENTRIES; ++i) {
        if (width == 4) {
            *(volatile uint32_t *)(t + 4 * i) = fill;
        } else {
            *(volatile uint8_t *)(t + i) = (uint8_t)fill;
        }
    }
    return t;
}

/* 0x7D6450: pool + 0x98, the local index of each pad position (-1: none). */
EXPORT uintptr_t mk8_v3q_tab98(uint32_t size) {
    return table(0, size, 4, 0xffffffffu);
}

/* 0x7D6460: pool + 0xA0, one byte per pad position. */
EXPORT uintptr_t mk8_v3q_taba0(uint32_t size) {
    return table(1, size, 1, 0);
}

/* 0x7D646C: pool + 0xA8, one int per pad position. */
EXPORT uintptr_t mk8_v3q_taba8(uint32_t size) {
    return table(2, size, 4, 0);
}

/* Only for P8 (j = 7) of eight players. An entry at a position the native resets do not reach is left over when it names
 * local 7 while local 7 is unbound: state [+0x78C], request [+0x774] and selected pad [+0x790] all zero (F0's busy test). */
static void drop_stale(void) {
    uintptr_t pool = ((uintptr_t (*)(void))(main_base() + UINT64_C(0x8bd320)))();
    uintptr_t locals, local, tab98, taba0, taba8;
    uint32_t i;
    if (!pool || *(volatile uint32_t *)(pool + 0x50) <= P8) {
        return;
    }
    locals = *(volatile uintptr_t *)(pool + 0x58);
    tab98 = *(volatile uintptr_t *)(pool + 0x98);
    taba0 = *(volatile uintptr_t *)(pool + 0xa0);
    taba8 = *(volatile uintptr_t *)(pool + 0xa8);
    if (!locals || !tab98 || !taba0 || !taba8) {
        return;
    }
    local = *(volatile uintptr_t *)(locals + 8 * P8);
    if (!local || *(volatile uint32_t *)(local + 0x78c) || *(volatile uint8_t *)(local + 0x774) ||
        *(volatile uint64_t *)(local + 0x790)) {
        return;
    }
    for (i = NATIVE_ENTRIES; i < ENTRIES; ++i) {
        if (*(volatile uint32_t *)(tab98 + 4 * i) == P8) {
            *(volatile uint32_t *)(tab98 + 4 * i) = 0xffffffffu;
            *(volatile uint8_t *)(taba0 + i) = 0;
            *(volatile uint32_t *)(taba8 + 4 * i) = 0;
        }
    }
}

extern void __real_mk8_valid_pre(void *desc, uint32_t flag, void *scene, uint32_t r, uint32_t j)
    __attribute__((visibility("hidden")));

EXPORT void __wrap_mk8_valid_pre(void *desc, uint32_t flag, void *scene, uint32_t r, uint32_t j) {
    if (r == 8 && j == P8) {
        drop_stale();
    }
    __real_mk8_valid_pre(desc, flag, scene, r, j);
}
