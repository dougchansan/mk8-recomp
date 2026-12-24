/* SPDX-License-Identifier: MIT */
/* V3-turntables: players 5..8 get a turntable disc under their kart at character and kart select, as players 1..4 have.
 * Linked after every other object so that no earlier text entry moves and the order of data and BSS stays; stubs in v3_turntables.S.
 *
 * Why (static, v4.0.0). The menu's 3D scene Y' ([0x398628() + 0x270]) owns a row owner [Y' + 0x70] with exactly four
 * turntable rows (UI3D/BaseTable) at owner + 0x568, 0x138 bytes apart. Each stand pushes its view bits, base and yaw to
 * row p through six thunks that index the rows by the player. D1 (hooks.S) skips the pushes of rows 4..7, which would write
 * past the four rows, so players 5..8 have no disc although the game computes everything one needs.
 *
 * What it does. Four more rows, built, set up and updated by the game's own row methods, at the same three moments as the
 * native four:
 *  - 0x425B90, the owner's init 0x42FFE8: the rows are allocated from the current heap (where the owner itself was just
 *    allocated, so they live and die with it), copied from native row 0 while that is freshly constructed (no model yet; a
 *    constructed row holds constants and vtable pointers only), and initialised by the row's vt+0x10, which loads the model
 *    into the menu's resident heap and registers it in the Main model scene. The native init hands a model it could not load
 *    straight to that registration and faults, so nothing can be checked afterwards: the room is checked before every row,
 *    after the native init. When it is short, the rows loaded so far are hidden and never used, and the menu stays as before.
 *    A row takes 28 KB (measured in suyu, 8 players): the 2.7 MB model file is loaded once, for native row 0, and shared. The
 *    menu's resident heap ("HeapResident") is a fixed 100 MB block made afresh in 0x425B04, and the native init is the last
 *    thing that function loads into it; in the code found, all else that allocates there runs before. The reserve is
 *    therefore only a margin.
 *  - 0x426010, the owner's setup 0x4300C4: the row's vt+0x18.
 *  - 0x42624C, the owner's update 0x4301F4: with five to eight players the view bits are reconciled, then the row's vt+0x20.
 *  - The six D1 records go to the stubs, which redirect rows 4..7 to the extra rows while the gate is open.
 *
 * Visibility. A disc of player p (4..7) shows in the views of its entry's view mask [entry + 0x362], the byte the native push
 * 0x148368 uses for players 1..4, provided that p is playing, the menu is in the four-view layout 3 and at least one native
 * disc is visible. The native park moves the stand's base, which the redirected pushes hand on, so a parked stand takes its
 * disc along.
 *
 * One to four players: the gate stays closed, the pushes of rows 4..7 are skipped as before and the extra rows are neither
 * shown nor updated. The player count is not known when the menu is built (it is chosen in it, and the menu is not rebuilt for
 * another count), so the rows are allocated at every count.
 *
 * Switch (BSS): mk8_v3tt_off (1 = no extra rows at the next menu build; live: the gate closes and shown discs are hidden).
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3TT_MAGIC UINT64_C(0x4d4b385633545431) /* "MK8V3TT1" */
#define ROW_VPTR UINT64_C(0x1267358)            /* the turntable row's vtable */
#define ROWS 4u
#define ROW_SIZE 0x138u
#define OWNER_ROWS 0x568u                       /* native row 0 in the owner */
#define ROW_NEED UINT64_C(0x40000)              /* resident heap wanted for one row: 9 times the 28 KB measured; a larger measured row replaces it */
#define RESIDENT_RESERVE UINT64_C(0x80000)      /* ... and a margin that stays free; no later user of that heap is known */
#define CURRENT_MIN UINT64_C(0x80000)           /* largest free block wanted in the current heap (rows and drawers) */
#define SCENE_SPARE 64                          /* free model slots wanted in the Main model scene */

enum { REFUSE_NONE, REFUSE_OFF, REFUSE_OWNER, REFUSE_ROOTS, REFUSE_RESIDENT, REFUSE_CURRENT, REFUSE_SCENE, REFUSE_ALLOC,
       REFUSE_LATER_ROW };
