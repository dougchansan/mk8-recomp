/* SPDX-License-Identifier: MIT */
/* V3-start: every player's character-select cursor starts on a character of its own. Linked after every other object so
 * that no earlier text entry moves.
 *
 * Why (MEASURED, run m5-v66, six players on rig 2). When the character page opens, the per-player loop of 0x4B7338 places
 * each player's row on the cell of its saved character ([owner + 0x1FB4 + 4 p], 0x4B79EC): `0x8BF908(mgr, p, cell, 0, 1,
 * 0)` at 0x4B7A60, for p = 0..R-1 (players 5..8 included; their rows are C7-S1's sidecars through 0x8C0800). On a fresh
 * profile every saved character is Mario, so all six calls passed cell 0 and every cursor sat on Mario, only the top one
 * visible. The group placement at 0x4B87F0 ([page + 0x8C8] != -1) did not run.
 *
 * What it does. mk8_v3_start_place replaces that BL (x0 = mgr, w1 = p, w2 = cell, w3..w5 the native's flags). It keeps one
 * pass per manager: a call for a player already placed in the pass, or for another manager, starts a new one. When an
 * earlier player of the pass took the cell, the player gets the next cell after it (wrapping over the manager's [mgr + 0x10]
 * cells) that no player of the pass took and that is eligible for it as 0x8BF908's first placement requires (pane =
 * [[mgr + 0x18] + 8 cell]: byte +0x78 set, [pane + 0x58] bit 31 and bit p & 3). Then the native runs with that cell. A free
 * saved character keeps its cell, so players who saved different characters start where they did.
 * For players 5..8 the C7-S1 sidecar row gets the cell too (side_row), since C7-S1 makes their first placement.
 *
 * Integer only (-mgeneral-regs-only). No literal constants. Switch (BSS): mk8_v3t_off (1 = every player starts on its saved
 * character's cell, as natively). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3T_MAGIC UINT64_C(0x4d4b385633535441) /* "MK8V3STA" */

typedef struct {
    uint64_t magic;        /* 0x00 */
    uint32_t version;      /* 0x08 */
    uint32_t last_p;       /* 0x0C */
    uint64_t calls;        /* 0x10 */
    uint64_t moved;        /* 0x18 players given another cell */
    uint64_t kept;         /* 0x20 players left on their saved cell */
    uint64_t passes;       /* 0x28 */
    uint32_t in_cell[8];   /* 0x30 per player: the saved cell of the latest call */
    uint32_t out_cell[8];  /* 0x50 per player: the cell handed to 0x8BF908 */
    uint64_t mgr;          /* 0x70 the pass's manager */
    uint32_t seen;         /* 0x78 bit p: player p placed in this pass */
    uint32_t full;         /* 0x7C calls that found no free eligible cell (the saved cell stays) */
    uint64_t taken;        /* 0x80 bit c: cell c (< 64) taken in this pass */
    uint32_t side_rows;    /* 0x88 idle sidecar rows (players 5..8) given their cell */
    uint32_t side_none;    /* 0x8C no sidecar rows for the manager */
    uint32_t side_active;  /* 0x90 the sidecar row was already active */
    uint32_t side_state;   /* 0x94 that row's state */
    uint32_t side_made;    /* 0x98 managers given their sidecar rows here (mk8_c7s1_reset) */
    uint32_t views_r;      /* 0x9C R at the latest race-view decision */
    uint32_t views_on;     /* 0xA0 passes that switched the race views on */
    uint32_t views_off;    /* 0xA4 passes that switched them back off */
} mk8_v3t_block;
_Static_assert(sizeof(mk8_v3t_block) == 0xA8, "mk8_v3t size");

EXPORT mk8_v3t_block mk8_v3t;
EXPORT volatile uint32_t mk8_v3t_off;
EXPORT volatile uint32_t mk8_v3t_views_off;
static uint32_t views_set;   /* 1 while this module holds the race-view switches on */

/* hidden: with -fno-plt a default-visibility external reference would go through a GOT slot, which nothing relocates here */
extern uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));
extern void mk8_c7s1_reset(void *manager) __attribute__((visibility("hidden")));
extern volatile uintptr_t mk8_global_owner __attribute__((visibility("hidden")));
extern volatile uint32_t mk8_c12_v2_on __attribute__((visibility("hidden")));
extern volatile uint32_t mk8_v21_on __attribute__((visibility("hidden")));
extern volatile uint32_t mk8_v22_on __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3t_block *block(void) {
    mk8_v3t_block *b = &mk8_v3t;
    if (b->magic != V3T_MAGIC) {
        b->magic = V3T_MAGIC;
        b->version = 1;
    }
    return b;
}

