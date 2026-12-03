// SPDX-License-Identifier: MIT
/* CNE: the menu's player table (the KartDirector table behind character select) built with eight entries at boot, inside the
 * native builder 0x13D588, as the Switch 2 build builds it. Linked after CHN, so every earlier text entry keeps its module
 * offset.
 *
 * Why (MEASURED): run m5-v26 showed that an entry built lazily at character select cannot be built there. The view object
 * (0x60) and then the entry init 0x16C838 (0x69F080 allocates 0x2F0 with x3 = 0) allocate from the current heap, which at
 * character select is the scene's and is full. The native builder 0x13D588 builds its entries at boot with the KartWork arena
 * current (0x13D880). It takes the count from the setup word [setup + 0x180] (0x13D5C8): 4 for the menu table
 * ((mode | 2) == 7, table + 0xE9 = 1), 12 for a race (one per racer).
 *
 * Switch 2 (MEASURED in the decompilation of 0x15BCA0): the same count source, and a menu KartWork arena of 0x30C8000 =
 * 8 x 0x610000 (its per-entry KartOneWork heap with the flag set) + 0x48000; the race arena is 0x24C8000 = 12 x 0x310000 +
 * 0x8000. v4.0.0's arenas are the same formula for four menu entries: 0x1864000 = 4 x 0x608000 + 0x44000, and
 * 0x2464000 = 12 x 0x308000 + 0x4000 for a race. So Switch 2 builds eight menu entries at boot. Its entry writer 0x15B910 has no
 * bound check because they always exist.
 *
 * What it does here:
 *   0x13D5C8  the native instruction (x19 = the table, x20 = the setup): for the menu table ((mode | 2) == 7) with the native
 *             count 4 the count is 8; any other table (every race, every other count) keeps the native value. Switch
 *             mk8_cne_off = 1, poked before boot, keeps 4.
 *   0x13D8CC  `0x8948BC(manager, i)` in the per-entry loop: the native loader wait, then for i = 4..7 of the eager table a
 *             check that the entry init can find a seat for player i (see 0x8B0194 below). When neither A[i] nor A[0] is a
 *             seat record the build stops cleanly before entry i: the count becomes i and the stub branches to the loop exit
 *             0x13D970 (the vector and every later builder step already follow the count).
 *   0x8B0194  the native instruction in 0x8B0160(i), "the racer of player i": seat = A[i] = [players + 0x1CC + 4 i] (0x87EDF8), the seat
 *             record [[players + 0x58] + 8 seat] when seat < [players + 0x50], else null, and 0x875EE0(record) reads
 *             [record + 0x230] with no null test (MEASURED, m5-v27 boot 1: the fault at main+0x875EF4 with x19 = 0). 0x879554
 *             fills A[e] with the e-th seated record and -1 after the last one, so at boot A[4..7] = -1. The entry init of
 *             an eager entry 4..7 (0x16C838 -> vt[0x18] 0x16EA8C -> 0x16EBEC -> 0x16DD04 / 0x16DEDC -> 0x11C0C4 / 0xD4E0C)
 *             asks for it. Switch 2's 0xB1BC40 has no null test at all (its A covers every entry it builds). Here a null
 *             record becomes player 1's (A[0]): the entry is built from player 1's racer, as the old lazy path built entry 4
 *             against slot 0, and once player i is seated 0x879554 maps A[i] and every later rebuild (the manager callback
 *             0x13E0F8 -> 0x16EE9C -> 0x16EBEC) uses player i's own racer. The native passed null only where it faults.
 *   0x13D960  the native instruction at the end of each loop pass (the entry built and inited, its heap swapped back): for
 *             i = 4..7 of the eager table the entry's view row [[entry + 0x30] + 0xC0] = i, as the lazy path set it (the six
 *             menu owner thunks skip a row above 3; GetEntry(table, row) at 0x147FC4 then finds the entry, where row -1 would
 *             hand 0x16EF88 a null entry). Manager slots are never written (version 2), so a four-player session updates no
 *             extra racer per frame.
 * The arena (static records 0x13D820..0x13D828): 0x30C8000 for the menu table, Switch 2's value (eight entries need
 * 0x3040000 plus overhead), and the race arena keeps the current package's 0x2C64000 (`sub x11, x10, #0x464, lsl #12`).
 *
 * The boot heap (CNE-heap, m5-v28 / m5-v29): with x2 = 0 the arena is carved from the current heap, which in the builder is
 * the menu scene task's own heap. sead::TaskMgr makes that heap (0x613918) with the size the scene's creator 0x398670 sets:
 * table[n] << 20, n = the scene's size class ([[[[GOT 0x12FC388]] + 0x28] + 0x240] + 0x28 + 4 x 4), table at 0xF252DC
 * {0, 190, 190, 210, 190, 180, 1, 190, 1, 190} MB. Switch 2's table (0xD8EC9C, read by 0x3F9E10) is {0, 230, 230, 230, 230,
 * 220, 1, 190, 1, 190}: 40 MB more for the scene classes 1..5, which covers its eight-entry arena. The same scene heap hands
 * out the stack of "MiiActorMgrDelegateThread" (0x3DFE04 -> 0x629270 -> 0x628A54, 0x60B2A8(0x10000, current heap)), which is
 * why the +0x1064000 arena made MapAliasStack abort. Static records give v4.0.0 Switch 2's table; the root heap request
 * (0x7F3AB8) grows by the same 256 MB as the memory heap (mk8_expanded_heap_size), keeping v4.0.0's gap of 0x11700000
 * between the two. mk8_cne_count records the current heap, its size and what it can still give before the arena, and
 * mk8_cne_entry what it can give after (the first loop end).
 *
 * The view list (CNE-layout, m5-v30): the builder's object [table + 0xB0] (0x1A0 bytes, ctor 0x5876C, called only from the
 * builder at 0x13D99C) keeps one 0x2B0-byte element per entry ([obj + 0x60][i], count [obj + 0x58], made by 0x70CB4(elem, i,
 * obj)). Its count is the same setup word [setup + 0x180], read again at 0x58848, so the eight-entry menu table got four
 * elements. The builder's loop-end store entry[i] + 0x18 = element i (0x13D9C8..) left entries 4..7 without one, and the
 * layout pass 0x13EA84 -> 0x13F430(table, i) -> 0x5AB7C([table + 0xB0], i) handed 0x714A0 a null element for i = 4 (the
 * m5-v30 boot fault at 0x5F9A4, lr 0x6F858). 0x58848 now answers the builder's own count when the build it belongs to was
 * the eager one (Switch 2's setup word is 8 there; a race reads 12 here natively, so the element code is generic).
 *
 * The director trees (CNE-units, m5-v31): every director of the menu scene sizes its per-racer lists from the same setup word
 * [setup + 0x180] in its create (slot 0x70), and the director tree create 0x4DD70 (slot 0x60 of every director: this->create,
 * then each child's slot 0x60, then the tail call of slot 0x78) is where all of them run. m5-v31 faulted in the KartUnit
 * update 0x182A24 on [[scene + 0x218] + 0x68][racer index] (the racer director 0x87DE2C builds +0x60/+0x68 and +0x70/+0x78 with
 * [setup + 0x180] entries; 0x182B00, 0x13B5CC, 0x13B61C and 0x177724 index them unbounded). Switch 2's menu has the word at 8
 * (its arena and builder show it), so for the outermost create tree of a menu ((mode | 2) == 7) whose word is the native 4,
 * the word reads 8 for the whole tree and is put back to 4 when the tree returns: every director built there is sized for
 * eight, as on Switch 2, and the menu's per-frame code that reads the word later sees the native 4 again (it iterates over
 * fewer players than the lists hold).
 *
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>
#include "cne_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define CNE_MAGIC UINT64_C(0x4d4b38434e453638) /* "MK8CNE68" */

