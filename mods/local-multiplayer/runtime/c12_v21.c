// SPDX-License-Identifier: MIT
/* C12 V2.1: the view directors Z of the race camera director M. Linked after V2c (c12_v2c.o), so every earlier text entry
 * keeps its module offset.
 *
 * Why. The race cameras are the view directors Z held by a camera director M (count u32 [M + 0x38], capacity u32 [M + 0x3C],
 * array [M + 0x40]); each Z owns a camera at Z + 0x30 ([Z + 0x20] points at it) and by default targets the racer of its own
 * index k ([Z + 8]). The M init 0xCEDC4 creates exactly four: the native instruction at 0xCEE50 is the capacity it passes to 0x60B930,
 * and the loop 0xCEE6C..0xCEEB4 makes one Z per unit of capacity (the Switch 2 build passes 8). The stock three-player race
 * turns the spare fourth view into a race cam with 0x7E5320(M, 3) at race state 1: Z_3's spectator flag [Z + 0xF4] = 1, then
 * Z->vtbl[0x48](Z, 0) picks the leader. With six directors, Z_4 is P5's own chase camera (target racer 4 by default) and Z_5
 * the race cam of the Switch 2 five-player screen.
 *
 * Three parts; 1 and 3 do nothing while mk8_v21_on == 0 (module BSS, 0 at load):
 *   1. mk8_v21_zcount(M), called by the stub mk8_hook_v21_count (c12_v21_hooks.S) in place of the native instruction: 6 when the switch
 *      is on and the kind-0 human count is 5..6, else the native 4. It never writes game memory. The switch is read when the
 *      race creates M, so it only takes effect if written before a race loads.
 *   2. the 0x7F843C entry stub (assembly only): k >= 5 returns without writing, below 5 the native runs (see the stub). It
 *      ignores the switch on purpose: an M made with six directors keeps them when the switch goes back to 0, and natively
 *      (four directors, k = [Z + 8] < 4) it only ever sees k < 5, where it is the native function.
 *   3. mk8_v21_frame(RLM), the last link of the frame-hook chain: the V2c interlock wrapper calls it where it called the V2.0
 *      helper (build.py renames that one reference of c12_v2c.o, `__real_mk8_c12_frame` -> mk8_v21_frame), and it calls the
 *      V2.0 helper itself (`__real_mk8_c12_frame`, resolved by the existing --wrap=mk8_c12_frame) before its own work. So the
 *      unchanged hook C stub reaches V2c, V2c's interlock decides, V2.0 runs, then V2.1; a frame V2c refuses reaches neither.
 *      With mk8_v21_on, the c12 guard (RLM self pointer, layout 2), exactly five kind-0 humans and M resolving with six or
 *      more view directors whose Z_4 and Z_5 pass their checks, it does once per M (a) 0x7E5320(M, 5), and every frame
 *      (b) layer 11's camera from Z_4 or Z_5 (mk8_v21_src 1 or 2), (c) record 4's LOD scale from record 3, (d) the E1 bisect
 *      (mk8_v21_novisible: layer 11 hidden again after V2.0 showed it, so only the active bit remains).
 *
 * The finding of M (static, the listing): R = [[main + 0x12FC388]] (the first two links of the human-count chain), X =
 * [[R + 0x20] + 8] valid only if bit 2 of u8 [X + 0x180] is set (0x7F7AC0), Y = [X + 0x1B0] and M = [Y + 0x228] (the race
 * state code 0x87CFAC..0x87D0D4 that calls 0x7E5320(M, 3)). M's vptr is main + 0x11B8DB0 (the ctor 0xCED8C stores [GOT
 * 0x12FCDB0] + 0x10; its vtable is the only one holding 0xCEDC4), a Z's main + 0x11B8D50 (the ctor 0xCC644 stores [GOT
 * 0x12FCD90] + 0x10). 0x7E528C (setViewTarget) clamps k >= 5 to ctx record 0 and is never called here.
 *
 * Compiled with -mgeneral-regs-only: the count stub saves x0..x18 and NZCV around mk8_v21_zcount, so the helper must not
 * touch the SIMD registers either. The telemetry block mk8_v21 and the switches are module BSS. */
