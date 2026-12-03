/* SPDX-License-Identifier: MIT */
/* V3: the race models get a per-view record for every view, and player 5..8's character-select cursor behaves like
 * players 1..4's, as on Switch 2. Linked after every other object so that no earlier text entry moves.
 *
 * 1. Race models. The draw-record builder 0x6F19A8 indexes a model's per-view array [model + 0x60] (0x58-byte records) and
 *    its (view, shape) table [model + 0x58] with the pass's view index, unchecked; both are sized at construction from the
 *    g3d ModelObj view count (u8 [model + 0xE0], ModelObj + 0x18), which 0x6AC198 takes from CreateArg + 8. For the race
 *    objects that value is the holder byte [holder + 0x9A], copied from holder-arg + 4, which the shared model-holder helpers
 *    0x890BD8 and 0x890CBC set to a literal 4 (the native instruction at 0x890C18 and 0x890CE8). Switch 2 passes 8 there (0xAF34A0,
 *    0xAF358C). mk8_v3_model_views() replaces the literal: 6 with five or six human racers (a view each plus the race cam),
 *    8 with seven or eight, and the native 4 otherwise, so a race of up to four players builds every model exactly as before.
 *    Views 0..3 keep their records; the extra ones are only read by a fifth or sixth view (Task 23 / m5-v25: view 4 wrote
 *    through the drawable's own vptr at 0x6F1BAC).
 * 2. The cursor's look. v4.0.0's cursor page cm_Page_Cursor has the parts cm_L_BtnCursor_00..03 only (Switch 2's has
 *    00..07), so player 5's cursor is a fifth BtnCursor made by c7s1.c. Its animations bind (In/Out, Decide/Loop,
 *    SizeChange, ColorChange), but SizeChange stayed at frame 0, the menu's hexagonal bracket, and ColorChange at the
 *    Switch 2 frame 7, which v4.0.0's six-frame animation lacks, so it showed the layout's default red bracket. After each
 *    sidecar tick (--wrap=mk8_c7s1_tick) every sidecar cursor takes player 1's SizeChange frame (the same cells, so the same
 *    corner shape) and the v4.0.0 ColorChange frame with Switch 2's colour: P5 frame 5 (240, 20, 10, Switch 2's frame 7
 *    exactly), P6 frame 6 (10, 50, 220 for 0, 60, 255); P7's purple and P8's (245, 28, 0) have no v4.0.0 frame yet (6, 5).
 * 3. The cursor's lifetime. The native cursors end character select with Out (BtnCursor::Out 0x442B60, or the handler's
 *    0x442BF0: group 0 tag 1), which nothing played for the sidecar, so it stayed on screen through kart select, the cup
 *    and course select and the race. A BL at each Out's tail calls mk8_v3_cursor_out: when the cursor is one of the page's
 *    four player cursors and all four have played Out, every sidecar cursor of that page plays Out too. A sidecar's own Out
 *    returns at once, so the call never recurses. c7s1.c's activation snaps the cursor back on at the next selection. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3_MAGIC UINT64_C(0x4d4b385633564957) /* "MK8V3VIW" */

/* c7s1.c's telemetry block mk8_cs1: the sidecar cursors (cursor_ptr[4]) and the cursor page they were made for. */
#define CS1_CURSOR_PTR 0x238u
#define CS1_FIND_OWNER 0x3F8u

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t off;                 /* 0x00C mk8_v3_off at the latest model call */
    uint64_t model_calls;         /* 0x010 */
    uint64_t model_widened;       /* 0x018 */
    uint32_t model_last_humans;   /* 0x020 0xFFFFFFFF: unreadable */
    uint32_t model_last_views;    /* 0x024 */
    uint64_t tick_calls;          /* 0x028 */
    uint64_t size_syncs[4];       /* 0x030 SizeChange frames copied from player 1, per sidecar */
    uint64_t colour_syncs[4];     /* 0x050 */
    uint32_t last_size;           /* 0x070 player 1's SizeChange frame at the latest tick */
    uint32_t last_colour[4];      /* 0x074 */
    uint64_t out_calls;           /* 0x088 */
    uint64_t out_native;          /* 0x090 the cursor was one of the page's four */
    uint64_t out_all;             /* 0x098 ... and all four had played Out */
    uint64_t out_sidecars;        /* 0x0A0 sidecar cursors sent Out */
    uint32_t out_last_slot;       /* 0x0A8 */
    uint32_t pad;                 /* 0x0AC */
    uint64_t window_syncs[4];     /* 0x0B0 the cursor's N_Window_00 given its cell's N_Cursor_00 size (0x443298) */
    uint64_t aux_syncs[4];        /* 0x0D0 the sidecar row's cell size set to player 1's */
    uint64_t tick_outs;           /* 0x0F0 sidecar cursors sent Out by the tick (the page's four were all Out) */
} mk8_v3_block;
_Static_assert(sizeof(mk8_v3_block) == 0xF8, "mk8_v3 size");

