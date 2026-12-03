// SPDX-License-Identifier: MIT
/* P8: the scene's player table extended for players 6..8 (indices 5..7). Linked after V2.2 (c12_v22.o), so every earlier
 * text entry keeps its module offset.
 *
 * Why. The C1b extension (guest.c mk8_extend_player_table, reached from the 0x13D234 entry stub) only builds entry 4: the
 * stub calls it for w1 == 4 alone, it returns early for any other index, needs the count to be exactly 4 and sets it to 5,
 * keeps one static entry, waits on the loader for index 4 (0x8948BC(manager, 4)), activates manager slot 4 and updates the
 * manager's racer object 4 only. With six to eight players the entries 5..7 are never built, so the 3D preview writes at
 * 0x13D234 (and every GetEntry consumer) dereference null for them.
 *
 * mk8_p8_extend(table, index) is the same native-shaped per-index sequence for index 5..7, called by mk8_hook_p8_table
 * (p8_hooks.S) when 5 <= w1 <= 7; index 4 still goes to mk8_extend_player_table unchanged (the stub calls it exactly as the
 * old stub did), so five players behave as before and four never reach either helper. Differences from the index-4 path,
 * all generalisations of its constants (MEASURED in the listing):
 *   - gated on index < R (R = [captured owner + 0x1FA4], at most 8): a scene for fewer players never grows;
 *   - the count must equal the index (entries are built in order, the index-4 path having made it 5) and becomes index + 1;
 *   - the loader wait 0x8948BC(manager, index): it spins while [manager + 0x5050] != 0 and the bit [0xF74534 + 4 * index]
 *     (4 << index) of [manager + 0x5040] is clear, so the argument is the index itself;
 *   - manager + 0x2E8 (= 4 in the index-4 path) is slot 4 of an int[12] at manager + 0x2D8 (-1 = inactive) that the manager
 *     frame 0x892F30 walks (0x893444 / 0x8934EC read [x19 + 4 * i + 0x2D8] and test it against -1, 12 slots), so slot `index` gets
 *     `index` at manager + 0x2D8 + 4 * index;
 *   - the racer object update is 0x8A284C([manager + 0xF8 + 8 * index], manager + 0x4D1C + 0x1C * index), the per-slot
 *     argument the native passes (formed at 0x8934E0, 0x89363C, 0x8935A8/0x8935B0);
 *   - the entry array is the module's own 8-slot vector (the earlier entries copied in), the entry the static
 *     p8_entries[index - 5].
 * Every failure before the table is touched leaves it unchanged; a missing view descriptor puts the old array and count back
 * (as the index-4 path does). The telemetry block mk8_p8 is module BSS. */
#include <stddef.h>
#include <stdint.h>
#include "m5a_layout.h"
#include "p8_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define P8_MAGIC UINT64_C(0x4d4b38503854424c) /* "MK8P8TBL" */
#define NONE 0xffffffffu

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t last_r;              /* 0x00C R at the latest helper call (NONE: no owner) */
    uint64_t hist[9];             /* 0x010 entries of 0x13D234 by w1 (stub) */
    uint64_t ext_calls[4];        /* 0x058 helper calls by index 4..7 (stub) */
    uint64_t ext_ok[4];           /* 0x078 (stub) */
    uint64_t ext_fail[4];         /* 0x098 (stub) */
    uint64_t built[4];            /* 0x0B8 entries built by mk8_p8_extend ([0], index 4, stays 0: guest.c builds it) */
    uint64_t already[4];          /* 0x0D8 calls that found the entry already built */
    uint32_t fail_reason[4];      /* 0x0F8 the latest failure code, see MK8_P8_FAIL_* */
    uint64_t gate_skips[4];       /* 0x108 see MK8_P8_GATE_* */
    uint32_t last_index;          /* 0x128 */
    uint32_t last_count;          /* 0x12C the table count at the latest call */
    uint64_t entry[4];            /* 0x130 the entry built for each index */
    uint32_t slot_before[4];      /* 0x150 u32 [manager + 0x2D8 + 4 * index] before the write */
    uint32_t slot_after[4];       /* 0x160 after it */
    uint64_t update_object[4];    /* 0x170 [manager + 0xF8 + 8 * index] given to 0x8A284C (0: none, no call) */
    uint64_t view_object[4];      /* 0x190 the 0x60-byte view object stored at table + 0x50 + 8 * index */
    uint32_t stage[4];            /* 0x1B0 how far the latest build of each index got (0..11, as mk8_m5a.ext_stage) */
} mk8_p8_block;

