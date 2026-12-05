// SPDX-License-Identifier: MIT
/* C12: the fifth 3D view of a five-human race (M5c steps V1 and V2.0; design: R9-view5).
 *
 * State today: five humans race, P5 is a kind-0 human driven by pad 5 but has no view (ctx record 4 view slot -1, view
 * map [0,1,2,3]), and the four views use layout 2 (RLM + 0xBD8 == 2), whose slots read geometry entries 4..7 of the
 * table at RLM + 0xA38 (26 entries of 16 bytes: x0, y0, x1, y1 as floats in a 1280x720 y-up base; the ctor fill 0x3C9BC0
 * writes entry 1 = (0, 0, W, H) and entry 4 = (0, H/2, W/2, H) in exactly this order, and the rect writer 0x3CCF24 reads
 * entry e as ldp (x0, y0), ldp (x1, y1) and stores BDC * each into the layer rect at D + 0x30..0x3C).
 *
 * Three hooks (c12_hooks.S), all guarded by G = { [RLM + 0x18] == RLM, [RLM + 0xBD8] == 2, the kind-0 human count
 * [S + 0x188] in 5..6 }; with four humans, or on any failed check, nothing is written to game memory:
 *   A, B  before the rect writer 0x3CCF24 (called at 0x3CBD38 and 0x3CC5FC): V1 stores the 3x2 cells into entries 4..7,
 *         unless mk8_c12_v1_off != 0. The fifth cell (426.67, 0, 853.33, 360), bottom middle, is left to layer 11;
 *         the sixth, bottom right (853.33, 0, 1280, 360), is kept for a race cam, as on the Switch 2 five-player screen.
 *   C     after the per-frame camera bind 0x3CBFA8 (called at 0x3C46EC), only while mk8_c12_v2_on != 0 (or while layer 11
 *         is shown and has to be hidden): V2.0 gives layer 11 (3D Extra, LT.array[11], created hidden AND inactive at
 *         0x3CA6A8..0x3CA6F0 with camera RLM + 0x8F8 and region r7 = RLM + 0x778) a copy of P4's view:
 *           - camera[3] (the 0x60-byte record at [RLM + 0x970]) data words +8..+0x58 into RLM + 0x8F8, never the vptr;
 *             RLM + 0x898 is the second record of 3D Back (layer 0) and is not touched;
 *           - region r3 (RLM + 0x478) bytes +0x10..+0xBF into r7, then aspect [r7 + 0xB0] = (x1 - x0) / (y1 - y0) of the
 *             scaled fifth cell and the dirty byte [r7 + 8] = 1 (what the rect writer does per slot);
 *           - rect D + 0x30..0x3C = BDC * (426.67, 0, 853.33, 360), bounds A, and bit 2 of [D + 0xDE4] from layer 5;
 *           - shown through 0x6757D0(D, 1) (the "active" bit 1 of [D + 0x78]) and 0x675834(D, 1) (the "visible" bit 0),
 *             in the order 0x3CCD98 uses for its full-screen layers. 0x676688 (the draw predicate, its only caller is the
 *             manager scan at 0x6777D4) needs both bits, and 0x3CA6E4 creates layer 11 with the active bit clear.
 *         While the maps [RLM + 0x970] and [RLM + 0x990] (camera[3], projection[3]) are null nothing is written and the
 *         layer stays hidden. Turning mk8_c12_v2_on back to 0 hides the layer again (once) if this module showed it.
 *
 * Bounds A (D + 0x48 is the object 0x62E790 reads; its payload is D + 0x50 x0, +0x54 y0, +0x58 x1, +0x5C y1, +0x60 the
 * rotation code): the layer update 0x6758E4 (called by the manager loop at 0x677688 for every layer whose [D + 0x78] bit 1
 * is set, i.e. NOT for layer 11 until it is activated) derives it at 0x6765AC..0x6765C8 as a plain copy of the rect
 * (D + 0x30, +0x34, +0x38, +0x3C) with [D + 0x60] = [D + 0x40] (and, when [D + 0x7E] != 0, a scaled variant at
 * 0x6765D4..0x676634 that this module does not reproduce: it skips the write and counts a_skip_mode). This helper writes A
 * the same way, right after the rect, so the first draw already has it; the native update recomputes the same values once
 * the layer is active.
 *
 * Separate object, linked last, so that no existing symbol moves. The telemetry block mk8_c12 and the three switches are
 * module BSS; the magic and version are written by the first call (the module has no startup writes).
 *
 * Later steps live in their own objects, linked after S2 so that no text offset here moves: V2.0b (c12_v2b.c) attaches layer 11 to
 * the race render owner, V2c (c12_v2c.c) gives that owner a per-view record for it (the record-count literal of the owner creation)
 * and interlocks the V2.0 pass below: mk8_c12_frame is wrapped at link time (`--wrap=mk8_c12_frame`, never edited), so the hook C
 * stub reaches mk8_c12_v2c_frame first, which calls this function as __real_mk8_c12_frame unless layer 11 is not bound to a record
 * of the race owner. The fields those steps write are appended to mk8_c12_block at the end. */
