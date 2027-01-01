/* SPDX-License-Identifier: MIT */
/* V3-mii-pick: players 5..8 choose which Mii they race as. Linked after every other object so that no earlier text entry moves.
 *
 * Why. A on the Mii cell opens a list for players 1..4: a page per player, with its own cursor rows, button reads and push
 * record, all of them for four players (S2 skips the push for players 5..8). Players 5..8 therefore always raced as the one Mii
 * their seat started with.
 *
 * What it does. On the Mii cell, L and R (or ZL and ZR) step player 5..8 through the same Miis, in the order of the list; the racer and the
 * name strip follow, and A confirms as before. The step does what the scene's queue consumer 0x4B9024 does for a pick from the
 * list: the seat takes the Mii (0x87504C and its three state bytes), then the suit colour and size (CHN's hover event, event
 * -1 of the player's own queue), then the preview waits for the new face (0x13D234 with flag 1).
 *
 * The seats of players 5..8 are made anew on each visit, with the standard Mii. On the Mii cell a player who chose one before
 * gets it back in the same way.
 *
 * Where. The consumer asks CHN for player p's queue once a frame (mk8_chn_qindex, site MK8_CHN_Q_CONSUME); the link wraps that
 * call (--wrap). Only while the player is choosing (status 3, phase 4) on a Chara M6/M8 scene.
 *
 * Integer code only (-mgeneral-regs-only). Switch mk8_v3_mii_pick_off (BSS): 1 = the seat's own Mii only. */
#include <stdint.h>
#include "chn_layout.h"
#include "scm_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define PAD_L 0x800u             /* L or ZL in the newly pressed bits [descriptor + 0x10] (MEASURED) */
#define PAD_R 0x1000u            /* R or ZR */
#define CHARA_MII 0x1du
#define CHARA_N 0x8c0u
#define STATUS 0xa28u            /* players 5..8's status slots in the scene, 8 bytes each */
#define CHOOSING 3u
#define SEQUENCE 3u              /* the sequence object that holds the Miis: count +0x498, array +0x4A0, ready +0x698 */
#define MII_COUNT 0x498u
#define MII_ARRAY 0x4a0u
#define MII_READY 0x698u
#define MII_MAX 1024u
#define SEAT_MII 0x240u          /* 0x87504C copies the record here */
#define MII_SIZE 0x5cu
#define NAME_CHARS 0x15u         /* 20 characters and the end */

typedef struct {
    uint32_t index[4];           /* 0x00 the Mii player 5 + k took last, plus 1; 0 = none yet */
    uint32_t steps[4];           /* 0x10 */
    uint32_t refused;            /* 0x20 L or R with no Mii, seat or table to use */
    uint32_t count;              /* 0x24 Miis at the latest step */
} mk8_v3mp_block;
_Static_assert(sizeof(mk8_v3mp_block) == 0x28, "mk8_v3mp size");

EXPORT mk8_v3mp_block mk8_v3mp;
EXPORT volatile uint32_t mk8_v3_mii_pick_off;

extern volatile uint32_t mk8_extra_selection[5][4];
extern uint8_t mk8_scm[MK8_SCM_BLOCK_SIZE];
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
extern uint32_t __real_mk8_chn_qindex(uint32_t p, uintptr_t scene, uint32_t site) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