#define LOADER_WAIT 0x8948bcu     /* (manager, i) */
#define PLAYERS 0x8bd33cu         /* () -> the player list: A[12] at +0x1CC, the 16 seat records at [+0x58], count +0x50 */

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t off;                 /* 0x00C mk8_cne_off at the latest count call */
    uint64_t builds;              /* 0x010 count reads of the builder (one per table build) */
    uint64_t eager_builds;        /* 0x018 ... raised to 8 */
    uint64_t last_table;          /* 0x020 */
    uint64_t eager_table;         /* 0x028 the table built with 8 (0: none) */
    uint32_t last_mode;           /* 0x030 [setup + 8] */
    uint32_t last_native;         /* 0x034 [setup + 0x180] */
    uint32_t last_count;          /* 0x038 the count handed to the builder */
    uint32_t last_e9;             /* 0x03C (mode | 2) == 7: the menu table */
    uint64_t arena;               /* 0x040 [table + 0xD0], the KartWork arena, at the first eager entry */
    uint64_t arena_span;          /* 0x048 [arena + 0x38] */
    uint32_t prepare_calls[8];    /* 0x050 loader waits of the eager table by entry index */
    uint32_t slot_before[4];      /* 0x070 manager slot i before the write, i = 4..7 */
    uint32_t slot_restored[4];    /* 0x080 manager slot i after the entry was built (put back) */
    uint64_t racer[4];            /* 0x090 [manager + 0xF8 + 8 i] given to 0x8A284C (0: none, no call) */
    uint32_t update_calls[4];     /* 0x0B0 */
    uint64_t entry[4];            /* 0x0C0 entry i of the eager table */
    uint64_t view[4];             /* 0x0E0 its view descriptor [entry + 0x30] */
    uint64_t entry_heap[4];       /* 0x100 its KartOneWork heap [entry + 0x340] */
    uint32_t row_set[4];          /* 0x120 the view row written (i), 0xFFFFFFFF: no view */
    uint32_t entry_calls[8];      /* 0x130 loop-end calls of the eager table by entry index */
    uint32_t built_mask;          /* 0x150 bit i: entry i of the eager table exists at its loop end */
    uint32_t final_count;         /* 0x154 [table + 0xC0] at the latest loop end */
    uint64_t seat_fallbacks;      /* 0x158 0x8B0194 with a null seat record: player 1's (A[0]) handed on instead */
    uint64_t seat_nulls;          /* 0x160 ... and A[0] was no seat record either: null handed on, as native */
    uint32_t seat_last_index;     /* 0x168 the seat index (w19) of the latest null */
    uint32_t seat_a0;             /* 0x16C A[0] at the latest fallback */
    uint64_t seat_record;         /* 0x170 the record handed on at the latest fallback */
    uint32_t seat_ok_mask;        /* 0x178 bit i: at the eager build A[i] was a seat record */
    uint32_t seat_borrow_mask;    /* 0x17C bit i: ... it was not, A[0] was (the init borrows player 1's racer) */
    uint32_t aborts;              /* 0x180 eager builds stopped before an entry with no seat at all */
    uint32_t abort_index;         /* 0x184 the entry the latest stop came before (the count it left) */
    uint64_t heap_cur;            /* 0x188 the current heap at the latest eager count read (the arena's parent: x2 = 0) */
    uint64_t heap_size;           /* 0x190 [heap + 0x38] */
    uint64_t heap_free_before;    /* 0x198 heap->vt[0x80](heap, 8), the largest block, before the arena */
    uint64_t heap_free_after;     /* 0x1A0 the same at the first loop end (arena and entry 0 taken) */
    uint32_t scene_heap_class;    /* 0x1A8 the menu scene's size class n (slot 4) */
    uint32_t scene_heap_mb;       /* 0x1AC table[n] (MB) as patched */
    uint64_t arena_parent;        /* 0x1B0 the heap the arena was carved from (heap_cur when the arena exists) */
    uint32_t elem_calls;          /* 0x1B8 0x58848 reads (one per table build) */
    uint32_t elem_native;         /* 0x1BC [setup + 0x180] at the latest read */
    uint32_t elem_count;          /* 0x1C0 the view-list count answered */
    uint32_t elem_raised;         /* 0x1C4 reads answered with the eager count */
    uint64_t tree_top;            /* 0x1C8 outermost director create trees (0x4DD70 at depth 0) */
    uint32_t tree_raised;         /* 0x1D0 ... of which ran with [setup + 0x180] raised 4 -> 8 (a menu) */
    uint32_t tree_restored;       /* 0x1D4 ... put back to 4 when the tree returned */
    uint32_t tree_depth_max;      /* 0x1D8 the deepest nesting seen */
    uint32_t tree_changed;        /* 0x1DC ... the word was no longer 8 when the tree returned (left as found) */
} mk8_cne_block;