enum { STATE_NONE, STATE_BUILT, STATE_READY };

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t gate;              /* 0x0C 1 = the stubs redirect rows 4..7 (read by v3_turntables.S) */
    uint64_t owner;             /* 0x10 the row owner the extra rows belong to (stubs) */
    uint64_t view_base;         /* 0x18 rows - 0x568 - 4 * 0x138: the owner the accessors see (stubs) */
    uint64_t redirects[6];      /* 0x20 pushes sent to an extra row: view bit, base, yaw, effect, ticket, ticket hide */
    uint64_t rows;              /* 0x50 the four extra rows */
    uint32_t refuse;            /* 0x58 why the latest menu build has no extra rows (REFUSE_*; 0: it has) */
    uint32_t state;             /* 0x5C STATE_*: 1 built, 2 set up */
    uint32_t builds;            /* 0x60 */
    uint32_t refusals;          /* 0x64 */
    int32_t scene_count;        /* 0x68 models in the Main model scene before the build */
    int32_t scene_capacity;     /* 0x6C */
    uint64_t resident_before;   /* 0x70 largest free block of the resident heap before the native init ... */
    uint64_t resident_after;    /* 0x78 ... and after the last extra row (resident_native: between the two) */
    uint64_t current_before;    /* 0x80 the same for the current heap */
    uint64_t current_after;     /* 0x88 */
    uint64_t updates;           /* 0x90 frames the extra rows were updated in */
    uint64_t shows;             /* 0x98 view bits set */
    uint64_t hides;             /* 0xA0 view bits cleared */
    uint32_t wanted;            /* 0xA8 view masks wanted at the latest update, one nibble per player 5..8 */
    uint32_t actual;            /* 0xAC view masks found on the models before that update */
    uint32_t last_r;            /* 0xB0 */
    uint32_t last_layout;       /* 0xB4 the menu's layout kind (0xFFFFFFFF: roots missing) */
    int32_t scene_count_after;  /* 0xB8 models in the scene after the build */
    uint32_t native_shown;      /* 0xBC 1 = a native disc was visible at the latest update */
    uint64_t resident_native;   /* 0xC0 largest free block of the resident heap after the native init, before the extra rows */
    uint32_t rows_loaded;       /* 0xC8 extra rows initialised by the latest build */
    uint32_t reserved;          /* 0xCC */
    uint32_t row_taken[4];      /* 0xD0 what each took from that block, in bytes */
} mk8_v3tt_block;
_Static_assert(sizeof(mk8_v3tt_block) == 0xE0, "mk8_v3tt size");
_Static_assert(offsetof(mk8_v3tt_block, resident_native) == 0xC0, "mk8_v3tt resident_native");
_Static_assert(offsetof(mk8_v3tt_block, gate) == 0x0C, "V3TT_GATE");
_Static_assert(offsetof(mk8_v3tt_block, owner) == 0x10, "V3TT_OWNER");
_Static_assert(offsetof(mk8_v3tt_block, view_base) == 0x18, "V3TT_VIEW_BASE");
_Static_assert(offsetof(mk8_v3tt_block, redirects) == 0x20, "V3TT_REDIRECTS");

EXPORT mk8_v3tt_block mk8_v3tt;   /* BSS: magic and version are set by the first helper call */
EXPORT volatile uint32_t mk8_v3tt_off;

extern volatile uintptr_t mk8_global_owner;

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

static mk8_v3tt_block *block(void) {
    mk8_v3tt_block *b = &mk8_v3tt;
    if (b->magic != V3TT_MAGIC) {
        b->magic = V3TT_MAGIC;
        b->version = 2;
    }
    return b;
}

/* [address] followed only when it is a plausible pointer. */
static uintptr_t follow(uintptr_t base, uint32_t offset) {
    uintptr_t value = ok(base) ? ptr_at(base, offset) : 0;
    return ok(value) ? value : 0;
}

static inline uintptr_t row_at(const mk8_v3tt_block *b, uint32_t i) {
    return (uintptr_t)b->rows + i * ROW_SIZE;
}

/* Virtual `slot` (byte offset) of every extra row. */
static void each_row(const mk8_v3tt_block *b, uint32_t slot) {
    uint32_t i;
    for (i = 0; i < ROWS; ++i) {
        uintptr_t row = row_at(b, i);
        ((void (*)(uintptr_t))ptr_at(ptr_at(row, 0), slot))(row);
    }
}

/* The largest free block of a heap (its vt+0x80 at alignment 8). */
static uint64_t heap_room(uintptr_t heap) {
    return ((uint64_t (*)(uintptr_t, int32_t))ptr_at(ptr_at(heap, 0), 0x80))(heap, 8);
}

static uintptr_t resident_heap(void) {
    uintptr_t ui = NATIVE(uintptr_t (*)(void), 0x398628)();
    return follow(follow(ui, 0x270), 0x50);
}

