/* SPDX-License-Identifier: MIT */
/* C8 (M5b race-binding fixes F1..F5): the telemetry block and the two guarded helpers that
 * c8_hooks.S calls. Separate object, linked last, so that no existing symbol moves. */
#include <stddef.h>
#include <stdint.h>
#include "c8_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define BIND_MAGIC UINT64_C(0x4d4b3842494e4431) /* "MK8BIND1" */
#define M4_VPTR UINT64_C(0x1278940)             /* the character-select scene class */
#define CHARA_MII 0x1du
#define NONE 0xffffffffu

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t reserved0;
    uint64_t dmap_hi_writes[4];   /* 0x010 F1: diverted D-map stores, index 4..7 */
    uint64_t dmap_dropped;        /* 0x030 index >= 8 */
    uint32_t dmap_hi[4];          /* 0x038 the sidecar D-map */
    uint32_t dmap_hi_mask;        /* 0x048 bit k: dmap_hi[k] written by the latest build */
    uint32_t dmap_last_idx;       /* 0x04C */
    uint32_t dmap_last_val;       /* 0x050 */
    uint32_t reserved1;
    uint64_t dmap_last_lr;        /* 0x058 */
    uint64_t loop_calls;          /* 0x060 F2: bound hook calls */
    uint64_t loop_widened;        /* 0x068 calls that returned max(N, R) > N */
    uint32_t loop_last_r;         /* 0x070 */
    uint32_t loop_last_n;         /* 0x074 */
    uint32_t loop_last_bound;     /* 0x078 */
    uint32_t loop_skip_scene;     /* 0x07C 5 <= R <= 8 but not the M4 scene class */
    uint64_t getter_reroutes[4];  /* 0x080 0x4BAFB8 calls, player index 4..7 */
    uint32_t getter_last_p;       /* 0x0A0 */
    uint32_t reserved2;
    uint64_t setkind_calls[4];    /* 0x0A8 SetKind calls for player index 4..7 (kind-0 marks) */
    uint32_t setkind_last_p;      /* 0x0C8 */
    int32_t setkind_last_rec;     /* 0x0CC */
    int32_t rec_seen[4];          /* 0x0D0 record 0x8CE550 returned, per player index 4..7 */
    uint32_t rec_agree;           /* 0x0E0 rec_seen == dmap_hi (the native builder's view) */
    uint32_t rec_disagree;        /* 0x0E4 */
    uint64_t setter_calls[4];     /* 0x0E8 F3: id-setter calls, per player index 4..7 */
    uint64_t setter_skip_unset;   /* 0x108 a sidecar id was still 0xFFFFFFFF */
    uint64_t setter_skip_rec;     /* 0x110 the record was -1 (descriptor not mapped) */
    uint64_t setter_skip_scene;   /* 0x118 not the M4 scene class */
    uint32_t setter_last_ids[4];  /* 0x120 character, body, tire, glider of the latest commit */
    int32_t setter_last_rec;      /* 0x130 */
    uint32_t setter_last_p;       /* 0x134 */
} mk8_bind_block;

_Static_assert(sizeof(mk8_bind_block) == MK8_BIND_BLOCK_SIZE, "bind block size");
_Static_assert(offsetof(mk8_bind_block, magic) == MK8_BIND_MAGIC, "bind magic");
_Static_assert(offsetof(mk8_bind_block, version) == MK8_BIND_VERSION_OFF, "bind version");
_Static_assert(offsetof(mk8_bind_block, dmap_hi_writes) == MK8_BIND_DMAP_HI_WRITES, "bind dhw");
_Static_assert(offsetof(mk8_bind_block, dmap_dropped) == MK8_BIND_DMAP_DROPPED, "bind dd");
_Static_assert(offsetof(mk8_bind_block, dmap_hi) == MK8_BIND_DMAP_HI, "bind dh");
_Static_assert(offsetof(mk8_bind_block, dmap_hi_mask) == MK8_BIND_DMAP_HI_MASK, "bind dhm");
_Static_assert(offsetof(mk8_bind_block, dmap_last_idx) == MK8_BIND_DMAP_LAST_IDX, "bind dli");
_Static_assert(offsetof(mk8_bind_block, dmap_last_val) == MK8_BIND_DMAP_LAST_VAL, "bind dlv");
_Static_assert(offsetof(mk8_bind_block, dmap_last_lr) == MK8_BIND_DMAP_LAST_LR, "bind dll");
_Static_assert(offsetof(mk8_bind_block, getter_reroutes) == MK8_BIND_GETTER_REROUTES, "bind gr");
_Static_assert(offsetof(mk8_bind_block, getter_last_p) == MK8_BIND_GETTER_LAST_P, "bind glp");