_Static_assert(sizeof(mk8_p8_block) == MK8_P8_BLOCK_SIZE, "p8 block size");
_Static_assert(offsetof(mk8_p8_block, hist) == MK8_P8_HIST_OFFSET, "p8 hist");
_Static_assert(offsetof(mk8_p8_block, ext_calls) == MK8_P8_EXT_CALLS_OFFSET, "p8 ext_calls");
_Static_assert(offsetof(mk8_p8_block, ext_ok) == MK8_P8_EXT_OK_OFFSET, "p8 ext_ok");
_Static_assert(offsetof(mk8_p8_block, ext_fail) == MK8_P8_EXT_FAIL_OFFSET, "p8 ext_fail");
_Static_assert(sizeof(((mk8_p8_block *)0)->gate_skips) == 8 * MK8_P8_GATE_COUNT, "p8 gate_skips");
_Static_assert(offsetof(mk8_p8_block, stage) == 0x1B0, "p8 last field");

EXPORT mk8_p8_block mk8_p8;

#define VF(f) (uint32_t)offsetof(mk8_p8_block, f)
EXPORT const uint32_t mk8_p8_layout[MK8_P8_LAYOUT_WORDS] = {
    MK8_P8_VERSION, (uint32_t)sizeof(mk8_p8_block),
    VF(magic), VF(version), VF(last_r), VF(hist), VF(ext_calls), VF(ext_ok), VF(ext_fail), VF(built), VF(already),
    VF(fail_reason), VF(gate_skips), VF(last_index), VF(last_count), VF(entry), VF(slot_before), VF(slot_after),
    VF(update_object), VF(view_object), VF(stage),
};

/* The entry array (the earlier entries copied in) and the entries of index 5..7 (native: 0x60B04C(count * 8) and
 * 0x60AFEC(0x368) under the KartWork heap; static here, as the index-4 path does). */
static void *p8_vector[8];
static uint8_t p8_entries[3][0x370] __attribute__((aligned(16)));

extern volatile uintptr_t mk8_global_owner;
extern volatile uintptr_t mk8_player_allocator;

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void put_ptr(uintptr_t base, uint32_t offset, uintptr_t value) {
    *(volatile uintptr_t *)(base + offset) = value;
}

static mk8_p8_block *block(void) {
    mk8_p8_block *b = &mk8_p8;
    if (b->magic != P8_MAGIC) {
        b->version = MK8_P8_VERSION;
        b->magic = P8_MAGIC;
    }
    return b;
}

static uint32_t fail(mk8_p8_block *b, uint32_t slot, uint32_t code) {
    b->fail_reason[slot] = code;
    return 0;
}

