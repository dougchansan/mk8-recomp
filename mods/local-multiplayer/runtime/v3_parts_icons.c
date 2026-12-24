/* SPDX-License-Identifier: MIT */
/* V3-parts-icons: players 5..8 get the body and glider icons of their own character at kart select, as players 1..4 have.
 * Linked after every other object so that no earlier text entry moves and the order of data and BSS stays.
 *
 * Why (static, v4.0.0). The icons of sixteen parts (fourteen bodies and two gliders, the standard ones among them) exist once
 * per character or character group. They are not resident: the part icon cache ([UI scene 3] + 0x1B0) loads them when the
 * players leave character select for kart select, in 0x4BAC44: reset 0x40C0F0, then for each decided player the descriptor
 * getter 0x8CF66C, the record and the request 0x410238 for its sixteen icons, then the start 0x40C02C. The next scene waits
 * for the loader. A reel cell asks 0x4104AC for the icon and shows a transparent texture when it was never loaded.
 *  - The getter's index 4 is the system descriptor (no record: player 5 is skipped) and 5..7 are clamped to player 1, so the
 *    characters of players 5..8 were never requested. The tires have no such variants, which is why they showed.
 *  - The request list holds 64 entries, four players' worth. An entry past the end lands on entry 0. With six or more players
 *    player 1's repeated requests already did that, so player 1's own standard body icon was lost.
 *
 * What it does, with five to eight players only: the four calls above are replaced. The getter call gives each player its own
 * descriptor; the requests are collected and, at the start, written without repeats (several characters share an icon), players
 * 1..4 first, then the standard body and glider of players 5..8, then the rest. Up to 62 icons fit the cache's native texture
 * heap (0x6D0000 bytes; one icon takes 0x1C000). When more are wanted, a larger texture heap and header heap are
 * made once in the native heap's own parent and put into the empty cache; the next reset empties them and puts the native ones
 * back. When the parent is short of room the list is cut at 62, in the order above.
 *
 * The larger heaps are kept for reuse and never destroyed here; they go with their parent. A cell stores a plain pointer to the
 * icon's texture object (0x8BDF58), the object lies in the header heap, and nothing clears the pointer when the page is hidden
 * or the cache is reset. The native reset is safe with that because its heap stays mapped. Nothing in the code shows that no
 * hidden cell of players 5..8 is looked at again, above all when four players play next and never bind those cells anew.
 *
 * One to four players, or mk8_v3pi_off = 1 (BSS, read when character select is left): the four native calls, unchanged.
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3PI_MAGIC UINT64_C(0x4d4b385633504931) /* "MK8V3PI1" */
#define EXPHEAP_VPTR UINT64_C(0x12b0078)
#define ICONS 0x230u                            /* icon indices of the cache */
#define ICON_BYTES 0x1c000u                     /* one icon file, rounded to its 0x1000 alignment with the block header */
#define NATIVE_ICONS 62u                        /* ... that fit the native texture heap */
#define MAX_ICONS 96u                           /* eight players want 94 at most */
#define HEAP_SLACK 0x8000u                      /* heap header and rounding, as the native heap has beyond 62 icons */
#define SMALL_BYTES 0x2000u                     /* header heap */
#define PARENT_RESERVE UINT64_C(0x400000)       /* left free in the parent */
#define BODY_ITEMS 0x29u
#define GLIDER_ITEMS 0xfu
#define NO_ICON 0xffffffffu

