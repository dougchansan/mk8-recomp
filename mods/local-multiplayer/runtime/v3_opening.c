/* SPDX-License-Identifier: MIT */
/* V3-opening: players 5..8 get the race opening players 1..4 have, the camera that swings from the front of the kart to
 * behind it, and the white fade covers views 7 and 8. Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED natively 2026-12-23 with eight players, a picture every quarter second of the opening: views 1..4 swing,
 * views 5..8 sit behind their karts from the first picture, and views 7 and 8 do not fade; the rest is static).
 *  - After the course fly-by the camera director M puts every view director Z in mode 3, the opening (0xCF034). Each Z
 *    takes its racer from the screen context's record of its view, a table of five: Z_4 finds the empty fifth record and
 *    stays idle, Z_5..Z_7 wrap to record 0 and film player 1.
 *  - A Z shows its camera by publishing it to the camera sink, which has four slots; an index above 3 wraps to slot 0,
 *    player 1's. V3-view5, V3-view6 and V3-view78 read the racer's own chase camera and never look at the Zs.
 *  - The fader page (a system page, found by its class) draws on layer 12, before layers 14 and 15 (P7 and P8's views).
 *
 * What it does.
 *  - The link wraps mk8_v3e_frame, the last step of the per-frame view work. When Z_0 enters mode 3 in a race of five to
 *    eight humans, each Z_k of a human k >= 4 gets racer k and starts mode 3 again, once per opening. While Z_k is in
 *    mode 3 its view matrix and field of view replace the chase camera in the view's own layer. The mode ends by itself,
 *    as for players 1..4, and the chase camera is back.
 *  - The link wraps mk8_v3_is_spare_director, so those Zs neither publish to nor withdraw from player 1's slot.
 *  - The fader page goes to layer 18 (V3-dialog-layer's) while a race of seven or eight shows its views, else to 12.
 *
 * FP code (the field of view is a float argument), reached only from the V3-view5 stub on a call boundary; no literal
 * constants. Switch (BSS): mk8_v3op_off (1 = as before this module). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define HIDDEN __attribute__((visibility("hidden")))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3OP_MAGIC UINT64_C(0x4d4b3856334f5031) /* "MK8V3OP1" */
#define M_VPTR 0x11b8db0u
#define Z_VPTR 0x11b8d50u
#define CAMERA_VT 0x12b0d40u
#define LAYER_VT 0x12b5fb8u
#define FADER_VPTR 0x12733d8u
#define PAGE_IDS 0x28u /* the system pages come before the menu pages */
#define FRONT_LAYER 12u
#define TOP_LAYER 18u
#define OPENING 3u

typedef struct {
    uint64_t magic;        /* 0x00 */
    uint32_t version;      /* 0x08 */
    uint32_t started;      /* 0x0C bit k: Z_k was started in the current opening */
    uint32_t openings;     /* 0x10 Z starts */
    uint32_t fader_moves;  /* 0x14 */
    uint32_t frames[4];    /* 0x18 frames views 5..8 showed their opening camera */
    uint32_t kept_out;     /* 0x28 publish and withdraw calls kept off player 1's slot */
    uint32_t fader_id;     /* 0x2C the fader's page id + 1, 0 until found */
} mk8_v3op_block;
_Static_assert(sizeof(mk8_v3op_block) == 0x30, "mk8_v3op size");

EXPORT mk8_v3op_block mk8_v3op;
EXPORT volatile uint32_t mk8_v3op_off;

extern volatile uint32_t mk8_c12_v2_on HIDDEN;
extern volatile uint32_t mk8_v22_on HIDDEN;
extern void __real_mk8_v3e_frame(uintptr_t rlm, uintptr_t g) HIDDEN;
extern uint32_t __real_mk8_v3_is_spare_director(uintptr_t z) HIDDEN;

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

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3op_block *block(void) {
    mk8_v3op_block *b = &mk8_v3op;
    if (b->magic != V3OP_MAGIC) {
        b->magic = V3OP_MAGIC;
        b->version = 1;
    }
    return b;
}

static uintptr_t root(void) {
    uintptr_t r = ptr_at(main_base(), 0x12fc388);
    r = ok(r) ? ptr_at(r, 0) : 0;
    return ok(r) ? r : 0;
}

/* The race settings' kind-0 human count [S + 0x188], S = [[[R + 0x28] + 0x248] + 0x10]. */
static uint32_t humans(uintptr_t r) {
    uintptr_t p = r ? ptr_at(r, 0x28) : 0;
    if (!ok(p) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0;
    }
    return u32_at(p, 0x188);
}

/* M = [[X + 0x1B0] + 0x228], X = [[R + 0x20] + 8] (live with bit 2 of u8 [X + 0x180]). */
static uintptr_t director(uintptr_t r) {
    uintptr_t x = r ? ptr_at(r, 0x20) : 0, m;
    if (!ok(x) || !ok(x = ptr_at(x, 8)) || !(u8_at(x, 0x180) & 4) || !ok(x = ptr_at(x, 0x1b0)) || !ok(m = ptr_at(x, 0x228))
        || ptr_at(m, 0) != main_base() + M_VPTR || u32_at(m, 0x38) > u32_at(m, 0x3c) || !ok(ptr_at(m, 0x40))) {
        return 0;
    }
    return m;
}

static uintptr_t view_director(uintptr_t m, uint32_t k) {
    uintptr_t z = u32_at(m, 0x38) > k ? ptr_at(ptr_at(m, 0x40), 8 * k) : 0;
    return ok(z) && ptr_at(z, 0) == main_base() + Z_VPTR && u32_at(z, 8) == k ? z : 0;
}

