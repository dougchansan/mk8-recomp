/* SPDX-License-Identifier: MIT */
/* V3-view5: the fifth race view (C12 V2.0's layer 11) shows player 5's own camera, and the 3x2 race views get whole-pixel
 * columns (see cells()). Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, run m5-v63, five players).
 *  - The views' cameras. The camera sink C (= [RLM + 0x958] - 0x5B0) has one slot per native view (0..3). Each frame
 *    0xC8970 hands every slot's top entry to 0xC8B2C; a race slot's entry is a player's camera block P (type 1), which
 *    0xC9378 copies into C's camera record k (a sead::LookAtCamera, vptr main + 0x12B0D40): position P + 0xC -> +0x38,
 *    look-at P + 0x18 -> +0x44, up P + 0x24 -> +0x50 (normalised), and the field of view P + 0x30 into projection record k
 *    (0x62C45C). The RLM's maps then point layers 2..5 at those records. Layer 11's camera RLM + 0x8F8 is a record of the
 *    same class, which V2.0 fills with a copy of record 3 (player 4's) every frame.
 *  - Player 5's camera block exists and is live: every racer object (the racer table [Y + 0x238], racer i at
 *    [tbl + 0x50 + 8 i], Y = [X + 0x1B0], X = [[R + 0x20] + 8]) holds its block at [racer + 0x48] + 0x300448 (vptr main +
 *    0x11B9C50). Racer 4's (player 5's) moved with P5's kart; the CPU racers' stay at their defaults. Z_4 (V2.1's fifth
 *    camera director) is never computed (its camera stays an identity matrix), so V2.1's copy of it could not work, and it
 *    refused anyway (another class, cam_mismatch every frame).
 *
 * What it does. The BL at 0x3C46F0 (in 0x3C46A8, right after the frame hook's camera bind and V2.0's copy, before anything
 * uses the cameras; every caller-saved register, FP included, and the flags are dead there) runs mk8_v3f_camera(RLM, G) and
 * then replays the native instruction. With V2.0 on, the race layout (2), five or six kind-0 humans and every object
 * checked, it writes racer 4's block into layer 11's camera as 0xC9378 does, rebuilds the camera's view matrix with its own
 * doUpdateMatrix 0x62A094 (into camera + 8), and sets layer 11's projection (RLM + 0x778) to the block's field of view.
 *
 * Not done here: the race start overlay still draws under layer 11. Drawing layer 11 right after layer 5 in the manager's
 * layer list (0x6777D4 / 0x693E94, drawn in list order by 0x6949F8) changed nothing visible (m5-v63), so the stacking is
 * decided elsewhere.
 *
 * FP code (the field of view is a float argument): the stub sits on a call boundary. No literal constants. Switch (BSS):
 * mk8_v3f_cam_off (1 = layer 11 keeps V2.0's copy of player 4's camera). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3F_MAGIC UINT64_C(0x4d4b385633564635) /* "MK8V3VF5" */
#define CAMERA_VT 0x12b0d40u                   /* sead::LookAtCamera vptr (C's records, layer 11's camera) */
#define BLOCK_VT 0x11b9c50u                    /* a racer's camera block vptr */
#define BLOCK_OFF 0x300448u                    /* the block inside [racer + 0x48] */

/* refusal reasons (cam_skips[] index) */
#define CS_OFF 0      /* the switch, or V2.0 off */
#define CS_RLM 1      /* RLM unusable, or not the race layout */
#define CS_HUMANS 2   /* not five or six kind-0 humans */
#define CS_CHAIN 3    /* the racer table or racer 4 unreachable */
#define CS_BLOCK 4    /* racer 4's camera block is not one (vptr, type) */
#define CS_CAMERA 5   /* layer 11's camera is not a LookAtCamera */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t last_skip;      /* 0x0C 1 + CS_* of the latest refusal (0: the latest call wrote) */
    uint64_t cam_calls;      /* 0x10 */
    uint64_t cam_writes;     /* 0x18 frames layer 11 got player 5's camera */
    uint64_t cam_skips[6];   /* 0x20 by CS_* */
    uint32_t last_pos[3];    /* 0x50 the latest position written (float bits) */
    uint32_t last_fovy;      /* 0x5C */
    uint64_t block;          /* 0x60 racer 4's camera block at the latest write */
    uint64_t edges;          /* 0x68 layer rect edges snapped to whole pixels (cells) */
} mk8_v3f_block;
_Static_assert(sizeof(mk8_v3f_block) == 0x70, "mk8_v3f size");

EXPORT mk8_v3f_block mk8_v3f;
EXPORT volatile uint32_t mk8_v3f_cam_off;

/* hidden: with -fno-plt a default-visibility external reference would go through a GOT slot, which nothing relocates here */
extern volatile uint32_t mk8_c12_v2_on __attribute__((visibility("hidden")));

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

static mk8_v3f_block *block(void) {
    mk8_v3f_block *b = &mk8_v3f;
    if (b->magic != V3F_MAGIC) {
        b->magic = V3F_MAGIC;
        b->version = 1;
    }
    return b;
}