enum { REFUSE_NONE, REFUSE_PARENT, REFUSE_ROOM, REFUSE_ALLOC };   /* why the larger heap was not made */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t active;            /* 0x0C 1 = the latest leave of character select was handled here */
    uint64_t cache;             /* 0x10 the part icon cache: loaded icon i is [[cache + 0x20] + 8 i] */
    uint32_t begins;            /* 0x18 leaves of character select, any player count */
    uint32_t commits;           /* 0x1C ... handled here */
    uint32_t last_r;            /* 0x20 */
    uint32_t players;           /* 0x24 players with a record at the latest handled leave */
    uint32_t player_mask;       /* 0x28 bit p: player p + 1 asked for its icons */
    uint32_t current;           /* 0x2C */
    uint32_t chara[8];          /* 0x30 by player */
    uint32_t variant[8];        /* 0x50 */
    uint32_t body[8];           /* 0x70 icon index of the player's standard body ... */
    uint32_t glider[8];         /* 0x90 ... and standard glider */
    uint32_t wanted;            /* 0xB0 different icons wanted */
    uint32_t queued;            /* 0xB4 ... requested */
    uint32_t dropped;           /* 0xB8 ... left out for want of room */
    uint32_t refuse;            /* 0xBC why the larger heap was not made (REFUSE_*; 0: made or not needed) */
    uint32_t units;             /* 0xC0 icons the larger heap holds (0: never made) */
    uint32_t swapped;           /* 0xC4 1 = the cache uses the larger heap now */
    uint64_t parent_room;       /* 0xC8 largest free block of the parent before it was made */
    uint64_t big[3];            /* 0xD0 larger header heap, texture heap, request list */
    uint64_t native[3];         /* 0xE8 the native ones, while swapped */
    uint32_t native_cap;        /* 0x100 */
    uint32_t made;              /* 0x104 larger heaps made, one per cache at most */
    uint64_t home;              /* 0x108 the native texture heap of this cache */
    uint64_t parent_low;        /* 0x110 the parent's largest free block while the larger heap exists: least seen ... */
    uint64_t parent_now;        /* 0x118 ... and latest, sampled at every leave of character select */
    uint32_t cache_inits;       /* 0x120 caches built (0x40C3D8) */
    uint32_t absent;            /* 0x124 descriptor calls for a player 5..8 who is not playing */
} mk8_v3pi_block;
_Static_assert(sizeof(mk8_v3pi_block) == 0x128, "mk8_v3pi size");
_Static_assert(offsetof(mk8_v3pi_block, wanted) == 0xB0, "mk8_v3pi wanted");
_Static_assert(offsetof(mk8_v3pi_block, native_cap) == 0x100, "mk8_v3pi native_cap");

EXPORT mk8_v3pi_block mk8_v3pi;   /* BSS: magic and version are set by the first call */
EXPORT volatile uint32_t mk8_v3pi_off;
static uint32_t list[MAX_ICONS];           /* what is wanted; also the request list that goes with the larger heap */
static uint32_t seen[(ICONS + 31u) / 32u];

static const char heap_name[] = "MK8_PartsTex8";

extern volatile uintptr_t mk8_global_owner;
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));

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