EXPORT mk8_v3_block mk8_v3;
EXPORT volatile uint32_t mk8_v3_off;      /* 1 = the native 4 model views (write before a race loads) */
EXPORT volatile uint32_t mk8_v3_cur_off;  /* 1 = no sidecar cursor shape, colour or Out changes */

extern volatile uint8_t mk8_cs1[] __attribute__((visibility("hidden")));
extern volatile uintptr_t mk8_global_owner;
extern void __real_mk8_c7s1_tick(void *manager) __attribute__((visibility("hidden")));
/* c7s1.c: the row base of player p (base + 0x28 = state, + 0x30 = selected cell, + 0x34 = the cell's cursor size). */
extern uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));

/* The v4.0.0 ColorChange frame with Switch 2's colour of player 5 + k (cm_L_BtnCursor_00 has six frames; see 2. above):
 * 5, 6, 6, 5. Computed rather than tabled so that no constant joins the module's earlier rodata. */
static inline uint32_t sidecar_colour(uint32_t k) {
    return k == 1 || k == 2 ? 6u : 5u;
}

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

static mk8_v3_block *block(void) {
    mk8_v3_block *b = &mk8_v3;
    if (b->magic != V3_MAGIC) {
        b->magic = V3_MAGIC;
        b->version = 1;
    }
    return b;
}

/* The race settings' kind-0 (human) count, as c12_v2c.c reads it: [[[P + 0x248] + 0x10] + 0x188], P = [[GOT 0x12FC388] + 0x28]. */
static uint32_t humans(void) {
    uintptr_t p = ptr_at(main_base(), 0x12FC388);
    if (!ok(p) || !ok(p = ptr_at(p, 0)) || !ok(p = ptr_at(p, 0x28)) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0xffffffffu;
    }
    return u32_at(p, 0x188);
}

EXPORT uint32_t mk8_v3_model_views(void) {
    mk8_v3_block *b = block();
    uint32_t n = humans(), views = 4;
    b->model_calls++;
    b->off = mk8_v3_off;
    b->model_last_humans = n;
    if (!mk8_v3_off && n - 5u <= 3u) {
        views = n <= 6 ? 6 : 8;
        b->model_widened++;
    }
    b->model_last_views = views;
    return views;
}

/* The group j of a BtnCursor: [cursor + 0x70][j] when j < [cursor + 0x68] (0x442978 makes four: In/Out, Decide/Loop,
 * SizeChange, ColorChange). */
static uintptr_t group_of(uintptr_t cursor, uint32_t j) {
    uintptr_t array = ptr_at(cursor, 0x70);
    if (!ok(array) || j >= u32_at(cursor, 0x68)) {
        return 0;
    }
    return ptr_at(array, 8u * j);
}

/* A group's current tag ([group + 0x28], set by 0x8BD8D8 / 0x8BD988), 0xFFFFFFFF when there is none. */
static uint32_t tag_of(uintptr_t cursor, uint32_t j) {
    uintptr_t group = group_of(cursor, j);
    return ok(group) ? u32_at(group, 0x28) : 0xffffffffu;
}

/* An IEEE single as an integer, truncated, without the FP unit (the module is built -mgeneral-regs-only). */
static int32_t float_bits_to_int(uint32_t bits) {
    uint32_t exponent = (bits >> 23) & 0xffu, mantissa = (bits & 0x7fffffu) | 0x800000u;
    int32_t e = (int32_t)exponent - 127, value;
    if (exponent == 0 || e < 0) {
        return 0;
    }
    if (e > 30) {
        return 0x7fffffff;
    }
    value = (int32_t)(e >= 23 ? mantissa << (e - 23) : mantissa >> (23 - e));
    return bits >> 31 ? -value : value;
}

/* The current frame of a group's current transform ([[group + 0x10][tag] + 0x20], a float), as an integer; -1 for none. */
static int32_t frame_of(uintptr_t cursor, uint32_t j) {
    uintptr_t group = group_of(cursor, j), array, transform;
    uint32_t tag;
    if (!ok(group) || !ok(array = ptr_at(group, 0x10))) {
        return -1;
    }
    tag = u32_at(group, 0x28);
    transform = ptr_at(array, 8u * (tag < u32_at(group, 8) ? tag : 0u));
    if (!ok(transform)) {
        return -1;
    }
    return float_bits_to_int(u32_at(transform, 0x20));
}

