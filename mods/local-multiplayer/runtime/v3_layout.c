/* SPDX-License-Identifier: MIT */
/* V3-layout: every player's character in its own slot of the five- to eight-player character and kart selects. Linked after
 * every other object so that no earlier text entry moves.
 *
 * The menu has four 3D preview views: layers 2..5, owner records 0..3, the preview cameras of players 1..4. v3_stands.c makes
 * some views two cells tall: views 2/3 on the six-player page, all four on the eight-player page. A player's character is
 * drawn in the views of its mask byte: ctx + 0xC0 + p, copied to entry + 0x362 and applied to the entry's models by 0x16DF94.
 * 0x14805C turns the preview's base X + 0xEC and yaw X + 0xDC into the model matrix every frame. It pushes the same base and
 * yaw to the player's turntable row, if it has one.
 *
 * The BL at 0x148040 (0x147FD8's native instruction) goes through mk8_hook_v3_stand_place (v3_layout_hooks.S). It first calls
 * mk8_v3_stand_place(X), which acts for menu layout 3 and R = 5..8:
 *  - Slots. Six-player page: P5 in view 2 under P3, P6 in view 3 under P4; P1..P4 keep their own views and are not touched.
 *    Eight-player page: P1 / P3 in view 0, P2 / P4 in view 1, P5 / P7 in view 2, P6 / P8 in view 3, upper / lower.
 *  - A lower-half player's base moves one slot down the view camera's up axis: K * |camera - stand| * -up. The camera is the
 *    view's preview camera, so the move follows it into kart select. Moving along -up keeps the stand's depth, so it lands
 *    K / (tan(fovy / 2) * cos(camera axis, line of sight)) of the view lower, in NDC. One cell is 1.0: K = 0.12764 with the
 *    two-cell telephoto (fovy 0.25397, v3_stands.c), within 0.02% for both the character (pitch -12.77) and kart select
 *    (-35.48) cameras; four times K with the plain two-cell fovy 0.94475 (within 0.4%). K is per page (module BSS).
 *  - A lowered kart has no floor under it. The menu kart's physics 0x182390 runs after this placement in the frame and adds
 *    the kart's vertical velocity (kart + 0x5C) to the position the matrix gave; with nothing to land on, that velocity sat at
 *    -8 (standing karts keep -0.15), so the kart hung 8 units under its base and under its turntable (m5-v54, watchpoint).
 *    The placement zeroes it every frame: settle().
 *  - Players 5..8 turn and spin with their column. The native stand states (the X + 0x188 machine 0x14A12C, before this
 *    placement in 0x147FD8) take a stand's yaw X + 0xDC from its preset copy: the base yaw (field 24, 140 degrees in every
 *    native preset), the column's turns (21 and 25, mirrored per column) and the kart-select spin X + 0xE0. Players 5..8
 *    have no row in the native layout pass, so their copy stayed zero: in kart select, which restarts every stand at field
 *    24 and spins it, P5/P6 turned 140 degrees out of step with P1..P4, backs to the camera (m5-v54). copy_fields keeps
 *    their fields 21..28 equal to the same column's player 1 or 2; until a state takes the copy, a yaw still 0 while not
 *    spinning gets the idle 140 degrees.
 *  - The mask byte (ctx and entry) is kept on the slot's view. A change reaches the entry's models at its next reload or
 *    show, or here once the entry is idle (state 3) and shown, as the native 0x16EF88 does (0x16DF94, plus 0x148368 for a
 *    player with a turntable row). Applying it to an entry that was still loading faulted in 0xB0C90 (m5-v54).
 * The telephoto replaced pitching the lower stand toward the camera: the matrix 0x14805C hands 0x172A68 is also the menu
 * kart's own pose, and a pitched pose faulted on a null effect object in 0xB0C90 (lr 0x173A00) for players 5..8 (m5-v54).
 *
 * Compiled with -mgeneral-regs-only; the float arithmetic is in v3_layout_math.c. Switch (BSS): mk8_v3l_off (1 = native
 * placement). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3L_MAGIC UINT64_C(0x4d4b3856334c4159) /* "MK8V3LAY" */
