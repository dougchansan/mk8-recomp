/* SPDX-License-Identifier: MIT */
/* V3-view6: the sixth cell (bottom right of the 3x2 grid) of a five- or six-player race, on layer 0 ("3D Back"): player 6's
 * own camera with six players, the race cam with five. Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, run m5-v71, six players on rig 1). With V2.0/V2.1/V2.2 on, five views drew (P1..P4 on layers 2..5, P5 on
 * layer 11 through V2.0 and V3-view5) and the sixth cell was the white spare cell. The race render owner already had six
 * records (V2c gives it one per human) and record 5 was free (phase -1). Layer 0 is a race view layer like the others: the
 * same class (vtable main + 0x12B5FB8), display bytes 00/FF, its camera a sead::LookAtCamera at RLM + 0x838 and its region
 * RLM + 0x5F8 (3D Back, created by 0x3CA594..0x3CA684). Natively it is only bound to a render owner in TurboMenu mode
 * (0x3C6B38 calls 0x3CCCA4 there), so in a race it stays unbound (owner 0, slot -1) and inactive (flags 0x4C0).
 *
 * What it does. The link wraps mk8_v3f_camera (--wrap), so V3-view5's unchanged stub at 0x3C46F0 reaches
 * __wrap_mk8_v3f_camera(RLM, G), which runs V3-view5 and then this. With V2.0 on, the race layout (2) at scale 1.0 (or the pause 0.05, m5-v88), six
 * kind-0 humans and every object checked:
 *  - once per race: when layer 0 has no owner, 0x3CCCA4(RLM, [G + 0x298]) binds the 3D Back list to the race render owner
 *    (0x69DB80: the first free owner record, here record 5, as slot [D + 0x1088]);
 *  - every frame: racer 5's camera block (as V3-view5 does for racer 4) into layer 0's camera, its view matrix rebuilt
 *    with doUpdateMatrix 0x62A094 and the field of view set into region r5 (0x62C45C); r5 gets layer 11's region r7 data
 *    (+0x10..+0xBF, the aspect of a 426 / 428 x 360 cell) and its dirty byte; layer 0 gets cell 6's rect (854, 0, 1280,
 *    360) and bounds A, layer 5's +0xDE4 bit 2, and the active then visible bits (0x6757D0, 0x675834) as V2.0 does for layer
 *    11. These are re-asserted each frame because the rect writers' follow-up 0x3CCD98 resets layer 0 to full screen and
 *    hidden at every layout event.
 *
 * Five players (the race cam, as Switch 2's five-player screen has in its sixth cell): V2.1/V2.2 already make view director
 * Z_5 a spectator (0x7E5320(M, 5)). The render owner gets a sixth record and layer 0 uses its private LookAtCamera.
 * Copy Z_5's computed matrix into that camera so it does not share Player 1's four-slot camera sink.
 * Seven players use the same path with Z_7 and layer 15. The camera is selected after the native race-state handler
 * enables the spectator.
 * M = [[X + 0x1B0] + 0x228] (vptr main + 0x11B8DB0), Z array [M + 0x40], count [M + 0x38], Z_k vptr main + 0x11B8D50.
 *
 * Seven and eight players (m5-v73): the Switch 2 grid is 4x2 (320 x 360 cells), P1..P4 on top, P5..P8 below. The view
 * modules accept five to eight humans and act as for six, so P5 is on layer 11 and P6 on layer 0 as above; then:
 *  - mk8_v3g_geometry, chained behind V3-stands' wrap of C12's hooks A/B (llvm-objcopy --redefine-sym in v3_stands.o),
 *    rewrites the layout-2 geometry entries 4..7 after V1 to the top row, so the rect writer 0x3CCF24 gives layers 2..5
 *    those cells and their regions the 320 / 360 aspect;
 *  - every frame layer 11 gets cell 5 (0, 0, 320, 360) and its region r7 that aspect (V2.0 writes the 3x2 fifth cell
 *    first, at hook C, which runs before this), and layer 0 gets cell 6 (320, 0, 640, 360).
 * V3-view78 draws cells 7 and 8.
 *
 * FP code (the field of view is a float argument), reached only from the V3-view5 stub on a call boundary; no literal
 * constants (the cell's float bits are immediates written one word at a time). Switch (BSS): mk8_v3g_off (1 = layer 0 is
 * left native). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3G_MAGIC UINT64_C(0x4d4b385633565736) /* "MK8V3VW6" */
