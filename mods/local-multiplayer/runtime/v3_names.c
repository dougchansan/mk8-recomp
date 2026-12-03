/* SPDX-License-Identifier: MIT */
/* V3-names: players 5..8's 2D name strips in the five- to eight-player character and kart selects name their own character and
 * kart. Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v55, breakpoint log of the strip writers):
 *  - Character select. When the page opens (0x4B7338, its BL at 0x4B8738) or comes back (0x4B1760, BL at 0x4B1C1C), a pass
 *    over p < N names each choosing player's strip with the setter 0x4B4248(scene, p, &chara, -1), chara from the player's
 *    cursor cell. The pass reads the status (scene + 0x904 + 8 i) and the cursor row ([scene + 0x1B0] + 0x30 + 0x20 i) with
 *    i = p > 3 ? 0 : p, so players 5..8 were named after player 1's cell: every extra strip said "Larry" (P1's saved pick, id
 *    22) until the player moved; a hover names the strip from the player's own cell (the scene handler, 0x4BC104).
 *  - Kart select. 0x4C1E74(scene, p, kind) names player p's strip after its selected body (tire, glider) and returns early
 *    when that part is -1. The parts come from the selection fields (owner + 0x1FD4 / 0x1FE4 / 0x1FF4; for p >= 4 the sidecar
 *    mk8_extra_selection[2..4][p - 4], -1 from the owner capture). When the page opens, 0x4B70AC loads each player's profile
 *    into them with 0x3FD334, which writes nothing for a controller without a user profile: players 2..4 keep the owner's 0
 *    (Standard Kart, Standard, Super Glider), players 5..8 kept -1. So P5's part lists opened on their first empty row (the
 *    search for id -1) and its strip kept the character's name. P6 had 0s only because the timed autoready fallback wrote them.
 *
 * What it does:
 *  - mk8_v3_name_init (the stub at both name-pass BLs): for players 5..8 of a Chara M6/M8 scene it hands the setter the
 *    character of the player's own cursor cell, read as the pass reads players 1..4's, from the player's sidecar row
 *    (mk8_c7s1_row, the row layout of mgr + 0x28 + 0x20 p): cell = [row + 0x30], pane = [[mgr + 0x18] + 8 cell], index =
 *    [pane + 0x18] (0 above 0x2F), character = [[scene + 0x740 + 8 index] + 0x3CC]. A row not made yet is the idle row on cell
 *    0, the cell the cursor first lands on. The seat record is no source here: when the pass runs it still holds an earlier
 *    session's pick (Peach, Villager) until the cursor's first placement sets it (m5-v55).
 *  - mk8_v3_guest_parts (after each profile load, BL at 0x4B72EC): a player 5..8 whose parts are still -1 gets the guest
 *    defaults 0, as players 2..4 have; parts a player already chose are kept.
 * Compiled with -mgeneral-regs-only. Switch mk8_v3_names_off (BSS): 1 = both native. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define V3N_MAGIC UINT64_C(0x4d4b3856334e414d) /* "MK8V3NAM" */
#define NONE 0xffffffffu
#define SCM_OBJ 0x30u                          /* mk8_scm.obj[6] */
#define SCM_CHARA6 2u
#define SCM_CHARA8 3u
#define CHARA_N 0x8c0u
#define CHARA_LAST 0x3fu                       /* character ids run below this */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_p;            /* 0x0C */
    uint64_t name_calls;        /* 0x10 name-pass calls for players 5..8 */
    uint64_t name_fixed;        /* 0x18 ... handed the seat's character */
    uint64_t name_skips;        /* 0x20 ... left as the pass made them (switch, count, scene, seat) */
    uint32_t last_from;         /* 0x28 the character the pass handed in (player 1's cell) */
    uint32_t last_to;           /* 0x2C the seat's character handed on */
    uint64_t parts_calls;       /* 0x30 profile loads of players 5..8 */
    uint64_t parts_set;         /* 0x38 ... after which -1 parts got the guest defaults */
    uint32_t last_parts_p;      /* 0x40 */
    uint32_t last_reason;       /* 0x44 0: the latest name call was fixed; 1 + a refusal: switch, count, scene, seat */
} mk8_v3n_block;
_Static_assert(sizeof(mk8_v3n_block) == 0x48, "mk8_v3n size");