#include <stddef.h>
#include <stdint.h>
#include "c12_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define C12_MAGIC UINT64_C(0x4d4b384331325635) /* "MK8C12V5" */
#define NONE 0xffffffffu

/* guard failure reasons (index into guard_fail; last_reason is index + 1) */
#define GF_RLM 0     /* the RLM pointer is unusable or [RLM + 0x18] != RLM */
#define GF_LAYOUT 1  /* [RLM + 0xBD8] != 2 */
#define GF_ROOT 2    /* a link of the root chain to S is null or unusable */
#define GF_HUMANS 3  /* the kind-0 human count is not 5..6 */

typedef struct {
    uint64_t magic;              /* 0x000 */
    uint32_t version;            /* 0x008 */
    uint32_t reserved0;
    uint64_t calls[3];           /* 0x010 hook entries: [0] A 0x3CBD38, [1] B 0x3CC5FC, [2] C 0x3C46EC */
    uint64_t guard_pass[3];      /* 0x028 calls per hook that passed the guard */
    uint64_t guard_fail[4];      /* 0x040 by reason: rlm, layout, root, humans */
    uint32_t last_reason;        /* 0x060 1 + the reason of the latest guard failure (0: none yet) */
    uint32_t last_humans;        /* 0x064 [S + 0x188] at the latest evaluation that read it */
    uint32_t last_layout;        /* 0x068 [RLM + 0xBD8] at the latest evaluation that got past the RLM check */
    uint32_t bdc_bits;           /* 0x06C [RLM + 0xBDC], raw float bits, at the latest call that passed the guard */
    uint64_t v1_applied;         /* 0x070 geometry writes (entries 4..7 stored) */
    uint64_t v1_skip_off;        /* 0x078 the guard held but mk8_c12_v1_off != 0 */
    uint32_t v1_entries[16];     /* 0x080 the words of the latest geometry write: entries 4..7, x0 y0 x1 y1 each */
    uint64_t v2_calls;           /* 0x0C0 hook C calls that passed the guard with mk8_c12_v2_on != 0 */
    uint64_t v2_copies;          /* 0x0C8 camera, region, rect and A written (a full V2 pass) */
    uint64_t v2_skip_map_null;   /* 0x0D0 camera[3] or projection[3] null (nothing written, layer left as it is) */
    uint64_t v2_skip_bdc;        /* 0x0D8 [RLM + 0xBDC] outside 2^-8 .. 256 */
    uint32_t map_null_mask;      /* 0x0E0 latest map skip: bit 0 camera[3] null, bit 1 projection[3] null */
    uint32_t l11_fail_mask;      /* 0x0E4 latest layer 11 check failure: 1 table or D11, 2 type id, 4 camera, 8 region */
    uint64_t l11_ok;             /* 0x0E8 layer 11 checks passed */
    uint64_t l11_fail;           /* 0x0F0 layer 11 checks failed (nothing written to the layer) */
    uint64_t d11;                /* 0x0F8 LT.array[11] at the latest check */
    uint64_t shown_d11;          /* 0x100 the D11 this module made visible and has not hidden (0: none) */
    uint64_t vis_set;            /* 0x108 0x675834(D11, 1) calls */
    uint64_t vis_hide;           /* 0x110 0x675834(D11, 0) calls */
    uint64_t act_set;            /* 0x118 0x6757D0(D11, 1) calls */
    uint64_t act_clear;          /* 0x120 0x6757D0(D11, 0) calls */
    uint32_t last_rect[4];       /* 0x128 [D11 + 0x30..0x3C] as written by the latest pass, raw float bits */
    uint32_t last_a[5];          /* 0x138 [D11 + 0x50..0x60] as written by the latest pass */
    uint32_t aspect_bits;        /* 0x14C [r7 + 0xB0] as written by the latest pass */
    uint64_t a_skip_mode;        /* 0x150 [D11 + 0x7E] != 0: bounds A not written */
    uint64_t de4_copies;         /* 0x158 [D11 + 0xDE4] bit 2 changed to layer 5's */
    uint64_t de4_skip;           /* 0x160 layer 5 unusable: bit 2 left as it is */
    uint64_t cam_vptr_native;    /* 0x168 [camera[3] + 0] at the latest copy */
    uint64_t cam_vptr_extra;     /* 0x170 [RLM + 0x8F8 + 0] at the latest copy (never written) */
    uint64_t cam_vptr_diff;      /* 0x178 copies whose two vptrs differed */
    uint32_t d11_flags78;        /* 0x180 u16 [D11 + 0x78] after the latest layer 11 pass (bit 0 visible, bit 1 active) */
    uint32_t d11_b79;            /* 0x184 [D11 + 0x79] */
    uint32_t d11_b7e;            /* 0x188 [D11 + 0x7E] */
    uint32_t reserved1;
    uint64_t owner_bind_calls;    /* 0x190 native 0x3CCD18(RLM, G+0x298) calls */
    uint64_t owner_bind_skips[8]; /* 0x198 by reason; see MK8_C12_OBS_* */
    uint64_t d11_owner;           /* 0x1D8 [D11 + 0x1020] after the latest bind/check */
    uint32_t d11_slot;            /* 0x1E0 u8 [D11 + 0x1088] after the latest bind/check */
    uint32_t reserved2;
    uint64_t owner_expected;      /* 0x1E8 ordinary race owner passed as G+0x298 */
    uint64_t count_calls;         /* 0x1F0 V2c: calls of the owner-count helper (hook 0x3C49C4 in the owner creation) */
    uint64_t count_applied;       /* 0x1F8 calls that returned 5 or 6 instead of the native 4 */
    uint64_t count_skips[4];      /* 0x200 by reason: switch, humans unreadable, humans outside 5..6, reserved */
    uint32_t count_last;          /* 0x220 the count the latest call returned */
    uint32_t count_humans;        /* 0x224 the kind-0 human count the latest call read (0xFFFFFFFF: unreadable) */
    uint32_t count_mode;          /* 0x228 u32 [&mode] at the latest call (0xFFFFFFFF: unreadable) */
    uint32_t owner_count_f0;      /* 0x22C u32 [owner + 0xF0] at the latest bind hook call that got as far as the owner */
    uint64_t owner_records_f8;    /* 0x230 u64 [owner + 0xF8] */
    uint64_t rec_link_390;        /* 0x238 u64 [records + slot * 0x3E0 + 0x390] when slot < owner_count_f0, else 0 */
    uint64_t v2_skip_slot;        /* 0x240 frames on which the V2.0 interlock kept layer 11 hidden */
    uint32_t v2_last_slot;        /* 0x248 u8 [D11 + 0x1088] at the latest refusal */
    uint32_t reserved3;
} mk8_c12_block;

