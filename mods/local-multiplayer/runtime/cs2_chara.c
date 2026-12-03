// SPDX-License-Identifier: MIT
/* CS2: the 5..8 player character select laid out as the Switch 2 build does it (phase 1: layout, panels, cursor colours).
 * Linked after every other object, so every earlier text entry keeps its module offset.
 *
 * Why. The character-select parts page picks its layout by scene id (0x4BE6E8: Single, WiFi, Multi from the table 0x12797F0)
 * and the loader 0x4BE764 builds a fixed four per-player children for Multi. The Switch 2 build picks
 * mn_Page_Lyt_CharaParts_6pl for five or six players and _8pl for seven or eight (0x568CF0), builds N = 6 / 8 children
 * with the child mask (1 << N) - 1, alternates the L_Name facing 1.0/0 over all N children and runs the L_CameraPlay loop
 * only for the 1/2/4-player layouts (the 6pl/8pl layouts have no L_CameraPlay panes). The v4.0.0 RomFS already holds both
 * layouts; the pane mn_CharaKartSlct_Multi is the part pane of all three Multi layouts and stays unchanged. Earlier packages
 * did this with static records (the string `Multi` -> `8pl`, `mov w20, #8`, `orr #0xff`) for every Multi session, two to
 * four players included, and ran the L_CameraPlay loop on the 8pl layout. These helpers derive everything from the
 * requested player count R = [mk8_global_owner + 0x1FA4] and return exactly the native values for R <= 4, a missing owner
 * or R > 8.
 *
 * The helpers are called by the stubs of cs2_hooks.S, which keep every other register and NZCV. Compiled with
 * -mgeneral-regs-only; the one float argument (0x8BD8D8's s0) is set by the assembly mk8_cs2_name_call. */
#include <stddef.h>
#include <stdint.h>
#include "cs2_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define CS2_MAGIC UINT64_C(0x4d4b384353325357) /* "MK8CS2SW" */
#define NONE 0xffffffffu
#define SCENE_MULTI 0x16u
#define SET_FRAME UINT64_C(0x8bd8d8)          /* 0x8BD8D8(pane, 0, s0): the native toggle block's call */

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t reserved0;
    /* the layout-name picker 0x4BE6E8 */
    uint64_t pick_calls;          /* 0x010 */
    uint64_t pick_layout[3];      /* 0x018 answers by MK8_CS2_PICK_*: native, 6pl, 8pl */
    uint32_t pick_last_id;        /* 0x030 u32 [scene + 0xE8] (0xFFFFFFFF: scene unusable) */
    uint32_t pick_last_r;         /* 0x034 R at the latest call (0xFFFFFFFF: no owner) */
    uint32_t pick_last_layout;    /* 0x038 MK8_CS2_PICK_* of the latest call */
    uint32_t reserved1;
    /* the child count 0x4BE8EC */
    uint64_t count_calls;         /* 0x040 */
    uint64_t count_widened;       /* 0x048 calls that returned 6 or 8 */
    uint32_t count_last_r;        /* 0x050 */
    uint32_t count_last_n;        /* 0x054 */
    /* the child mask 0x4BED74 */
    uint64_t mask_calls;          /* 0x058 */
    uint64_t mask_widened;        /* 0x060 calls with N > 4 */
    uint32_t mask_last_n;         /* 0x068 */
    uint32_t mask_last_out;       /* 0x06C the mask the latest call returned */
    /* the L_Name facing toggle 0x4BEBC0 */
    uint64_t name_calls;          /* 0x070 */
    uint64_t name_toggles;        /* 0x078 calls with N > 4 that ran the Switch 2 toggle */
    uint64_t name_sets;           /* 0x080 0x8BD8D8 calls made by the toggle */
    uint64_t name_misses;         /* 0x088 children skipped: index >= [scene + 0x1E8], array, child or pane unusable */
    uint32_t name_last_n;         /* 0x090 */
    uint32_t name_last_count;     /* 0x094 u32 [scene + 0x1E8], the L_Name children made */
    /* the L_CameraPlay loop guard 0x4BECE4 */
    uint64_t camera_calls;        /* 0x098 */
    uint64_t camera_skips;        /* 0x0A0 calls with N > 4: the loop skipped */
    uint32_t camera_last_id;      /* 0x0A8 */
    uint32_t camera_last_n;       /* 0x0AC */
    /* the BtnCursor colour frames of slots 0..7 (MK8_CS2_CURSOR_FRAME; the C7-S1 sidecar uses the same definition) */
    uint32_t cursor_frame[8];     /* 0x0B0 */
    uint64_t last_scene;          /* 0x0D0 x0/x19 of the latest picker or count call */
    uint32_t last_r;              /* 0x0D8 R at the latest helper call */
    uint32_t layout_mismatch;     /* 0x0DC count calls whose N disagreed with the latest picker answer */
} mk8_cs2_block;