#include <stddef.h>
#include <stdint.h>
#include "c12_v21_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V21_MAGIC UINT64_C(0x4d4b385632315a43) /* "MK8V21ZC" */
#define NONE 0xffffffffu
#define M_VPTR UINT64_C(0x11b8db0)      /* main offset of M's vptr (vtable 0x11B8DA0 + 0x10) */
#define Z_VPTR UINT64_C(0x11b8d50)      /* main offset of a Z's vptr (vtable 0x11B8D40 + 0x10) */
#define RACE_CAM UINT64_C(0x7e5320)     /* 0x7E5320(M, k): Z_k becomes a spectator (race) view */
#define VISIBLE UINT64_C(0x675834)      /* 0x675834(D, on): bit 0 of [D + 0x78] */

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t reserved0;
    /* the M init count (0xCEE50) */
    uint64_t zcount_calls;        /* 0x010 */
    uint64_t zcount_applied;      /* 0x018 calls that returned 6 */
    uint64_t zcount_skips[4];     /* 0x020 by reason: switch, humans unreadable, humans outside 5..6, reserved */
    uint64_t zcount_m;            /* 0x040 x19 (M) at the latest call */
    uint32_t zcount_last;         /* 0x048 the count the latest call returned (4 or 6) */
    uint32_t zcount_humans;       /* 0x04C the human count it read (0xFFFFFFFF: unreadable) */
    uint64_t zcount_m_vptr;       /* 0x050 [M] at the latest call (0 if M was unusable) */
    /* the 0x7F843C entry stub (written by the assembly) */
    uint64_t ctxflip_calls[8];    /* 0x058 entries by k for k < 8 */
    uint64_t ctxflip_other;       /* 0x098 entries with k >= 8 (unsigned) */
    uint64_t ctxflip_skipped;     /* 0x0A0 entries with k >= 5 (unsigned): returned without writing */
    uint64_t ctxflip_last_lr;     /* 0x0A8 x30 at the latest entry */
    uint32_t ctxflip_last_k;      /* 0x0B0 w1 at the latest entry */
    uint32_t reserved1;
    /* the frame helper */
    uint64_t frame_calls;         /* 0x0B8 */
    uint64_t frame_work;          /* 0x0C0 frames on which every condition held and (a)..(d) were evaluated */
    uint64_t v20_pass_frames;     /* 0x0C8 frames on which V2.0 made a full pass (mk8_c12.v2_copies advanced) */
    uint64_t frame_skips[10];     /* 0x0D0 by reason, see MK8_V21_FS_* */
    uint64_t chain_fail[8];       /* 0x120 by link, see MK8_V21_CF_* */
    uint32_t last_skip;           /* 0x160 1 + the reason of the latest frame skip (0: none yet) */
    uint32_t last_chain_fail;     /* 0x164 1 + the latest chain failure */
    uint32_t last_humans;         /* 0x168 the kind-0 human count at the latest frame that read it */
    uint32_t x_flags;             /* 0x16C u8 [X + 0x180] at the latest read */
    uint64_t x_ptr;               /* 0x170 */
    uint64_t y_ptr;               /* 0x178 */
    uint64_t m_ptr;               /* 0x180 */
    uint64_t m_vptr;              /* 0x188 */
    uint32_t m_count;             /* 0x190 u32 [M + 0x38] */
    uint32_t m_cap;               /* 0x194 u32 [M + 0x3C] */
    uint64_t m_data;              /* 0x198 [M + 0x40] */
    uint64_t z4;                  /* 0x1A0 [data + 0x20] */
    uint64_t z5;                  /* 0x1A8 [data + 0x28] */
    uint32_t z_fail_mask;         /* 0x1B0 latest Z check failure, see MK8_V21_ZF_* */
    uint32_t reserved2;
    /* per-frame samples, [0] Z_4 and [1] Z_5 */
    uint64_t z_samples;           /* 0x1B8 frames sampled */
    uint32_t z_k[2];              /* 0x1C0 u32 [Z + 0x08] */
    uint32_t z_mode[2];           /* 0x1C8 u32 [Z + 0xE8] */
    uint32_t z_target[2];         /* 0x1D0 u32 [Z + 0xF0], the target racer */
    uint32_t z_spectator[2];      /* 0x1D8 u8 [Z + 0xF4] */
    uint32_t z_cut[2];            /* 0x1E0 u8 [Z + 0xF5] */
    uint32_t z_cam[18];           /* 0x1E8 raw float words [Z + 0x68 .. 0x8B] (camera position, look-at, up), Z_4 then Z_5 */
    uint64_t z_cam_changes[2];    /* 0x230 samples whose nine words differed from the previous sample */
    /* (a) the race cam */
    uint64_t spec_calls;          /* 0x240 0x7E5320(M, 5) calls */
    uint64_t spec_m;              /* 0x248 the M it was applied to (cleared by the M init hook) */
    uint64_t spec_frame;          /* 0x250 frame_calls at the call */
    uint32_t spec_z5_f4;          /* 0x258 u8 [Z_5 + 0xF4] right after the call */
    uint32_t spec_z5_target;      /* 0x25C u32 [Z_5 + 0xF0] right after the call */
    uint32_t spec_z4_target;      /* 0x260 u32 [Z_4 + 0xF0] at the call (recorded, never changed) */
    /* (b) layer 11's camera source */
    uint32_t cam_src_last;        /* 0x264 mk8_v21_src at the latest frame with work */
    uint64_t cam_copies;          /* 0x268 */
    uint64_t cam_mismatch;        /* 0x270 the two camera vptrs differed: nothing copied, V2.0's copy kept */
    uint64_t cam_skip_nopass;     /* 0x278 source 1 or 2 but V2.0 made no pass this frame */
    uint64_t cam_skip_bad;        /* 0x280 source out of range, or [Z + 0x20] unusable */
    uint64_t cam_src_ptr;         /* 0x288 [Z + 0x20] at the latest attempt */
    uint64_t cam_vptr_src;        /* 0x290 [[Z + 0x20]] at the latest compare */
    uint64_t cam_vptr_extra;      /* 0x298 [RLM + 0x8F8] at the latest compare (never written) */
    /* (c) record 4's LOD scale */
    uint64_t lod_copies;          /* 0x2A0 */
    uint64_t lod_skips[4];        /* 0x2A8 by reason, see MK8_V21_LS_* */
    uint32_t lod_last;            /* 0x2C8 the f32 bits copied last */
    uint32_t lod_owner_count;     /* 0x2CC u32 [owner + 0xF0] at the latest read */
    /* (d) the E1 bisect */
    uint64_t nv_hides;            /* 0x2D0 0x675834(D11, 0) calls */
    uint64_t nv_already_hidden;   /* 0x2D8 V2.0 passed but the visible bit was clear */
    uint64_t nv_skip_nopass;      /* 0x2E0 switch on but V2.0 made no pass this frame */
    uint64_t nv_skip_bad;         /* 0x2E8 mk8_c12.shown_d11 unusable or not layer 11 */
    uint64_t nv_d11;              /* 0x2F0 */
    uint32_t nv_flags_before;     /* 0x2F8 u16 [D11 + 0x78] before the hide */
    uint32_t nv_flags_after;      /* 0x2FC u16 [D11 + 0x78] after it */
} mk8_v21_block;