static uintptr_t current_heap(void) {
    uintptr_t manager = follow(follow(main_base(), 0x12fae48), 0);
    uintptr_t heap = manager ? NATIVE(uintptr_t (*)(uintptr_t), 0x61a5f0)(manager) : 0;
    return ok(heap) ? heap : 0;
}

static uintptr_t model_scene(void) {
    uintptr_t rlm = NATIVE(uintptr_t (*)(void), 0x7f7a64)();
    return follow(follow(rlm, 0x1a0), 0x298);
}

/* Checks the roots and makes four copies of the freshly constructed native row 0; returns REFUSE_*. */
static uint32_t prepare(mk8_v3tt_block *b, uintptr_t owner) {
    uintptr_t resident, current, scene, rows, first = owner + OWNER_ROWS;
    uint32_t i;
    if (mk8_v3tt_off) {
        return REFUSE_OFF;
    }
    if (!ok(owner) || ptr_at(first, 0) != main_base() + ROW_VPTR || ptr_at(first, 8) != 0) {
        return REFUSE_OWNER;
    }
    resident = resident_heap();
    current = current_heap();
    scene = model_scene();
    if (!resident || !current || !scene) {
        return REFUSE_ROOTS;
    }
    b->resident_before = heap_room(resident);
    b->current_before = heap_room(current);
    b->scene_count = (int32_t)u32_at(scene, 0x55b0);
    b->scene_capacity = (int32_t)u32_at(scene, 0x55b4);
    if (b->current_before < CURRENT_MIN) {
        return REFUSE_CURRENT;
    }
    if (b->scene_count < 0 || b->scene_capacity - b->scene_count < SCENE_SPARE) {
        return REFUSE_SCENE;
    }
    rows = NATIVE(uintptr_t (*)(uint64_t), 0x60afec)(ROWS * ROW_SIZE);
    if (!ok(rows)) {
        return REFUSE_ALLOC;
    }
    for (i = 0; i < ROWS * ROW_SIZE; i += 8) {
        *(volatile uint64_t *)(rows + i) = ptr_at(first, i % ROW_SIZE);
    }
    b->rows = rows;
    return REFUSE_NONE;
}

/* Initialises the extra rows one by one, each only when the heaps have room for it; returns REFUSE_*. */
static uint32_t load_rows(mk8_v3tt_block *b) {
    uintptr_t resident = resident_heap(), current = current_heap(), row;
    uint64_t room, left, need = ROW_NEED;
    uint32_t i;
    if (!resident || !current) {
        return REFUSE_ROOTS;
    }
    room = heap_room(resident);
    b->resident_native = room;
    for (i = 0; i < ROWS; ++i) {
        if (room < need + RESIDENT_RESERVE) {
            return i ? REFUSE_LATER_ROW : REFUSE_RESIDENT;
        }
        if (heap_room(current) < CURRENT_MIN) {
            return i ? REFUSE_LATER_ROW : REFUSE_CURRENT;
        }
        row = row_at(b, i);
        ((void (*)(uintptr_t))ptr_at(ptr_at(row, 0), 0x10))(row);
        b->rows_loaded = i + 1;
        left = heap_room(resident);
        b->row_taken[i] = left < room ? (uint32_t)(room - left) : 0;
        if (b->row_taken[i] > need) {
            need = b->row_taken[i];
        }
        room = left;
    }
    return REFUSE_NONE;
}

/* 0x425B90 (BL, the owner's init; x0 = the owner, just constructed). */
EXPORT void mk8_v3tt_init(uintptr_t owner) {
    mk8_v3tt_block *b = block();
    uint32_t i, view;
    uintptr_t heap;
    b->gate = 0;
    b->state = STATE_NONE;
    b->owner = 0;
    b->rows = 0;
    b->view_base = 0;
    b->resident_native = 0;
    b->rows_loaded = 0;
    for (i = 0; i < ROWS; ++i) {
        b->row_taken[i] = 0;
    }
    b->refuse = prepare(b, owner);
    NATIVE(void (*)(uintptr_t), 0x42ffe8)(owner);
    if (!b->refuse) {
        b->refuse = load_rows(b);
    }
    if (b->refuse) {
        b->refusals++;
        for (i = 0; i < b->rows_loaded; ++i) {     /* registered in the scene already: visible in no view */
            for (view = 0; view < 4; ++view) {
                NATIVE(void (*)(uintptr_t, uint32_t, uint32_t), 0x6a00c4)(ptr_at(row_at(b, i), 8), 0, view);
            }
        }
        return;
    }
    b->owner = owner;
    b->view_base = b->rows - OWNER_ROWS - 4u * ROW_SIZE;
    b->state = STATE_BUILT;
    b->builds++;
    heap = resident_heap();
    b->resident_after = heap ? heap_room(heap) : 0;
    heap = current_heap();
    b->current_after = heap ? heap_room(heap) : 0;
    heap = model_scene();
    b->scene_count_after = heap ? (int32_t)u32_at(heap, 0x55b0) : -1;
}