/* 0x8BF908's first-placement test: the cell's pane is enabled and carries bit 31 and the player's bit. */
static int eligible(uintptr_t vector, uint32_t cell, uint32_t p) {
    uintptr_t pane = ptr_at(vector, 8u * cell);
    uint32_t mask;
    if (!ok(pane) || !u8_at(pane, 0x78)) {
        return 0;
    }
    mask = u32_at(pane, 0x58);
    return (mask >> 31) && (mask & (1u << (p & 3)));
}

/* Players 5..8: 0x8BF908 does not place C7-S1's sidecar row, whose first placement C7-S1 makes later on the row's own
 * `selected`. The page manager has no sidecar rows yet at this point (MEASURED, m5-v66): C7-S1's first poll would make them
 * with `selected` 0. So the rows are made here, with C7-S1's own reset helper mk8_c7s1_reset (the rows of a manager, idle,
 * at the manager's default position; the poll then finds them), and the idle row gets the cell. mk8_c7s1_row hands every
 * player of a manager without sidecar rows the same null row, so rows 4 and 5 must be 0x20 apart. */
static int has_rows(uintptr_t mgr) {
    return mk8_c7s1_row((void *)mgr, 5, 0) - mk8_c7s1_row((void *)mgr, 4, 0) == 0x20;
}

static void side_row(mk8_v3t_block *b, uintptr_t mgr, uint32_t p, uint32_t cell) {
    uintptr_t row;
    if (!has_rows(mgr)) {
        mk8_c7s1_reset((void *)mgr);
        b->side_made++;
    }
    row = mk8_c7s1_row((void *)mgr, p, 0) + 0x28;
    if (!has_rows(mgr) || !row || (row & 3)) {          /* rows sit at hi_mgr + 0x24: 4-byte aligned */
        b->side_none++;
        return;
    }
    if (u32_at(row, 0)) {
        b->side_active++;
        b->side_state = u32_at(row, 0);
        return;
    }
    *(volatile uint32_t *)(row + 8) = cell;
    b->side_rows++;
}

/* Race views by default: the character page opens before every race, and V2.1's director count and V2c's owner count are
 * read when the race loads, so a new pass decides. With R = 5..8 ([owner + 0x1FA4]) V2.0, V2.1 and V2.2 are switched on
 * (the five-player race views, stable since m5-v62; six players with V3-view6, m5-v71; seven and eight in V3-view6's 4x2
 * cells, m5-v73); for any other R the switches this module turned on go back to 0. mk8_v3t_views_off = 1 stops this (the
 * switches are then only what a probe writes). */
static void race_views(mk8_v3t_block *b) {
    uintptr_t owner = mk8_global_owner;
    uint32_t r = ok(owner) ? u32_at(owner, 0x1fa4) : 0;
    b->views_r = r;
    if (mk8_v3t_views_off) {
        return;
    }
    if (r - 5u <= 3u) {   /* 5..8 (m5-v73) */
        mk8_c12_v2_on = 1;
        mk8_v21_on = 1;
        mk8_v22_on = 1;
        views_set = 1;
        b->views_on++;
    } else if (views_set) {
        mk8_c12_v2_on = 0;
        mk8_v21_on = 0;
        mk8_v22_on = 0;
        views_set = 0;
        b->views_off++;
    }
}

EXPORT uint64_t mk8_v3_start_place(uintptr_t mgr, uint32_t p, uint32_t cell, uint32_t a3, uint32_t a4, uint32_t a5) {
    mk8_v3t_block *b = block();
    uintptr_t vector;
    uint32_t count, k, c;
    b->calls++;
    if (mk8_v3t_off || p > 7 || !ok(mgr)) {
        return NATIVE(uint64_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0x8bf908)(
            mgr, p, cell, a3, a4, a5);
    }
    b->last_p = p;
    if (b->mgr != mgr || (b->seen & (1u << p))) {
        b->mgr = mgr;
        b->seen = 0;
        b->taken = 0;
        b->passes++;
        race_views(b);
    }
    b->seen |= 1u << p;
    b->in_cell[p] = cell;
    count = u32_at(mgr, 0x10);
    vector = ptr_at(mgr, 0x18);
    if (cell < count && cell < 64 && ok(vector) && (b->taken >> cell & 1)) {
        for (k = 1; k < count; ++k) {
            c = cell + k < count ? cell + k : cell + k - count;
            if (c < 64 && !(b->taken >> c & 1) && eligible(vector, c, p)) {
                break;
            }
        }
        if (k < count) {
            cell = c;
            b->moved++;
        } else {
            b->full++;
        }
    } else {
        b->kept++;
    }
    if (cell < 64) {
        b->taken |= UINT64_C(1) << cell;
    }
    b->out_cell[p] = cell;
    if (p >= 4) {
        side_row(b, mgr, p, cell);
    }
    return NATIVE(uint64_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0x8bf908)(
        mgr, p, cell, a3, a4, a5);
}

