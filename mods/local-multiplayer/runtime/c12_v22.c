// SPDX-License-Identifier: MIT
/* C12 V2.2: race cameras for five and six humans. Linked after CS2 (cs2_chara.o), so every earlier text entry keeps its
 * module offset.
 *
 * Why (Task 23, live): V2.1 builds six view directors Z for five humans, but Z_4 kept target -1 and never moved, and Z_5's
 * spectator flag was reset after V2.1's early once-per-M 0x7E5320(M, 5). Static (the listing): every Z takes its target from
 * ctx view record k when it is reset (0x7E2C9C via M vfunc +0x28 0xCEEC8 -> 0x7E5174): the store at 0x7E2DB4
 * writes the record's racer or -1 to +0xF0, and the store at 0x7E2DC0 (+0xF4) clears the spectator and cut bytes; M's target
 * sync 0xCF034 follows. The M5b hook (0x7F7ED0) leaves ctx record 4 invalid, hence Z_4 = -1. The race-state handler
 * 0x87CB78 case 1 reads the human count (0x87CF98 the native instruction) and only for three humans (0x87CF9C the native instruction,
 * the branch at 0x87CFA0 to 0x87CFF4) tail-calls 0x7E5320(M, 3); the Switch 2 build calls it for k = n..7 at the same point.
 *
 * Three parts; every write needs mk8_v22_on (module BSS, 0 at load):
 *   1. mk8_v22_race(n), called by mk8_hook_v22_race (c12_v22_hooks.S) in place of the native instruction at 0x87CF9C, after the Z
 *      reset of race state 1: with five or six humans and an M of six or more directors whose Z_4 and Z_5 pass their checks,
 *      Z_4 targets racer 4 with the cut byte set; for five humans 0x7E5320(M, 5) makes Z_5 the race cam (spectator, leader);
 *      for six Z_5 targets racer 5 with the cut byte set. The stub then executes the native instruction, so the native b.ne sees the
 *      native flags and the three-human path is unchanged.
 *   2. mk8_v22_frame(RLM), now the last link of the frame-hook chain: the V2c interlock's tail call reaches it
 *      (build.py renames c12_v2c.o's `__real_mk8_c12_frame` to mk8_v22_frame instead of mk8_v21_frame) and it calls
 *      mk8_v21_frame (V2.0 then V2.1, unchanged) before its own work. With mk8_v22_on it first sets V2.1's once-per-M key
 *      (mk8_v21.spec_m) to the current M, so V2.1's early 0x7E5320(M, 5) is not made (part 1 makes it at race state 1). Then,
 *      every frame with five or six kind-0 humans and six or more directors, Z_4's target is written back to 4 (cut byte 1)
 *      whenever it reads -1, and records 4..count-1 of the race render owner get record 3's LOD scale.
 *   3. a read-only crash diagnostic in the frame helper while mk8_c12_v2_on == 1 (whatever mk8_v22_on): the race render
 *      owner's record count [[G + 0x298] + 0xF0] and the model factory's view byte u8 [[owner + 0x5660] + 0x9A] (the owner is
 *      the ModelScene 0x6B9678 builds: param_1[0x1E] count, param_1[0x1F] records of 0x3E0 bytes, param_1[0xACC] the factory).
 *
 * 0x3C4914 is not touched (it is overwritten on the race path). With mk8_v22_on == 0 the hook only counts and the frame
 * chain is V2.1's exactly. Compiled with -mgeneral-regs-only: the race stub saves x0..x18 and NZCV, not the SIMD registers. */