_Static_assert(sizeof(mk8_c12_block) == MK8_C12_BLOCK_SIZE, "c12 block size");
_Static_assert(offsetof(mk8_c12_block, calls) == 0x10, "c12 calls");
_Static_assert(offsetof(mk8_c12_block, guard_fail) == 0x40, "c12 guard_fail");
_Static_assert(offsetof(mk8_c12_block, v1_entries) == 0x80, "c12 v1_entries");
_Static_assert(offsetof(mk8_c12_block, v2_calls) == 0xC0, "c12 v2_calls");
_Static_assert(offsetof(mk8_c12_block, l11_ok) == 0xE8, "c12 l11_ok");
_Static_assert(offsetof(mk8_c12_block, last_rect) == 0x128, "c12 last_rect");
_Static_assert(offsetof(mk8_c12_block, cam_vptr_native) == 0x168, "c12 cam_vptr_native");
_Static_assert(offsetof(mk8_c12_block, d11_flags78) == 0x180, "c12 d11_flags78");
_Static_assert(offsetof(mk8_c12_block, owner_bind_calls) == MK8_C12_OWNER_BIND_CALLS_OFFSET, "c12 owner_bind_calls");
_Static_assert(offsetof(mk8_c12_block, owner_bind_skips) == MK8_C12_OWNER_BIND_SKIPS_OFFSET, "c12 owner_bind_skips");
_Static_assert(offsetof(mk8_c12_block, d11_owner) == MK8_C12_D11_OWNER_OFFSET, "c12 d11_owner");
_Static_assert(offsetof(mk8_c12_block, d11_slot) == MK8_C12_D11_SLOT_OFFSET, "c12 d11_slot");
_Static_assert(offsetof(mk8_c12_block, owner_expected) == MK8_C12_OWNER_EXPECTED_OFFSET, "c12 owner_expected");
_Static_assert(offsetof(mk8_c12_block, calls) == MK8_C12_CALLS_OFFSET, "c12 calls (V2c)");
_Static_assert(offsetof(mk8_c12_block, guard_pass) == MK8_C12_GUARD_PASS_OFFSET, "c12 guard_pass (V2c)");
_Static_assert(offsetof(mk8_c12_block, d11) == MK8_C12_D11_LATEST_OFFSET, "c12 d11 (V2c)");
_Static_assert(offsetof(mk8_c12_block, count_calls) == MK8_C12_COUNT_CALLS_OFFSET, "c12 count_calls");
_Static_assert(offsetof(mk8_c12_block, count_applied) == MK8_C12_COUNT_APPLIED_OFFSET, "c12 count_applied");
_Static_assert(offsetof(mk8_c12_block, count_skips) == MK8_C12_COUNT_SKIPS_OFFSET, "c12 count_skips");
_Static_assert(sizeof(((mk8_c12_block *)0)->count_skips) == 8 * MK8_C12_COUNT_SKIP_COUNT, "c12 count_skips size");
_Static_assert(offsetof(mk8_c12_block, count_last) == MK8_C12_COUNT_LAST_OFFSET, "c12 count_last");
_Static_assert(offsetof(mk8_c12_block, count_humans) == MK8_C12_COUNT_HUMANS_OFFSET, "c12 count_humans");
_Static_assert(offsetof(mk8_c12_block, count_mode) == MK8_C12_COUNT_MODE_OFFSET, "c12 count_mode");
_Static_assert(offsetof(mk8_c12_block, owner_count_f0) == MK8_C12_OWNER_COUNT_F0_OFFSET, "c12 owner_count_f0");
_Static_assert(offsetof(mk8_c12_block, owner_records_f8) == MK8_C12_OWNER_RECORDS_F8_OFFSET, "c12 owner_records_f8");
_Static_assert(offsetof(mk8_c12_block, rec_link_390) == MK8_C12_REC_LINK_390_OFFSET, "c12 rec_link_390");
_Static_assert(offsetof(mk8_c12_block, v2_skip_slot) == MK8_C12_V2_SKIP_SLOT_OFFSET, "c12 v2_skip_slot");
_Static_assert(offsetof(mk8_c12_block, v2_last_slot) == MK8_C12_V2_LAST_SLOT_OFFSET, "c12 v2_last_slot");