/* Called by mk8_hook_p8_table for 5 <= index <= 7 (x0 = the table, w1 = the index). 1 when the entry exists afterwards. */
EXPORT uint32_t mk8_p8_extend(void *table_pointer, uint32_t index) {
    mk8_p8_block *b = block();
    uintptr_t table = (uintptr_t)table_pointer, owner = mk8_global_owner, guest_base, main_base;
    uintptr_t allocator, original, manager, object, view_object, entry, entry_heap, view, device, state, component;
    void *previous, *entry_previous;
    uint32_t r, count, slot = index - 4u, flag, i;
    if (index - 5u > 2u) return 0;
    b->last_index = index;
    r = owner ? u32_at(owner, 0x1fa4) : NONE;
    b->last_r = r;
    if (!owner) {
        b->gate_skips[MK8_P8_GATE_NO_OWNER]++;
        return 0;
    }
    if (r > 8) {
        b->gate_skips[MK8_P8_GATE_R_HIGH]++;
        return 0;
    }
    if (index >= r) {
        b->gate_skips[MK8_P8_GATE_INDEX]++;
        return 0;
    }
    if (!table) return fail(b, slot, MK8_P8_FAIL_TABLE);
    count = u32_at(table, 0xc0);
    b->last_count = count;
    if (count > index) {
        b->already[slot]++;
        return 1;
    }
    original = ptr_at(table, 0xc8);
    if (count != index || !original) return fail(b, slot, MK8_P8_FAIL_COUNT);
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*get_manager)(void) = (void *(*)(void))(main_base + 0x8bd358);
    void (*prepare)(void *, unsigned) = (void (*)(void *, unsigned))(main_base + 0x8948bc);
    void (*construct)(void *, unsigned, unsigned) = (void (*)(void *, unsigned, unsigned))(main_base + 0x16e1ec);
    void (*initialize)(void *) = (void (*)(void *))(main_base + 0x16c838);
    void (*enable)(void *, unsigned) = (void (*)(void *, unsigned))(main_base + 0x119af4);
    void *(*swap_allocator)(void *, void *) = (void *(*)(void *, void *))(main_base + 0x61a634);
    void *(*allocate)(uint32_t) = (void *(*)(uint32_t))(main_base + 0x60afec);
    void (*construct_view)(void *, unsigned) = (void (*)(void *, unsigned))(main_base + 0x14186c);
    void (*update)(void *, const void *) = (void (*)(void *, const void *))(main_base + 0x8a284c);
    flag = *(const volatile uint8_t *)(table + 0xe9);
    b->stage[slot] = 0;
    /* The heap the native builder made for this table (table + 0xD0, the KartWork heap) unless an allocator is injected,
     * exactly as the index-4 path chooses it. */
    allocator = mk8_player_allocator;
    if (!allocator) {
        allocator = ptr_at(table, 0xd0);
        if (!allocator) return fail(b, slot, MK8_P8_FAIL_NO_ARENA);
        if (*(const volatile uint64_t *)(allocator + 0x38) != MK8_M5A_ARENA_SPAN) return fail(b, slot, MK8_P8_FAIL_SPAN);
    }
    b->stage[slot] = 1;
    view_object = (uintptr_t)allocate(0x60);
    if (!view_object) return fail(b, slot, MK8_P8_FAIL_ALLOC);
    b->stage[slot] = 2;
    previous = swap_allocator(0, (void *)allocator);
    b->stage[slot] = 3;
    if (original != (uintptr_t)p8_vector) {
        for (i = 0; i < count; ++i) {
            p8_vector[i] = (void *)ptr_at(original, 8 * i);
        }
    }
    for (i = count; i < 8; ++i) {
        p8_vector[i] = 0;
    }
    manager = (uintptr_t)get_manager();
    if (!manager) {
        swap_allocator(0, previous);
        return fail(b, slot, MK8_P8_FAIL_MANAGER);
    }
    prepare((void *)manager, index);
    put_ptr(table, 0xc8, (uintptr_t)p8_vector);
    put_u32(table, 0xc0, index + 1);
    b->slot_before[slot] = u32_at(manager, 0x2d8 + 4 * index);
    put_u32(manager, 0x2d8 + 4 * index, index);
    b->slot_after[slot] = u32_at(manager, 0x2d8 + 4 * index);
    object = ptr_at(manager, 0xf8 + 8 * index);
    b->update_object[slot] = object;
    if (object) {
        update((void *)object, (const void *)(manager + 0x4d1c + 0x1c * index));
    }
    b->stage[slot] = 4;
    entry = (uintptr_t)p8_entries[slot - 1];
    construct((void *)entry, index, flag);
    p8_vector[index] = (void *)entry;
    b->entry[slot] = entry;
    b->stage[slot] = 5;
    entry_heap = ptr_at(entry, 0x340);
    entry_previous = entry_heap ? swap_allocator(0, (void *)entry_heap) : 0;
    b->stage[slot] = 6;
    initialize((void *)entry);
    b->stage[slot] = 7;
    view = ptr_at(entry, 0x30);
    if (view) {
        put_u32(view, 0xc0, index);
        b->stage[slot] = 8;
    }
    device = ptr_at(entry, 8);
    state = device ? ptr_at(device, 0x28) : 0;
    if (state) {
        *(volatile uint8_t *)(state + 0x27b) = 1;
    }
    component = ptr_at(entry, 0x20);
    if (component) {
        enable((void *)component, 1);
    }
    b->stage[slot] = 9;
    if (entry_heap) {
        swap_allocator(0, entry_previous);
    }
    swap_allocator(0, previous);
    b->stage[slot] = 10;
    if (!view) {
        put_ptr(table, 0xc8, original);
        put_u32(table, 0xc0, count);
        return fail(b, slot, MK8_P8_FAIL_NO_VIEW);
    }
    construct_view((void *)view_object, index);
    put_ptr(table, 0x50 + 8 * index, view_object);
    b->view_object[slot] = view_object;
    b->stage[slot] = 11;
    b->fail_reason[slot] = 0;
    b->built[slot]++;
    return 1;
}
