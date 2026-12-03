/* SPDX-License-Identifier: MIT */
/* V3-pool16: the menu's shared resource pools get 16 slots, as Switch 2 has, so seven and eight players stop overflowing
 * them. Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v78..m5-v82). Each player's racer record (loader 0x8BD358 → +0x808, two buffers per player) loads its
 * parts through providers, each backed by a 12-slot pool inside the loader. Two buffers per player need 14 slots at seven
 * players and 16 at eight. When all 12 are referenced the lookup returns -1 and the provider keeps a resource it no longer
 * holds a reference to; the slot is reused for another character and the stand rebuild faults (crash 1). Switch 2's lookups
 * (0xB03CE0, 0xB08628, ...) have 16 slots.
 *
 * What it does. In each pool, slots 0..11 stay where they are and slots 12..15 live in a block allocated when the loader
 * constructor builds the pool, so every native access to slots 0..11 (by absolute loader offset) is still right. Per pool:
 *   the constructor's reset call after its slot loop  → build slots 12..15 as the loop builds 0..11, then the reset;
 *   the pool create call (heap per slot)               → the native create for 0..11, then a heap for each of 12..15;
 *   the provider's lookup call, the preload call       → the same three passes over 16 slots, counter mod 16;
 *   the provider's slot-entry the native instruction           → a stub answering the entry address, returning past the native math;
 *   the release's reference-count the native instruction       → a stub answering the count's address, returning past the native math;
 *   the instruction after the pool's loop in 0x3DBD80's inline key search → slots 12..15 get the seen byte on a key match;
 *   the 30-frame seen clear 0x894B08 (from 0x3DEFD4)    → the native call, then slots 12..15 of every pool.
 * Pools (index: loader offset, slot size, key words; heap / entries / references / in use / seen / name string; counter):
 *   0: 0x5060, 0xC0, 2; +0x10 / +0x18 / +0x30 / +0x34 / +0x35 / +0x38; pool + 0x990 (character files, provider 0x89EAB0)
 *   1: 0x77F8, 0xC8, 3; +0x18 / +0x20 / +0x38 / +0x3C / +0x3D / +0x40; pool + 0xC58 (the +0x4D0 cache, provider 0x89F960)
 *   2: 0x8458, 0xC8, 3; as pool 1                                    ; pool + 0xC58 (the +0x880 cache, provider 0x8A071C)
 *   3: 0x59F8, 0xB0, 2; +0x10 / +0x18 / +0x20 / +0x24 / +0x25 / +0x28; pool + 0x8C0 (the +0x3F0 cache, provider 0x89F550)
 *   4: 0x62C0, 0xB0, 2; as pool 3                                    ; pool + 0x8C0 (the +0x7A0 cache, provider 0x8A02E4)
 *   5: 0x90B8, 0xC0, 2 or 3 + a byte; +0x18 / +0x20 / +0x30 / +0x34 / +0x35 / +0x38; pool + 0x990 (the +0xB50 cache,
 *      provider 0x8A0C90). Its key is three words and a halfword: below 0x100 only words 0 and 1 are compared, else words
 *      0..2 and the byte at slot + 0x14 against the halfword's low byte. Two entries (sub < 2). Its slots are built by the
 *      routine 0x891C84 (no reset call after), so the hook is that call; its key search exits at 0x3DC098 for every path.
 * Pools 3 and 4 keep one resource word, and their lookups answer the fill function's pointer (0 when no slot) instead of
 * an index: their providers keep that pointer, so there is no entry or reference-count address to hook; their release
 * (0x89F844 / 0x8A0650) searches slots 0..11 for the key and decrements the count, and a hook at its common exit
 * does the same for slots 12..15.
 * The descriptor is built from immediates (opaque), not a table, so the object has no .rodata.
 *
 * Integer code only. Switch (BSS): mk8_v3z_off (1 = no extension is built; every hook then behaves as 12 slots). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3Z_MAGIC UINT64_C(0x4d4b3856335a3136) /* "MK8V3Z16" */