EXPORT mk8_v3n_block mk8_v3n;
EXPORT volatile uint32_t mk8_v3_names_off;

extern volatile uintptr_t mk8_global_owner;
extern uint8_t mk8_scm[];
extern volatile uint32_t mk8_extra_selection[5][4];
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static mk8_v3n_block *block(void) {
    mk8_v3n_block *b = &mk8_v3n;
    if (b->magic != V3N_MAGIC) {
        b->magic = V3N_MAGIC;
        b->version = 1;
    }
    return b;
}

static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok(owner) ? u32_at(owner, 0x1fa4) : 0;
}

static int chara_scene(uintptr_t scene) {
    uintptr_t objects = (uintptr_t)mk8_scm + SCM_OBJ;
    return ok(scene) && (scene == ptr_at(objects, 8 * SCM_CHARA6) || scene == ptr_at(objects, 8 * SCM_CHARA8));
}

static void name_skip(mk8_v3n_block *b, uint32_t reason) {
    b->name_skips++;
    b->last_reason = reason;
}

/* Called by mk8_hook_v3_name_init before the setter 0x4B4248(scene, p, sel, -1) of a name pass. For a player 5..8 the
 * character word *sel (the caller's local) becomes the character of the player's own cursor cell; everything else is left as
 * the pass made it. */
EXPORT void mk8_v3_name_init(uintptr_t scene, uint32_t p, uint32_t *sel) {
    mk8_v3n_block *b;
    uintptr_t s = (uintptr_t)sel, mgr, row, panes, pane, cell_obj;
    uint32_t r, cell, index, chara;
    if (p - 4u > 3u) {
        return;                                    /* players 1..4: the pass reads their own cell */
    }
    b = block();
    b->name_calls++;
    b->last_p = p;
    if (mk8_v3_names_off || !s || (s & 3) || s >= (UINT64_C(1) << 40)) {
        name_skip(b, 1);
        return;
    }
    r = owner_r();
    if (r - 5u > 3u || p >= r) {
        name_skip(b, 2);
        return;
    }
    if (!chara_scene(scene) || p >= u32_at(scene, CHARA_N)) {
        name_skip(b, 3);
        return;
    }
    mgr = ptr_at(scene, 0x1b0);
    panes = ok(mgr) ? ptr_at(mgr, 0x18) : 0;
    if (!ok(panes)) {
        name_skip(b, 4);
        return;
    }
    row = mk8_c7s1_row((void *)mgr, p, 0);         /* a sidecar row or the static idle row, minus 0x28: 4-aligned */
    if (!row || (row & 3) || row >= (UINT64_C(1) << 40)) {
        name_skip(b, 4);
        return;
    }
    cell = u32_at(row, 0x30);
    pane = cell < u32_at(mgr, 0x10) ? ptr_at(panes, 8 * cell) : 0;
    if (!ok(pane)) {
        name_skip(b, 4);
        return;
    }
    index = u32_at(pane, 0x18);
    cell_obj = ptr_at(scene, 0x740 + 8 * (index > 0x2fu ? 0 : index));
    chara = ok(cell_obj) ? u32_at(cell_obj, 0x3cc) : NONE;
    if (chara > CHARA_LAST) {
        name_skip(b, 4);
        return;
    }
    b->last_from = *sel;
    b->last_to = chara;
    *sel = chara;
    b->name_fixed++;
    b->last_reason = 0;
}

/* Called by mk8_hook_v3_guest_parts after the profile load 0x3FD334(owner + 0x1FA4, profile, p). */
EXPORT void mk8_v3_guest_parts(uint32_t p) {
    mk8_v3n_block *b;
    uint32_t r, k, f, changed = 0;
    if (p - 4u > 3u) {
        return;
    }
    b = block();
    b->parts_calls++;
    b->last_parts_p = p;
    r = owner_r();
    if (mk8_v3_names_off || r - 5u > 3u || p >= r) {
        return;
    }
    k = p - 4u;
    for (f = 2; f <= 4; ++f) {
        if (mk8_extra_selection[f][k] == NONE) {
            mk8_extra_selection[f][k] = 0;
            changed = 1;
        }
    }
    b->parts_set += changed;
}