EXPORT mk8_c12_block mk8_c12;
/* Switches, module BSS, all 0 at load. Write from the host with a guest memory write at module base + the manifest offset. */
EXPORT volatile uint32_t mk8_c12_v1_off;       /* V1: 0 = the 3x2 cells are written (default ON); nonzero = switched off */
EXPORT volatile uint32_t mk8_c12_v2_on;        /* V2.0: 0 = off (default); nonzero = layer 11 shows P4's camera */
EXPORT volatile uint32_t mk8_c12_v2_noactive;  /* V2.0: 0 = also set the active bit with 0x6757D0; nonzero = only 0x675834 */

/* The compiled schema: version, block size, then the field offsets in build.py's C12_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_c12_block, f)
EXPORT const uint32_t mk8_c12_layout[MK8_C12_LAYOUT_WORDS] = {
    MK8_C12_VERSION, (uint32_t)sizeof(mk8_c12_block),
    CF(magic), CF(version), CF(calls), CF(guard_pass), CF(guard_fail), CF(last_reason), CF(last_humans),
    CF(last_layout), CF(bdc_bits), CF(v1_applied), CF(v1_skip_off), CF(v1_entries), CF(v2_calls), CF(v2_copies),
    CF(v2_skip_map_null), CF(v2_skip_bdc), CF(map_null_mask), CF(l11_fail_mask), CF(l11_ok), CF(l11_fail), CF(d11),
    CF(shown_d11), CF(vis_set), CF(vis_hide), CF(act_set), CF(act_clear), CF(last_rect), CF(last_a), CF(aspect_bits),
    CF(a_skip_mode), CF(de4_copies), CF(de4_skip), CF(cam_vptr_native), CF(cam_vptr_extra), CF(cam_vptr_diff),
    CF(d11_flags78), CF(d11_b79), CF(d11_b7e),
    CF(owner_bind_calls), CF(owner_bind_skips), CF(d11_owner), CF(d11_slot), CF(owner_expected),
    CF(count_calls), CF(count_applied), CF(count_skips), CF(count_last), CF(count_humans), CF(count_mode),
    CF(owner_count_f0), CF(owner_records_f8), CF(rec_link_390), CF(v2_skip_slot), CF(v2_last_slot),
};

/* Geometry entries 4..7 (RLM + 0xA38 + 16 * e): x0, y0, x1, y1 as float bits in the 1280x720 y-up base. Slots 0..3 of
 * layout 2 are P1..P4 in a 3x2 grid of equal cells, row-major like the Switch 2 five-player screen: P1..P3 on top, P4
 * bottom left, the fifth cell (426.67, 0, 853.33, 360) is P5's (layer 11) and the sixth, bottom right, the race cam's.
 * 426.6667 = 0x43D55555, 853.3333 = 0x44555555, 1280 = 0x44A00000, 360 = 0x43B40000, 720 = 0x44340000. */