#include <stddef.h>
#include <stdint.h>
#include "c12_v22_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V22_MAGIC UINT64_C(0x4d4b385632325243) /* "MK8V22RC" */
#define NONE MK8_V22_NONE
#define M_VPTR UINT64_C(0x11b8db0)      /* main offset of M's vptr */
#define Z_VPTR UINT64_C(0x11b8d50)      /* main offset of a Z's vptr */
#define RACE_CAM UINT64_C(0x7e5320)     /* 0x7E5320(M, k): Z_k becomes a spectator (race) view */

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t reserved0;
    /* 1. the race-state record 0x87CF9C */
    uint64_t race_calls;          /* 0x010 */
    uint64_t race_n[8];           /* 0x018 calls by the human count w8 (0..6; 7 and above in [7]) */
    uint64_t race_applied;        /* 0x058 calls that wrote Z_4 */
    uint64_t race_skips[8];       /* 0x060 by reason, see MK8_V22_RS_* */
    uint64_t z4_writes;           /* 0x0A0 Z_4 target 4 + cut written (race hook) */
    uint64_t z5_writes;           /* 0x0A8 Z_5 target 5 + cut written (race hook, six humans) */
    uint64_t spec_calls;          /* 0x0B0 0x7E5320(M, 5) calls (race hook, five humans) */
    uint32_t race_last_n;         /* 0x0B8 w8 at the latest call */
    uint32_t race_last_skip;      /* 0x0BC 1 + the reason of the latest skip (0: none yet) */
    uint64_t race_m;              /* 0x0C0 M at the latest call that resolved it */
    uint32_t race_m_count;        /* 0x0C8 u32 [M + 0x38] then */
    uint32_t race_z_fail;         /* 0x0CC the Z check failure bits (1/2/4 Z_4, 8/0x10/0x20 Z_5) */
    /* 2. the frame helper */
    uint64_t frame_calls;         /* 0x0D0 */
    uint64_t frame_work;          /* 0x0D8 frames on which every check held */
    uint64_t frame_skips[8];      /* 0x0E0 by reason, see MK8_V22_FS_* */
    uint64_t retargets;           /* 0x120 frames that found Z_4's target -1 and wrote 4 back */
    uint64_t v21_spec_suppressed; /* 0x128 frames that set V2.1's spec_m to a new M (its early race cam not made) */
    uint32_t frame_last_humans;   /* 0x130 */
    uint32_t frame_last_skip;     /* 0x134 1 + the reason of the latest skip */
    uint64_t lod_copies;          /* 0x138 frames that copied the LOD scale */
    uint32_t lod_records;         /* 0x140 records written at the latest copy (count - 4) */
    uint32_t lod_last;            /* 0x144 the f32 bits copied last */
    uint64_t lod_skips[4];        /* 0x148 by reason, see MK8_V22_LS_* */
    /* the latest Z_4 ([0]) and Z_5 ([1]) state seen by either part */
    uint32_t z_target[2];         /* 0x168 u32 [Z + 0xF0] */
    uint32_t z_spectator[2];      /* 0x170 u8 [Z + 0xF4] */
    uint32_t z_cut[2];            /* 0x178 u8 [Z + 0xF5] */
    /* 3. the crash diagnostic (read-only) */
    uint64_t diag_frames;         /* 0x180 frames sampled (mk8_c12_v2_on == 1) */
    uint64_t diag_fail[4];        /* 0x188 by link, see MK8_V22_DF_* */
    uint64_t diag_owner;          /* 0x1A8 [G + 0x298] */
    uint64_t diag_factory;        /* 0x1B0 [owner + 0x5660] */
    uint32_t diag_owner_count;    /* 0x1B8 u32 [owner + 0xF0] (NONE: unreadable) */
    uint32_t diag_view_byte;      /* 0x1BC u8 [factory + 0x9A] (NONE: unreachable) */
    uint32_t diag_owner_count_max;/* 0x1C0 */
    uint32_t diag_view_changes;   /* 0x1C4 samples whose view byte differed from the previous sample */
} mk8_v22_block;

_Static_assert(sizeof(mk8_v22_block) == MK8_V22_BLOCK_SIZE, "v22 block size");
_Static_assert(sizeof(((mk8_v22_block *)0)->race_skips) == 8 * MK8_V22_RS_COUNT_SLOTS, "v22 race_skips");
_Static_assert(sizeof(((mk8_v22_block *)0)->frame_skips) == 8 * MK8_V22_FS_COUNT_SLOTS, "v22 frame_skips");
_Static_assert(sizeof(((mk8_v22_block *)0)->lod_skips) == 8 * MK8_V22_LS_COUNT, "v22 lod_skips");
_Static_assert(sizeof(((mk8_v22_block *)0)->diag_fail) == 8 * MK8_V22_DF_COUNT, "v22 diag_fail");
_Static_assert(offsetof(mk8_v22_block, diag_view_changes) == 0x1C4, "v22 last field");

EXPORT mk8_v22_block mk8_v22;
/* Switch, module BSS, 0 at load. Write from the host (rsp_probe module_switch) at module base + the manifest offset. */
EXPORT volatile uint32_t mk8_v22_on;   /* 0 = V2.2 off (the race hook counts only, the frame chain is V2.1's); 1 = on */