static inline void put_ptr(uintptr_t base, uint32_t offset, uintptr_t value) {
    *(volatile uintptr_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3pi_block *block(void) {
    mk8_v3pi_block *b = &mk8_v3pi;
    if (b->magic != V3PI_MAGIC) {
        b->magic = V3PI_MAGIC;
        b->version = 3;
    }
    return b;
}

/* The cache's header heap (+0x08), texture heap (+0x10), request capacity (+0x38) and request list (+0x40). */
static void put_storage(uintptr_t cache, const uint64_t *from, uint32_t capacity) {
    put_ptr(cache, 0x08, from[0]);
    put_ptr(cache, 0x10, from[1]);
    put_u32(cache, 0x38, capacity);
    put_ptr(cache, 0x40, from[2]);
}

/* The largest free block of a heap (its vt+0x80 at alignment 8). */
static uint64_t heap_room(uintptr_t heap) {
    return ((uint64_t (*)(uintptr_t, int32_t))ptr_at(ptr_at(heap, 0), 0x80))(heap, 8);
}

static void heap_destroy(uintptr_t heap) {
    ((void (*)(uintptr_t))ptr_at(ptr_at(heap, 0), 0x20))(heap);
}

/* How much the larger heap leaves in its parent. */
static void sample(mk8_v3pi_block *b) {
    b->parent_now = heap_room(ptr_at((uintptr_t)b->big[1], 0x40));
    if (!b->parent_low || b->parent_now < b->parent_low) {
        b->parent_low = b->parent_now;
    }
}

/* 0x40C3D8 (the cache's constructor call, once per UI common heap): a larger heap of an earlier cache is gone with its parent. */
EXPORT void mk8_v3pi_cache_init(uintptr_t cache, uint32_t icons, uint32_t requests, const void *name, uint32_t bytes, uint32_t unit) {
    mk8_v3pi_block *b = block();
    b->cache_inits++;
    b->cache = 0;
    b->home = 0;
    b->units = 0;
    b->swapped = 0;
    b->active = 0;
    b->refuse = REFUSE_NONE;
    NATIVE(void (*)(uintptr_t, uint32_t, uint32_t, const void *, uint32_t, uint32_t), 0x40bac8)(cache, icons, requests, name, bytes, unit);
}

/* 0x4BB2F0 (the cache's reset; x0 = the cache). */
EXPORT void mk8_v3pi_begin(uintptr_t cache) {
    mk8_v3pi_block *b = block();
    uintptr_t owner = mk8_global_owner;
    uint32_t p, r = ok(owner) ? u32_at(owner, 0x1fa4) : 0;
    NATIVE(void (*)(uintptr_t), 0x40c0f0)(cache);          /* empties whichever heaps are in use */
    if (b->swapped && b->cache == cache && ptr_at(cache, 0x10) == b->big[1]) {
        put_storage(cache, b->native, b->native_cap);
    }
    b->swapped = 0;
    b->begins++;
    if (b->units && b->cache == cache && b->home == ptr_at(cache, 0x10)) {
        sample(b);
    }
    b->last_r = r;
    b->active = !mk8_v3pi_off && r - 5u <= 3u && ptr_at(cache, 8) != 0;
    if (!b->active) {
        return;
    }
    if (b->cache != cache || b->home != ptr_at(cache, 0x10)) {   /* a new cache: the larger heap belonged to the old one */
        b->cache = cache;
        b->home = ptr_at(cache, 0x10);
        b->units = 0;
        b->refuse = REFUSE_NONE;
    }
    b->player_mask = 0;
    b->players = 0;
    for (p = 0; p < 8; ++p) {
        b->chara[p] = NO_ICON;
        b->variant[p] = 0;
        b->body[p] = NO_ICON;
        b->glider[p] = NO_ICON;
    }
}

/* 0x4BB320 (the descriptor getter; w0 = the player index). */
EXPORT uintptr_t mk8_v3pi_desc(uint32_t player) {
    mk8_v3pi_block *b = block();
    b->current = player;
    if (b->active && player - 4u <= 3u) {
        if (player < b->last_r) {
            return (uintptr_t)mk8_extended_get_handle(player);
        }
        b->absent++;
        player = 4;                                        /* the descriptor without a record: the caller skips the player */
    }
    return NATIVE(uintptr_t (*)(uint32_t), 0x8cf66c)(player);
}

/* 0x4BB34C (the request; x0 = the cache, x1 = &character, w2 = its variant). */
EXPORT void mk8_v3pi_request(uintptr_t cache, uint32_t *chara, uint32_t variant) {
    mk8_v3pi_block *b = block();
    uint32_t p = b->current;
    if (!b->active) {
        NATIVE(void (*)(uintptr_t, uint32_t *, uint32_t), 0x410238)(cache, chara, variant);
        return;
    }
    if (p < 8 && !(b->player_mask >> p & 1u)) {
        b->player_mask |= 1u << p;
        b->players++;
        b->chara[p] = *chara;
        b->variant[p] = variant;
    }
}

/* The icon index of a part (kind 0 body, 2 glider) for player p's character; NO_ICON: resident, the same for everyone. */
static uint32_t icon_of(const mk8_v3pi_block *b, uint32_t p, uint32_t kind, uint32_t item) {
    uint32_t chara = b->chara[p];                          /* the native lookup rewrites its argument */
    return NATIVE(uint32_t (*)(uintptr_t, uint32_t, uint32_t, uint32_t *, uint32_t), 0x40f614)(
        b->cache, kind, item, &chara, b->variant[p]);
}

static void want(mk8_v3pi_block *b, uint32_t icon) {
    if (icon >= ICONS || (seen[icon / 32u] >> icon % 32u & 1u)) {
        return;
    }
    seen[icon / 32u] |= 1u << icon % 32u;
    if (b->wanted < MAX_ICONS) {
        list[b->wanted] = icon;
    }
    b->wanted++;
}

static void want_all(mk8_v3pi_block *b, uint32_t p) {
    uint32_t item;
    if (!(b->player_mask >> p & 1u)) {
        return;
    }
    for (item = 0; item < BODY_ITEMS; ++item) {
        want(b, icon_of(b, p, 0, item));
    }
    for (item = 0; item < GLIDER_ITEMS; ++item) {
        want(b, icon_of(b, p, 2, item));
    }
}

static void collect(mk8_v3pi_block *b) {
    uint32_t p, i;
    b->wanted = 0;
    for (i = 0; i < sizeof(seen) / sizeof(seen[0]); ++i) {
        *(volatile uint32_t *)&seen[i] = 0;                /* volatile: the module has no memset */
    }
    for (p = 0; p < 8; ++p) {
        if (b->player_mask >> p & 1u) {
            b->body[p] = icon_of(b, p, 0, 0);
            b->glider[p] = icon_of(b, p, 2, 0);
        }
    }
    for (p = 0; p < 4; ++p) {
        want_all(b, p);
    }
    for (p = 4; p < 8; ++p) {
        want(b, b->body[p]);
    }
    for (p = 4; p < 8; ++p) {
        want(b, b->glider[p]);
    }
    for (p = 4; p < 8; ++p) {
        want_all(b, p);
    }
}

/* Makes the larger texture and header heap in the parent of the native texture heap; returns REFUSE_*. */
static uint32_t grow(mk8_v3pi_block *b) {
    uintptr_t main = main_base(), heap = ptr_at(b->cache, 0x10), parent = ok(heap) ? ptr_at(heap, 0x40) : 0;
    uintptr_t text = ptr_at(main, 0x12fae28);
    uint64_t name[2], spare;
    uint32_t units;
    if (!ok(parent) || !ok(text) || ptr_at(heap, 0) != main + EXPHEAP_VPTR || ptr_at(parent, 0) != main + EXPHEAP_VPTR) {
        return REFUSE_PARENT;
    }
    b->parent_room = heap_room(parent);
    if (b->parent_room < PARENT_RESERVE + SMALL_BYTES + HEAP_SLACK) {
        return REFUSE_ROOM;
    }
    spare = (b->parent_room - PARENT_RESERVE - SMALL_BYTES - HEAP_SLACK) / ICON_BYTES;
    units = spare < MAX_ICONS ? (uint32_t)spare : MAX_ICONS;
    if (units <= NATIVE_ICONS) {
        return REFUSE_ROOM;
    }
    name[0] = text + 0x10;                                 /* the game's string class: vtable, characters */
    name[1] = (uintptr_t)heap_name;
    b->big[0] = NATIVE(uintptr_t (*)(uint32_t, uint32_t, uint64_t *, uint32_t, uintptr_t, uint32_t), 0x61aacc)(
        0x18, units, name, 8, parent, 0);
    b->big[1] = NATIVE(uintptr_t (*)(uint64_t, uint64_t *, uintptr_t, uint32_t, int32_t, uint32_t), 0x6157b4)(
        (uint64_t)units * ICON_BYTES + HEAP_SLACK, name, parent, 8, 1, 0);
    if (!ok(b->big[0]) || !ok(b->big[1])) {
        if (ok(b->big[0])) {
            heap_destroy((uintptr_t)b->big[0]);
        }
        if (ok(b->big[1])) {
            heap_destroy((uintptr_t)b->big[1]);
        }
        return REFUSE_ALLOC;
    }
    b->big[2] = (uintptr_t)list;
    b->units = units;
    b->made++;
    sample(b);
    return REFUSE_NONE;
}

/* 0x4BB360 (the loader's start; x0 = the cache). */
EXPORT void mk8_v3pi_commit(uintptr_t cache) {
    mk8_v3pi_block *b = block();
    uint32_t i, room = NATIVE_ICONS, capacity;
    uintptr_t requests;
    if (b->active && b->cache == cache) {
        collect(b);
        if (b->refuse != REFUSE_ALLOC) {                   /* a failed allocation is not tried again */
            b->refuse = b->wanted > NATIVE_ICONS && !b->units ? grow(b) : REFUSE_NONE;
        }
        if (b->wanted > NATIVE_ICONS && b->units) {
            b->native[0] = ptr_at(cache, 0x08);
            b->native[1] = ptr_at(cache, 0x10);
            b->native[2] = ptr_at(cache, 0x40);
            b->native_cap = u32_at(cache, 0x38);
            put_storage(cache, b->big, b->units);
            b->swapped = 1;
            room = b->units;
        }
        capacity = u32_at(cache, 0x38);
        room = room < capacity ? room : capacity;
        b->queued = b->wanted < room ? b->wanted : room;
        b->dropped = b->wanted - b->queued;
        requests = ptr_at(cache, 0x40);
        for (i = 0; i < b->queued; ++i) {
            put_u32(requests, 4u * i, list[i]);
        }
        put_u32(cache, 0x48, b->queued);
        b->commits++;
    }
    NATIVE(void (*)(uintptr_t), 0x40c02c)(cache);
}