_Static_assert(sizeof(mk8_cne_block) == MK8_CNE_BLOCK_SIZE, "cne block size");
_Static_assert(offsetof(mk8_cne_block, prepare_calls) == 0x50, "cne prepare_calls");
_Static_assert(offsetof(mk8_cne_block, entry_calls) == 0x130, "cne entry_calls");
_Static_assert(offsetof(mk8_cne_block, final_count) == 0x154, "cne final_count");
_Static_assert(offsetof(mk8_cne_block, abort_index) == 0x184, "cne abort_index");
_Static_assert(offsetof(mk8_cne_block, arena_parent) == 0x1B0, "cne arena_parent");
_Static_assert(offsetof(mk8_cne_block, elem_raised) == 0x1C4, "cne elem_raised");
_Static_assert(offsetof(mk8_cne_block, tree_changed) == 0x1DC, "cne last field");

EXPORT mk8_cne_block mk8_cne;
/* 1 (poked before boot): the menu table keeps the native count 4. BSS, so the default 0 builds eight. */
EXPORT volatile uint32_t mk8_cne_off;

#define EF(f) (uint32_t)offsetof(mk8_cne_block, f)
EXPORT const uint32_t mk8_cne_layout[MK8_CNE_LAYOUT_WORDS] = {
    MK8_CNE_VERSION, (uint32_t)sizeof(mk8_cne_block),
    EF(magic), EF(version), EF(off), EF(builds), EF(eager_builds), EF(last_table), EF(eager_table), EF(last_mode),
    EF(last_native), EF(last_count), EF(last_e9), EF(arena), EF(arena_span), EF(prepare_calls), EF(slot_before),
    EF(slot_restored), EF(racer), EF(update_calls), EF(entry), EF(view), EF(entry_heap), EF(row_set), EF(entry_calls),
    EF(built_mask), EF(final_count), EF(seat_fallbacks), EF(seat_nulls), EF(seat_last_index), EF(seat_a0), EF(seat_record),
    EF(seat_ok_mask), EF(seat_borrow_mask), EF(aborts), EF(abort_index), EF(heap_cur), EF(heap_size), EF(heap_free_before),
    EF(heap_free_after), EF(scene_heap_class), EF(scene_heap_mb), EF(arena_parent), EF(elem_calls), EF(elem_native),
    EF(elem_count), EF(elem_raised), EF(tree_top), EF(tree_raised), EF(tree_restored), EF(tree_depth_max), EF(tree_changed),
};