/* 0x426010 (tail B, the owner's setup; x0 = the owner). */
EXPORT void mk8_v3tt_setup(uintptr_t owner) {
    mk8_v3tt_block *b = block();
    NATIVE(void (*)(uintptr_t), 0x4300c4)(owner);
    if (b->state != STATE_NONE && b->owner == owner) {
        each_row(b, 0x18);
        b->state = STATE_READY;
    }
}

/* The views (bits 0..3) a row's model is visible in. */
static uint32_t views_of(uintptr_t row) {
    uintptr_t model = ptr_at(row, 8);
    uint32_t view, mask = 0;
    for (view = 0; view < 4; ++view) {
        mask |= (NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x6a01ac)(model, view) & 1u) << view;
    }
    return mask;
}

static uint32_t native_shown(uintptr_t owner) {
    uint32_t i;
    for (i = 0; i < 4; ++i) {
        uintptr_t row = owner + OWNER_ROWS + i * ROW_SIZE;
        if (ok(ptr_at(row, 8)) && views_of(row)) {
            return 1;
        }
    }
    return 0;
}

/* The view masks players 5..8's discs should have, one nibble each (0: hidden). */
static uint32_t wanted_views(mk8_v3tt_block *b, uintptr_t owner, uint32_t count) {
    uintptr_t r = follow(follow(main_base(), 0x12fc388), 0), rlm, table, entries, entry;
    uint32_t p, want = 0;
    rlm = follow(follow(follow(r, 0x28), 0x1a0), 0x420);
    table = follow(follow(follow(follow(r, 0x20), 8), 0x1b0), 0x238);
    entries = follow(table, 0xc8);
    b->last_layout = rlm ? u32_at(rlm, 0xbd8) : 0xffffffffu;
    b->native_shown = native_shown(owner);
    if (b->last_layout != 3 || !entries || !b->native_shown) {
        return 0;
    }
    for (p = 4; p < count && p < u32_at(table, 0xc0); ++p) {
        entry = follow(entries, 8 * p);
        if (entry) {
            want |= (u8_at(entry, 0x362) & 0xfu) << (4 * (p - 4));
        }
    }
    return want;
}

/* Sets each extra row's view bits to `want` through the game's own setter. */
static void apply_views(mk8_v3tt_block *b, uint32_t want) {
    uint32_t i, view, actual = 0, now, bit;
    b->wanted = want;
    for (i = 0; i < ROWS; ++i) {
        now = views_of(row_at(b, i));
        actual |= now << (4 * i);
        for (view = 0; view < 4; ++view) {
            bit = want >> (4 * i + view) & 1u;
            if ((now >> view & 1u) != bit) {
                NATIVE(void (*)(uintptr_t, uint32_t, uint32_t, uint32_t), 0x430b58)(b->view_base, 4 + i, bit, view);
                if (bit) {
                    b->shows++;
                } else {
                    b->hides++;
                }
            }
        }
    }
    b->actual = actual;
}

/* 0x42624C (BL, the owner's update; x0 = the owner). */
EXPORT void mk8_v3tt_update(uintptr_t owner) {
    mk8_v3tt_block *b = block();
    uintptr_t global = mk8_global_owner;
    uint32_t count;
    NATIVE(void (*)(uintptr_t), 0x4301f4)(owner);
    if (b->state != STATE_READY || b->owner != owner) {
        return;
    }
    count = ok(global) ? u32_at(global, 0x1fa4) : 0;
    b->last_r = count;
    if (mk8_v3tt_off || count - 5u > 3u) {
        if (b->gate) {                     /* five or more players until now: leave no disc behind */
            b->gate = 0;
            apply_views(b, 0);
        }
        return;
    }
    b->gate = 1;
    apply_views(b, wanted_views(b, owner, count));
    each_row(b, 0x20);
    b->updates++;
}
