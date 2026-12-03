/* SPDX-License-Identifier: MIT */
/* V3-hudp: P5..P8's own race HUDs (rank, coins, lap, item), each in its cell. Linked after every other object so that no
 * earlier text entry moves.
 *
 * Why (static research and the m5-v76 probe, five players on rig 1). Each local player's HUD is a RaceView UI page (ids
 * 0x65..0x68, vtable main + 0x1289240), registered by the creation loop of 0x406600 for screen-context records with a cell
 * below 4, each on its own 2D layer (6..9, sized to the cell). The page's init 0x547B98 takes cell = id - 0x65, the HUD-data
 * index 0x87F098(cell) (the context's cell -> player map, -1 from cell 4 on), its HUD-data record from the Race page 0x69
 * ([+0x358][index], count +0x350, an inline array of 5 at +0x360), and builds its parts (item box, rank, lap/coin) for the
 * record's racer +0xF4. Measured: the Race page holds five HUD-data records, the fifth bound to context record 4, which is
 * empty in a five-player race (cell, player and racer -1).
 *
 * What it does, with five to eight kind-0 humans n (and mk8_v3w_off clear), for P5..Pn (cell c = 4..n-1, page 0x8E + c):
 *  - 0x5327EC (right after the Race page built its five HUD-data records; x19 = the Race page): with six or more humans the
 *    record list moves to an 8-entry array from the same allocator (0x60AFEC) and records 5..n-1 are built by the native
 *    ctor 0x54FB3C(record, c, context, race) from module context records shaped like the native ones (+0 index, +4 1,
 *    +8 1, +0xC player, +0x10 player, +0x14 player number c + 1; see mk8_v3w_records), and record 4 gets one too;
 *  - 0x406B6C (after the creation loop; x19 = the page owner): pages 0x92..0x8E + n - 1 are registered as the loop
 *    registers 0x65..0x68, on full-screen 2D layers drawn after their player's view: P5 and P6 on 2D Front (12, after
 *    layers 11 and 0), P7 and P8 on V3-view78's 2D layer 16 (after layers 14 and 15; measured m5-v77: on 12, P7's view
 *    covered its HUD);
 *  - 0x8CD100 (the registry's factory select, until now the module's mk8_hook_ui_factory_select): for those ids the entry is
 *    native slot 0x65, which the loop filled with the RaceView factory ([GOT 0x1308D70]) and this owner; every other id
 *    goes on to the earlier hook unchanged;
 *  - 0x547BD4 / 0x547C6C (their init): cell = id - 0x8E, HUD-data index c; record c gets racer c (+0xF4, +0xF8) and cell
 *    c (+0x100) before the parts are built from it (record 4's context record is the empty native one);
 *  - 0x547D30: instead of the four-player (2, 2) root scale, the page's root gets its cell on the full-screen layer: the
 *    4P layout is 640 x 360 units there, so (0.667, 1) centred on (-426.67 + 426.67 (c - 3), -180) in 3x2 (as P1..P4's 4P
 *    HUDs are squeezed into their 426-wide cells) and (0.5, 1) centred on (-480 + 320 (c - 4), -180) in 4x2;
 *  - 0x533750 (the race-end close walk) and 0x5357BC (the pause walk) do for these pages what they do for 0x65..0x68:
 *    0x8C26F0(&id, 0) and 0x547A40(page, flag).
 *
 * FP code (scales and positions are floats), reached only through BLs on call boundaries; no literal constants.
 * Switch (BSS): mk8_v3w_off (1 = no extra page). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3W_MAGIC UINT64_C(0x4d4b385633485550) /* "MK8V3HUP" */
#define RACEVIEW_VT 0x1289240u
#define FIRST_ID 0x92u                         /* P5's page; P(5 + k)'s is FIRST_ID + k */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t humans;         /* 0x0C at the latest registration */
    uint64_t registers;      /* 0x10 pages registered */
    uint64_t inits;          /* 0x18 inits of the module's pages */
    uint64_t records;        /* 0x20 HUD-data records given their player's racer */
    uint64_t placed;         /* 0x28 roots placed in their cell */
    uint64_t closes;         /* 0x30 race-end closes of the module's pages */
    uint64_t pauses;         /* 0x38 pause calls for the module's pages */
    uint64_t page;           /* 0x40 page 0x92 at the latest lookup */
    uint32_t last_skip;      /* 0x48 1 switch, 2 humans, 3 owner, 5 record, 6 allocation */
    uint32_t built;          /* 0x4C HUD-data records the module built (5..7) at the latest race */
    uint32_t ctx[3][6];      /* 0x50 the context records of P6..P8 */
    uint64_t reserved;       /* 0x98 */
} mk8_v3w_block;
_Static_assert(sizeof(mk8_v3w_block) == 0xA0, "mk8_v3w size");