/* The director tree raise (0x4DD70): nesting depth, and the setup the outermost tree raised (0: none). BSS. */
static uint32_t tree_depth;
static uintptr_t tree_setup;


static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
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

#define NATIVE(type, offset) ((type)(main_base() + (offset)))

static mk8_cne_block *block(void) {
    mk8_cne_block *b = &mk8_cne;
    if (b->magic != CNE_MAGIC) {
        b->version = MK8_CNE_VERSION;
        b->magic = CNE_MAGIC;
    }
    return b;
}

/* The thread's current sead heap (0x61A5F0(HeapMgr), as 0x6157BC asks when its parent is 0) and its largest free block. */
static uintptr_t current_heap(void) {
    uintptr_t got = *(const volatile uintptr_t *)(main_base() + 0x12fae48u);
    return got ? NATIVE(uintptr_t (*)(uintptr_t), 0x61a5f0u)(*(const volatile uintptr_t *)got) : 0;
}

static uint64_t heap_free(uintptr_t heap) {
    uintptr_t vt;
    if (!ok(heap) || !ok(vt = *(const volatile uintptr_t *)heap)) {
        return 0;
    }
    return ((uint64_t (*)(uintptr_t, int32_t))*(const volatile uintptr_t *)(vt + 0x80))(heap, 8);
}