/* Z_k's own view matrix (+0x68, 3x4) and field of view into the layer that draws view k. */
static void show(mk8_v3op_block *b, uintptr_t z, uint32_t k) {
    uintptr_t main = main_base(), lt = ptr_at(main, 0x12fb5e0), arr, d, cam, region, projection;
    uint32_t i, id = k == 4 ? 11 : k == 5 ? 0 : k + 8;           /* layers 11, 0, 14 and 15 */
    float fov;
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(lt) || u32_at(lt, 0x40) <= id || !ok(arr = ptr_at(lt, 0x48)) || !ok(d = ptr_at(arr, 8 * id))
        || ptr_at(d, 0) != main + LAYER_VT || !ok(cam = ptr_at(d, 0x68)) || ptr_at(cam, 0) != main + CAMERA_VT
        || !ok(region = ptr_at(d, 0x70)) || !ok(projection = ptr_at(z, 0x28))) {
        return;
    }
    for (i = 0; i < 0x30; i += 4) {
        *(volatile uint32_t *)(cam + 8 + i) = u32_at(z, 0x68 + i);
    }
    fov = *(const volatile float *)(projection + 0xa0);
    if (fov > 0.0f && fov < 3.0f) {
        NATIVE(void (*)(uintptr_t, float), 0x62c45c)(region, fov);
        *(volatile uint8_t *)(region + 8) = 1;
    }
    b->frames[k - 4]++;
}

static void opening(mk8_v3op_block *b, uintptr_t m, uint32_t n) {
    uintptr_t z = view_director(m, 0);
    uint32_t k, mode = OPENING;
    if (!z || u32_at(z, 0xe8) != OPENING) {
        b->started = 0;
    }
    for (k = 4; k < n; ++k) {
        uintptr_t own = view_director(m, k);
        if (!own) {
            continue;
        }
        if (z && u32_at(z, 0xe8) == OPENING && !(b->started >> k & 1)) {
            b->started |= 1u << k;
            *(volatile uint32_t *)(own + 0xf0) = k;                       /* racer k */
            NATIVE(void (*)(uintptr_t, const uint32_t *, uint32_t, uint32_t, uint32_t), 0xcd2d0)(own, &mode, 1, 0, 1);
            b->openings++;
            continue;                                                     /* its first camera comes with the next frame */
        }
        if (u32_at(own, 0xe8) == OPENING && u32_at(own, 0xf0) == k) {
            show(b, own, k);
        }
    }
}

static void fader(mk8_v3op_block *b, uint32_t want) {
    uintptr_t main = main_base(), lt = ptr_at(main, 0x12fb5e0), arr, page = 0;
    uint32_t id = b->fader_id - 1;
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(lt) || u32_at(lt, 0x40) <= TOP_LAYER || !ok(arr = ptr_at(lt, 0x48)) || !ok(ptr_at(arr, 8 * TOP_LAYER))) {
        return;
    }
    if (id < PAGE_IDS) {
        page = NATIVE(uintptr_t (*)(uint32_t *), 0x8cf600)(&id);
    }
    if (!ok(page) || ptr_at(page, 0) != main + FADER_VPTR) {
        b->fader_id = 0;
        for (id = 0; id < PAGE_IDS; ++id) {
            page = NATIVE(uintptr_t (*)(uint32_t *), 0x8cf600)(&id);
            if (ok(page) && ptr_at(page, 0) == main + FADER_VPTR) {
                b->fader_id = id + 1;
                break;
            }
        }
        if (!b->fader_id) {
            return;
        }
    }
    if (u8_at(page, 0xdc) == want) {
        return;
    }
    NATIVE(void (*)(uintptr_t, uint32_t), 0x7360a8)(page, want);
    b->fader_moves++;
}

/* Every frame, after V3-view5, V3-view6 and V3-view78 gave the views their chase cameras. */
EXPORT void __wrap_mk8_v3e_frame(uintptr_t rlm, uintptr_t g) {
    mk8_v3op_block *b = block();
    uintptr_t r, m;
    uint32_t n, scale;
    __real_mk8_v3e_frame(rlm, g);
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        b->started = 0;
        if (b->fader_moves) {
            fader(b, FRONT_LAYER);
        }
        return;
    }
    r = root();
    n = humans(r);
    scale = u32_at(rlm, 0xbe0);
    if (mk8_v3op_off || !mk8_c12_v2_on || !mk8_v22_on || n - 5u > 3u || u32_at(rlm, 0xbd8) != 2
        || (scale != 0x3f800000u && scale != 0x3d4ccccdu)) {              /* 1.0, or 0.05 while paused */
        b->started = 0;
        if (b->fader_moves) {
            fader(b, FRONT_LAYER);
        }
        return;
    }
    fader(b, n >= 7 ? TOP_LAYER : FRONT_LAYER);
    m = director(r);
    if (m && scale == 0x3f800000u) {
        opening(b, m, n);
    }
}

/* The Zs of players 5..8 have a layer of their own and no slot in the camera sink. */
EXPORT uint32_t __wrap_mk8_v3_is_spare_director(uintptr_t z) {
    uintptr_t r, m;
    uint32_t k, n;
    if (__real_mk8_v3_is_spare_director(z)) {
        return 1;
    }
    if (mk8_v3op_off || !mk8_v22_on || !ok(z) || (k = u32_at(z, 8)) - 4u > 3u) {
        return 0;
    }
    r = root();
    n = humans(r);
    if (n - 5u > 3u || k >= n || !(m = director(r)) || view_director(m, k) != z) {
        return 0;
    }
    block()->kept_out++;
    return 1;
}