#define NATIVE 12u
#define SLOTS 16u
#define EXTRA (SLOTS - NATIVE)
#define POOLS 6u

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t ctors;          /* 0x0C */
    uint64_t pool[POOLS];    /* 0x10 pools with an extension */
    uint64_t ext[POOLS];     /* 0x40 their slots 12..15 */
    uint32_t lookups[POOLS]; /* 0x70 */
    uint16_t ext_used[POOLS];/* 0x88 lookups answered with slot 12..15 */
    uint16_t full[POOLS];    /* 0x94 lookups that found no slot (-1) */
    uint8_t heaps[POOLS];    /* 0xA0 extension heaps created */
    uint8_t max_slot[POOLS]; /* 0xA6 the highest slot a lookup answered */
    uint16_t heap_fails;     /* 0xAC */
    uint16_t alloc_fails;    /* 0xAE */
    uint32_t entries;        /* 0xB0 provider entries for slot 12..15 */
    uint32_t refs;           /* 0xB4 release reference counts for slot 12..15 */
    uint32_t marks;          /* 0xB8 slots 12..15 marked by the key search */
    uint32_t ticks;          /* 0xBC */
    uint32_t preloads;       /* 0xC0 */
    uint32_t pad;            /* 0xC4 */
} mk8_v3z_block;
_Static_assert(sizeof(mk8_v3z_block) == 0xC8, "mk8_v3z size");

EXPORT mk8_v3z_block mk8_v3z;
EXPORT volatile uint32_t mk8_v3z_off;

typedef struct {
    uint32_t off, slot, keyw;                 /* loader offset, slot size, key words */
    uint32_t heap, res, ref, inuse, seen, str; /* slot fields */
    uint32_t ctr;                              /* round-robin counter, pool relative */
    uint32_t got_vt0, got_vt1;                 /* the slot's base and final vtables (GOT slots) */
    uint32_t fill, prefill, reset, create;     /* native functions: the lookup's fill, the preload's fill */
    uint32_t zero_lo, zero_hi;                 /* the create's per-slot zeroed range */
    uint32_t sub, entry;                       /* the provider's sub field; the native entry load's offset */
    uint32_t nres;                             /* resource words */
    uint32_t ptrmode;                          /* 1: the lookup answers the fill's pointer, not an index */
    uint32_t keyinit;                          /* key words a fresh slot sets to -1 */
    uint32_t subn;                             /* the provider's entries per slot (its sub clamp) */
    uint32_t varkey;                           /* 1: pool 5's variable key (three words and a halfword) */
} desc_t;

static inline uint32_t opaque(uint32_t value) {
    __asm__("" : "+r"(value));
    return value;
}