/* A Mii record: 0x5C bytes each, so every second one is on a 4-byte boundary only. */
static inline int ok_mii(uintptr_t address) {
    return address && !(address & 3) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static int chara_scene(uintptr_t scene) {
    uintptr_t objects = (uintptr_t)mk8_scm + 0x30;   /* mk8_scm.obj */
    return ok(scene) && (scene == ptr_at(objects, 8 * MK8_SCM_CHARA6) || scene == ptr_at(objects, 8 * MK8_SCM_CHARA8));
}

/* Player p's own seat, or 0 unless its controller is the one the racer's preview reads (as CHN's mii_seat asks). */
static uintptr_t own_seat(uint32_t p) {
    uintptr_t players = NATIVE(uintptr_t (*)(void), 0x8bd33cu)(), records, seat;
    int32_t rec = NATIVE(int32_t (*)(void *), 0x8ce550u)(mk8_extended_get_handle(p));
    if (!ok(players) || rec < 0 || rec != (int32_t)u32_at(players, 0x1cc + 4 * p) || (uint32_t)rec >= u32_at(players, 0x50)) {
        return 0;
    }
    records = ptr_at(players, 0x58);
    seat = ok(records) ? ptr_at(records, 8 * (uint32_t)rec) : 0;
    return ok(seat) ? seat : 0;
}

/* The preview table, as the consumer finds it: [[root + 0x1B0] + 0x238]. */
static uintptr_t preview_table(void) {
    uintptr_t root = NATIVE(uintptr_t (*)(void), 0x7f7ac0u)(), sequence = ok(root) ? ptr_at(root, 0x1b0) : 0;
    return ok(sequence) ? ptr_at(sequence, 0x238) : 0;
}

/* Writes the Mii's name on player p's strip: 0x821870 fills a sead string, 0x4BE204 sets the L_Name child [[page + 0x1F0] + 8 p]. */
static void show_name(uintptr_t scene, uint32_t p, uintptr_t mii) {
    uint16_t name[NAME_CHARS + 3];
    struct { uintptr_t vt; uint16_t *text; uint32_t size; } string;
    uintptr_t page = ptr_at(scene, 0x728), children, child;
    uint32_t i;
    if (!ok(page) || p >= u32_at(page, 0x1e8)) {
        return;
    }
    children = ptr_at(page, 0x1f0);
    child = ok(children) ? ptr_at(children, 8 * p) : 0;
    if (!ok(child)) {
        return;
    }
    for (i = 0; i < NAME_CHARS + 3; ++i) {
        ((volatile uint16_t *)name)[i] = 0;
    }
    string.vt = ptr_at(main_base(), 0x13070d8) + 0x10;
    string.text = name;
    string.size = NAME_CHARS;
    NATIVE(void (*)(void *, uintptr_t), 0x821870u)(&string, mii);
    NATIVE(void (*)(uintptr_t, const uint16_t *), 0x4be204u)(child, name);
}

static int has(uintptr_t seat, uintptr_t mii) {
    uint32_t i;
    for (i = 0; i < MII_SIZE; i += 4) {
        if (u32_at(seat, SEAT_MII + i) != u32_at(mii, i)) {
            return 0;
        }
    }
    return 1;
}

/* Steps player p when L or R was pressed this frame, or gives back the Mii of an earlier visit. Returns the preview table when
 * the player took another Mii, else 0. */
static uintptr_t step(uintptr_t scene, uint32_t p) {
    mk8_v3mp_block *b = &mk8_v3mp;
    uint32_t k = p - 4, id = SEQUENCE, pressed, count, at, tries, i, before[MII_SIZE / 4];
    int refused;
    uintptr_t desc, miis, array, entry, mii = 0, seat, table;
    if (mk8_v3_mii_pick_off || u32_at(scene, 0x120) != 4 || u32_at(scene, STATUS + 8 * k) != CHOOSING ||
        mk8_extra_selection[0][k] != CHARA_MII) {
        return 0;
    }
    desc = (uintptr_t)mk8_extended_get_handle(p);
    pressed = ok(desc) ? u32_at(desc, 0x10) & (PAD_L | PAD_R) : 0;
    if (pressed != PAD_L && pressed != PAD_R) {
        if (!b->index[k]) {
            return 0;
        }
        pressed = 0;
    }
    miis = NATIVE(uintptr_t (*)(const uint32_t *), 0x8cf5c4u)(&id);
    count = ok(miis) && *(const volatile uint8_t *)(miis + MII_READY) ? u32_at(miis, MII_COUNT) : 0;
    array = count ? ptr_at(miis, MII_ARRAY) : 0;
    seat = own_seat(p);
    table = preview_table();
    b->count = count;
    if (!count || count > MII_MAX || !ok(array) || !seat || !table) {
        b->refused += pressed != 0;
        return 0;
    }
    at = b->index[k];                                /* one more than the index, so 0 steps to the first or the last */
    if (!pressed && at > count) {
        b->index[k] = 0;
        return 0;
    }
    for (tries = 0; tries < count && !mii; ++tries) { /* past an entry without a Mii */
        at = !pressed ? at - 1 : pressed == PAD_R ? (at >= count ? 0 : at) : (at < 2 || at > count ? count - 1 : at - 2);
        entry = ptr_at(array, 8 * at);
        mii = ok(entry) ? ptr_at(entry, 0) : 0;
        mii = ok_mii(mii) ? mii : 0;
        at++;
    }
    if (!mii) {
        b->refused++;
        return 0;
    }
    if (!pressed && has(seat, mii)) {
        return 0;
    }
    for (i = 0; i < MII_SIZE / 4; ++i) {
        ((volatile uint32_t *)before)[i] = u32_at(seat, SEAT_MII + 4 * i);
    }
    NATIVE(void (*)(uintptr_t, uintptr_t), 0x87504cu)(seat, mii);
    refused = !has(seat, mii);
    if (refused) {                                   /* not a Mii to the game, and the seat is empty now: put its own back */
        NATIVE(void (*)(uintptr_t, uintptr_t), 0x87504cu)(seat, (uintptr_t)before);
    }
    *(volatile uint16_t *)(seat + 0x234) = 0x101;
    *(volatile uint8_t *)(seat + 0x236) = 0;
    if (refused) {
        b->index[k] = 0;                             /* do not try it again each frame */
        b->refused++;
        return 0;
    }
    b->index[k] = at;
    b->steps[k]++;
    show_name(scene, p, mii);
    NATIVE(void (*)(uintptr_t, uint32_t, uint32_t), 0x4b4d9cu)(scene, p, 0xffffffffu);
    return table;
}

EXPORT uint32_t __wrap_mk8_chn_qindex(uint32_t p, uintptr_t scene, uint32_t site) {
    uintptr_t table = 0;
    uint32_t index;
    if (site == MK8_CHN_Q_CONSUME && p - 4u <= 3u && chara_scene(scene) && p < u32_at(scene, CHARA_N)) {
        table = step(scene, p);
    }
    index = __real_mk8_chn_qindex(p, scene, site);   /* takes the hover event: suit colour, body and size */
    if (table) {
        NATIVE(void (*)(uintptr_t, uint32_t, uint32_t), 0x13d234u)(table, p, 1);
    }
    return index;
}