#define CAMERA_VT 0x12b0d40u                   /* sead::LookAtCamera vptr */
#define LAYER_VT 0x12b5fb8u                    /* race view layer class (layers 0, 2..5, 11) */
#define BLOCK_VT 0x11b9c50u                    /* a racer's camera block vptr */
#define BLOCK_OFF 0x300448u                    /* the block inside [racer + 0x48] */
#define M_VPTR 0x11b8db0u                      /* the race camera director M */
#define Z_VPTR 0x11b8d50u                      /* a view director Z */

/* refusal reasons (skips[] index) */
#define GS_OFF 0      /* the switch, or V2.0 off */
#define GS_RLM 1      /* RLM unusable, not the race layout, or [RLM + 0xBE0] neither 1.0 nor the pause 0.05 */
#define GS_HUMANS 2   /* not five to eight kind-0 humans (five only with the race cam) */
#define GS_LAYER 3    /* layer 0 or 11 missing or not a race view layer */
#define GS_BIND 4     /* layer 0 still has no owner after the bind */
#define GS_BLOCK 5    /* racer 5's camera block (six) or Z_5's camera (five) unreachable or not one */
#define GS_CAMERA 6   /* layer 0's camera is not a LookAtCamera */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t last_skip;      /* 0x0C 1 + GS_* of the latest refusal (0: the latest call wrote) */
    uint64_t calls;          /* 0x10 */
    uint64_t writes;         /* 0x18 frames layer 0 showed player 6's camera */
    uint64_t skips[7];       /* 0x20 by GS_* */
    uint64_t binds;          /* 0x58 0x3CCCA4 calls */
    int32_t slot;            /* 0x60 layer 0's owner slot after the latest bind */
    uint32_t flags;          /* 0x64 layer 0's u16 +0x78 after the latest write */
    uint64_t block;          /* 0x68 racer 5's camera block, or Z_5's camera, at the latest write */
    uint32_t humans;         /* 0x70 at the latest call */
    uint32_t counts_widened; /* 0x74 owner counts turned from 5 into 6 */
    uint64_t race_cam;       /* 0x78 frames layer 0 showed Z_5 (five players) */
    uint64_t grid;           /* 0x80 frames layers 11 and 0 got the 4x2 cells 5 and 6 (seven or eight players) */
    uint64_t geo_writes;     /* 0x88 layout-2 geometry entries 4..7 rewritten to the 4x2 top row */
} mk8_v3g_block;
_Static_assert(sizeof(mk8_v3g_block) == 0x90, "mk8_v3g size");

EXPORT mk8_v3g_block mk8_v3g;
EXPORT volatile uint32_t mk8_v3g_off;
EXPORT volatile uint32_t mk8_v3g_race_cam_off;   /* 1 = leave the odd-player spectator layer disabled */

/* hidden: with -fno-plt a default-visibility external reference would go through a GOT slot, which nothing relocates here */
extern volatile uint32_t mk8_c12_v2_on __attribute__((visibility("hidden")));
extern volatile uint32_t mk8_c12_v1_off __attribute__((visibility("hidden")));
extern void __real_mk8_c12_geometry(void *rlm, uint32_t hook) __attribute__((visibility("hidden")));
extern void mk8_v3e_frame(uintptr_t rlm, uintptr_t g) __attribute__((visibility("hidden")));
extern void mk8_v3e_hide(void) __attribute__((visibility("hidden")));
extern void __real_mk8_v3f_camera(uintptr_t rlm, uintptr_t g) __attribute__((visibility("hidden")));
extern uint32_t __real_mk8_c12_owner_count(void *g, void *mode) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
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