static void get_desc(uint32_t i, desc_t *d) {
    if (i == 0) {
        d->off = opaque(0x5060);
        d->slot = opaque(0xc0);
        d->keyw = opaque(2);
        d->heap = opaque(0x10);
        d->res = opaque(0x18);
        d->ref = opaque(0x30);
        d->inuse = opaque(0x34);
        d->seen = opaque(0x35);
        d->str = opaque(0x38);
        d->ctr = opaque(0x990);
        d->got_vt0 = opaque(0x1311668);
        d->got_vt1 = opaque(0x1311670);
        d->fill = opaque(0x3dcf64);
        d->prefill = opaque(0x3dcf64);
        d->reset = opaque(0x893920);
        d->create = opaque(0x3da9c8);
        d->zero_lo = opaque(0x90);
        d->zero_hi = opaque(0x98);
        d->sub = opaque(0xa8);
        d->entry = opaque(0x5078);
        d->nres = opaque(3);
        d->ptrmode = 0;
        d->keyinit = opaque(1);
        d->subn = opaque(3);
        d->varkey = 0;
        return;
    }
    d->varkey = 0;
    if (i == 5) {
        d->off = opaque(0x90b8);
        d->slot = opaque(0xc0);
        d->keyw = opaque(3);
        d->heap = opaque(0x18);
        d->res = opaque(0x20);
        d->ref = opaque(0x30);
        d->inuse = opaque(0x34);
        d->seen = opaque(0x35);
        d->str = opaque(0x38);
        d->ctr = opaque(0x990);
        d->got_vt0 = opaque(0x13116e0);
        d->got_vt1 = opaque(0x13116e8);
        d->fill = opaque(0x3dd658);
        d->prefill = opaque(0x3dd658);
        d->reset = opaque(0x891c84);
        d->create = opaque(0x3dba40);
        d->zero_lo = opaque(0x90);
        d->zero_hi = opaque(0x98);
        d->sub = opaque(0xb0);
        d->entry = opaque(0x90d8);
        d->nres = opaque(2);
        d->ptrmode = 0;
        d->keyinit = opaque(3);
        d->subn = opaque(2);
        d->varkey = opaque(1);
        return;
    }
    if (i >= 3) {
        d->slot = opaque(0xb0);
        d->keyw = opaque(2);
        d->heap = opaque(0x10);
        d->res = opaque(0x18);
        d->ref = opaque(0x20);
        d->inuse = opaque(0x24);
        d->seen = opaque(0x25);
        d->str = opaque(0x28);
        d->ctr = opaque(0x8c0);
        d->zero_lo = opaque(0x80);
        d->zero_hi = opaque(0x88);
        d->sub = 0;
        d->entry = 0;
        d->nres = opaque(1);
        d->ptrmode = opaque(1);
        d->keyinit = opaque(1);
        d->subn = 0;
        if (i == 3) {
            d->off = opaque(0x59f8);
            d->got_vt0 = opaque(0x1311680);
            d->got_vt1 = opaque(0x1311688);
            d->fill = opaque(0x8a3850);
            d->prefill = opaque(0x3dd0e0);
            d->reset = opaque(0x893a84);
            d->create = opaque(0x3dad10);
        } else {
            d->off = opaque(0x62c0);
            d->got_vt0 = opaque(0x1311698);
            d->got_vt1 = opaque(0x13116a0);
            d->fill = opaque(0x8a3a50);
            d->prefill = opaque(0x3dd39c);
            d->reset = opaque(0x893b94);
            d->create = opaque(0x3db050);
        }
        return;
    }
    d->nres = opaque(3);
    d->ptrmode = 0;
    d->keyinit = opaque(2);
    d->subn = opaque(3);
    d->slot = opaque(0xc8);
    d->keyw = opaque(3);
    d->heap = opaque(0x18);
    d->res = opaque(0x20);
    d->ref = opaque(0x38);
    d->inuse = opaque(0x3c);
    d->seen = opaque(0x3d);
    d->str = opaque(0x40);
    d->ctr = opaque(0xc58);
    d->zero_lo = opaque(0x98);
    d->zero_hi = opaque(0xc0);
    d->sub = opaque(0xb0);
    if (i == 1) {
        d->off = opaque(0x77f8);
        d->got_vt0 = opaque(0x13116c0);
        d->got_vt1 = opaque(0x13116c8);
        d->fill = opaque(0x3dd208);
        d->prefill = opaque(0x3dd208);
        d->reset = opaque(0x893ca4);
        d->create = opaque(0x3db390);
        d->entry = opaque(0x7818);
    } else {
        d->off = opaque(0x8458);
        d->got_vt0 = opaque(0x13116d0);
        d->got_vt1 = opaque(0x13116d8);
        d->fill = opaque(0x3dd4c4);
        d->prefill = opaque(0x3dd4c4);
        d->reset = opaque(0x893e08);
        d->create = opaque(0x3db6e8);
        d->entry = opaque(0x8478);
    }
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put64(uintptr_t base, uint32_t offset, uint64_t value) {
    *(volatile uint64_t *)(base + offset) = value;
}

static inline void put32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void put8(uintptr_t base, uint32_t offset, uint8_t value) {
    *(volatile uint8_t *)(base + offset) = value;
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static mk8_v3z_block *block(void) {
    mk8_v3z_block *b = &mk8_v3z;
    if (b->magic != V3Z_MAGIC) {
        b->magic = V3Z_MAGIC;
        b->version = 2;
    }
    return b;
}

/* slots 12..15 of pool i, or 0 (the pool keeps 12) */
static uintptr_t ext_of(uint32_t i, uintptr_t pool) {
    mk8_v3z_block *b = block();
    return (i < POOLS && pool && b->pool[i] == pool) ? b->ext[i] : 0;
}

static uintptr_t slot_at(const desc_t *d, uintptr_t pool, uintptr_t ext, uint32_t k) {
    return k < NATIVE ? pool + d->slot * k : ext + d->slot * (k - NATIVE);
}

static int has_key(const desc_t *d, uintptr_t s, const uint32_t *key) {
    uint32_t w, n = d->keyw;
    if (!ptr_at(s, d->heap) || !u8_at(s, d->inuse)) {
        return 0;
    }
    if (d->varkey) {
        if ((key[3] & 0xffffu) < 0x100) {
            n = 2;
        } else if (u8_at(s, 0x14) != (key[3] & 0xffu)) {
            return 0;
        }
    }
    for (w = 0; w < n; ++w) {
        if (u32_at(s, 0x08 + 4 * w) != key[w]) {
            return 0;
        }
    }
    return 1;
}

/* the pool's fill function (0x3DCF64 / 0x3DD208 / 0x3DD4C4: bit 0 is success; 0x8A3850 / 0x8A3A50: the resource pointer)
 * (slot, key copy, x2, preload) */
static uintptr_t fill_with(uintptr_t main, const desc_t *d, uint32_t fn, uintptr_t s, const uint32_t *key, uintptr_t x2,
                           uint32_t preload) {
    uint32_t k[4];
    k[0] = key[0];
    k[1] = key[1];
    k[2] = d->keyw > 2 ? key[2] : 0;
    k[3] = d->varkey ? (key[3] & 0xffffu) : 0;
    return ((uintptr_t (*)(uintptr_t, uint32_t *, uintptr_t, uint32_t))(main + fn))(s, k, x2, preload);
}

static uintptr_t fill(uintptr_t main, const desc_t *d, uintptr_t s, const uint32_t *key, uintptr_t x2, uint32_t preload) {
    return fill_with(main, d, d->fill, s, key, x2, preload);
}

/* the preload's fill (pools 3 and 4 preload through 0x3DD0E0 / 0x3DD39C, the others through their lookup's fill) */
static uintptr_t prefill(uintptr_t main, const desc_t *d, uintptr_t s, const uint32_t *key, uintptr_t x2) {
    return fill_with(main, d, d->prefill, s, key, x2, 1);
}

/* ---- constructor and create -------------------------------------------------------------------------------------- */

static void ctor(uint32_t i, uintptr_t pool) {
    mk8_v3z_block *b = block();
    uintptr_t main = main_base();
    uintptr_t ext = 0;
    desc_t d;
    uint32_t k, z;
    get_desc(i, &d);
    b->ctors++;
    if (!mk8_v3z_off) {
        ext = ((uintptr_t (*)(uint64_t))(main + UINT64_C(0x60afec)))(d.slot * EXTRA);
        if (!ok(ext)) {
            b->alloc_fails++;
            ext = 0;
        }
    }
    if (ext) {
        uintptr_t vt0 = ptr_at(main, d.got_vt0) + 0x10;
        uintptr_t vt1 = ptr_at(main, d.got_vt1) + 0x10;
        uintptr_t str0 = ptr_at(main, 0x12fada0) + 0x10;
        uintptr_t str1 = ptr_at(main, 0x12fadb0) + 0x10;
        uint8_t nul = u8_at(ptr_at(main, 0x12fada8), 0);
        for (k = 0; k < d.slot * EXTRA; k += 8) {
            put64(ext, k, 0);
        }
        for (k = 0; k < EXTRA; ++k) {
            uintptr_t s = ext + d.slot * k;
            put64(s, 0x00, vt0);
            for (z = 0; z < d.keyinit; ++z) {
                put32(s, 0x08 + 4 * z, 0xffffffffu);          /* the fresh key words */
            }
            put64(s, d.heap, 0);
            put32(s, d.ref, 0);
            put8(s, d.inuse, 0);
            put8(s, d.seen, 0);
            put64(s, d.str + 0x08, s + d.str + 0x14);         /* the name's buffer */
            put64(s, d.str, str0);
            put32(s, d.str + 0x10, 0x40);
            ((void (*)(uintptr_t))(main + UINT64_C(0x61cc48)))(s + d.str);
            put8(ptr_at(s, d.str + 0x08), 0, nul);
            put64(s, d.str, str1);
            for (z = 0; z < d.nres; ++z) {
                put64(s, d.res + 8 * z, 0);
            }
            put64(s, 0x00, vt1);
        }
        b->pool[i] = pool;
        b->ext[i] = ext;
    }
    ((void (*)(uintptr_t))(main + d.reset))(pool);
}

static void create(uint32_t i, uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    mk8_v3z_block *b = block();
    uintptr_t main = main_base();
    uintptr_t ext = ext_of(i, pool);
    desc_t d;
    uint32_t k, z;
    get_desc(i, &d);
    ((void (*)(uintptr_t, int32_t, uintptr_t, uintptr_t, uintptr_t))(main + d.create))(pool, size, parent, x3, name);
    for (k = 0; ext && k < EXTRA; ++k) {
        uintptr_t s = ext + d.slot * k;
        uintptr_t heap;
        for (z = d.zero_lo; z < d.zero_hi; z += 8) {
            put64(s, z, 0);
        }
        heap = ((uintptr_t (*)(int64_t, uintptr_t, uintptr_t, uint32_t, uint32_t, uint32_t))(main + UINT64_C(0x6157b4)))(
            (int64_t)size, s + d.str, parent, 8, 1, 0);
        put64(s, d.heap, heap);
        if (heap) {
            b->heaps[i]++;
            ((void (*)(uintptr_t))(main + UINT64_C(0x8bd554)))(heap);
            put8(s, d.inuse, 0);
            for (z = 0; z < d.nres; ++z) {
                put64(s, d.res + 8 * z, 0);
            }
        } else {
            b->heap_fails++;
        }
        put32(s, d.ref, 0);
        put8(s, d.seen, 0);
    }
}

/* ---- lookups ----------------------------------------------------------------------------------------------------- */

/* the caller's key: its words, and for the variable key the halfword at key + 0xC as word 3 */
static void read_key(const desc_t *d, const uint32_t *native_key, uint32_t *key) {
    key[0] = native_key[0];
    key[1] = native_key[1];
    key[2] = d->keyw > 2 ? native_key[2] : 0;
    key[3] = d->varkey ? *(const volatile uint16_t *)((uintptr_t)native_key + 0xc) : 0;
}

/* the provider's lookup: key match → that slot; else the first slot with a heap not in use; else round robin over slots
 * with no reference (counter mod 16). Index pools answer the slot index or -1 (the fill's bit 0 is success; preload 0);
 * pointer pools answer the fill's pointer or 0 (preload 1 on every path, as 0x89F5D4 / 0x8A03E0 do). */
static uintptr_t lookup(uint32_t i, uintptr_t pool, const uint32_t *native_key, uintptr_t x2) {
    uint32_t key[4];
    mk8_v3z_block *b = block();
    uintptr_t main = main_base();
    uintptr_t ext = ext_of(i, pool);
    uint32_t n = ext ? SLOTS : NATIVE, k, ctr;
    uintptr_t s = 0, r = 0;
    int32_t found = -1;
    desc_t d;
    get_desc(i, &d);
    read_key(&d, native_key, key);
    b->lookups[i]++;
    for (k = 0; k < n; ++k) {
        s = slot_at(&d, pool, ext, k);
        if (has_key(&d, s, key)) {
            r = fill(main, &d, s, key, x2, d.ptrmode);
            found = (int32_t)k;
            goto out;
        }
    }
    for (k = 0; k < n; ++k) {
        s = slot_at(&d, pool, ext, k);
        if (ptr_at(s, d.heap) && !u8_at(s, d.inuse)) {
            r = fill(main, &d, s, key, x2, d.ptrmode);
            found = (d.ptrmode || (r & 1)) ? (int32_t)k : -1;
            goto out;
        }
    }
    ctr = u32_at(pool, d.ctr);
    for (k = 0; k < n; ++k) {
        uint32_t idx = (ctr + k) % n;
        s = slot_at(&d, pool, ext, idx);
        if (ptr_at(s, d.heap) && (int32_t)u32_at(s, d.ref) <= 0) {
            put32(pool, d.ctr, (ctr + 1) % n);
            r = fill(main, &d, s, key, x2, d.ptrmode);
            found = (d.ptrmode || (r & 1)) ? (int32_t)idx : -1;
            goto out;
        }
    }
out:
    if (found < 0) {
        b->full[i]++;
    } else {
        if ((uint32_t)found >= NATIVE) {
            b->ext_used[i]++;
        }
        if ((uint32_t)found > b->max_slot[i]) {
            b->max_slot[i] = (uint8_t)found;
        }
    }
    if (d.ptrmode) {
        return found < 0 ? 0 : r;
    }
    return (uintptr_t)(intptr_t)found;
}

/* the preload: nothing when a slot has the key; else the first free slot, else the first slot with no reference and not
 * seen, filled with preload 1 */
static uintptr_t preload(uint32_t i, uintptr_t pool, const uint32_t *native_key, uintptr_t x2) {
    uint32_t key[4];
    uintptr_t main = main_base();
    uintptr_t ext = ext_of(i, pool);
    uint32_t n = ext ? SLOTS : NATIVE, k;
    desc_t d;
    get_desc(i, &d);
    read_key(&d, native_key, key);
    block()->preloads++;
    for (k = 0; k < n; ++k) {
        if (has_key(&d, slot_at(&d, pool, ext, k), key)) {
            return 0;
        }
    }
    for (k = 0; k < n; ++k) {
        uintptr_t s = slot_at(&d, pool, ext, k);
        if (ptr_at(s, d.heap) && !u8_at(s, d.inuse)) {
            return prefill(main, &d, s, key, x2);
        }
    }
    for (k = 0; k < n; ++k) {
        uintptr_t s = slot_at(&d, pool, ext, k);
        if (ptr_at(s, d.heap) && (int32_t)u32_at(s, d.ref) <= 0 && !u8_at(s, d.seen)) {
            return prefill(main, &d, s, key, x2);
        }
    }
    return 0;
}

/* ---- provider and release addresses ------------------------------------------------------------------------------ */

/* the slot the provider's index names, as the native clamp does (index outside the pool → slot 0) */
static uintptr_t indexed_slot(const desc_t *d, uint32_t i, uintptr_t loader, int64_t idx) {
    uintptr_t pool = loader + d->off;
    uintptr_t ext = ext_of(i, pool);
    uint64_t u = (uint64_t)idx;
    if (u >= (ext ? SLOTS : NATIVE)) {
        u = 0;
    }
    return slot_at(d, pool, ext, (uint32_t)u);
}

/* the value of x8 such that the native entry load (`ldr x8, [x8, #entry]` / `ldr x8, [x8, x9 = entry]`) reads
 * slot + entries + 8 sub */
EXPORT uintptr_t mk8_v3z_entry(uintptr_t loader, int64_t idx, uintptr_t provider, uint32_t i) {
    desc_t d;
    int64_t sub;
    get_desc(i, &d);
    sub = (int64_t)(int32_t)u32_at(provider, d.sub);
    if ((uint64_t)sub >= d.subn) {
        sub = 0;
    }
    if ((uint64_t)idx >= NATIVE && (uint64_t)idx < SLOTS) {
        block()->entries++;
    }
    return indexed_slot(&d, i, loader, idx) + d.res + 8 * (uint64_t)sub - d.entry;
}

/* the address of the slot's reference count */
EXPORT uintptr_t mk8_v3z_refcount(uintptr_t loader, int64_t idx, uint32_t i) {
    desc_t d;
    get_desc(i, &d);
    if ((uint64_t)idx >= NATIVE && (uint64_t)idx < SLOTS) {
        block()->refs++;
    }
    return indexed_slot(&d, i, loader, idx) + d.ref;
}

/* ---- upkeep and key search --------------------------------------------------------------------------------------- */

/* 0x3DEFD4: 0x894B08(loader), every 30 frames: each slot with a heap gets its seen byte cleared; slots 12..15 too */
EXPORT void mk8_v3z_tick(uintptr_t loader) {
    mk8_v3z_block *b = block();
    uintptr_t main = main_base();
    uint32_t i, k;
    ((void (*)(uintptr_t))(main + UINT64_C(0x894b08)))(loader);
    b->ticks++;
    for (i = 0; i < POOLS; ++i) {
        desc_t d;
        uintptr_t ext;
        get_desc(i, &d);
        ext = ext_of(i, loader + d.off);
        for (k = 0; ext && k < EXTRA; ++k) {
            uintptr_t s = ext + d.slot * k;
            if (ptr_at(s, d.heap)) {
                put8(s, d.seen, 0);
            }
        }
    }
}

/* after pool i's loop in 0x3DBD80's inline key search: slots 12..15 with the key get the seen byte, as its hit path does */
EXPORT void mk8_v3z_mark(uintptr_t loader, uint32_t k0, uint32_t k1, uint32_t k2, uint32_t i, uint32_t half) {
    desc_t d;
    uintptr_t ext;
    uint32_t key[4], k;
    get_desc(i, &d);
    ext = ext_of(i, loader + d.off);
    key[0] = k0;
    key[1] = k1;
    key[2] = k2;
    key[3] = i == 5 ? half : 0;
    for (k = 0; ext && k < EXTRA; ++k) {
        uintptr_t s = ext + d.slot * k;
        if (has_key(&d, s, key)) {
            put8(s, d.seen, 1);
            block()->marks++;
        }
    }
}

/* pools 3 and 4: at the release's exit (the native instruction, x19 = the provider), slots 12..15 holding the provider's
 * key ([provider + 8], [provider + 0xC]) get their count decremented, as the native match path does for 0..11 */
EXPORT void mk8_v3z_release(uintptr_t provider, uint32_t i) {
    uintptr_t main = main_base();
    uintptr_t loader = ((uintptr_t (*)(void))(main + UINT64_C(0x8bd358)))();
    desc_t d;
    uintptr_t ext;
    uint32_t key[4], k;
    get_desc(i, &d);
    ext = ok(loader) ? ext_of(i, loader + d.off) : 0;
    key[0] = u32_at(provider, 0x08);
    key[1] = u32_at(provider, 0x0c);
    key[2] = 0;
    key[3] = 0;
    for (k = 0; ext && k < EXTRA; ++k) {
        uintptr_t s = ext + d.slot * k;
        if (has_key(&d, s, key)) {
            int32_t c = (int32_t)u32_at(s, d.ref) - 1;
            if (c >= 0) {
                put32(s, d.ref, (uint32_t)c);
            }
            block()->refs++;
            break;
        }
    }
}

/* ---- per-pool entry points (the BL records) ---------------------------------------------------------------------- */

EXPORT void mk8_v3z_ctor(uintptr_t pool) { ctor(0, pool); }
EXPORT void mk8_v3z_ctor_p4(uintptr_t pool) { ctor(1, pool); }
EXPORT void mk8_v3z_ctor_p5(uintptr_t pool) { ctor(2, pool); }
EXPORT void mk8_v3z_ctor_p2(uintptr_t pool) { ctor(3, pool); }
EXPORT void mk8_v3z_ctor_p3(uintptr_t pool) { ctor(4, pool); }
EXPORT void mk8_v3z_ctor_p6(uintptr_t pool) { ctor(5, pool); }

EXPORT void mk8_v3z_create(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(0, pool, size, parent, x3, name);
}
EXPORT void mk8_v3z_create_p4(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(1, pool, size, parent, x3, name);
}
EXPORT void mk8_v3z_create_p5(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(2, pool, size, parent, x3, name);
}
EXPORT void mk8_v3z_create_p2(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(3, pool, size, parent, x3, name);
}
EXPORT void mk8_v3z_create_p3(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(4, pool, size, parent, x3, name);
}
EXPORT void mk8_v3z_create_p6(uintptr_t pool, int32_t size, uintptr_t parent, uintptr_t x3, uintptr_t name) {
    create(5, pool, size, parent, x3, name);
}

EXPORT uintptr_t mk8_v3z_lookup(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(0, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_lookup_p4(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(1, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_lookup_p5(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(2, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_lookup_p2(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(3, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_lookup_p3(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(4, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_lookup_p6(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return lookup(5, pool, key, x2); }

EXPORT uintptr_t mk8_v3z_preload(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(0, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_preload_p4(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(1, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_preload_p5(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(2, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_preload_p2(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(3, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_preload_p3(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(4, pool, key, x2); }
EXPORT uintptr_t mk8_v3z_preload_p6(uintptr_t pool, const uint32_t *key, uintptr_t x2) { return preload(5, pool, key, x2); }