#define IDLE_YAW 0x401c61abu                   /* 140 degrees, the idle yaw of players 1..4 */
#define K_DEFAULT 0x3e02b45eu                  /* 0.12764: one cell through the telephoto (see above) */
#define TELE_FOVY 0x3e820818u                  /* v3_stands.c V3S_TELE_FOVY */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t page;              /* 0x0C 6 or 8 at the latest placement */
    uint64_t calls;             /* 0x10 */
    uint64_t placed;            /* 0x18 placements done (menu layout 3, R = 5..8) */
    uint64_t lowered;           /* 0x20 ... of a lower-half player */
    uint64_t mask_writes;       /* 0x28 mask bytes rewritten for a slot's view */
    uint64_t yaw_inits;         /* 0x30 */
    uint32_t last_p;            /* 0x38 */
    uint32_t last_view;         /* 0x3C */
    uint32_t last_pos[3];       /* 0x40 the latest lower-half base (float bits) */
    uint32_t last_dist;         /* 0x4C |camera - stand| at that placement (float bits) */
    uint32_t k6_bits;           /* 0x50 K of the six-player page (float bits, telephoto) */
    uint32_t k8_bits;           /* 0x54 K of the eight-player page */
    uint64_t skips;             /* 0x58 calls refused (switch, layout, count, roots) */
    uint64_t settles;           /* 0x60 lowered karts' vertical velocity zeroed (settle) */
    uint32_t last_k;            /* 0x68 the K of the latest lowering (float bits) */
    uint32_t wide;              /* 0x6C lowerings through a view without the telephoto fovy (K times 4) */
    uint64_t mask_applies;      /* 0x70 masks applied to an idle, shown entry */
    uint32_t applied[8];        /* 0x78 per player: 0x100 + the mask applied to its entry (0: none yet) */
    uint64_t applied_entry[8];  /* 0x98 the entry that mask was applied to */
    uint64_t field_copies;      /* 0xD8 stand fields 21..28 copied to a player 5..8 (copy_fields) */
} mk8_v3l_block;
_Static_assert(sizeof(mk8_v3l_block) == 0xE0, "mk8_v3l size");

EXPORT mk8_v3l_block mk8_v3l;
EXPORT volatile uint32_t mk8_v3l_off;
static uint32_t math_out[4];      /* mk8_v3l_lower: position, distance */

extern volatile uintptr_t mk8_global_owner;
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern void mk8_v3l_lower(const void *cam, const void *up, const void *k, void *out) __attribute__((visibility("hidden")));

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

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3l_block *block(void) {
    mk8_v3l_block *b = &mk8_v3l;
    if (b->magic != V3L_MAGIC) {
        b->magic = V3L_MAGIC;
        b->version = 2;
        put_u32((uintptr_t)b, 0x50, K_DEFAULT);
        put_u32((uintptr_t)b, 0x54, K_DEFAULT);
    }
    return b;
}

/* The slot of player p (0..7) on a page: its view (0..3) and whether it is the lower half. */
static uint32_t view_of(uint32_t page, uint32_t p) {
    if (page == 6) {
        return p < 4 ? p : p - 2;                  /* P5 -> view 2, P6 -> view 3 */
    }
    return (p >> 2) * 2 + (p & 1);                 /* P1/P3 -> 0, P2/P4 -> 1, P5/P7 -> 2, P6/P8 -> 3 */
}

static int lower_of(uint32_t page, uint32_t p) {
    return page == 6 ? p >= 4 : (p & 2) != 0;      /* eight-player page: P3, P4, P7, P8 */
}

/* Keeps player p's mask byte on its view; applies it to the entry's models once the entry is idle and shown. */
static void keep_mask(mk8_v3l_block *b, uintptr_t main, uintptr_t ctx, uintptr_t entry, uintptr_t x, uint32_t p, uint32_t mask) {
    uintptr_t list;
    if (u8_at(ctx, 0xc0 + p) != mask || u8_at(entry, 0x362) != mask) {
        *(volatile uint8_t *)(ctx + 0xc0 + p) = (uint8_t)mask;
        *(volatile uint8_t *)(entry + 0x362) = (uint8_t)mask;
        b->mask_writes++;
    }
    if (b->applied[p] == 0x100 + mask && b->applied_entry[p] == entry) {
        return;
    }
    list = entry + 0x248 + 0x78 * (u32_at(entry, 0x348) & 1u);
    if (u32_at(entry, 0x358) != 3 || !u8_at(list, 0x38) || ptr_at(list, 8) == list) {
        return;                                    /* loading, hidden or empty: its reload or show applies the byte */
    }
    ((void (*)(uintptr_t, uint32_t))(main + 0x16df94))(list, mask);
    if (p < 4) {
        ((void (*)(uintptr_t))(main + 0x148368))(x);
    }
    b->applied[p] = 0x100 + mask;
    b->applied_entry[p] = entry;
    b->mask_applies++;
}

/* Keeps a lowered kart on its base: zeroes its vertical velocity before the kart physics adds it (see the header). The model
 * holder is X + 0x178 while 0x147FD8 runs (it clears it after); the kart is [holder + 0x28], and [kart + 0x50] points at its
 * position kart + 0x2C, which tells the kart object from anything else. */