#define VF(f) (uint32_t)offsetof(mk8_v22_block, f)
EXPORT const uint32_t mk8_v22_layout[MK8_V22_LAYOUT_WORDS] = {
    MK8_V22_VERSION, (uint32_t)sizeof(mk8_v22_block),
    VF(magic), VF(version), VF(race_calls), VF(race_n), VF(race_applied), VF(race_skips), VF(z4_writes), VF(z5_writes),
    VF(spec_calls), VF(race_last_n), VF(race_last_skip), VF(race_m), VF(race_m_count), VF(race_z_fail), VF(frame_calls),
    VF(frame_work), VF(frame_skips), VF(retargets), VF(v21_spec_suppressed), VF(frame_last_humans), VF(frame_last_skip),
    VF(lod_copies), VF(lod_records), VF(lod_last), VF(lod_skips), VF(z_target), VF(z_spectator), VF(z_cut),
    VF(diag_frames), VF(diag_fail), VF(diag_owner), VF(diag_factory), VF(diag_owner_count), VF(diag_view_byte),
    VF(diag_owner_count_max), VF(diag_view_changes),
};

extern volatile uint8_t mk8_v21[];
extern volatile uint32_t mk8_c12_v2_on;
/* V2.1's frame helper (c12_v21.c): V2.0 (as __real_mk8_c12_frame), then V2.1's work. */
extern void mk8_v21_frame(void *rlm) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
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

static inline void set_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v22_block *block(void) {
    mk8_v22_block *b = &mk8_v22;
    if (b->magic != V22_MAGIC) {
        b->version = MK8_V22_VERSION;
        b->magic = V22_MAGIC;
    }
    return b;
}

/* R = [[main + 0x12FC388]] (0 if a link is null or unusable), as V2.1 resolves it. */
static uintptr_t root(uintptr_t main) {
    uintptr_t r = ptr_at(main, 0x12FC388);
    if (!ok(r)) return 0;
    r = ptr_at(r, 0);
    return ok(r) ? r : 0;
}

static uintptr_t race_p(uintptr_t r) {
    uintptr_t p;
    if (!r) return 0;
    p = ptr_at(r, 0x28);
    return ok(p) ? p : 0;
}

/* The kind-0 human count [S + 0x188], S = [[P + 0x248] + 0x10]; NONE if a link is unusable. */
static uint32_t kind0_humans(uintptr_t r) {
    uintptr_t p = race_p(r);
    if (!p) return NONE;
    p = ptr_at(p, 0x248);
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0x10);
    if (!ok(p)) return NONE;
    return u32_at(p, 0x188);
}

/* M = [[X + 0x1B0] + 0x228], X = [[R + 0x20] + 8] with bit 2 of u8 [X + 0x180], checked by its vptr (0 on any failure). */
static uintptr_t director(uintptr_t main, uintptr_t r) {
    uintptr_t x, y, m;
    x = ptr_at(r, 0x20);
    if (!ok(x)) return 0;
    x = ptr_at(x, 8);
    if (!ok(x) || !(u8_at(x, 0x180) & 4u)) return 0;
    y = ptr_at(x, 0x1B0);
    if (!ok(y)) return 0;
    m = ptr_at(y, 0x228);
    if (!ok(m) || ptr_at(m, 0) != main + M_VPTR) return 0;
    return m;
}

/* 0, or the failure bits of one Z (1 pointer, 2 vptr, 4 index); the caller shifts them by 3 for Z_5. */
static uint32_t z_check(uintptr_t main, uintptr_t z, uint32_t k) {
    if (!ok(z)) return 1;
    if (ptr_at(z, 0) != main + Z_VPTR) return 2;
    return u32_at(z, 8) == k ? 0u : 4u;
}

static void z_state(mk8_v22_block *b, uintptr_t z, uint32_t i) {
    b->z_target[i] = u32_at(z, 0xF0);
    b->z_spectator[i] = u8_at(z, 0xF4);
    b->z_cut[i] = u8_at(z, 0xF5);
}

/* The NS1 camera sink has four slots. The spare director has its own
 * render layer and must neither publish to nor withdraw from slot zero. */
EXPORT uint32_t mk8_v3_is_spare_director(uintptr_t z) {
    if (!mk8_v22_on || !ok(z)) return 0;
    const uint32_t index = u32_at(z, 8);
    if (index != 5 && index != 7) return 0;
    const uintptr_t main = main_base();
    const uintptr_t r = root(main);
    if (kind0_humans(r) != index) return 0;
    const uintptr_t m = director(main, r);
    if (!m || u32_at(m, 0x38) <= index) return 0;
    const uintptr_t data = ptr_at(m, 0x40);
    return ok(data) && ptr_at(data, index * 8) == z && !z_check(main, z, index);
}

/* Z_k targets racer k, cut byte set (the view cuts to it at once). */
static void target(uintptr_t z, uint32_t k) {
    set_u32(z, 0xF0, k);
    set_u8(z, 0xF5, 1);
}