static uintptr_t sidecar(uint32_t k) {
    return ptr_at((uintptr_t)mk8_cs1, CS1_CURSOR_PTR + 8u * k);
}

EXPORT void __wrap_mk8_c7s1_tick(void *manager) {
    mk8_v3_block *b;
    uintptr_t owner, first, cursor, mgr = (uintptr_t)manager, vector = 0, row, cell;
    int32_t size, cell_size = -1;
    uint32_t k, i, count = 0, all_out = 1, selected;
    __real_mk8_c7s1_tick(manager);
    owner = mk8_global_owner;                    /* R, as the C7-S1 tick gates on it: nothing happens outside 5..8 */
    if (mk8_v3_cur_off || !ok(owner) || u32_at(owner, 0x1fa4) - 5u > 3u) {
        return;
    }
    owner = NATIVE(uintptr_t (*)(void), 0x8cf73c)();
    if (!ok(owner) || ptr_at((uintptr_t)mk8_cs1, CS1_FIND_OWNER) != owner) {
        return;                                  /* no page, or the sidecars belong to an older page instance */
    }
    b = block();
    b->tick_calls++;
    for (i = 0; i < 4; ++i) {                    /* the end of character select: the page's four cursors are all Out */
        first = ptr_at(owner, 0x1d0 + 8u * i);
        if (!ok(first) || tag_of(first, 0) != 1) {
            all_out = 0;
        }
    }
    first = ptr_at(owner, 0x1d0);
    size = ok(first) ? frame_of(first, 2) : -1;
    b->last_size = (uint32_t)size;
    if (ok(mgr)) {
        count = u32_at(mgr, 0x10);
        vector = count ? ptr_at(mgr, 0x18) : 0;
        cell_size = (int32_t)u32_at(mgr, 0x34); /* player 1's row: the cursor size of the cell it is on */
    }
    for (k = 0; k < 4; ++k) {
        cursor = sidecar(k);
        if (!ok(cursor)) {
            continue;
        }
        if (all_out) {
            if (tag_of(cursor, 0) != 1) {
                NATIVE(void (*)(uintptr_t), 0x442b60)(cursor);
                b->tick_outs++;
            }
            continue;
        }
        /* Measured dead ends, kept out (m5-v46/v47): giving the cursor's N_Window_00 its cell's N_Cursor_00 geometry
         * (0x443298) and giving the sidecar row player 1's cell size both moved the cursor off its cell, so window_syncs
         * and aux_syncs stay 0. The oversized corners came from the cell's transform (0x8BEB3C) going to player 1's
         * cursor instead of the sidecar's; v3_cursor.c fixes that (m5-v57). */
        (void)row;
        (void)cell;
        (void)selected;
        (void)vector;
        (void)cell_size;
        if (size >= 0 && frame_of(cursor, 2) != size) {
            NATIVE(void (*)(uintptr_t, int32_t), 0x442b10)(cursor, size);
            b->size_syncs[k]++;
        }
        if (frame_of(cursor, 3) != (int32_t)sidecar_colour(k)) {
            NATIVE(void (*)(uintptr_t, uint32_t), 0x442b34)(cursor, sidecar_colour(k));
            b->colour_syncs[k]++;
        }
        b->last_colour[k] = (uint32_t)frame_of(cursor, 3);
    }
}

EXPORT void mk8_v3_cursor_out(uintptr_t cursor) {
    mk8_v3_block *b;
    uintptr_t owner, other;
    uint32_t i, k, slot = 4;
    if (mk8_v3_cur_off || !ok(cursor)) {
        return;
    }
    b = block();
    b->out_calls++;
    owner = NATIVE(uintptr_t (*)(void), 0x8cf73c)();
    if (!ok(owner)) {
        return;
    }
    for (i = 0; i < 4; ++i) {
        if (ptr_at(owner, 0x1d0 + 8u * i) == cursor) {
            slot = i;
        }
    }
    if (slot == 4) {
        return;                                  /* not one of the page's player cursors (a sidecar's own Out lands here) */
    }
    b->out_native++;
    b->out_last_slot = slot;
    for (i = 0; i < 4; ++i) {
        other = ptr_at(owner, 0x1d0 + 8u * i);
        if (!ok(other) || tag_of(other, 0) != 1) {
            return;                              /* not every player cursor has played Out yet */
        }
    }
    b->out_all++;
    if (ptr_at((uintptr_t)mk8_cs1, CS1_FIND_OWNER) != owner) {
        return;
    }
    for (k = 0; k < 4; ++k) {
        cursor = sidecar(k);
        if (ok(cursor) && tag_of(cursor, 0) != 1) {
            NATIVE(void (*)(uintptr_t), 0x442b60)(cursor);
            b->out_sidecars++;
        }
    }
}