/* A bottom-row cell (y 0..360) from x0 to x1 into layer D's rect and bounds A (float bits). */
static void bottom_cell(uintptr_t d, uint32_t x0, uint32_t x1) {
    uint32_t k;
    put_u32(d, 0x30, x0);
    put_u32(d, 0x34, 0);
    put_u32(d, 0x38, x1);
    put_u32(d, 0x3c, 0x43b40000u);
    for (k = 0; k < 0x10; k += 4) {
        put_u32(d, 0x50 + k, u32_at(d, 0x30 + k));                      /* bounds A = the rect */
    }
    put_u32(d, 0x60, u32_at(d, 0x40));
}

static mk8_v3g_block *block(void) {
    mk8_v3g_block *b = &mk8_v3g;
    if (b->magic != V3G_MAGIC) {
        b->magic = V3G_MAGIC;
        b->version = 1;
    }
    return b;
}

static void skip(mk8_v3g_block *b, uint32_t reason) {
    b->skips[reason]++;
    b->last_skip = reason + 1;
}

/* R = [[main + 0x12FC388]]; the race settings' kind-0 human count u32 [S + 0x188], S = [[[R + 0x28] + 0x248] + 0x10]. */
static uint32_t humans(uintptr_t r) {
    uintptr_t p = ok(r) ? ptr_at(r, 0x28) : 0;
    if (!ok(p) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0xffffffffu;
    }
    return u32_at(p, 0x188);
}

/* Racer i's camera block (V3-view5's chain): X = [[R + 0x20] + 8] (live with bit 2 of u8 [X + 0x180]), Y = [X + 0x1B0], the
 * racer table [Y + 0x238], racer i = [tbl + 0x50 + 8 i], the block = [racer + 0x48] + 0x300448. 0 when any link fails. */
#include "v3_rear_camera.h"

static uintptr_t camera_block(uintptr_t r, uint32_t i) {
    uintptr_t x = ok(r) ? ptr_at(r, 0x20) : 0, y, tbl, racer, q;
    if (!ok(x) || !ok(x = ptr_at(x, 8)) || !(u8_at(x, 0x180) & 4) || !ok(y = ptr_at(x, 0x1b0)) || !ok(tbl = ptr_at(y, 0x238))
        || !ok(racer = ptr_at(tbl, 0x50 + 8 * i)) || !ok(q = ptr_at(racer, 0x48))) {
        return 0;
    }
    return q + BLOCK_OFF;
}

/* Copy the odd-player director into a private layer camera. X = [[R + 0x20] + 8], M = [[X + 0x1B0] + 0x228]. */
extern void mk8_v3_resume_spectator(uintptr_t) __attribute__((visibility("hidden")));

EXPORT uintptr_t mk8_v3_spectator_camera(uintptr_t r, uint32_t index, uint32_t active, uintptr_t cam, float *fov) {
    const uintptr_t main = main_base();
    uintptr_t x = ok(r) ? ptr_at(r, 0x20) : 0, y, m, data, z;
    if (!ok(x) || !ok(x = ptr_at(x, 8)) || !(u8_at(x, 0x180) & 4) || !ok(y = ptr_at(x, 0x1b0)) || !ok(m = ptr_at(y, 0x228))
        || ptr_at(m, 0) != main + M_VPTR || u32_at(m, 0x38) <= index || u32_at(m, 0x38) > u32_at(m, 0x3c) || !ok(data = ptr_at(m, 0x40))
        || !ok(z = ptr_at(data, index * 8)) || ptr_at(z, 0) != main + Z_VPTR || u32_at(z, 8) != index || !u8_at(z, 0xf4) || !ok(cam) || ptr_at(cam, 0) != main + CAMERA_VT) {
        return 0;
    }
    if (active) mk8_v3_resume_spectator(z);
    /* The director calculates a 3x4 view matrix at +0x68. Its old public
     * camera is populated through the four-slot sink, which we bypass. */
    for (uint32_t i = 0; i < 0x30; i += 4) {
        put_u32(cam, 8 + i, u32_at(z, 0x68 + i));
    }
    const uintptr_t projection = ptr_at(z, 0x28);
    const float angle = ok(projection) ? *(const volatile float *)(projection + 0xa0) : 0.0f;
    *fov = angle > 0.0f && angle < 3.141593f ? angle : 0.0f;
    return cam;
}