EXPORT mk8_bind_block mk8_bind;

/* The compiled schema: version, block size, then the field offsets in build.py's BIND_SPECS order. */
#define BF(f) (uint32_t)offsetof(mk8_bind_block, f)
EXPORT const uint32_t mk8_bind_layout[MK8_BIND_LAYOUT_WORDS] = {
    MK8_BIND_VERSION, (uint32_t)sizeof(mk8_bind_block),
    BF(magic), BF(version), BF(dmap_hi_writes), BF(dmap_dropped), BF(dmap_hi), BF(dmap_hi_mask),
    BF(dmap_last_idx), BF(dmap_last_val), BF(dmap_last_lr), BF(loop_calls), BF(loop_widened),
    BF(loop_last_r), BF(loop_last_n), BF(loop_last_bound), BF(loop_skip_scene),
    BF(getter_reroutes), BF(getter_last_p), BF(setkind_calls), BF(setkind_last_p),
    BF(setkind_last_rec), BF(rec_seen), BF(rec_agree), BF(rec_disagree), BF(setter_calls),
    BF(setter_skip_unset), BF(setter_skip_rec), BF(setter_skip_scene), BF(setter_last_ids),
    BF(setter_last_rec), BF(setter_last_p),
};

extern volatile uintptr_t mk8_global_owner;
extern volatile uint32_t mk8_extra_selection[5][4];