static void settle(mk8_v3l_block *b, uintptr_t x) {
    uintptr_t holder = ptr_at(x, 0x178), kart;
    kart = ok(holder) ? ptr_at(holder, 0x28) : 0;
    if (!ok(kart) || ptr_at(kart, 0x50) != kart + 0x2c || u32_at(kart, 0x5c) == 0) {
        return;
    }
    put_u32(kart, 0x5c, 0);
    b->settles++;
}

/* Keeps a player 5..8's stand fields 21..28 (X + 0x5C..0x7B: turns, base yaw, scale) equal to src's, the same column's
 * player 1 or 2 (see the header). */
static void copy_fields(mk8_v3l_block *b, uintptr_t x, uintptr_t src) {
    uint32_t k, changed = 0;
    for (k = 0x5c; k < 0x7c; k += 4) {
        if (u32_at(x, k) != u32_at(src, k)) {
            put_u32(x, k, u32_at(src, k));
            changed = 1;
        }
    }
    b->field_copies += changed;
}

EXPORT void mk8_v3_stand_place(uintptr_t x) {
    mk8_v3l_block *b = block();
    uintptr_t main = main_base(), owner = mk8_global_owner, r, w, scene, rlm, ctx, table, entries, entry, xv, src;
    uint32_t count, page, p, view, k, kbits;
    b->calls++;
    count = ok(owner) ? u32_at(owner, 0x1fa4) : 0;
    page = count - 5u <= 1u ? 6u : count - 7u <= 1u ? 8u : 0u;
    r = ptr_at(main, 0x12fc388);
    r = ok(r) ? ptr_at(r, 0) : 0;
    if (mk8_v3l_off || page == 0 || !ok(x) || !ok(r)) {
        b->skips++;
        return;
    }
    w = ptr_at(r, 0x28);
    scene = ptr_at(r, 0x20);
    scene = ok(scene) ? ptr_at(scene, 8) : 0;
    if (!ok(w) || !ok(scene) || !ok(ptr_at(w, 0x190)) || !ok(ptr_at(w, 0x1a0)) || !ok(ptr_at(scene, 0x1b0))) {
        b->skips++;
        return;
    }
    rlm = ptr_at(ptr_at(w, 0x1a0), 0x420);
    ctx = ptr_at(ptr_at(w, 0x190), 0x7f8);
    table = ptr_at(ptr_at(scene, 0x1b0), 0x238);
    if (!ok(rlm) || u32_at(rlm, 0xbd8) != 3 || !ok(ctx) || !ok(table)) {
        b->skips++;
        return;
    }
    p = u32_at(x, 0xc0);
    entries = ptr_at(table, 0xc8);
    if (p > 7 || p >= count || p >= u32_at(table, 0xc0) || !ok(entries) || (page == 6 && p < 4)) {
        return;                                    /* players past R and, on the six-player page, players 1..4 stay native */
    }
    entry = ptr_at(entries, 8 * p);
    view = view_of(page, p);
    xv = ptr_at(entries, 8 * view);
    xv = ok(xv) ? ptr_at(xv, 0x30) : 0;
    if (!ok(entry) || !ok(xv)) {
        b->skips++;
        return;
    }
    b->placed++;
    b->page = page;
    b->last_p = p;
    b->last_view = view;
    if (lower_of(page, p)) {
        kbits = page == 6 ? b->k6_bits : b->k8_bits;
        if (u32_at(xv, 0xb0) != TELE_FOVY && (kbits & 0x7fffffffu)) {
            kbits += 2u << 23;                     /* a view without the telephoto: K times 4 (exponent + 2) */
            b->wide++;
        }
        b->last_k = kbits;
        mk8_v3l_lower((const void *)(xv + 0x8c), (const void *)(xv + 0xa4), &kbits, math_out);
        for (k = 0; k < 3; ++k) {
            put_u32(x, 0xec + 4 * k, math_out[k]);
            b->last_pos[k] = math_out[k];
        }
        b->last_dist = math_out[3];
        b->lowered++;
        settle(b, x);
    } else {
        for (k = 0; k < 3; ++k) {
            put_u32(x, 0xec + 4 * k, 0);
        }
    }
    if (p >= 4) {
        src = ptr_at(entries, 8 * (p & 1));
        src = ok(src) ? ptr_at(src, 0x30) : 0;
        if (ok(src)) {
            copy_fields(b, x, src);
        }
        if (u32_at(x, 0xdc) == 0 && u32_at(x, 0xe0) == 0) {
            put_u32(x, 0xdc, IDLE_YAW);
            b->yaw_inits++;
        }
    }
    keep_mask(b, main, ctx, entry, x, p, 1u << view);
}