/* 1 when the game's own race views (layers 2..5, players 1 to 4) are bound to this owner. The other layers must be bound after
 * them. A layer takes the owner's first free record, and that number is its view number everywhere else: the course clip
 * manager hides track sections in views 0..3 by the lap position of players 1 to 4 and leaves the higher views whole.
 * Bound first, the added layers took records 0..2 (MEASURED, native build, seven players: the race cam had record 2 and
 * player 1 record 3), so they lost the road wherever player 1, 2 or 3 could not see it, and player 1 had player 4's. */
EXPORT uint32_t mk8_v3_native_views_bound(uintptr_t layers, uintptr_t owner) {
    if (!ok(layers) || !ok(owner)) {
        return 0;
    }
    for (uint32_t i = 2; i <= 5; ++i) {
        const uintptr_t d = ptr_at(layers, 8 * i);
        if (!ok(d) || ptr_at(d, 0x1020) != owner) {
            return 0;
        }
    }
    return 1;
}

static void view6(mk8_v3g_block *b, uintptr_t rlm, uintptr_t g) {
    uintptr_t main = main_base(), r, lt, arr, d0, d11, d5, blk, cam, owner;
    uint32_t k, type, n;
    if (mk8_v3g_off || !mk8_c12_v2_on) {
        skip(b, GS_OFF);
        return;
    }
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm || u32_at(rlm, 0xbd8) != 2
        || (u32_at(rlm, 0xbe0) != 0x3f800000u && u32_at(rlm, 0xbe0) != 0x3d4ccccdu)) {  /* 1.0, or 0.05 while paused */
        skip(b, GS_RLM);
        return;
    }
    r = ptr_at(main, 0x12fc388);
    r = ok(r) ? ptr_at(r, 0) : 0;
    n = humans(r);
    b->humans = n;
    if (n - 5u > 3u || (n == 5 && mk8_v3g_race_cam_off)) {
        skip(b, GS_HUMANS);
        return;
    }
    lt = ptr_at(main, 0x12fb5e0);
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(lt) || u32_at(lt, 0x40) < 12 || !ok(arr = ptr_at(lt, 0x48)) || !ok(d0 = ptr_at(arr, 0)) || !ok(d5 = ptr_at(arr, 8 * 5))
        || !ok(d11 = ptr_at(arr, 8 * 11)) || ptr_at(d0, 0) != main + LAYER_VT || ptr_at(d11, 0) != main + LAYER_VT
        || ptr_at(d0, 0x70) != rlm + 0x5f8) {
        skip(b, GS_LAYER);
        return;
    }
    if (!(*(const volatile uint16_t *)(d5 + 0x78) & 1u)) {   /* native views hidden (quit teardown, see c12_view5.c): do not show layer 0 */
        skip(b, GS_RLM);
        return;
    }
    owner = ok(g) ? ptr_at(g, 0x298) : 0;
    if (!ptr_at(d0, 0x1020) && mk8_v3_native_views_bound(arr, owner)) {
        NATIVE(void (*)(uintptr_t, uintptr_t), 0x3ccca4)(rlm, owner);      /* bind the 3D Back list to the render owner */
        b->binds++;
        b->slot = (int8_t)u8_at(d0, 0x1088);
    }
    if (!ptr_at(d0, 0x1020)) {
        skip(b, GS_BIND);
        return;
    }
    if (n >= 7) {                                                        /* 4x2: P5 in cell 5, before r7 is copied */
        bottom_cell(d11, 0, 0x43a00000u);                                /* (0, 0, 320, 360) */
        put_u32(rlm + 0x778, 0xb0, 0x3f638e39u);                         /* aspect 320 / 360 */
        *(volatile uint8_t *)(rlm + 0x778 + 8) = 1;
        b->grid++;
    }
    if (n == 5) {                                                        /* the race cam: Z_5's own camera */
        float fov;
        blk = mk8_v3_spectator_camera(r, 5, u32_at(rlm, 0xbe0) == 0x3f800000u, rlm + 0x838, &fov);
        if (!blk) {
            skip(b, GS_BLOCK);
            return;
        }
        *(volatile uintptr_t *)(d0 + 0x68) = blk;
        for (k = 0x10; k < 0xc0; k += 4) {
            put_u32(rlm + 0x5f8, k, u32_at(rlm + 0x778, k));              /* layer 11's region data (cell size, fov) */
        }
        if (fov > 0.0f) NATIVE(void (*)(uintptr_t, float), 0x62c45c)(rlm + 0x5f8, fov);
        b->race_cam++;
    } else {                                                             /* player 6's own camera */
        blk = camera_block(r, 5);
        type = blk ? u32_at(blk, 8) : 0;
        if (!blk || ptr_at(blk, 0) != main + BLOCK_VT || type - 1u > 1u) {
            skip(b, GS_BLOCK);
            return;
        }
        blk = rear_camera_block(main, blk, 5);
        cam = rlm + 0x838;
        if (ptr_at(cam, 0) != main + CAMERA_VT) {
            skip(b, GS_CAMERA);
            return;
        }
        *(volatile uintptr_t *)(d0 + 0x68) = cam;
        for (k = 0; k < 9; ++k) {
            put_u32(cam, 0x38 + 4 * k, u32_at(blk, 0xc + 4 * k));       /* position, look-at, up */
        }
        NATIVE(void (*)(uintptr_t, uintptr_t), 0x62a094)(cam, cam + 8);  /* LookAtCamera::doUpdateMatrix */
        for (k = 0x10; k < 0xc0; k += 4) {
            put_u32(rlm + 0x5f8, k, u32_at(rlm + 0x778, k));              /* layer 11's region data (cell size) */
        }
        NATIVE(void (*)(uintptr_t, float), 0x62c45c)(rlm + 0x5f8, *(const volatile float *)(blk + 0x30));
    }
    *(volatile uint8_t *)(rlm + 0x5f8 + 8) = 1;
    if (n >= 7) {
        bottom_cell(d0, 0x43a00000u, 0x44200000u);                       /* cell 6 of 4x2 = (320, 0, 640, 360) */
    } else {
        bottom_cell(d0, 0x44558000u, 0x44a00000u);                       /* cell 6 of 3x2 = (854, 0, 1280, 360) */
    }
    put_u32(d0, 0xde4, (u32_at(d0, 0xde4) & ~4u) | (u32_at(d5, 0xde4) & 4u));
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(d0, 1);              /* active */
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(d0, 1);              /* visible */
    b->flags = *(const volatile uint16_t *)(d0 + 0x78);
    b->block = blk;
    b->writes++;
    b->last_skip = 0;
}

