/* SPDX-License-Identifier: MIT */
/* V3-parts row: players 5..8 drive their own body / tire / glider cells in the six/eight-player kart-parts scene and
 * confirm them with their own A, as Switch 2's eight-wide parts code does (coordination/research/parts-cursor-*.md).
 * Linked after every other object so that no earlier text entry moves.
 *
 * The parts cursor manager [PartsM6 + 0x1B0] is the character-select manager class (rows at +0x28 + 0x20 p), but it had
 * no row for player 5, the Hotkey event for player 5 carried the system "any controller" descriptor, and player 5's cells
 * had no player bit, so its A never reached the parts decide (state 1 -> 2) and kart select could not finish (m5-v49).
 *  1. mk8_v3_place_row replaces the native instruction at 0x4C16CC, the parts entry's row placement of player i at its body cell
 *     (x0 = mgr, w1 = i, w2 = cell). For i = 4..7 on a module PartsM6/M8 scene it sets bit 31 | bit i in the player masks
 *     of player i's three reels ([reel + 0x88], the native loop 0x4C072C only sets bits 0..3) and places the module row
 *     at that cell (state 4); otherwise the native placement runs. It runs at every entry of the scene.
 *  2. mk8_v3_parts_row hands those rows to the decide/cancel handler 0x4C3B70 (the ROW_BASE stubs of v3_parts_state.S).
 *  3. __wrap_mk8_c7s1_poll_high (the C7-S1 poll tail, run after every manager's native poll) polls players 5..R-1 of a
 *     module parts manager as the native poll does for players 1..4: the scene gate 0x8CAB48(scene, p) with the real p,
 *     the pad's bits ([desc + 0x14]) masked by [mgr + 0xA8], the manager's strategy for the next cell and 0x8BFD90 for
 *     the player-bit check; the row keeps state 4. mk8_v3pf_moved (v3_parts_focus.c) then sends the cells the native move's events.
 *  4. __wrap_mk8_s2_desc gives the parts scene's Hotkey (site 0, scene [hk + 0x10]) the sidecar descriptor of players
 *     5..8, so the event that reaches 0x4C3B70 for player 5 carries pad 5's buttons, not the system descriptor's. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3R_MAGIC UINT64_C(0x4d4b385633524f57) /* "MK8V3ROW" */
#define PARTS_MGRS 2

typedef struct {
    uint32_t state;    /* 0x00 0 none, 4 choosing (the native row layout: base + 0x28) */
    uint32_t flag;     /* 0x04 */
    uint32_t selected; /* 0x08 the cell */
    int32_t aux;       /* 0x0C */
    int32_t prev;      /* 0x10 */
    uint32_t pos[3];   /* 0x14 */
} prow;
_Static_assert(sizeof(prow) == 0x20, "prow size");

typedef struct {
    uintptr_t mgr;
    prow row[4];
} pmgr;

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t last_p;         /* 0x0C */
    uint64_t place_calls;    /* 0x10 every 0x4C16CC call */
    uint64_t places;         /* 0x18 module rows placed */
    uint64_t poll_calls;     /* 0x20 */
    uint64_t gate_scene;     /* 0x28 0x8CAB48 refused */
    uint64_t no_input;       /* 0x30 */
    uint64_t moves;          /* 0x38 the row moved to another cell */
    uint64_t desc_reroutes;  /* 0x40 Hotkey descriptors given to players 5..8 of a parts scene */
    uint32_t last_sel[4];    /* 0x48 */
    uint32_t last_bits[4];   /* 0x58 */
    uint32_t place_cell[4];  /* 0x68 */
} mk8_v3r_block;
_Static_assert(sizeof(mk8_v3r_block) == 0x78, "mk8_v3r size");

EXPORT mk8_v3r_block mk8_v3r;
static pmgr parts_mgrs[PARTS_MGRS];
static prow null_prow;

extern uint64_t mk8_scm_parts_vt[] __attribute__((visibility("hidden")));
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
extern void mk8_v3pf_moved(uintptr_t mgr, uint32_t p, uint32_t from, uint32_t to, uint32_t bits) __attribute__((visibility("hidden")));
extern volatile uintptr_t mk8_global_owner;
extern volatile uint32_t mk8_v3pg[16]; /* v3_pause_page.c: [0] Ounce pause page humans (0 = native page) */
extern void __real_mk8_c7s1_poll_high(void *manager) __attribute__((visibility("hidden")));
extern void *__real_mk8_s2_desc(uint32_t p, uintptr_t obj, uint32_t site) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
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

static mk8_v3r_block *block(void) {
    mk8_v3r_block *b = &mk8_v3r;
    if (b->magic != V3R_MAGIC) {
        b->magic = V3R_MAGIC;
        b->version = 1;
    }
    return b;
}

static int is_module_parts(uintptr_t scene) {
    return ok(scene) && ptr_at(scene, 0) == (uintptr_t)&mk8_scm_parts_vt[2];
}

static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok(owner) ? u32_at(owner, 0x1fa4) : 0;
}

/* Field by field: a struct literal could become a memset call, which the module does not have. */
static void clear_row(prow *row) {
    row->state = 0;
    row->flag = 0;
    row->selected = 0;
    row->aux = -1;
    row->prev = -1;
    row->pos[0] = 0;
    row->pos[1] = 0;
    row->pos[2] = 0;
}