EXPORT mk8_v3w_block mk8_v3w;
EXPORT volatile uint32_t mk8_v3w_off;

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u8(uintptr_t base, uint32_t offset, uint8_t value) {
    *(volatile uint8_t *)(base + offset) = value;
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void put_ptr(uintptr_t base, uint32_t offset, uintptr_t value) {
    *(volatile uintptr_t *)(base + offset) = value;
}

/* Hides a constant from the optimizer, so it stays an immediate instead of a .rodata entry. */
static inline uint32_t opaque(uint32_t value) {
    __asm__("" : "+r"(value));
    return value;
}

static inline float as_float(uint32_t bits) {
    union {
        uint32_t u;
        float f;
    } c = {bits};
    return c.f;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3w_block *block(void) {
    mk8_v3w_block *b = &mk8_v3w;
    if (b->magic != V3W_MAGIC) {
        b->magic = V3W_MAGIC;
        b->version = 2;
    }
    return b;
}

/* The race settings' kind-0 human count [S + 0x188], S = [[[R + 0x28] + 0x248] + 0x10], R = [[main + 0x12FC388]]. */
static uint32_t humans(uintptr_t main) {
    uintptr_t p = ptr_at(main, 0x12fc388);
    if (!ok(p) || !ok(p = ptr_at(p, 0)) || !ok(p = ptr_at(p, 0x28)) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0xffffffffu;
    }
    return u32_at(p, 0x188);
}

/* n (5..8) when the module's pages are on, else 0. */
static uint32_t active(mk8_v3w_block *b, uintptr_t main) {
    uint32_t n = humans(main);
    if (mk8_v3w_off) {
        b->last_skip = 1;
        return 0;
    }
    if (n - 5u > 3u) {
        b->last_skip = 2;
        return 0;
    }
    return n;
}

/* Page FIRST_ID + k through the UI registry (0x8CE1A0, lookup 0x8CD5FC), if it is a RaceView page; else 0. */
static uintptr_t page(uintptr_t main, uint32_t k) {
    uint32_t id = FIRST_ID + k;
    uintptr_t reg = NATIVE(uintptr_t (*)(void), 0x8ce1a0)(), p;
    if (!ok(reg) || u32_at(reg, 0x28) <= id) {
        return 0;
    }
    p = NATIVE(uintptr_t (*)(uintptr_t, uint32_t *), 0x8cd5fc)(reg, &id);
    return ok(p) && ptr_at(p, 0) == main + RACEVIEW_VT ? p : 0;
}

/* Site 0x5327EC (x19 = the Race page, its five HUD-data records built): context records for P5..Pn, and records 5..n-1.
 * A HUD-data record keeps its context record at +8, and its parts read it. The native ones are [index, 1, 1, player,
 * player, index + 1] (MEASURED, m5-v84 hud probe: ctxrec 0..3 = [i, 1, 1, i, i, i + 1]); record 4's own is the race
 * context's empty fifth record [-1, 0, 0, -1, -1, 0]. Until m5-v85 records 5..7 had [c, c, 1, 1, c, c] and record 4 the
 * empty one, and P5..P8's HUD showed no position and a red lap/coin panel. Now each of P5..Pn gets a native-shaped record
 * from the same allocator, for the race: record 4 is rebuilt with it, and records 5..n-1 are built with theirs. */
EXPORT void mk8_v3w_records(uintptr_t race) {
    mk8_v3w_block *b = block();
    uintptr_t main = main_base(), old, arr, rec, ctxs;
    uint32_t n = active(b, main), count, c, k;
    b->built = 0;
    if (n < 5 || !ok(race) || (count = u32_at(race, 0x350)) != 5 || !ok(old = ptr_at(race, 0x358))) {
        return;
    }
    ctxs = NATIVE(uintptr_t (*)(uint32_t), 0x60afec)(4 * 0x18);
    if (!ok(ctxs)) {
        b->last_skip = 6;
        return;
    }
    for (c = 4; c < n; ++c) {
        uint32_t *ctx = (uint32_t *)(ctxs + 0x18 * (c - 4));
        ctx[0] = c;                                                       /* index */
        ctx[1] = 1;
        ctx[2] = 1;
        ctx[3] = c;                                                       /* player */
        ctx[4] = c;
        ctx[5] = c + 1;                                                   /* player number */
    }
    if (ok(rec = ptr_at(old, 8 * 4))) {
        /* Record 4 was built against the race context's empty fifth record, so its constructor skipped the racer
         * binding (+0x18 / +0x20 from the racer tables) that the update 0x54FF5C and the rank part need: P5 showed no
         * position while P6 and P7 did (m5-v85 hud probe: record 4 +0x20 = 0). Rebuild it in place with P5's record,
         * as records 5..n-1 are built; the first build's small allocations stay with the race's heap. */
        NATIVE(void (*)(uintptr_t, uint32_t, uint32_t *, uintptr_t), 0x54fb3c)(rec, 4, (uint32_t *)ctxs, race);
    }
    if (n < 6) {
        return;
    }
    arr = NATIVE(uintptr_t (*)(uint32_t), 0x60afec)(8 * 8);
    if (!ok(arr)) {
        b->last_skip = 6;
        return;
    }
    for (k = 0; k < 5; ++k) {
        put_ptr(arr, 8 * k, ptr_at(old, 8 * k));
    }
    for (c = 5; c < n; ++c) {
        uint32_t *ctx = (uint32_t *)(ctxs + 0x18 * (c - 4));
        for (k = 0; k < 6; ++k) {
            b->ctx[c - 5][k] = ctx[k];                                    /* telemetry copy */
        }
        rec = NATIVE(uintptr_t (*)(uint32_t), 0x60afec)(0x118);
        if (!ok(rec)) {
            b->last_skip = 6;
            break;
        }
        NATIVE(void (*)(uintptr_t, uint32_t, uint32_t *, uintptr_t), 0x54fb3c)(rec, c, ctx, race);
        put_ptr(arr, 8 * c, rec);
        b->built++;
    }
    put_ptr(race, 0x358, arr);
    put_u32(race, 0x354, 8);
    put_u32(race, 0x350, 5 + b->built);
}

/* Site 0x406B6C (after the creation loop; owner = x19): register pages 0x92.., then answer 0x87FCD0(). */
EXPORT uintptr_t mk8_v3w_register(uintptr_t owner) {
    mk8_v3w_block *b = block();
    uintptr_t main = main_base();
    uint32_t n = active(b, main), id, k;
    b->humans = humans(main);
    if (n && !ok(owner)) {
        b->last_skip = 3;
    } else if (n) {
        for (k = 0; k + 4 < n; ++k) {
            id = FIRST_ID + k;
            NATIVE(void (*)(uintptr_t, uint32_t *, uint32_t), 0x8c41c4)(owner, &id, k < 2 ? 12 : 16);
            b->registers++;
        }
        b->last_skip = 0;
    }
    return NATIVE(uintptr_t (*)(void), 0x87fcd0)();
}

/* Site 0x547C6C (w0 = the cell, x1 = the Race page): the HUD-data index. */
EXPORT int32_t mk8_v3w_player(uint32_t cell, uintptr_t race) {
    mk8_v3w_block *b;
    uintptr_t recs, rec;
    if (cell - 4u > 3u) {
        return NATIVE(int32_t (*)(uint32_t), 0x87f098)(cell);
    }
    b = block();
    b->inits++;
    if (!ok(race) || u32_at(race, 0x350) <= cell || !ok(recs = ptr_at(race, 0x358)) || !ok(rec = ptr_at(recs, 8 * cell))) {
        b->last_skip = 5;
        return -1;   /* the caller's unsigned `cmp count, index; b.ls` then takes its no-record path */
    }
    put_u32(rec, 0xf4, cell);                                            /* racer */
    put_u32(rec, 0xf8, cell);
    put_u32(rec, 0x100, cell);                                           /* cell */
    b->records++;
    return (int32_t)cell;
}

/* Site 0x547D30 (x0 = the layout root, x1 = the (2, 2) scale, x2 = the page). */
EXPORT void mk8_v3w_scale(uintptr_t root, float *scale, uintptr_t self) {
    mk8_v3w_block *b;
    float s[2], t[3];
    uint32_t n, id = ok(self) ? u32_at(self, 0xe8) : 0, k = id - FIRST_ID;
    if (k > 3u) {
        NATIVE(void (*)(uintptr_t, float *), 0x8be534)(root, scale);
        return;
    }
    b = block();
    n = humans(main_base());
    if (n >= 7) {                                                        /* 4x2: cells 5..8 of the bottom row */
        s[0] = as_float(opaque(0x3f000000u));                            /* 0.5 */
        t[0] = as_float(opaque(0xc3f00000u)) + as_float(opaque(0x43a00000u)) * (float)k;   /* -480 + 320 k */
    } else {                                                             /* 3x2: cells 5, 6 of the bottom row */
        s[0] = as_float(opaque(0x3f2aaaabu));                            /* 0.6667 */
        t[0] = as_float(opaque(0x43d55555u)) * (float)k;                 /* 426.67 k */
    }
    s[1] = as_float(opaque(0x3f800000u));                                /* 1 */
    t[1] = as_float(opaque(0xc3340000u));                                /* -180 */
    t[2] = as_float(opaque(0u));
    NATIVE(void (*)(uintptr_t, float *), 0x8be534)(root, s);
    NATIVE(void (*)(uintptr_t, float *), 0x8be504)(root, t);
    b->placed++;
}

/* Site 0x533750 (the race-end close walk; x0 = &0x65): close the module's pages too, then the native lookup. */
EXPORT uintptr_t mk8_v3w_close(uint32_t *id) {
    mk8_v3w_block *b = block();
    uintptr_t main = main_base(), p;
    uint32_t k, extra;
    for (k = 0; k < 4; ++k) {
        p = page(main, k);
        if (!k) {
            b->page = p;
        }
        if (p) {
            extra = FIRST_ID + k;
            NATIVE(void (*)(uint32_t *, uint32_t), 0x8c26f0)(&extra, 0);
            b->closes++;
        }
    }
    return NATIVE(uintptr_t (*)(uint32_t *), 0x8cf600)(id);
}

/* Site 0x5357BC (the pause walk; x0 = &0x65, w1 = the walk's flag): pause the module's pages too, then the lookup. */
EXPORT uintptr_t mk8_v3w_pause(uint32_t *id, uint32_t flag) {
    mk8_v3w_block *b = block();
    uintptr_t main = main_base(), p;
    uint32_t k;
    for (k = 0; k < 4; ++k) {
        p = page(main, k);
        if (p) {
            NATIVE(void (*)(uintptr_t, uint32_t), 0x547a40)(p, flag & 1);
            b->pauses++;
        }
    }
    return NATIVE(uintptr_t (*)(uint32_t *), 0x8cf600)(id);
}

/* The Race page's update 0x534184 starts (0x550168, sets +0x111, which lets the rank part get its racer: 0x550F70) and
 * updates (0x54FF5C) its HUD-data records in two unrolled runs of five calls, records 0..4 (0x5347B8..0x534838 and
 * 0x534EBC..0x534F48). Records 5..count-1 (P6..P8) were never started or updated, and their position never showed
 * (m5-v85: vv_review read no rank_text for P5..P7). The record-4 call of each run goes through these, which make it and
 * then the same call for records 5..count-1 (x1 = the Race page). */
EXPORT void mk8_v3w_start(uintptr_t rec4, uintptr_t race) {
    uintptr_t main = main_base(), arr, rec;
    uint32_t count, k;
    NATIVE(void (*)(uintptr_t), 0x550168)(rec4);
    if (!ok(race) || !ok(arr = ptr_at(race, 0x358))) {
        return;
    }
    count = u32_at(race, 0x350);
    for (k = 5; k < count && k < 8; ++k) {
        if (ok(rec = ptr_at(arr, 8 * k)) && !*(const volatile uint8_t *)(rec + 0x111)) {
            NATIVE(void (*)(uintptr_t), 0x550168)(rec);
        }
    }
    (void)main;
}

EXPORT void mk8_v3w_update(uintptr_t rec4, uintptr_t race) {
    uintptr_t main = main_base(), arr, rec;
    uint32_t count, k;
    NATIVE(void (*)(uintptr_t), 0x54ff5c)(rec4);
    if (!ok(race) || !ok(arr = ptr_at(race, 0x358))) {
        return;
    }
    count = u32_at(race, 0x350);
    for (k = 5; k < count && k < 8; ++k) {
        if (ok(rec = ptr_at(arr, 8 * k))) {
            NATIVE(void (*)(uintptr_t), 0x54ff5c)(rec);
        }
    }
    (void)main;
}

/* Read-only count export for the guarded Stage A pause-page selector. */
EXPORT uint32_t mk8_v3w_humans(uintptr_t main) { return humans(main); }