EXPORT void __wrap_mk8_v3f_camera(uintptr_t rlm, uintptr_t g) {
    mk8_v3g_block *b;
    __real_mk8_v3f_camera(rlm, g);
    b = block();
    b->calls++;
    view6(b, rlm, g);
    mk8_v3e_frame(rlm, g);   /* V3-view78: P7 and P8 on layers 14 and 15 */
}

/* The link wraps V2c's owner-record count (mk8_c12_owner_count, called by its stub at 0x3C49C4): five and seven humans get one
 * additional record for the spectator layer. Every other count is V2c's own. */
EXPORT uint32_t __wrap_mk8_c12_owner_count(void *g, void *mode) {
    uint32_t n = __real_mk8_c12_owner_count(g, mode);
    if ((n == 5 || n == 7) && !mk8_v3g_off && !mk8_v3g_race_cam_off && mk8_c12_v2_on) {
        block()->counts_widened++;
        ++n;
    }
    return n;
}

/* Reached as V3-stands' __real_mk8_c12_geometry (C12's hooks A/B, before the rect writer): C12 V1 first (3x2 for five to
 * eight humans), then, for seven or eight, the layout-2 entries 4..7 (RLM + 0xA78, x0 y0 x1 y1, y-up) become the 4x2 top
 * row (320 e, 360, 320 (e + 1), 720). Only at scale 1.0 and with V1 and V2.0 on, as the frame part needs. */
