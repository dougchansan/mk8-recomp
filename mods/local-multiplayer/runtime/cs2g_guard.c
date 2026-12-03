// SPDX-License-Identifier: MIT
/* CS2-G: no null L_Name pane is handed to native code for players 5..8. Linked after every other object, so every earlier text
 * entry keeps its module offset.
 *
 * Why (MEASURED, run m5-v24-five-20261026T121427Z): the character-select scene's per-player name setter 0x4B4248(scene, p, sel,
 * arg) ends in 0x4BE204(entry, ..) with entry = [[page + 0x1F0] + 8p] for p < [page + 0x1E8] and entry = 0 otherwise (page =
 * [scene + 0x728], 0x4B4B2C..0x4B4B50; the `sel == -1` case reads the entry with no check at all); 0x4BE204 then reads
 * [entry + 0x108]. Natively p < 4 always holds and the page always has four L_Name children. The page is built once, before the
 * player count is chosen (the CS2 telemetry of that run: pick_last_r 1, count_last_n 4; the menu writes the count to
 * [owner + 0x1FA4] at 0x4D9834 only when it is confirmed), so in a five-player session it is the four-child Multi layout, and
 * P5's first hover, through the S2 descriptor reroute of the scene handler (0x4BBBAC -> 0x4BC104), crashed the guest in
 * 0x4BE204 with entry 0.
 *
 * What it does: the stub of cs2g_hooks.S at the entry of 0x4B4248 sends p < 4 straight to the native (the displaced word, then
 * 0x4B424C). For p >= 4 (unsigned, so any out-of-range index too) mk8_cs2g_lname checks the page, the child count and the
 * entry; when the native would read a null or missing L_Name child it answers 1 and the stub returns without calling it,
 * counted in mk8_cs2g. A page that has child p (the 6pl/8pl layouts) runs the native unchanged. Every caller of 0x4B4248 (the
 * scene handler, the status loop 0x4B985C and the others) is covered, not only the S2 path. Compiled with
 * -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>
#include "cs2g_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define CS2G_MAGIC UINT64_C(0x4d4b384353324744) /* "MK8CS2GD" */
#define NONE 0xffffffffu

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t last_r;              /* 0x00C R = [mk8_global_owner + 0x1FA4] at the latest guarded call (0xFFFFFFFF: no owner) */
    uint64_t calls;               /* 0x010 entries of 0x4B4248 with p >= 4 (p < 4 never reaches the helper) */
    uint64_t native;              /* 0x018 ... that ran the native: the page has an L_Name child p */
    uint64_t skips[4];            /* 0x020 ... skipped, by p - 4 (players 5..8) */
    uint64_t skip_wild;           /* 0x040 ... skipped with p >= 8 */
    uint32_t last_p;              /* 0x048 */
    uint32_t last_reason;         /* 0x04C MK8_CS2G_RAN or MK8_CS2G_SKIP_* */
    uint32_t last_count;          /* 0x050 u32 [page + 0x1E8], the L_Name children (0xFFFFFFFF: no page) */
    uint32_t last_sel;            /* 0x054 *sel, the setter's case (0xFFFFFFFF: sel unusable) */
    uint64_t last_page;           /* 0x058 [scene + 0x728] */
} mk8_cs2g_block;

_Static_assert(sizeof(mk8_cs2g_block) == MK8_CS2G_BLOCK_SIZE, "cs2g block size");
_Static_assert(offsetof(mk8_cs2g_block, skips) == 0x20, "cs2g skips");
_Static_assert(offsetof(mk8_cs2g_block, last_page) == 0x58, "cs2g last field");

EXPORT mk8_cs2g_block mk8_cs2g;

/* The compiled schema: version, block size, then the field offsets in build.py's CS2G_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_cs2g_block, f)
EXPORT const uint32_t mk8_cs2g_layout[MK8_CS2G_LAYOUT_WORDS] = {
    MK8_CS2G_VERSION, (uint32_t)sizeof(mk8_cs2g_block),
    CF(magic), CF(version), CF(last_r), CF(calls), CF(native), CF(skips), CF(skip_wild), CF(last_p), CF(last_reason),
    CF(last_count), CF(last_sel), CF(last_page),
};

extern volatile uintptr_t mk8_global_owner;

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

/* 0x4B4248 for p >= 4 (x0 = the scene, w1 = p, x2 = sel). 1: skip the native (it would hand 0x4BE204 a null L_Name child),
 * 0: run it. */
EXPORT uint32_t mk8_cs2g_lname(void *scene_pointer, uint32_t p, const int32_t *sel) {
    mk8_cs2g_block *b = &mk8_cs2g;
    uintptr_t scene = (uintptr_t)scene_pointer, s = (uintptr_t)sel, owner = mk8_global_owner, page, array;
    uint32_t reason = MK8_CS2G_RAN, count = NONE;
    if (b->magic != CS2G_MAGIC) {
        b->version = MK8_CS2G_VERSION;
        b->magic = CS2G_MAGIC;
    }
    b->calls++;
    b->last_p = p;
    b->last_r = ok(owner) ? u32_at(owner, 0x1fa4) : NONE;
    b->last_sel = s && !(s & 3) && s < (UINT64_C(1) << 40) ? (uint32_t)*(const volatile int32_t *)s : NONE;
    page = ok(scene) ? ptr_at(scene, 0x728) : 0;
    b->last_page = page;
    if (!ok(page)) {
        reason = MK8_CS2G_SKIP_PAGE;
    } else {
        count = u32_at(page, 0x1e8);
        array = ptr_at(page, 0x1f0);
        if (count <= p) {
            reason = MK8_CS2G_SKIP_SHORT;
        } else if (!ok(array) || !ok(ptr_at(array, 8 * p))) {
            reason = MK8_CS2G_SKIP_ENTRY;
        }
    }
    b->last_count = count;
    b->last_reason = reason;
    if (reason == MK8_CS2G_RAN) {
        b->native++;
        return 0;
    }
    if (p - 4u < 4u) {
        b->skips[p - 4u]++;
    } else {
        b->skip_wild++;
    }
    return 1;
}