static const uint32_t CELLS[4][4] = {
    {0x00000000u, 0x43B40000u, 0x43D55555u, 0x44340000u},
    {0x43D55555u, 0x43B40000u, 0x44555555u, 0x44340000u},
    {0x44555555u, 0x43B40000u, 0x44A00000u, 0x44340000u},
    {0x00000000u, 0x00000000u, 0x43D55555u, 0x43B40000u},
};
static const uint32_t FIFTH[4] = {0x43D55555u, 0x00000000u, 0x44555555u, 0x43B40000u};

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static inline uint16_t u16_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint16_t *)(base + offset);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void set_u8(uintptr_t base, uint32_t offset, uint8_t value) {
    *(volatile uint8_t *)(base + offset) = value;
}

static inline void set_u16(uintptr_t base, uint32_t offset, uint16_t value) {
    *(volatile uint16_t *)(base + offset) = value;
}

static inline void set_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void set_u64(uintptr_t base, uint32_t offset, uint64_t value) {
    *(volatile uint64_t *)(base + offset) = value;
}

static inline float as_float(uint32_t bits) {
    union {
        uint32_t u;
        float f;
    } c = {bits};
    return c.f;
}

static inline uint32_t as_bits(float value) {
    union {
        float f;
        uint32_t u;
    } c = {value};
    return c.u;
}