static pmgr *pm_find(uintptr_t mgr, int create) {
    uint32_t i, k;
    for (i = 0; i < PARTS_MGRS; ++i) {
        if (parts_mgrs[i].mgr == mgr) {
            return &parts_mgrs[i];
        }
    }
    if (!create) {
        return 0;
    }
    for (i = 0; i < PARTS_MGRS; ++i) {
        if (!parts_mgrs[i].mgr) {
            break;
        }
    }
    if (i == PARTS_MGRS) {
        i = 0;                                   /* two parts scenes at most (M6, M8): reuse the first slot */
    }
    parts_mgrs[i].mgr = mgr;
    for (k = 0; k < 4; ++k) {
        clear_row(&parts_mgrs[i].row[k]);
    }
    return &parts_mgrs[i];
}

EXPORT uint64_t mk8_v3_place_row(uintptr_t mgr, uint32_t i, uint32_t cell, uint32_t a3, uint32_t a4, uint32_t a5) {
    mk8_v3r_block *b = block();
    uintptr_t scene = ok(mgr) ? ptr_at(mgr, 8) : 0, reel;
    uint32_t list;
    pmgr *pm;
    prow *row;
    b->place_calls++;
    if (i - 4u > 3u || !is_module_parts(scene)) {
        return NATIVE(uint64_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t), 0x8bf908)(
            mgr, i, cell, a3, a4, a5);
    }
    for (list = 0x3d0; list <= 0x3f0; list += 0x10) {   /* body, tire and glider reels: {u32 count, reel **array} */
        if (i < u32_at(scene, list) && ok(ptr_at(scene, list + 8))) {
            reel = ptr_at(ptr_at(scene, list + 8), 8u * i);
            if (ok(reel)) {
                *(volatile uint32_t *)(reel + 0x88) = u32_at(reel, 0x88) | 0x80000000u | (1u << i);
            }
        }
    }
    pm = pm_find(mgr, 1);
    row = &pm->row[i - 4];
    clear_row(row);
    row->state = 4;
    row->selected = cell;
    row->aux = -1;
    row->prev = -1;
    b->places++;
    b->place_cell[i - 4] = cell;
    return 0;
}

EXPORT uintptr_t mk8_v3_parts_row(uintptr_t mgr, uint32_t p, uintptr_t native) {
    pmgr *pm;
    (void)native;
    pm = p - 4u <= 3u ? pm_find(mgr, 0) : 0;
    return (uintptr_t)(pm ? &pm->row[p - 4] : &null_prow) - 0x28;
}

static void parts_poll(mk8_v3r_block *b, pmgr *pm, uintptr_t mgr, uintptr_t scene, uint32_t p) {
    prow *row = &pm->row[p - 4];
    uintptr_t desc, strategy;
    uint32_t bits, wanted;
    int32_t cell, next;
    if (row->state != 4) {
        return;
    }
    b->poll_calls++;
    if (!(NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, p) & 1)) {
        b->gate_scene++;
        return;
    }
    desc = (uintptr_t)mk8_extended_get_handle(p);
    if (!ok(desc)) {
        return;
    }
    bits = u32_at(desc, 0x14);
    b->last_bits[p - 4] = bits;
    wanted = u32_at(mgr, 0xa8) & bits;
    strategy = ptr_at(mgr, 0x20);
    if (!wanted || !ok(strategy)) {
        b->no_input++;
        return;
    }
    cell = ((int32_t (*)(uintptr_t, uint32_t, uint32_t))ptr_at(ptr_at(strategy, 0), 0))(strategy, row->selected, bits);
    next = NATIVE(int32_t (*)(uintptr_t, uint32_t, int32_t, uint32_t), 0x8bfd90)(mgr, p, cell, bits);
    if (next < 0 || (uint32_t)next == row->selected || (uint32_t)next >= u32_at(mgr, 0x10)) {
        return;
    }
    row->prev = (int32_t)row->selected;
    row->selected = (uint32_t)next;
    b->moves++;
    b->last_sel[p - 4] = (uint32_t)next;
    b->last_p = p;
    mk8_v3pf_moved(mgr, p, (uint32_t)row->prev, (uint32_t)next, bits);
}

EXPORT void __wrap_mk8_c7s1_poll_high(void *manager) {
    mk8_v3r_block *b;
    uintptr_t mgr = (uintptr_t)manager, scene;
    uint32_t r, p;
    pmgr *pm;
    __real_mk8_c7s1_poll_high(manager);
    r = owner_r();
    if (r - 5u > 3u || !ok(mgr) || !u32_at(mgr, 0x10)) {
        return;
    }
    scene = ptr_at(mgr, 8);
    if (!is_module_parts(scene) || !(pm = pm_find(mgr, 0))) {
        return;
    }
    b = block();
    for (p = 4; p < r; ++p) {
        parts_poll(b, pm, mgr, scene, p);
    }
}

EXPORT void *__wrap_mk8_s2_desc(uint32_t p, uintptr_t obj, uint32_t site) {
    void *desc = __real_mk8_s2_desc(p, obj, site);
    uintptr_t pane;
    if (desc || p - 4u > 3u || site != 0 || !ok(obj)) {
        return desc;
    }
    /* Pause guide on the Ounce page: a Hotkey whose pane carries player p's own bit (v3_pause_guide.S sets bits 4..7
     * on guide children only) reads pad p + 1, not the system descriptor (p = 4) or player 1's (p = 5..7). */
    pane = ptr_at(obj, 0x18);
    if (mk8_v3pg[0] && ok(pane) && (u32_at(pane, 0x58) & (1u << p))) {
        mk8_v3pg[13]++;
        return mk8_extended_get_handle(p);
    }
    if (!is_module_parts(ptr_at(obj, 0x10))) {
        return desc;
    }
    block()->desc_reroutes++;
    return mk8_extended_get_handle(p);
}