_Static_assert(sizeof(mk8_cs2_block) == MK8_CS2_BLOCK_SIZE, "cs2 block size");
_Static_assert(sizeof(((mk8_cs2_block *)0)->pick_layout) == 8 * MK8_CS2_PICK_COUNT, "cs2 pick_layout");
_Static_assert(offsetof(mk8_cs2_block, layout_mismatch) == 0xDC, "cs2 last field");

EXPORT mk8_cs2_block mk8_cs2;

/* The compiled schema: version, block size, then the field offsets in build.py's CS2_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_cs2_block, f)
EXPORT const uint32_t mk8_cs2_layout[MK8_CS2_LAYOUT_WORDS] = {
    MK8_CS2_VERSION, (uint32_t)sizeof(mk8_cs2_block),
    CF(magic), CF(version), CF(pick_calls), CF(pick_layout), CF(pick_last_id), CF(pick_last_r), CF(pick_last_layout),
    CF(count_calls), CF(count_widened), CF(count_last_r), CF(count_last_n), CF(mask_calls), CF(mask_widened),
    CF(mask_last_n), CF(mask_last_out), CF(name_calls), CF(name_toggles), CF(name_sets), CF(name_misses), CF(name_last_n),
    CF(name_last_count), CF(camera_calls), CF(camera_skips), CF(camera_last_id), CF(camera_last_n), CF(cursor_frame),
    CF(last_scene), CF(last_r), CF(layout_mismatch),
};

/* The Switch 2 layout names (main+0xEEB539 is mn_Page_Lyt_CharaParts_Multi; the RomFS holds the 6pl and 8pl layouts). */
static const char layout_6pl[] = "mn_Page_Lyt_CharaParts_6pl";
static const char layout_8pl[] = "mn_Page_Lyt_CharaParts_8pl";

extern volatile uintptr_t mk8_global_owner;
extern void mk8_cs2_name_call(uintptr_t pane, uint32_t on, uintptr_t function) __attribute__((visibility("hidden")));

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

static mk8_cs2_block *block(void) {
    mk8_cs2_block *b = &mk8_cs2;
    uint32_t s;
    if (b->magic != CS2_MAGIC) {
        b->version = MK8_CS2_VERSION;
        for (s = 0; s < 8; ++s) {
            b->cursor_frame[s] = MK8_CS2_CURSOR_FRAME(s);
        }
        b->magic = CS2_MAGIC;
    }
    return b;
}

/* R = [captured global owner + 0x1FA4]; 0xFFFFFFFF with no owner. */
static uint32_t owner_r(mk8_cs2_block *b) {
    uintptr_t owner = mk8_global_owner;
    uint32_t r = ok(owner) ? u32_at(owner, 0x1fa4) : NONE;
    b->last_r = r;
    return r;
}

/* The per-player child count of the Multi layout for R: 6 for 5..6, 8 for 7..8, else the native 4. */
static uint32_t children(uint32_t r) {
    if (r - 5u <= 1u) return 6;
    if (r - 7u <= 1u) return 8;
    return 4;
}