/* Hides a constant from the optimizer: the fifth-cell floats are then built in a register (`mov`, `fmov s, w`) instead of
 * being merged into the shared .rodata.cst4 pool, whose growth would shift the .rodata symbols of every earlier object. */
static inline uint32_t opaque(uint32_t value) {
    __asm__("" : "+r"(value));
    return value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_c12_block *block(void) {
    mk8_c12_block *b = &mk8_c12;
    if (b->magic != C12_MAGIC) {
        b->version = MK8_C12_VERSION;
        b->magic = C12_MAGIC;
    }
    return b;
}

static int fail(mk8_c12_block *b, uint32_t reason) {
    b->guard_fail[reason]++;
    b->last_reason = reason + 1;
    return 0;
}

/* The kind-0 human count [S + 0x188], S = [[P + 0x248] + 0x10] as 0x87FCE8 computes it, P = [[[main + 0x12FC388]] + 0x28]
 * as 0x7F7AA8 does (the same chain rsp_probe race_state reads); NONE if a link is null or unusable. */
static uint32_t kind0_humans(uintptr_t main) {
    uintptr_t p = ptr_at(main, 0x12FC388);
    if (!ok(p)) {
        return NONE;
    }
    p = ptr_at(p, 0);
    if (!ok(p)) {
        return NONE;
    }
    p = ptr_at(p, 0x28);
    if (!ok(p)) {
        return NONE;
    }
    p = ptr_at(p, 0x248);
    if (!ok(p)) {
        return NONE;
    }
    p = ptr_at(p, 0x10);
    if (!ok(p)) {
        return NONE;
    }
    return u32_at(p, 0x188);
}

/* LT = [[main + 0x12FB5E0]], array at LT + 0x48, capacity at LT + 0x40 (the rect writer loads the same LT at 0x3CCF40). */
static uintptr_t layer_at(uintptr_t main, uint32_t id) {
    uintptr_t slot = ptr_at(main, 0x12FB5E0), table, array;
    if (!ok(slot)) {
        return 0;
    }
    table = ptr_at(slot, 0);
    if (!ok(table) || u32_at(table, 0x40) <= id) {
        return 0;
    }
    array = ptr_at(table, 0x48);
    if (!ok(array)) {
        return 0;
    }
    return ptr_at(array, 8u * id);
}

/* The guard G. On success bdc_bits holds the scale the rect writer will multiply with. */
static int guard(mk8_c12_block *b, uintptr_t rlm, uint32_t hook, uintptr_t main) {
    uint32_t layout, humans;
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        return fail(b, GF_RLM);
    }
    layout = u32_at(rlm, 0xBD8);
    b->last_layout = layout;
    if (layout != 2) {
        return fail(b, GF_LAYOUT);
    }
    humans = kind0_humans(main);
    if (humans == NONE) {
        return fail(b, GF_ROOT);
    }
    b->last_humans = humans;
    if (humans < 5 || humans > 8) {   /* 5..8 (m5-v73); seven and eight get the 4x2 cells from V3-view6 */
        return fail(b, GF_HUMANS);
    }
    b->bdc_bits = u32_at(rlm, 0xBDC);
    b->guard_pass[hook]++;
    return 1;
}