/* The menu scene's heap size class and its table entry (0x398670), read-only. */
static void scene_class(mk8_cne_block *b) {
    uintptr_t base = main_base(), got = *(const volatile uintptr_t *)(base + 0x12fc388u), p, table;
    uint32_t n;
    p = ok(got) ? *(const volatile uintptr_t *)got : 0;
    p = ok(p) ? *(const volatile uintptr_t *)(p + 0x28) : 0;
    p = ok(p) ? *(const volatile uintptr_t *)(p + 0x240) : 0;
    if (!ok(p)) {
        return;
    }
    n = *(const volatile uint32_t *)(p + 0x28 + 4 * 4);
    b->scene_heap_class = n;
    table = *(const volatile uintptr_t *)(base + 0x1307548u);
    b->scene_heap_mb = ok(table) && n < 10 ? *(const volatile uint32_t *)(table + 4 * n) : 0;
}

/* 0x13D5C8: the count the builder stores at table + 0xC0. */
EXPORT uint32_t mk8_cne_count(uintptr_t table, uintptr_t setup, uint32_t native) {
    mk8_cne_block *b = block();
    uint32_t mode = ok(setup) ? u32_at(setup, 8) : 0, menu = (mode | 2) == 7, count = native;
    b->builds++;
    b->off = mk8_cne_off;
    b->last_table = table;
    b->last_mode = mode;
    b->last_native = native;
    b->last_e9 = menu;
    if (menu && !mk8_cne_off && (native == MK8_CNE_NATIVE_COUNT || (native == MK8_CNE_COUNT && tree_setup == setup))) {
        count = MK8_CNE_COUNT;
        b->eager_builds++;
        b->eager_table = table;
        b->built_mask = 0;
        b->heap_cur = current_heap();
        b->heap_size = ok(b->heap_cur) ? *(const volatile uint64_t *)(b->heap_cur + 0x38) : 0;
        b->heap_free_before = heap_free(b->heap_cur);
        b->heap_free_after = 0;
        b->arena_parent = 0;
        scene_class(b);
    } else if (table == b->eager_table) {
        b->eager_table = 0;
    }
    b->last_count = count;
    return count;
}

/* The seat record of A[e] ([players + 0x1CC + 4 e]) as 0x8B0160 looks it up, or 0. */
static uintptr_t seat_record(uintptr_t players, uint32_t e, uint32_t *seat) {
    uint32_t s = u32_at(players, 0x1cc + 4 * e);
    uintptr_t records = ptr_at(players, 0x58);
    *seat = s;
    return s < u32_at(players, 0x50) && ok(records) ? ptr_at(records, 8 * s) : 0;
}

/* 0x13D8CC: the loop's `0x8948BC(manager, i)`. Returns 1 to stop the build before entry i (the stub then branches to the
 * loop exit 0x13D970), 0 to go on. The v1 manager-slot write and racer update for i = 4..7 are gone: the init asks for the
 * racer through the seat (0x8B0160), not through manager slot i (m5-v27), so slot_before / slot_restored / update_calls stay 0
 * and racer[] only records [manager + 0xF8 + 8 i]. */
EXPORT uint32_t mk8_cne_prepare(uintptr_t manager, uint32_t index, uintptr_t table) {
    mk8_cne_block *b = block();
    uint32_t k = index - 4u, seat;
    uintptr_t players;
    NATIVE(void (*)(uintptr_t, uint32_t), LOADER_WAIT)(manager, index);
    if (!table || table != b->eager_table || index >= MK8_CNE_COUNT) {
        return 0;
    }
    b->prepare_calls[index]++;
    if (k > 3u) {
        return 0;
    }
    if (!b->arena) {
        b->arena = ptr_at(table, 0xd0);
        b->arena_span = ok(b->arena) ? ptr_at(b->arena, 0x38) : 0;
    }
    b->racer[k] = ok(manager) ? ptr_at(manager, 0xf8 + 8 * index) : 0;
    players = NATIVE(uintptr_t (*)(void), PLAYERS)();
    if (ok(players) && seat_record(players, index, &seat)) {
        b->seat_ok_mask |= 1u << index;
        return 0;
    }
    if (ok(players) && seat_record(players, 0, &seat)) {
        b->seat_borrow_mask |= 1u << index;
        return 0;
    }
    put_u32(table, 0xc0, index);
    b->aborts++;
    b->abort_index = index;
    return 1;
}

/* 0x8B0194: the native instruction with x0 = the seat record of player i or null (w19 = its seat index). Only called for null: the
 * record of A[0], or 0 (the native null) when there is none. */