static inline int ok(const void *pointer) {
    uintptr_t address = (uintptr_t)pointer;
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_bind_block *block(void) {
    mk8_bind_block *b = &mk8_bind;
    if (b->magic != BIND_MAGIC) {
        b->version = MK8_BIND_VERSION;
        b->magic = BIND_MAGIC;
    }
    return b;
}

/* R = [captured global owner + 0x1FA4]; 0xFFFFFFFF with no owner. */
static uint32_t owner_r(void) {
    const void *owner = (const void *)mk8_global_owner;
    return ok(owner) ? *(const volatile uint32_t *)((const uint8_t *)owner + 0x1fa4) : NONE;
}

static int scene_is_m4(const void *scene) {
    return ok(scene) && *(const volatile uintptr_t *)scene == main_base() + M4_VPTR;
}

/* F2: the loop bound of the kind-0 marking loop at 0x4BAF8C. max(N, R) for 5 <= R <= 8 in the M4
 * scene class, else N unchanged (so R <= 4 and R > 8 see the original value). */
EXPORT uint32_t mk8_bind_loop_bound(void *scene, uint32_t n) {
    mk8_bind_block *b = block();
    uint32_t r = owner_r();
    b->loop_calls++;
    b->loop_last_r = r;
    b->loop_last_n = n;
    b->loop_last_bound = n;
    if (r < 5 || r > 8) {
        return n;
    }
    if (!scene_is_m4(scene)) {
        b->loop_skip_scene++;
        return n;
    }
    if (n >= r) {
        return n;
    }
    b->loop_widened++;
    b->loop_last_bound = r;
    return r;
}

/* The game's own test for a Booster Course racer (0x2C..0x33), as on confirm (0x4BBEC0..0x4BBEDC): 0 = the player may use it.
 * 0x873BB0 writes one word through x8; a struct above 16 bytes makes the compiler pass x8. */
typedef struct { uint32_t why, rest[7]; } mk8_racer_state;

static int racer_locked(uint32_t character) {
    uintptr_t base = main_base();
    if (character - 0x2cu > 7u) {
        return 0;
    }
    const uint8_t *owned = ((const uint8_t *(*)(void))(base + UINT64_C(0x8bd304)))();
    return !ok(owned) || ((mk8_racer_state (*)(const uint8_t *, const uint32_t *))(base + UINT64_C(0x873bb0)))(owned, &character).why;
}

/* F2/F3: called before SetKind for player index p >= 4 (rec = the record 0x8CE550 returned). Records
 * the call and cross-checks rec against the sidecar D-map, then, for 5 <= R <= 8 and p < R in the M4
 * scene class, commits the sidecar selection to the record with the four setters, in the order of
 * the native four-player block: 0x420188 (character, w2 = variant 0, w3 = 0, but a Mii keeps its own), 0x420954 (body,
 * rec+0x210), 0x420A1C (tire, +0x214), 0x420AE4 (glider, +0x218). The setters run before SetKind so
 * that its recount already sees kind 0 with all four ids set. */
EXPORT void mk8_bind_commit(int32_t rec, uint32_t p, void *scene) {
    if (p < 4 || p > 7) {
        return;
    }
    mk8_bind_block *b = block();
    uint32_t k = p - 4;
    b->setkind_calls[k]++;
    b->setkind_last_p = p;
    b->setkind_last_rec = rec;
    b->rec_seen[k] = rec;
    if (b->dmap_hi_mask & (1u << k)) {
        if ((uint32_t)rec == b->dmap_hi[k]) {
            b->rec_agree++;
        } else {
            b->rec_disagree++;
        }
    }
    uint32_t r = owner_r();
    if (r < 5 || r > 8 || p >= r) {
        return;
    }
    if (!scene_is_m4(scene)) {
        b->setter_skip_scene++;
        return;
    }
    if (rec < 0) {
        b->setter_skip_rec++;
        return;
    }
    /* Array 0 is the racer the player is on. Array 1 ("last valid") is written for ids below 0x2C only (0x4BC044), so for the
     * racers 0x2C..0x33 it still names the one the cursor passed before. It is the answer when array 0 is empty or on a racer
     * that is locked: a second confirm while the shop notice is open can get past the native check. */
    uint32_t character = mk8_extra_selection[0][k];
    if (character == NONE || racer_locked(character)) {
        character = mk8_extra_selection[1][k];
    }
    uint32_t body = mk8_extra_selection[2][k];
    uint32_t tire = mk8_extra_selection[3][k];
    uint32_t glider = mk8_extra_selection[4][k];
    if (character == NONE || body == NONE || tire == NONE || glider == NONE) {
        b->setter_skip_unset++;
        return;
    }
    b->setter_last_ids[0] = character;
    b->setter_last_ids[1] = body;
    b->setter_last_ids[2] = tire;
    b->setter_last_ids[3] = glider;
    b->setter_last_rec = rec;
    b->setter_last_p = p;
    uintptr_t base = main_base();
    uint32_t body_type = 0, size = 0;
    if (character == CHARA_MII) {      /* the suit colour and size character select gave the seat (chn_chara.c) stay */
        const uint8_t *players = ((const uint8_t *(*)(void))(base + UINT64_C(0x8bd33c)))();
        const uint8_t *const *records = ok(players) && (uint32_t)rec < *(const volatile uint32_t *)(players + 0x50)
                                            ? *(const uint8_t *const *const *)(players + 0x58) : 0;
        const uint8_t *seat = ok(records) ? records[rec] : 0;
        if (ok(seat) && *(const volatile uint32_t *)(seat + 0x21c) == CHARA_MII) {
            body_type = seat[0x220];
            size = seat[0x221];
        }
    }
    ((void (*)(int32_t, const uint32_t *, uint32_t, uint32_t))(base + UINT64_C(0x420188)))(
        rec, &character, body_type, size);
    ((void (*)(int32_t, const uint32_t *))(base + UINT64_C(0x420954)))(rec, &body);
    ((void (*)(int32_t, const uint32_t *))(base + UINT64_C(0x420a1c)))(rec, &tire);
    ((void (*)(int32_t, const uint32_t *))(base + UINT64_C(0x420ae4)))(rec, &glider);
    b->setter_calls[k] += 4;
}