/* Hooks A (hook = 0) and B (hook = 1): called before the native rect writer 0x3CCF24(RLM, flag). */
EXPORT void mk8_c12_geometry(void *rlm_pointer, uint32_t hook) {
    mk8_c12_block *b = block();
    uintptr_t rlm = (uintptr_t)rlm_pointer;
    uint32_t e, k;
    hook &= 1u;
    b->calls[hook]++;
    if (!guard(b, rlm, hook, main_base())) {
        return;
    }
    if (mk8_c12_v1_off) {
        b->v1_skip_off++;
        return;
    }
    for (e = 0; e < 4; ++e) {
        for (k = 0; k < 4; ++k) {
            set_u32(rlm, 0xA78 + 16 * e + 4 * k, CELLS[e][k]);
            b->v1_entries[4 * e + k] = CELLS[e][k];
        }
    }
    b->v1_applied++;
}

static void native_visible(uintptr_t main, uintptr_t layer, uint32_t on) {
    ((void (*)(void *, uint32_t))(main + UINT64_C(0x675834)))((void *)layer, on);
}

static void native_active(uintptr_t main, uintptr_t layer, uint32_t on) {
    ((void (*)(void *, uint32_t))(main + UINT64_C(0x6757d0)))((void *)layer, on);
}

/* V2.0, one pass: the guard held, mk8_c12_v2_on != 0 and layer 11 passed its checks (flags = its u16 at +0x78). */
static void v2_pass(mk8_c12_block *b, uintptr_t main, uintptr_t rlm, uintptr_t d11, uint32_t flags) {
    uintptr_t camera, projection, extra = rlm + 0x8F8, r3 = rlm + 0x478, r7 = rlm + 0x778, d5;
    uint32_t off, mask, x0, y0, x1, y1, aspect, bits = b->bdc_bits;
    uint16_t bit2;
    if (bits < 0x3B800000u || bits >= 0x43800000u) {   /* 2^-8 <= BDC < 256, as raw bits of a positive float */
        b->v2_skip_bdc++;
        return;
    }
    camera = ptr_at(rlm, 0x970);                        /* the camera map entry of view slot 3 (P4) */
    projection = ptr_at(rlm, 0x990);                    /* the projection map entry of view slot 3 */
    mask = (ok(camera) ? 0u : 1u) | (ok(projection) ? 0u : 2u);
    if (mask) {
        b->v2_skip_map_null++;
        b->map_null_mask = mask;
        return;
    }
    b->cam_vptr_native = ptr_at(camera, 0);
    b->cam_vptr_extra = ptr_at(extra, 0);
    if (b->cam_vptr_native != b->cam_vptr_extra) {
        b->cam_vptr_diff++;
    }
    for (off = 8; off < 0x60; off += 8) {
        set_u64(extra, off, *(const volatile uint64_t *)(camera + off));
    }
    for (off = 0x10; off < 0xC0; off += 8) {
        set_u64(r7, off, *(const volatile uint64_t *)(r3 + off));
    }
    /* The rect writer's arithmetic: rect = BDC * cell, aspect = (x1 - x0) / (y1 - y0) of the scaled cell. */
    x0 = as_bits(as_float(bits) * as_float(opaque(FIFTH[0])));
    y0 = as_bits(as_float(bits) * as_float(opaque(FIFTH[1])));
    x1 = as_bits(as_float(bits) * as_float(opaque(FIFTH[2])));
    y1 = as_bits(as_float(bits) * as_float(opaque(FIFTH[3])));
    aspect = as_bits((as_float(x1) - as_float(x0)) / (as_float(y1) - as_float(y0)));
    set_u32(r7, 0xB0, aspect);
    set_u8(r7, 8, 1);
    b->aspect_bits = aspect;
    set_u32(d11, 0x30, x0);
    set_u32(d11, 0x34, y0);
    set_u32(d11, 0x38, x1);
    set_u32(d11, 0x3C, y1);
    b->last_rect[0] = x0;
    b->last_rect[1] = y0;
    b->last_rect[2] = x1;
    b->last_rect[3] = y1;
    if (u8_at(d11, 0x7E) == 0) {                        /* 0x6765AC..0x6765C8: A = the rect, [A + 0x10] = [D + 0x40] */
        set_u32(d11, 0x50, x0);
        set_u32(d11, 0x54, y0);
        set_u32(d11, 0x58, x1);
        set_u32(d11, 0x5C, y1);
        set_u32(d11, 0x60, u32_at(d11, 0x40));
        b->last_a[0] = x0;
        b->last_a[1] = y0;
        b->last_a[2] = x1;
        b->last_a[3] = y1;
        b->last_a[4] = u32_at(d11, 0x40);
    } else {
        b->a_skip_mode++;
    }
    d5 = layer_at(main, 5);
    if (ok(d5) && u32_at(d5, 0x84) == 5) {
        bit2 = (uint16_t)((u16_at(d11, 0xDE4) & ~4u) | (u16_at(d5, 0xDE4) & 4u));
        if (bit2 != u16_at(d11, 0xDE4)) {
            set_u16(d11, 0xDE4, bit2);
            b->de4_copies++;
        }
    } else {
        b->de4_skip++;
    }
    if (!mk8_c12_v2_noactive && !(flags & 2u)) {
        native_active(main, d11, 1);
        b->act_set++;
    }
    if (!(flags & 1u)) {
        native_visible(main, d11, 1);
        b->vis_set++;
    }
    b->shown_d11 = d11;
    b->v2_copies++;
}

