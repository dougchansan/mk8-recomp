/* SPDX-License-Identifier: MIT */
/* V3-buffers: players 5..8's menu models get model holders of their own, so that no load overwrites the resources of a model
 * still on screen.
 *  - Part 1: the double-buffered holders that players 1..4 get.
 *  - Part 2: their own copy of player 1's racer at boot.
 * Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v56). The six-player character-select crash was a use-after-free. A passive debugger stayed attached
 * through the hover stress (tools/stress_hovers.py) and caught it twice:
 *  - once on P5's shown model, while the manager was loading player 5;
 *  - once on P6's shown model.
 * Each time, the GPU first logged "Invalid GPU address for shader", then the core read garbage out of the model's resources.
 *
 * How the menu loads a player (native, read from the disassembly):
 *  - The menu player manager (0x8BD358) keeps, per player i, two holders H0/H1 at [manager + 0x160 + 0x20 i] and
 *    [manager + 0x168 + 0x20 i], with the current index k at [manager + 0x170 + 0x20 i]. A holder is usable once its resource
 *    set [holder + 0xD38] exists. There is also one first-time holder F_i at [manager + 0xF8 + 8 i].
 *  - The load job 0x892F30 runs on the BackgroundLoad thread. If H_k has a set, it loads into H_(1-k), the holder nothing
 *    shows. Then it calls the KartDirector back (0x13E0F8 -> 0x16EE9C), which flips k and builds the entry's new units from
 *    the new holder (0x895064).
 *  - The entry hides the old units, deletes them two frames later, and frees their heap.
 *  - Without a set, every load goes into F_i, the holder the shown units were built from. If the hover changed again during
 *    the load, 0x16EE9C does not even rebuild, so the shown model keeps pointing into the overwritten resources.
 *
 * Part 1. The sets are made by 0x8950EC, the menu player manager's setup, which the KartDirector builder 0x13D588 calls at
 * boot. It makes them for i < the table count, but only where player i's setup kind [setup + 0x44 + 0x1C i] is 0. CNE builds
 * the menu table with eight entries, so the loop reaches i = 4..7, but the setup lists only four local players. Measured live
 * in character select:
 *  - count [setup + 0x180] = 4;
 *  - kind 4 for players 5..12;
 *  - [H + 0xD38] null for players 5..8, while players 1..4's were set.
 * Switch 2's copy of the loop (0xAF7BA0) has the same gate. The BL at 0x8951B0 (mk8_hook_v3_buffers, v3_buffers_hooks.S)
 * replays the kind load, and a non-zero kind comes to mk8_v3_buffers_kind.
 *  - For players 5..8 of the table CNE is building with eight entries, the answer is 0, so the native loop makes their two
 *    sets from the same heap, at the same 1.5 scale, as players 1..4's (0x1465B8 bytes each, eight more at boot). This is
 *    decided by CNE's latest count read: the eager table, count 8.
 *  - Every other call keeps its kind: the native four-entry menu, a race table (which skips the loop), and players 9..12.
 *
 * Part 2 (MEASURED with part 1 alone). CNE builds entries 5..8 at boot through its seat fallback: 0x8B0160(i) hands an unseated
 * player 1's seat record to 0x875EE0, so 0x895064(manager, 0) gives player 1's current holder. Those units therefore read
 * player 1's resources until the entry is rebuilt from its own player's load. Entries of absent players are never rebuilt:
 *  - 4..7 in a four-player menu, 6..7 in six.
 * Player 1's second load writes its other holder, the one those units read. With part 1 alone:
 *  - stressing players 1..6 crashed 2 of 2 boots, in the CalcApply job (0x16CB24 -> 0x1746B4 -> 0x11F2BC);
 *  - stressing players 1..4 of a four-player menu crashed in the same job (0x16CB24 -> 0xDA568);
 *  - in both, two workers faulted at once, on two entries.
 * - __wrap_mk8_cne_prepare (--wrap; CNE's stub at 0x13D8CC). It runs CNE's step, whose native loader wait has let the boot
 *   load finish, and then looks at each eager entry 5..8 whose player has no seat. It loads player 1's boot request
 *   ([manager + 0x4D1C], as the load job passes it) into that player's own current holder H_k, with the load job's two
 *   steps 0x8A284C and 0x8A2600. Then it marks the entry as being built.
 * - __wrap_mk8_cne_seat (--wrap; CNE's stub at 0x8B0194). While an entry is marked, a null seat record of the build gets a
 *   record whose racer slot [+0x230], the only field 0x875EE0 reads, is the entry's own. 0x895064 then gives the entry's own
 *   holder.
 * - __wrap_mk8_cne_entry (--wrap; CNE's stub at 0x13D960, the loop end) clears the mark.
 * The entry shows player 1's character as before, from resources that only its own player's loads replace. A player who
 * sits down later loads into H_(1-k) as usual.
 *
 * The crash was seen only in the first character select after a boot (0 of 21 re-entries). Why later visits were spared is
 * not measured.
 *
 * Switch mk8_v3_buffers_off = 1, poked before boot: both parts keep the native path. Compiled with -mgeneral-regs-only. */