/* 0x4BE6E8: the layout name for the Multi scene with R 5..8, else 0 (the stub then runs the native picker). */
EXPORT const char *mk8_cs2_pick(void *scene_pointer) {
    mk8_cs2_block *b = block();
    uintptr_t scene = (uintptr_t)scene_pointer;
    uint32_t id = ok(scene) ? u32_at(scene, 0xe8) : NONE, r = owner_r(b), layout = MK8_CS2_PICK_NATIVE, n;
    b->pick_calls++;
    b->last_scene = scene;
    b->pick_last_id = id;
    b->pick_last_r = r;
    if (id == SCENE_MULTI) {
        n = children(r);
        layout = n == 6 ? MK8_CS2_PICK_6PL : n == 8 ? MK8_CS2_PICK_8PL : MK8_CS2_PICK_NATIVE;
    }
    b->pick_layout[layout]++;
    b->pick_last_layout = layout;
    return layout == MK8_CS2_PICK_6PL ? layout_6pl : layout == MK8_CS2_PICK_8PL ? layout_8pl : 0;
}

/* 0x4BE8EC (the Multi branch of the loader): N. */
EXPORT uint32_t mk8_cs2_count(void *scene_pointer) {
    mk8_cs2_block *b = block();
    uint32_t r = owner_r(b), n = children(r), expected;
    b->count_calls++;
    b->last_scene = (uintptr_t)scene_pointer;
    b->count_last_r = r;
    b->count_last_n = n;
    if (n != 4) {
        b->count_widened++;
    }
    expected = n == 6 ? MK8_CS2_PICK_6PL : n == 8 ? MK8_CS2_PICK_8PL : MK8_CS2_PICK_NATIVE;
    if (b->pick_calls && b->pick_last_id == SCENE_MULTI && b->pick_last_layout != expected) {
        b->layout_mismatch++;
    }
    return n;
}

/* 0x4BED74: the native the native instruction for N <= 4, the N child bits for N 5..8. */
EXPORT uint32_t mk8_cs2_mask(uint32_t mask, uint32_t n) {
    mk8_cs2_block *b = block();
    uint32_t out;
    b->mask_calls++;
    if (n - 5u <= 3u) {
        out = mask | ((1u << n) - 1u);
        b->mask_widened++;
    } else {
        out = mask | 0xfu;
    }
    b->mask_last_n = n;
    b->mask_last_out = out;
    return out;
}

/* 0x4BECE4: the native `id - 0x14` for N <= 4; 3 for N > 4, which the following `; b.hs` turns into a skip. */
EXPORT uint32_t mk8_cs2_camera(uint32_t id, uint32_t n) {
    mk8_cs2_block *b = block();
    b->camera_calls++;
    b->camera_last_id = id;
    b->camera_last_n = n;
    if (n > 4u) {
        b->camera_skips++;
        return 3;
    }
    return id - 0x14u;
}

/* 0x4BEBC0: the native `N & 7` for N <= 4. For N 5..8, the Switch 2 toggle: L_Name child i (the array [scene + 0x1F0], count
 * [scene + 0x1E8]) gets 0x8BD8D8(pane, 0, i even ? 1.0 : 0.0) with pane = [[child + 0x70] + (u32 [child + 0x68] > 3 ? 0x18 :
 * 0)], exactly the native block's pane choice; then 0, so the native block is skipped. */
EXPORT uint32_t mk8_cs2_name(void *scene_pointer, uint32_t n) {
    mk8_cs2_block *b = block();
    uintptr_t scene = (uintptr_t)scene_pointer, array, child, panes, pane, function;
    uint32_t i, count;
    b->name_calls++;
    b->name_last_n = n;
    if (n - 5u > 3u) {
        return n & 7u;
    }
    b->name_toggles++;
    count = ok(scene) ? u32_at(scene, 0x1e8) : 0;
    array = ok(scene) ? ptr_at(scene, 0x1f0) : 0;
    b->name_last_count = count;
    function = main_base() + SET_FRAME;
    for (i = 0; i < n; ++i) {
        if (i >= count || !ok(array)) {
            b->name_misses++;
            continue;
        }
        child = ptr_at(array, 8 * i);
        panes = ok(child) ? ptr_at(child, 0x70) : 0;
        if (!ok(panes)) {
            b->name_misses++;
            continue;
        }
        pane = ptr_at(panes, u32_at(child, 0x68) > 3u ? 0x18 : 0);
        if (!ok(pane)) {
            b->name_misses++;
            continue;
        }
        mk8_cs2_name_call(pane, !(i & 1u), function);
        b->name_sets++;
    }
    return 0;
}