_Static_assert(sizeof(mk8_v21_block) == MK8_V21_BLOCK_SIZE, "v21 block size");
_Static_assert(offsetof(mk8_v21_block, ctxflip_calls) == MK8_V21_CTXFLIP_CALLS_OFFSET, "v21 ctxflip_calls");
_Static_assert(offsetof(mk8_v21_block, ctxflip_other) == MK8_V21_CTXFLIP_OTHER_OFFSET, "v21 ctxflip_other");
_Static_assert(offsetof(mk8_v21_block, ctxflip_skipped) == MK8_V21_CTXFLIP_SKIPPED_OFFSET, "v21 ctxflip_skipped");
_Static_assert(offsetof(mk8_v21_block, ctxflip_last_lr) == MK8_V21_CTXFLIP_LAST_LR_OFFSET, "v21 ctxflip_last_lr");
_Static_assert(offsetof(mk8_v21_block, ctxflip_last_k) == MK8_V21_CTXFLIP_LAST_K_OFFSET, "v21 ctxflip_last_k");
_Static_assert(sizeof(((mk8_v21_block *)0)->zcount_skips) == 8 * MK8_V21_ZS_COUNT, "v21 zcount_skips");
_Static_assert(sizeof(((mk8_v21_block *)0)->frame_skips) == 8 * MK8_V21_FS_COUNT_SLOTS, "v21 frame_skips");
_Static_assert(sizeof(((mk8_v21_block *)0)->chain_fail) == 8 * MK8_V21_CF_COUNT, "v21 chain_fail");
_Static_assert(sizeof(((mk8_v21_block *)0)->lod_skips) == 8 * MK8_V21_LS_COUNT, "v21 lod_skips");
_Static_assert(offsetof(mk8_v21_block, nv_flags_after) == 0x2FC, "v21 last field");