#include <stdint.h>
#include "cne_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3B_MAGIC UINT64_C(0x4d4b385633425546) /* "MK8V3BUF" */
/* cne_boot.c's mk8_cne block (cne_layout.h, build.py CNE_SPECS) */
#define CNE_LAST_TABLE 0x20u
#define CNE_EAGER_TABLE 0x28u
#define CNE_LAST_COUNT 0x38u
#define PLAYERS 0x8bd33cu           /* () -> the player list: A[12] at +0x1CC, the seat records at [+0x58], count +0x50 */
#define LOAD_RACER 0x8a284cu        /* (holder, request) */
#define LOAD_RACER_TAIL 0x8a2600u   /* (holder, request): the load job's second step. Flag bit 3 comes with bit 2 (racer loads)
                                     * in every load type that loads racers (1, 3, 5, 9: 0x1FE, 0xC, 0xC, 0xFE at 0xF74570). */
#define BOOT_REQUEST 0x4d1cu        /* manager + 0x4D1C + 0x1C j: player j's request of the latest load start (0x8926D4) */
#define RACER_SLOT 0x230u           /* the seat record's racer slot, read by 0x875EE0 */
#define CHARA_LAST 0x3fu            /* character ids run below this */

/* refusal reasons (skips[] index) */
#define VB_OFF 0
#define VB_PLAYER 1     /* i outside 4..7 */
#define VB_TABLE 2      /* not the table CNE is building with eight entries */
/* boot refusals (boot_skips[] index) */
#define VBB_OFF 0
#define VBB_SEATED 1    /* the player has a seat: the entry is built from its own racer natively */
#define VBB_HOLDER 2    /* no set in its current holder (part 1 did not run) */
#define VBB_REQUEST 3   /* player 1's request has no character */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_i;            /* 0x0C */
    uint64_t calls;             /* 0x10 gate reads with a non-zero kind */
    uint64_t granted;           /* 0x18 ... answered 0: player i gets its two holders */
    uint32_t granted_mask;      /* 0x20 bit i */
    uint32_t last_kind;         /* 0x24 the kind read at the latest call */
    uint64_t last_table;        /* 0x28 the eager table at the latest grant */
    uint64_t manager;           /* 0x30 the menu player manager at the latest call */
    uint32_t skips[3];          /* 0x38 refusals by VB_* */
    uint32_t boot_mask;         /* 0x44 bit i: entry i's own holder got player 1's racer at boot */
    uint64_t boot_holder[4];    /* 0x48 that holder, entries 4..7 */
    uint32_t boot_skips[4];     /* 0x68 eager entries 4..7 left on the borrow, by VBB_* */
    uint32_t seat_redirects;    /* 0x78 null seat lookups answered with the entry's own racer slot */
    uint32_t last_chara;        /* 0x7C the character of player 1's request at the latest boot load */
} mk8_v3b_block;
_Static_assert(sizeof(mk8_v3b_block) == 0x80, "mk8_v3b size");

EXPORT mk8_v3b_block mk8_v3b;
EXPORT volatile uint32_t mk8_v3_buffers_off;

extern volatile uint8_t mk8_cne[] __attribute__((visibility("hidden")));
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern uint32_t __real_mk8_cne_prepare(uintptr_t manager, uint32_t index, uintptr_t table) __attribute__((visibility("hidden")));
extern uintptr_t __real_mk8_cne_seat(uint32_t seat) __attribute__((visibility("hidden")));
extern void __real_mk8_cne_entry(uintptr_t table, uint32_t index) __attribute__((visibility("hidden")));

/* 1 + the eager entry being built from its own holder (0: none), and the racer slot its fake seat record holds. */
static uint32_t building;
static uint32_t slot_word;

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

static inline uint32_t cne_u32(uint32_t offset) {
    return *(const volatile uint32_t *)(mk8_cne + offset);
}