static void race_skip(mk8_v22_block *b, uint32_t reason) {
    b->race_skips[reason]++;
    b->race_last_skip = reason + 1;
}

/* Mode zero is the idle director. The stock follow-camera transition
 * builds its state using the spectator target selected by the race handler. */
EXPORT void mk8_v3_resume_spectator(uintptr_t z) {
    if (u32_at(z, 0xE8) == 0 && u32_at(z, 0xF0) < 12) {
        const uint32_t follow = 1;
        ((void (*)(uintptr_t, const uint32_t *, uint32_t, uint32_t, uint32_t))(main_base() + 0xcd2d0))(
            z, &follow, 0, 0, 1);
    }
}

static void start_spectator(uintptr_t main, uintptr_t m, uintptr_t z, uint32_t index) {
    ((void (*)(void *, uint32_t))(main + RACE_CAM))((void *)m, index);
    mk8_v3_resume_spectator(z);
}

/* 1. Called by mk8_hook_v22_race at 0x87CF9C with w0 = w8, the human count [x0 + 0x184] of race state 1. */
EXPORT void mk8_v22_race(uint32_t n) {
    mk8_v22_block *b = block();
    uintptr_t main, r, m, data, z4, z5;
    uint32_t count, cap, mask;
    b->race_calls++;
    b->race_n[n < 7 ? n : 7]++;
    b->race_last_n = n;
    if (!mk8_v22_on) {
        race_skip(b, MK8_V22_RS_OFF);
        return;
    }
    if (n - 5u > 2u) {   /* 5..7; seven also has a spare spectator cell */
        race_skip(b, MK8_V22_RS_RANGE);
        return;
    }
    main = main_base();
    r = root(main);
    if (!r) {
        race_skip(b, MK8_V22_RS_ROOT);
        return;
    }
    m = director(main, r);
    if (!m) {
        race_skip(b, MK8_V22_RS_CHAIN);
        return;
    }
    count = u32_at(m, 0x38);
    cap = u32_at(m, 0x3C);
    data = ptr_at(m, 0x40);
    b->race_m = m;
    b->race_m_count = count;
    if (count > cap || cap > 16 || !ok(data)) {
        race_skip(b, MK8_V22_RS_SHAPE);
        return;
    }
    if (count < 6) {
        race_skip(b, MK8_V22_RS_COUNT);
        return;
    }
    if (n == 7) {
        if (count <= n || z_check(main, ptr_at(data, n * 8), n)) {
            race_skip(b, MK8_V22_RS_Z);
            return;
        }
        start_spectator(main, m, ptr_at(data, n * 8), n);
        b->race_applied++;
        b->spec_calls++;
        return;
    }
    z4 = ptr_at(data, 4 * 8);
    z5 = ptr_at(data, 5 * 8);
    mask = z_check(main, z4, 4) | (z_check(main, z5, 5) << 3);
    b->race_z_fail = mask;
    if (mask) {
        race_skip(b, MK8_V22_RS_Z);
        return;
    }
    b->race_applied++;
    target(z4, 4);
    b->z4_writes++;
    if (n == 5) {
        /* count >= 6 checked above, so 0x7E5320 finds Z_5 */
        start_spectator(main, m, z5, 5);
        b->spec_calls++;
    } else {
        target(z5, 5);
        b->z5_writes++;
    }
    z_state(b, z4, 0);
    z_state(b, z5, 1);
}

static void frame_skip(mk8_v22_block *b, uint32_t reason) {
    b->frame_skips[reason]++;
    b->frame_last_skip = reason + 1;
}

/* Records 4..count-1 of the race render owner get record 3's LOD scale (the RLM per-frame writer 0x3CC8AC stores it for
 * records 0..3 only; it depends on the field of view alone, which V2.0 copies from P4). */
static void lod(mk8_v22_block *b, uintptr_t r, uintptr_t rlm) {
    uintptr_t p = race_p(r), g, owner, records;
    uint32_t count, value, i;
    g = p ? ptr_at(p, 0x1A0) : 0;
    if (!ok(g)) {
        b->lod_skips[MK8_V22_LS_G]++;
        return;
    }
    if (ptr_at(g, 0x420) != rlm) {
        b->lod_skips[MK8_V22_LS_G_RLM]++;
        return;
    }
    owner = ptr_at(g, 0x298);
    records = ok(owner) ? ptr_at(owner, 0xF8) : 0;
    if (!ok(records)) {
        b->lod_skips[MK8_V22_LS_OWNER]++;
        return;
    }
    count = u32_at(owner, 0xF0);
    if (count < 5 || count > 16) {
        b->lod_skips[MK8_V22_LS_RECORDS]++;
        return;
    }
    value = u32_at(records + 3 * 0x3E0u, 0x3A8);
    for (i = 4; i < count; ++i) {
        set_u32(records + i * 0x3E0u, 0x3A8, value);
    }
    b->lod_records = count - 4;
    b->lod_last = value;
    b->lod_copies++;
}