EXPORT mk8_v21_block mk8_v21;
/* Switches, module BSS, all 0 at load. Write from the host (rsp_probe module_switch) at module base + the manifest offset. */
EXPORT volatile uint32_t mk8_v21_on;         /* 0 = V2.1 off (every hook native); 1 = on (write before a race loads) */
EXPORT volatile uint32_t mk8_v21_src;        /* layer 11's camera: 0 = V2.0's copy of P4, 1 = Z_4 (P5's chase cam), 2 = Z_5 */
EXPORT volatile uint32_t mk8_v21_novisible;  /* 1 = bisect E1: hide layer 11 right after V2.0 showed it (active bit only) */

/* The compiled schema: version, block size, then the field offsets in build.py's V21_SPECS order. */
#define VF(f) (uint32_t)offsetof(mk8_v21_block, f)
EXPORT const uint32_t mk8_v21_layout[MK8_V21_LAYOUT_WORDS] = {
    MK8_V21_VERSION, (uint32_t)sizeof(mk8_v21_block),
    VF(magic), VF(version), VF(zcount_calls), VF(zcount_applied), VF(zcount_skips), VF(zcount_m), VF(zcount_last),
    VF(zcount_humans), VF(zcount_m_vptr), VF(ctxflip_calls), VF(ctxflip_other), VF(ctxflip_skipped), VF(ctxflip_last_lr),
    VF(ctxflip_last_k), VF(frame_calls), VF(frame_work), VF(v20_pass_frames), VF(frame_skips), VF(chain_fail),
    VF(last_skip), VF(last_chain_fail), VF(last_humans), VF(x_flags), VF(x_ptr), VF(y_ptr), VF(m_ptr), VF(m_vptr),
    VF(m_count), VF(m_cap), VF(m_data), VF(z4), VF(z5), VF(z_fail_mask), VF(z_samples), VF(z_k), VF(z_mode),
    VF(z_target), VF(z_spectator), VF(z_cut), VF(z_cam), VF(z_cam_changes), VF(spec_calls), VF(spec_m), VF(spec_frame),
    VF(spec_z5_f4), VF(spec_z5_target), VF(spec_z4_target), VF(cam_src_last), VF(cam_copies), VF(cam_mismatch),
    VF(cam_skip_nopass), VF(cam_skip_bad), VF(cam_src_ptr), VF(cam_vptr_src), VF(cam_vptr_extra), VF(lod_copies),
    VF(lod_skips), VF(lod_last), VF(lod_owner_count), VF(nv_hides), VF(nv_already_hidden), VF(nv_skip_nopass),
    VF(nv_skip_bad), VF(nv_d11), VF(nv_flags_before), VF(nv_flags_after),
};