static inline uintptr_t cne_ptr(uint32_t offset) {
    return *(const volatile uintptr_t *)(mk8_cne + offset);
}

static mk8_v3b_block *block(void) {
    mk8_v3b_block *b = &mk8_v3b;
    if (b->magic != V3B_MAGIC) {
        b->magic = V3B_MAGIC;
        b->version = 2;
    }
    return b;
}

/* Called by mk8_hook_v3_buffers with player i's non-zero setup kind; returns the kind 0x8950EC goes on with (0 makes player
 * i's two holders). */
EXPORT uint32_t mk8_v3_buffers_kind(uint32_t kind, uint32_t i, uintptr_t manager) {
    mk8_v3b_block *b = block();
    uintptr_t table = cne_ptr(CNE_LAST_TABLE);
    b->calls++;
    b->last_i = i;
    b->last_kind = kind;
    b->manager = manager;
    if (mk8_v3_buffers_off) {
        b->skips[VB_OFF]++;
        return kind;
    }
    if (i - 4u > 3u) {
        b->skips[VB_PLAYER]++;
        return kind;
    }
    if (!table || cne_ptr(CNE_EAGER_TABLE) != table || cne_u32(CNE_LAST_COUNT) != MK8_CNE_COUNT) {
        b->skips[VB_TABLE]++;
        return kind;
    }
    b->granted++;
    b->granted_mask |= 1u << i;
    b->last_table = table;
    return 0;
}

/* 1 if player i has a seat record (A[i] = [players + 0x1CC + 4 i] names one), as 0x8B0160 looks it up. */
static int seated(uint32_t i) {
    uintptr_t players = NATIVE(uintptr_t (*)(void), PLAYERS)(), records;
    uint32_t seat;
    if (!ok(players)) {
        return 0;
    }
    seat = u32_at(players, 0x1cc + 4 * i);
    records = ptr_at(players, 0x58);
    return seat < u32_at(players, 0x50) && ok(records) && ok(ptr_at(records, 8 * seat));
}

/* CNE's step before entry `index` of a table build (0x13D8CC). Returns its answer: 1 stops the build. */
EXPORT uint32_t __wrap_mk8_cne_prepare(uintptr_t manager, uint32_t index, uintptr_t table) {
    uint32_t stop = __real_mk8_cne_prepare(manager, index, table), k = index - 4u, reason;
    uintptr_t holder, request = manager + BOOT_REQUEST;
    mk8_v3b_block *b;
    building = 0;
    if (stop || k > 3u || !table || table != cne_ptr(CNE_EAGER_TABLE) || !ok(manager)) {
        return stop;
    }
    b = block();
    /* H_k: both read, then picked (a select, not a computed offset, for the host suites' interpreter) */
    holder = u32_at(manager, 0x170 + 0x20 * index) & 1u ? ptr_at(manager, 0x168 + 0x20 * index)
                                                        : ptr_at(manager, 0x160 + 0x20 * index);
    if (mk8_v3_buffers_off) {
        reason = VBB_OFF;
    } else if (seated(index)) {
        reason = VBB_SEATED;
    } else if (!ok(holder) || !ok(ptr_at(holder, 0xd38))) {
        reason = VBB_HOLDER;
    } else if (u32_at(request, 0xc) > CHARA_LAST) {
        reason = VBB_REQUEST;
    } else {
        NATIVE(void (*)(uintptr_t, uintptr_t), LOAD_RACER)(holder, request);
        NATIVE(void (*)(uintptr_t, uintptr_t), LOAD_RACER_TAIL)(holder, request);
        b->boot_mask |= 1u << index;
        b->boot_holder[k] = holder;
        b->last_chara = u32_at(request, 0xc);
        building = index + 1;
        return stop;
    }
    b->boot_skips[reason]++;
    return stop;
}

/* CNE's null seat record of 0x8B0160 (0x8B0194): the record 0x875EE0 gets. */
EXPORT uintptr_t __wrap_mk8_cne_seat(uint32_t seat) {
    if (!building) {
        return __real_mk8_cne_seat(seat);
    }
    block()->seat_redirects++;
    slot_word = building - 1;
    return (uintptr_t)&slot_word - RACER_SLOT;    /* 0x875EE0 reads only [record + 0x230] */
}

/* CNE's loop end of a table build (0x13D960). */
EXPORT void __wrap_mk8_cne_entry(uintptr_t table, uint32_t index) {
    __real_mk8_cne_entry(table, index);
    if (building == index + 1) {
        building = 0;
    }
}