/* 3. Read-only: the race render owner's record count and the model factory's view byte. */
static void diagnose(mk8_v22_block *b, uintptr_t main) {
    uintptr_t p, g, owner, factory;
    uint32_t count, view;
    if (mk8_c12_v2_on != 1) return;
    b->diag_frames++;
    p = race_p(root(main));
    g = p ? ptr_at(p, 0x1A0) : 0;
    if (!ok(g)) {
        b->diag_fail[MK8_V22_DF_G]++;
        return;
    }
    owner = ptr_at(g, 0x298);
    b->diag_owner = owner;
    if (!ok(owner)) {
        b->diag_fail[MK8_V22_DF_OWNER]++;
        b->diag_owner_count = NONE;
        return;
    }
    count = u32_at(owner, 0xF0);
    b->diag_owner_count = count;
    if (count > b->diag_owner_count_max) {
        b->diag_owner_count_max = count;
    }
    factory = ptr_at(owner, 0x5660);
    b->diag_factory = factory;
    view = ok(factory) ? u8_at(factory, 0x9A) : NONE;
    if (view == NONE) {
        b->diag_fail[MK8_V22_DF_FACTORY]++;
    }
    if (b->diag_frames > 1 && view != b->diag_view_byte) {
        b->diag_view_changes++;
    }
    b->diag_view_byte = view;
}

static void frame_work(uintptr_t main, uintptr_t rlm) {
    mk8_v22_block *b = block();
    uintptr_t r, m, data, z4, z5;
    uint32_t humans, count, cap;
    b->frame_calls++;
    diagnose(b, main);
    if (!mk8_v22_on) {
        frame_skip(b, MK8_V22_FS_OFF);
        return;
    }
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        frame_skip(b, MK8_V22_FS_RLM);
        return;
    }
    r = root(main);
    humans = kind0_humans(r);
    if (humans == NONE) {
        frame_skip(b, MK8_V22_FS_ROOT);
        return;
    }
    b->frame_last_humans = humans;
    if (humans - 5u > 3u) {   /* 5..8 (m5-v73) */
        frame_skip(b, MK8_V22_FS_HUMANS);
        return;
    }
    m = director(main, r);
    if (!m) {
        frame_skip(b, MK8_V22_FS_CHAIN);
        return;
    }
    count = u32_at(m, 0x38);
    cap = u32_at(m, 0x3C);
    data = ptr_at(m, 0x40);
    if (count > cap || cap > 16 || !ok(data)) {
        frame_skip(b, MK8_V22_FS_SHAPE);
        return;
    }
    if (count < 6) {
        frame_skip(b, MK8_V22_FS_COUNT);
        return;
    }
    z4 = ptr_at(data, 4 * 8);
    if (z_check(main, z4, 4)) {
        frame_skip(b, MK8_V22_FS_Z);
        return;
    }
    b->frame_work++;
    if (u32_at(z4, 0xF0) == NONE) {
        target(z4, 4);
        b->retargets++;
    }
    z_state(b, z4, 0);
    z5 = ptr_at(data, 5 * 8);
    if (!z_check(main, z5, 5)) {
        z_state(b, z5, 1);
    }
    lod(b, r, rlm);
}

/* With mk8_v22_on: V2.1's once-per-M key (mk8_v21.spec_m) is set to the current M before V2.1 runs, so V2.1 does not make
 * its early 0x7E5320(M, 5) (a new M clears the key in V2.1's M init hook; the key is rewritten every frame). */
static void suppress_v21_race_cam(uintptr_t main) {
    uintptr_t r = root(main), m;
    volatile uint64_t *key = (volatile uint64_t *)(mk8_v21 + MK8_V22_V21_SPEC_M_OFFSET);
    if (!r) return;
    m = director(main, r);
    if (!m || *key == m) return;
    *key = m;
    block()->v21_spec_suppressed++;
}

/* 2. The last link of the frame-hook chain: V2.1's frame helper (V2.0, then V2.1), then V2.2's work. */
EXPORT void mk8_v22_frame(void *rlm_pointer) {
    uintptr_t main = main_base();
    if (mk8_v22_on) {
        suppress_v21_race_cam(main);
    }
    mk8_v21_frame(rlm_pointer);
    frame_work(main, (uintptr_t)rlm_pointer);
}
