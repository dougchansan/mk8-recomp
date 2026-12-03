/* SPDX-License-Identifier: MIT */
/* V3-base: V3-layout's slot is added to each stand's own base, so the game's slides and its park still move the stand. Linked
 * after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, run m5-v60). The stand states (the X + 0x188 machine 0x14A12C) move a stand only through its base X + 0xEC:
 *  - state 0 (enter 0x148254) and state 14 (enter 0x149DCC) park it at the vector 0x132046C, (-120, 0, -120), out of every
 *    camera; the row writer 0x147488 parks it too;
 *  - state 1 (0x1485B8 / 0x1486DC) slides it in from preset fields 21..23 to 0, and state 2 (0x148C4C / 0x148CF4) out to them;
 *  - when kart select ends, state 12 (0x149A88 / 0x149B10) slides it out along fields 25..27 and hands over to state 14.
 * The cup select then draws one full-screen view (RLM layout 0, context class 0) with player 1's record, so whatever carries
 * view bit 0 and stands in front of that camera shows. In the native four-player game every stand is parked there (state 14,
 * base (-120, 0, -120), turntables too). V3-layout wrote its slot as the absolute base every frame, after the state machine,
 * so on the eight-player page neither the slides nor the park took. When the cup select switched the layout to 0, V3-layout
 * stopped and left player 1's stand at its slot (base 0) and player 3's lowered one, both in view 0, in front of the
 * full-screen camera (m5-v59 H5; m5-v60 probes c7-cup / c4-cup).
 *
 * What it does. The link wraps mk8_v3_stand_place (--wrap), so the unchanged V3-layout stub calls __wrap_mk8_v3_stand_place(X).
 * It runs V3-layout, then rebuilds the base of player p = X + 0xC0:
 *  - The game's base is the base found on entry, unless that is still the one this helper left for the same X (then nothing
 *    has written it since, and the game's base is the one recorded then).
 *  - When V3-layout placed the stand in this call (its placed counter moved), it wrote its slot as the base: zero for an upper
 *    slot, the lowering for a lower one. The base becomes the game's base plus that slot, except that a parked game base is
 *    left as it is.
 *  - Otherwise (a native player, another layout, mk8_v3l_off) the base is the game's own, so a slot added in an earlier frame
 *    is taken back as soon as V3-layout stops placing the stand, e.g. when the cup select switches the layout.
 * 0x14805C then hands that base to the model and to the turntable, as before.
 *
 * Compiled with FP: the base addition is float. The V3-layout stub sits on a call boundary (0x147FD8's native instruction), so the
 * caller-saved FP registers are dead there. No literal constants: the park vector is read from the game, so nothing joins
 * the module's earlier rodata. Switch (BSS): mk8_v3a_off (1 = V3-layout's slot is the absolute base, as in m5-v54..v59; the
 * game's base is still tracked, so the switch can be flipped while a page is open). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3B_MAGIC UINT64_C(0x4d4b385633424153) /* "MK8V3BAS" */
#define PARK_VECTOR 0x132046cu                 /* (-120, 0, -120): a parked stand's base (states 0 and 14, 0x147488) */
#define V3L_PLACED 0x18u                       /* mk8_v3l.placed (runtime/v3_layout.c) */

typedef struct {
    uint64_t magic;            /* 0x00 */
    uint32_t version;          /* 0x08 */
    uint32_t last_p;           /* 0x0C */
    uint64_t calls;            /* 0x10 */
    uint64_t offsets;          /* 0x18 bases rebuilt as the game's base plus V3-layout's slot */
    uint64_t parked;           /* 0x20 placements that left the game's park as it was */
    uint64_t returned;         /* 0x28 bases given back to the game's value once V3-layout no longer placed the stand */
    uint64_t game_writes;      /* 0x30 calls that found a base the game had written since this helper's last call */
    uint32_t game[8][3];       /* 0x38 per player: the game's own base (float bits) */
    uint32_t left[8][3];       /* 0x98 per player: the base this helper left (float bits) */
    uint64_t stand[8];         /* 0xF8 per player: the stand X those two belong to */
} mk8_v3a_block;
_Static_assert(sizeof(mk8_v3a_block) == 0x138, "mk8_v3a size");

EXPORT mk8_v3a_block mk8_v3a;
EXPORT volatile uint32_t mk8_v3a_off;

/* hidden: with -fno-plt a default-visibility external reference would go through a GOT slot, which nothing relocates here */
extern volatile uint8_t mk8_v3l[] __attribute__((visibility("hidden")));
extern void __real_mk8_v3_stand_place(uintptr_t x) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline uint64_t v3l_placed(void) {
    return *(const volatile uint64_t *)(mk8_v3l + V3L_PLACED);
}

static mk8_v3a_block *block(void) {
    mk8_v3a_block *b = &mk8_v3a;
    if (b->magic != V3B_MAGIC) {
        b->magic = V3B_MAGIC;
        b->version = 1;
    }
    return b;
}

/* a + b on float bits */
static uint32_t add_bits(uint32_t a, uint32_t b) {
    union { uint32_t u; float f; } x = {a}, y = {b}, r;
    r.f = x.f + y.f;
    return r.u;
}

EXPORT void __wrap_mk8_v3_stand_place(uintptr_t x) {
    mk8_v3a_block *b;
    uintptr_t park;
    uint64_t placed;
    uint32_t p, k, own, parked, cur[3], game[3], out[3];
    if (!ok(x) || (p = u32_at(x, 0xc0)) > 7) {
        __real_mk8_v3_stand_place(x);
        return;
    }
    b = block();
    b->calls++;
    b->last_p = p;
    own = b->stand[p] == x;
    for (k = 0; k < 3; ++k) {
        cur[k] = u32_at(x, 0xec + 4 * k);
        own &= cur[k] == b->left[p][k];
    }
    for (k = 0; k < 3; ++k) {
        game[k] = own ? b->game[p][k] : cur[k];
    }
    b->game_writes += !own && b->stand[p] == x;
    placed = v3l_placed();
    __real_mk8_v3_stand_place(x);
    if (mk8_v3a_off) {
        for (k = 0; k < 3; ++k) {
            out[k] = u32_at(x, 0xec + 4 * k);      /* V3-layout's absolute slot, or the base it left alone */
        }
    } else if (v3l_placed() != placed) {
        park = main_base() + PARK_VECTOR;
        parked = 1;
        for (k = 0; k < 3; ++k) {
            parked &= game[k] == u32_at(park, 4 * k);
        }
        for (k = 0; k < 3; ++k) {
            out[k] = parked ? game[k] : add_bits(game[k], u32_at(x, 0xec + 4 * k));
        }
        if (parked) {
            b->parked++;
        } else {
            b->offsets++;
        }
    } else {
        for (k = 0; k < 3; ++k) {
            out[k] = game[k];
        }
        b->returned += out[0] != cur[0] || out[1] != cur[1] || out[2] != cur[2];
    }
    for (k = 0; k < 3; ++k) {
        *(volatile uint32_t *)(x + 0xec + 4 * k) = out[k];
        b->game[p][k] = game[k];
        b->left[p][k] = out[k];
    }
    b->stand[p] = x;
}