extern volatile uint8_t mk8_c12[];
/* The V2.0 helper mk8_c12_frame (c12_view5.c): --wrap=mk8_c12_frame resolves this name to it. */
extern void __real_mk8_c12_frame(void *rlm) __attribute__((visibility("hidden")));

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

static inline void set_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void set_u64(uintptr_t base, uint32_t offset, uint64_t value) {
    *(volatile uint64_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline uint64_t c12_u64(uint32_t offset) {
    return *(volatile uint64_t *)(mk8_c12 + offset);
}

static mk8_v21_block *block(void) {
    mk8_v21_block *b = &mk8_v21;
    if (b->magic != V21_MAGIC) {
        b->version = MK8_V21_VERSION;
        b->magic = V21_MAGIC;
    }
    return b;
}

/* R = [[main + 0x12FC388]], the root both chains start from (0 if a link is null or unusable). */
static uintptr_t root(uintptr_t main) {
    uintptr_t r = ptr_at(main, 0x12FC388);
    if (!ok(r)) return 0;
    r = ptr_at(r, 0);
    return ok(r) ? r : 0;
}

/* P = [R + 0x28] as 0x7F7AA8 computes it (0 if R is 0 or P unusable). */
static uintptr_t race_p(uintptr_t r) {
    uintptr_t p;
    if (!r) return 0;
    p = ptr_at(r, 0x28);
    return ok(p) ? p : 0;
}

/* The kind-0 human count [S + 0x188], S = [[P + 0x248] + 0x10] (0x87FCE8); NONE if a link is null or unusable. */
static uint32_t kind0_humans(uintptr_t r) {
    uintptr_t p = race_p(r);
    if (!p) return NONE;
    p = ptr_at(p, 0x248);
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0x10);
    if (!ok(p)) return NONE;
    return u32_at(p, 0x188);
}

/* 0 only when the current sequence X = 0x7F7AC0() is readable and is not a Race (type u32 [X + 0x184] != 4, set by the
 * sequence ctor 0x7F6BA0; 6 = the end-of-cup Award "TurboAward"). The session human count [S + 0x188] outlives the last race
 * and mk8_v21_on is only cleared by a later character page, so without this the Award's camera director M also got 6/8
 * view directors where native code builds 4; the end of a 5..8-human cup then crashed in 0xD0C68 (claude-campaign-20261202,
 * crash C). An unreadable chain keeps the previous behaviour; the flag bit 0x7F7AC0 also tests is not needed to read the type. */
static int race_sequence(uintptr_t r) {
    uintptr_t x;
    if (!r) return 1;
    x = ptr_at(r, 0x20);
    if (!ok(x)) return 1;
    x = ptr_at(x, 8);
    return !ok(x) || u32_at(x, 0x184) == 4;
}

/* 1. Called by mk8_hook_v21_count in place of the native instruction at 0xCEE50 (x19 = M, kept by the M init from 0xCEDD4). Returns
 * the capacity of M's view-director array, i.e. how many Z the init makes: 6 with mk8_v21_on and five or six kind-0 humans,
 * eight for seven or eight, else the native 4. One reason per call in zcount_skips (switch, humans unreadable, humans outside 5..8). Reads only; a
 * new M (even at the address of the last race's) clears the once-per-M key of the race cam. */
EXPORT uint32_t mk8_v21_zcount(void *m_pointer) {
    mk8_v21_block *b = block();
    uintptr_t m = (uintptr_t)m_pointer;
    uintptr_t r = root(main_base());
    uint32_t humans = kind0_humans(r), result = 4;
    b->zcount_calls++;
    b->zcount_m = m;
    b->zcount_m_vptr = ok(m) ? ptr_at(m, 0) : 0;
    b->zcount_humans = humans;
    b->spec_m = 0;
    if (!mk8_v21_on) {
        b->zcount_skips[MK8_V21_ZS_SWITCH]++;
    } else if (!race_sequence(r)) {
        b->zcount_skips[MK8_V21_ZS_SEQUENCE]++;
    } else if (humans == NONE) {
        b->zcount_skips[MK8_V21_ZS_UNREADABLE]++;
    } else if (humans - 5u > 3u) {   /* 5..8; seven's spectator is Z_7, eight's opening cameras Z_6 and Z_7 */
        b->zcount_skips[MK8_V21_ZS_RANGE]++;
    } else {
        result = humans >= 7 ? 8 : 6;
        b->zcount_applied++;
    }
    b->zcount_last = result;
    return result;
}

static void frame_skip(mk8_v21_block *b, uint32_t reason) {
    b->frame_skips[reason]++;
    b->last_skip = reason + 1;
}

static uintptr_t chain_fail(mk8_v21_block *b, uint32_t link) {
    b->chain_fail[link]++;
    b->last_chain_fail = link + 1;
    return 0;
}

/* M = [[X + 0x1B0] + 0x228], X = [[R + 0x20] + 8] with bit 2 of u8 [X + 0x180] (0x7F7AC0), checked by its vptr. R is the
 * usable root the human-count guard resolved. */
static uintptr_t director(mk8_v21_block *b, uintptr_t main, uintptr_t r) {
    uintptr_t x, y, m;
    uint32_t flags;
    x = ptr_at(r, 0x20);
    if (!ok(x)) return chain_fail(b, MK8_V21_CF_R20);
    x = ptr_at(x, 8);
    b->x_ptr = x;
    if (!ok(x)) return chain_fail(b, MK8_V21_CF_X);
    flags = u8_at(x, 0x180);
    b->x_flags = flags;
    if (!(flags & 4u)) return chain_fail(b, MK8_V21_CF_XFLAG);
    y = ptr_at(x, 0x1B0);
    b->y_ptr = y;
    if (!ok(y)) return chain_fail(b, MK8_V21_CF_Y);
    m = ptr_at(y, 0x228);
    b->m_ptr = m;
    if (!ok(m)) return chain_fail(b, MK8_V21_CF_M);
    b->m_vptr = ptr_at(m, 0);
    if (b->m_vptr != main + M_VPTR) return chain_fail(b, MK8_V21_CF_MVPTR);
    return m;
}

/* 0, or the failure bits of one Z (pointer, vptr, index) at the Z_4 position; the caller shifts them for Z_5. */
static uint32_t z_check(uintptr_t main, uintptr_t z, uint32_t k) {
    if (!ok(z)) return MK8_V21_ZF_Z4_POINTER;
    if (ptr_at(z, 0) != main + Z_VPTR) return MK8_V21_ZF_Z4_VPTR;
    return u32_at(z, 8) == k ? 0u : MK8_V21_ZF_Z4_INDEX;
}

static void sample(mk8_v21_block *b, uintptr_t z, uint32_t i) {
    uint32_t j, word, changed = 0;
    b->z_k[i] = u32_at(z, 0x08);
    b->z_mode[i] = u32_at(z, 0xE8);
    b->z_target[i] = u32_at(z, 0xF0);
    b->z_spectator[i] = u8_at(z, 0xF4);
    b->z_cut[i] = u8_at(z, 0xF5);
    for (j = 0; j < 9; ++j) {
        word = u32_at(z, 0x68 + 4 * j);
        changed |= word ^ b->z_cam[9 * i + j];
        b->z_cam[9 * i + j] = word;
    }
    if (changed) {
        b->z_cam_changes[i]++;
    }
}

/* (b) Layer 11's camera from Z_4 (src 1) or Z_5 (src 2): the data words +8..+0x58 of [Z + 0x20] over V2.0's copy of P4's,
 * only when V2.0 made its pass this frame and the two cameras have the same vptr; the vptr at +0 is never written. */
static void camera_source(mk8_v21_block *b, uintptr_t rlm, uintptr_t z4, uintptr_t z5, uint32_t v20) {
    uint32_t src = mk8_v21_src, off;
    uintptr_t cam, extra = rlm + 0x8F8;
    b->cam_src_last = src;
    if (!src) return;
    if (src > 2) {
        b->cam_skip_bad++;
        return;
    }
    if (!v20) {
        b->cam_skip_nopass++;
        return;
    }
    cam = ptr_at(src == 1 ? z4 : z5, 0x20);
    b->cam_src_ptr = cam;
    if (!ok(cam)) {
        b->cam_skip_bad++;
        return;
    }
    b->cam_vptr_src = ptr_at(cam, 0);
    b->cam_vptr_extra = ptr_at(extra, 0);
    if (b->cam_vptr_src != b->cam_vptr_extra) {
        b->cam_mismatch++;
        return;
    }
    for (off = 8; off < 0x60; off += 8) {
        set_u64(extra, off, *(const volatile uint64_t *)(cam + off));
    }
    b->cam_copies++;
}

static void lod_skip(mk8_v21_block *b, uint32_t reason) {
    b->lod_skips[reason]++;
}

/* (c) The RLM per-frame writer 0x3CC8AC stores the LOD scale f32 [rec + 0x3A8] for records 0..3 of the race owner only;
 * it depends on the field of view alone, which V2.0 copies from P4, so record 4 (layer 11's) gets record 3's. */
static void lod(mk8_v21_block *b, uintptr_t r, uintptr_t rlm) {
    uintptr_t p = race_p(r), g, owner, records;
    uint32_t count, value;
    g = p ? ptr_at(p, 0x1A0) : 0;
    if (!ok(g)) {
        lod_skip(b, MK8_V21_LS_G);
        return;
    }
    if (ptr_at(g, 0x420) != rlm) {
        lod_skip(b, MK8_V21_LS_G_RLM);
        return;
    }
    owner = ptr_at(g, 0x298);
    records = ok(owner) ? ptr_at(owner, 0xF8) : 0;
    if (!ok(records)) {
        lod_skip(b, MK8_V21_LS_OWNER);
        return;
    }
    count = u32_at(owner, 0xF0);
    b->lod_owner_count = count;
    if (count < 5) {
        lod_skip(b, MK8_V21_LS_RECORDS);
        return;
    }
    value = u32_at(records + 3 * 0x3E0u, 0x3A8);
    set_u32(records + 4 * 0x3E0u, 0x3A8, value);
    b->lod_last = value;
    b->lod_copies++;
}

/* (d) Bisect E1: when V2.0 made its pass this frame (it keeps layer 11 visible and active), hide the layer again with the
 * native 0x675834(D11, 0), so the native layer calc 0x6758E4 runs for it (active bit) but the draw predicate 0x676688,
 * which needs both bits, skips it. */
static void novisible(mk8_v21_block *b, uintptr_t main, uint32_t v20) {
    uintptr_t d11;
    uint32_t flags;
    if (!mk8_v21_novisible) return;
    if (!v20) {
        b->nv_skip_nopass++;
        return;
    }
    d11 = (uintptr_t)c12_u64(MK8_V21_C12_SHOWN_D11_OFFSET);
    b->nv_d11 = d11;
    if (!ok(d11) || u32_at(d11, 0x84) != 11) {
        b->nv_skip_bad++;
        return;
    }
    flags = u16_at(d11, 0x78);
    b->nv_flags_before = flags;
    if (flags & 1u) {
        ((void (*)(void *, uint32_t))(main + VISIBLE))((void *)d11, 0);
        b->nv_hides++;
    } else {
        b->nv_already_hidden++;
    }
    b->nv_flags_after = u16_at(d11, 0x78);
}

static void frame_work(uintptr_t rlm, uint32_t v20) {
    mk8_v21_block *b = block();
    uintptr_t main = main_base(), r, m, data, z4, z5;
    uint32_t humans, count, cap, mask;
    b->frame_calls++;
    if (v20) {
        b->v20_pass_frames++;
    }
    if (!mk8_v21_on) {
        frame_skip(b, MK8_V21_FS_OFF);
        return;
    }
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        frame_skip(b, MK8_V21_FS_RLM);
        return;
    }
    if (u32_at(rlm, 0xBD8) != 2) {
        frame_skip(b, MK8_V21_FS_LAYOUT);
        return;
    }
    r = root(main);
    humans = kind0_humans(r);
    if (humans == NONE) {
        frame_skip(b, MK8_V21_FS_ROOT);
        return;
    }
    b->last_humans = humans;
    if (humans != 5) {
        frame_skip(b, MK8_V21_FS_HUMANS);
        return;
    }
    m = director(b, main, r);
    if (!m) {
        frame_skip(b, MK8_V21_FS_CHAIN);
        return;
    }
    count = u32_at(m, 0x38);
    cap = u32_at(m, 0x3C);
    data = ptr_at(m, 0x40);
    b->m_count = count;
    b->m_cap = cap;
    b->m_data = data;
    if (count > cap || cap > 16 || !ok(data)) {
        frame_skip(b, MK8_V21_FS_SHAPE);
        return;
    }
    if (count < 6) {
        frame_skip(b, MK8_V21_FS_COUNT);
        return;
    }
    z4 = ptr_at(data, 4 * 8);
    z5 = ptr_at(data, 5 * 8);
    b->z4 = z4;
    b->z5 = z5;
    mask = z_check(main, z4, 4) | (z_check(main, z5, 5) << 3);
    b->z_fail_mask = mask;
    if (mask) {
        frame_skip(b, MK8_V21_FS_Z);
        return;
    }
    b->frame_work++;
    sample(b, z4, 0);
    sample(b, z5, 1);
    b->z_samples++;
    /* (a) once per M: Z_5 becomes the race cam, as 0x87D0DC does for Z_3 of a three-player race (count >= 6 checked above,
     * so 0x7E5320 finds Z_5). Z_4 keeps its default target, racer 4 (P5's kart): recorded, never changed. */
    if (b->spec_m != m) {
        b->spec_z4_target = u32_at(z4, 0xF0);
        ((void (*)(void *, uint32_t))(main + RACE_CAM))((void *)m, 5);
        b->spec_m = m;
        b->spec_calls++;
        b->spec_frame = b->frame_calls;
        b->spec_z5_f4 = u8_at(z5, 0xF4);
        b->spec_z5_target = u32_at(z5, 0xF0);
    }
    camera_source(b, rlm, z4, z5, v20);
    lod(b, r, rlm);
    novisible(b, main, v20);
}

/* 3. The last link of the frame-hook chain (see the header): the V2.0 helper first, then V2.1's work. v20 is whether V2.0
 * made a full pass this frame (its v2_copies counter advanced). */
EXPORT void mk8_v21_frame(void *rlm_pointer) {
    uint64_t passes = c12_u64(MK8_V21_C12_V2_COPIES_OFFSET);
    __real_mk8_c12_frame(rlm_pointer);
    frame_work((uintptr_t)rlm_pointer, c12_u64(MK8_V21_C12_V2_COPIES_OFFSET) != passes);
}