/* Hook C: called after the native per-frame camera bind 0x3CBFA8(RLM). */
EXPORT void mk8_c12_frame(void *rlm_pointer) {
    mk8_c12_block *b = block();
    uintptr_t rlm = (uintptr_t)rlm_pointer, main = main_base(), d11;
    uint32_t mask = 0, flags, native_on;
    b->calls[2]++;
    if (!guard(b, rlm, 2, main)) {
        return;
    }
    if (!mk8_c12_v2_on && !b->shown_d11) {
        return;
    }
    d11 = layer_at(main, 11);
    b->d11 = d11;
    if (!ok(d11)) {
        mask = 1;
    } else {
        if (u32_at(d11, 0x84) != 11) {
            mask |= 2;
        }
        if (ptr_at(d11, 0x68) != rlm + 0x8F8) {
            mask |= 4;
        }
        if (ptr_at(d11, 0x70) != rlm + 0x778) {
            mask |= 8;
        }
    }
    if (mask) {
        b->l11_fail++;
        b->l11_fail_mask = mask;
        return;
    }
    b->l11_ok++;
    flags = u16_at(d11, 0x78);
    {
        /* Quit from the pause menu (measured, quitcrash qc3..qc6): the native rect writer hides layers 2..5 one frame
         * before the race unbinds its render owner and frees the views' GPU memory. Showing layer 11 in that frame
         * made suyu draw from freed constant buffers and crash. Show it only while native layer 5 is visible. */
        uintptr_t d5 = layer_at(main, 5);
        native_on = ok(d5) && u32_at(d5, 0x84) == 5 && (u16_at(d5, 0x78) & 1u);
    }
    if (mk8_c12_v2_on && native_on) {
        b->v2_calls++;
        v2_pass(b, main, rlm, d11, flags);
    } else {
        /* V2 is off, or the native views are hidden: hide layer 11 again, once, in the native order. */
        if (b->shown_d11 == d11) {
            if (flags & 2u) {
                native_active(main, d11, 0);
                b->act_clear++;
            }
            if (flags & 1u) {
                native_visible(main, d11, 0);
                b->vis_hide++;
            }
        }
        b->shown_d11 = 0;
    }
    b->d11_flags78 = u16_at(d11, 0x78);
    b->d11_b79 = u8_at(d11, 0x79);
    b->d11_b7e = u8_at(d11, 0x7E);
}