/* Hides a constant from the optimizer, so the cell floats stay immediates instead of becoming a .rodata table. */
static inline uint32_t opaque(uint32_t value) {
    __asm__("" : "+r"(value));
    return value;
}

/* Geometry entry e of the top row: (x0, 360, x1, 720) as float bits. */
static void top_entry(uintptr_t rlm, uint32_t e, uint32_t x0, uint32_t x1) {
    put_u32(rlm, 0xa78 + 16 * e, opaque(x0));
    put_u32(rlm, 0xa7c + 16 * e, opaque(0x43b40000u));                   /* 360 */
    put_u32(rlm, 0xa80 + 16 * e, opaque(x1));
    put_u32(rlm, 0xa84 + 16 * e, opaque(0x44340000u));                   /* 720 */
}

/* The game's own layout-2 entries 4..7. The table outlives the race and the game fills it only once, so without this a race
 * of two to four players after one of five to eight kept the larger grid's cells (seen live: four views in the top row).
 * Saved before the first write, put back at the first layout event with one to four humans.
 * V3-stands saves and restores the same table's entries 8..11 (measured, m5-v52), so the two never overlap. */
static uint32_t race_cells[16];
static uint32_t race_cells_saved;

static void keep_race_cells(uintptr_t rlm, uint32_t n) {
    uint32_t k;
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        return;
    }
    if (n - 5u <= 3u) {
        if (!race_cells_saved && u32_at(rlm, 0xbd8) == 2) {
            for (k = 0; k < 16; ++k) {
                race_cells[k] = u32_at(rlm, 0xa78 + 4 * k);
            }
            race_cells_saved = 1;
        }
    } else if (n - 1u <= 3u && race_cells_saved) {
        for (k = 0; k < 16; ++k) {
            put_u32(rlm, 0xa78 + 4 * k, race_cells[k]);
        }
        race_cells_saved = 0;
    }
}

EXPORT void mk8_v3g_geometry(void *rlm_pointer, uint32_t hook) {
    uintptr_t rlm = (uintptr_t)rlm_pointer, main = main_base(), r;
    uint32_t n;
    r = ptr_at(main, 0x12fc388);
    n = humans(ok(r) ? ptr_at(r, 0) : 0);
    keep_race_cells(rlm, n);
    __real_mk8_c12_geometry(rlm_pointer, hook);
    mk8_v3e_hide();          /* a layout event: V3-view78's layers go hidden until its next frame shows them */
    if (mk8_v3g_off || mk8_c12_v1_off || !mk8_c12_v2_on || !ok(rlm) || ptr_at(rlm, 0x18) != rlm || u32_at(rlm, 0xbd8) != 2
        || u32_at(rlm, 0xbdc) != 0x3f800000u) {
        return;
    }
    if (n - 7u > 1u) {
        return;
    }
    top_entry(rlm, 0, 0, 0x43a00000u);                                  /* 0..320 */
    top_entry(rlm, 1, 0x43a00000u, 0x44200000u);                        /* 320..640 */
    top_entry(rlm, 2, 0x44200000u, 0x44700000u);                        /* 640..960 */
    top_entry(rlm, 3, 0x44700000u, 0x44a00000u);                        /* 960..1280 */
    block()->geo_writes++;
}