EXPORT uintptr_t mk8_cne_seat(uint32_t seat) {
    mk8_cne_block *b = block();
    uintptr_t players = NATIVE(uintptr_t (*)(void), PLAYERS)(), record;
    uint32_t a0;
    b->seat_last_index = seat;
    record = ok(players) ? seat_record(players, 0, &a0) : 0;
    if (!record) {
        b->seat_nulls++;
        return 0;
    }
    b->seat_fallbacks++;
    b->seat_a0 = a0;
    b->seat_record = record;
    return record;
}

/* 0x13D960: the end of loop pass i (x19 = the table, w21 = i). */
EXPORT void mk8_cne_entry(uintptr_t table, uint32_t index) {
    mk8_cne_block *b = block();
    uint32_t k = index - 4u, count;
    uintptr_t entries, entry, view;
    if (!table || table != b->eager_table || index >= MK8_CNE_COUNT) {
        return;
    }
    b->entry_calls[index]++;
    if (index == 0) {
        b->heap_free_after = heap_free(b->heap_cur);
        b->arena_parent = ok(ptr_at(table, 0xd0)) ? b->heap_cur : 0;
    }
    count = u32_at(table, 0xc0);
    b->final_count = count;
    entries = ptr_at(table, 0xc8);
    entry = index < count && ok(entries) ? ptr_at(entries, 8 * index) : 0;
    if (ok(entry)) {
        b->built_mask |= 1u << index;
    }
    if (k > 3u) {
        return;
    }
    b->entry[k] = entry;
    view = ok(entry) ? ptr_at(entry, 0x30) : 0;
    b->view[k] = view;
    b->entry_heap[k] = ok(entry) ? ptr_at(entry, 0x340) : 0;
    b->row_set[k] = 0xffffffffu;
    if (ok(view)) {
        put_u32(view, 0xc0, index);
        b->row_set[k] = index;
    }
}

/* 0x58848 in 0x5876C (the ctor of [table + 0xB0], reached only from the builder at 0x13D99C): the native instruction, the
 * view-list count. The table's own count when this build is the eager one (the count read at 0x13D5C8 of the same build
 * raised it), else the native value. */
EXPORT uint32_t mk8_cne_elements(uintptr_t setup, uint32_t native) {
    mk8_cne_block *b = block();
    uint32_t count = native;
    (void)setup;
    b->elem_calls++;
    b->elem_native = native;
    if (b->eager_table && b->last_table == b->eager_table && native == MK8_CNE_NATIVE_COUNT && !mk8_cne_off) {
        count = b->last_count;
        b->elem_raised++;
    }
    b->elem_count = count;
    return count;
}

/* ---- the director create tree 0x4DD70 (entry B record; the stub calls the native body as a subroutine) ------------------ */

/* Before the body: the outermost tree of a menu with the native word 4 raises [setup + 0x180] to 8. */
EXPORT void mk8_cne_tree_enter(void) {
    mk8_cne_block *b = block();
    uintptr_t setup;
    uint32_t mode;
    if (++tree_depth > b->tree_depth_max) {
        b->tree_depth_max = tree_depth;
    }
    if (tree_depth != 1) {
        return;
    }
    b->tree_top++;
    tree_setup = 0;
    if (mk8_cne_off) {
        return;
    }
    setup = NATIVE(uintptr_t (*)(void), 0x87fcd0u)();
    if (!ok(setup)) {
        return;
    }
    mode = u32_at(setup, 8);
    if ((mode | 2) != 7 || u32_at(setup, 0x180) != MK8_CNE_NATIVE_COUNT) {
        return;
    }
    put_u32(setup, 0x180, MK8_CNE_COUNT);
    tree_setup = setup;
    b->tree_raised++;
}

/* After the body: the outermost tree puts the word back to 4 (only if it still reads 8). */
EXPORT void mk8_cne_tree_leave(void) {
    mk8_cne_block *b = block();
    if (tree_depth) {
        --tree_depth;
    }
    if (tree_depth || !tree_setup) {
        return;
    }
    if (u32_at(tree_setup, 0x180) == MK8_CNE_COUNT) {
        put_u32(tree_setup, 0x180, MK8_CNE_NATIVE_COUNT);
        b->tree_restored++;
    } else {
        b->tree_changed++;
    }
    tree_setup = 0;
}