static void cam_skip(mk8_v3f_block *b, uint32_t reason) {
    b->cam_skips[reason]++;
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

/* Racer i's camera block: X = [[R + 0x20] + 8] (live only with bit 2 of u8 [X + 0x180], as 0x7F7AC0 tests), Y = [X + 0x1B0],
 * the racer table [Y + 0x238], racer i = [tbl + 0x50 + 8 i], the block = [racer + 0x48] + 0x300448. 0 when any link fails. */
#include "v3_rear_camera.h"

static uintptr_t camera_block(uintptr_t r, uint32_t i) {
    uintptr_t x = ok(r) ? ptr_at(r, 0x20) : 0, y, tbl, racer, q;
    if (!ok(x) || !ok(x = ptr_at(x, 8)) || !(u8_at(x, 0x180) & 4) || !ok(y = ptr_at(x, 0x1b0)) || !ok(tbl = ptr_at(y, 0x238))
        || !ok(racer = ptr_at(tbl, 0x50 + 8 * i)) || !ok(q = ptr_at(racer, 0x48))) {
        return 0;
    }
    return q + BLOCK_OFF;
}

/* Whole-pixel 3x2 columns. C12 V1 (and V2.0 for layer 11) give the 3D layers exact float thirds, x 426.6667 / 853.3333
 * (0x43D55555 / 0x44555555); with them each view showed a cleared white column near its right edge, a seam between P2 and
 * P3 (m5-v63; poking 426 / 854 live removed it). c12_view5.c is not edited (its constants are code and rodata that earlier
 * baselines pin), so every frame, with the scale RLM + 0xBE0 at 1.0 and the race layout, the rect (+0x30) and its bounds
 * copy (+0x50) of layers 2..5 and 11 get 426 / 854 (0x43D50000 / 0x44558000) for those two edges. The layer table is
 * [[main + 0x12FB5E0]] (count +0x40, array +0x48). Integer only. */
static void cells(mk8_v3f_block *b, uintptr_t main, uintptr_t rlm) {
    uintptr_t lt = ptr_at(main, 0x12fb5e0), array, layer;
    uint32_t i, k, v;
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm || u32_at(rlm, 0xbd8) != 2 || u32_at(rlm, 0xbe0) != 0x3f800000u) {
        return;
    }
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(lt) || u32_at(lt, 0x40) < 12 || !ok(array = ptr_at(lt, 0x48))) {
        return;
    }
    for (i = 2; i < 12; i = i == 5 ? 11 : i + 1) {
        if (!ok(layer = ptr_at(array, 8 * i))) {
            continue;
        }
        for (k = 0x30; k < 0x60; k += k == 0x38 ? 0x18 : 8) {          /* x0 +0x30, x1 +0x38, A.x0 +0x50, A.x1 +0x58 */
            v = u32_at(layer, k);
            if (v == 0x43d55555u || v == 0x44555555u) {
                *(volatile uint32_t *)(layer + k) = v == 0x43d55555u ? 0x43d50000u : 0x44558000u;
                b->edges++;
            }
        }
    }
}

EXPORT void mk8_v3f_camera(uintptr_t rlm, uintptr_t g) {
    mk8_v3f_block *b = block();
    uintptr_t main = main_base(), r, blk, cam;
    uint32_t n, k, type;
    (void)g;
    b->cam_calls++;
    cells(b, main, rlm);
    if (mk8_v3f_cam_off || !mk8_c12_v2_on) {
        cam_skip(b, CS_OFF);
        return;
    }
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm || u32_at(rlm, 0xbd8) != 2) {
        cam_skip(b, CS_RLM);
        return;
    }
    r = ptr_at(main, 0x12fc388);
    r = ok(r) ? ptr_at(r, 0) : 0;
    n = humans(r);
    if (n - 5u > 3u) {   /* 5..8 (m5-v73) */
        cam_skip(b, CS_HUMANS);
        return;
    }
    blk = camera_block(r, 4);
    if (!blk) {
        cam_skip(b, CS_CHAIN);
        return;
    }
    type = u32_at(blk, 8);
    if (ptr_at(blk, 0) != main + BLOCK_VT || type - 1u > 1u) {
        cam_skip(b, CS_BLOCK);
        return;
    }
    blk = rear_camera_block(main, blk, 4);
    cam = rlm + 0x8f8;
    if (ptr_at(cam, 0) != main + CAMERA_VT) {
        cam_skip(b, CS_CAMERA);
        return;
    }
    for (k = 0; k < 9; ++k) {
        *(volatile uint32_t *)(cam + 0x38 + 4 * k) = u32_at(blk, 0xc + 4 * k);   /* position, look-at, up */
    }
    NATIVE(void (*)(uintptr_t, uintptr_t), 0x62a094)(cam, cam + 8);                /* LookAtCamera::doUpdateMatrix */
    NATIVE(void (*)(uintptr_t, float), 0x62c45c)(rlm + 0x778, *(const volatile float *)(blk + 0x30));
    for (k = 0; k < 3; ++k) {
        b->last_pos[k] = u32_at(blk, 0xc + 4 * k);
    }
    b->last_fovy = u32_at(blk, 0x30);
    b->block = blk;
    b->cam_writes++;
    b->last_skip = 0;
}
