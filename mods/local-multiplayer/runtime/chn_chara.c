// SPDX-License-Identifier: MIT
/* CHN: character select with N = 6 / 8 for five to eight players (the SCM Chara M6/M8 scenes with mk8_scm_n_native = 0),
 * without crashing and with a per-player preview path for players 5..8 of their own. Linked after SCM, so every earlier text
 * entry keeps its module offset.
 *
 * Why (MEASURED, run m5-v25 boot 1, and the v4.0.0 listing):
 *   - The preview entry writer 0x13D234(table, p, flag) reads [[table + 0xC8] + 8 p] before any bound check and, for
 *     p >= [table + 0xC0], tail-calls 0x147F18(0), whose load of [x19 + 0xC0] at 0x147F4C faults (the boot-1 crash; x1 = 4 there
 *     is not the index: 0x147F18 calls 0x398628 four times before the fault). The P8 stub at its entry builds entry 4 (guest.c,
 *     index 4) and 5..7 (p8_table.c, gated on index < R), but a failed or gated build (R = 5 with the six-wide scene asking
 *     for p = 5) still reached the native. 0x13D2BC(table, p, &chara) bounds p but then calls 0x147E48(0), which faults the
 *     same way. With N = 6 / 8 the native loops of the scene reach both for p >= 4.
 *   - Each player has a two-event preview queue in the scene (the 0x28-byte record at scene + 0x928 + 0x28 p, CharaM4 base ctor
 *     0x4BC6D8); every reader clamps p >= 4 to player 1's record (a clamp of p to 0 when p >= 4). Switch 2's class (0xB88 bytes,
 *     base ctor 0x566420) has eight such records at +0x9E8 + 0x28 p. In v4.0.0 a fifth player's events land in player 1's
 *     queue, and the consumer 0x4B9024 at p = 4 pops player 1's events and resolves its seat through 0x8CF66C(4), the Invalid
 *     sentinel, so the seat is null and the event path dereferences it.
 *   - The S2 guards at 0x4BC554 / 0x4BC574 skipped the preview writes of 0x4BBBAC for p >= 4 because the table was four wide, so
 *     player 5 never got a preview entry (MEASURED: no P5 model with N = 4).
 *
 * What it does (every path needs a player index of 4..7; 0..3 is always the native path; nothing here acts for R <= 4):
 *   T1  0x13D238 (the native instruction, reached by the P8 stub's resume): for 4 <= w1 <= 7 with w1 >= [table + 0xC0]
 *       (the entry was not built) the writer returns; otherwise the displaced load and 0x13D23C. Pure assembly, counted.
 *   T2  0x13D2BC (entry of the model setter): for 4 <= w1 <= 7, mk8_chn_bc builds the entry exactly as the 0x13D234 stub does
 *       (mk8_extend_player_table for 4, mk8_p8_extend for 5..7) and the setter returns when the entry still does not exist.
 *   Q   the five queue clamps of the M6/M8 objects (push 0x4B4DA4, reset push 0x4BC388, consumer 0x4B907C, the panel check
 *       0x4B5260, the scene's pending loop 0x4BB124): for 4 <= p < min(N, 8) the clamped index becomes p + 4, player p's own
 *       sidecar queue at scene + 0xA68 + 0x28 (p - 4), as Switch 2's eight records. The consumer gets the always-empty record 12
 *       instead and mk8_chn_drain serves the player's queue in its place: one event per frame, like the native, whose preview
 *       part (0x13D234(table, p, chara != -1), reaching T1 / the P8 builders) it repeats. Event -1 is the hover of the Mii cell:
 *       the native first puts the seat on its Mii (0x4207DC), and without that the reload showed the racer hovered before, so
 *       mii_seat does it for the player's own seat. Players 5..8 have no Mii list, so the other events (0x87504C) do not come.
 *   P   the link wraps mk8_s2_guard (--wrap): for the 3D preview writes (which 1) of players 4..R-1 below N on an M6/M8 object
 *       the native runs (T1 / T2 make it safe); the record setter (which 0), N = 4 (mk8_scm_n_native = 1) and every other case
 *       keep the S2 guard.
 * Switches (BSS, 0 = on): mk8_chn_queue_off (1: every queue site keeps the native clamp), mk8_chn_preview_off (1: the S2 guard
 * as before). T1 and T2 have no switch: they only replace a fault with a return.
 *
 * Compiled with -mgeneral-regs-only; the stubs of chn_hooks.S keep every register but their result, and NZCV. */
#include <stddef.h>
#include <stdint.h>
#include "chn_layout.h"
#include "scm_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define CHN_MAGIC UINT64_C(0x4d4b3843484e3638) /* "MK8CHN68" */
#define NONE 0xffffffffu

/* main-relative natives */
#define ENTRY_WRITER 0x13d234u    /* (table, p, flag): the preview entry writer (its entry is the P8 record) */
#define SCENE_ROOT 0x7f7ac0u      /* () -> the scene root: [root + 0x190 + 8 * 4] the menu sequence, its +0x238 the table */
#define CHARA_N 0x8c0u
#define CHARA_MII 0x1du
#define SCM_OBJ 0x30u             /* mk8_scm.obj[6] */

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t last_r;              /* 0x00C R at the latest helper call (NONE: no owner) */
    uint64_t tbl_skip[4];         /* 0x010 (stub) 0x13D238: the writer returned, no entry for the index */
    uint64_t tbl_pass[4];         /* 0x030 (stub) 0x13D238: the entry exists, the native ran */
    uint64_t tbl_entry[4];        /* 0x050 (stub) the entry at the latest pass */
    uint64_t bc_calls[4];         /* 0x070 0x13D2BC for index 4..7 */
    uint64_t bc_skip[4];          /* 0x090 ... returned: no entry after the builders */
    uint32_t bc_last_count;       /* 0x0B0 the table count after the builders, latest call */
    uint32_t bc_last_index;       /* 0x0B4 */
    uint64_t preview_pass[4];     /* 0x0B8 S2 guard (which 1) answered "run the native" for an M6/M8 object */
    uint64_t preview_guard[4];    /* 0x0D8 S2 guard calls of players 4..7 handed to the S2 guard (switch, which 0, scene, R) */
    uint64_t q_calls[MK8_CHN_Q_SITES];    /* 0x0F8 queue-site calls with p >= 4 */
    uint64_t q_redirect[MK8_CHN_Q_SITES]; /* 0x120 ... given the sidecar (the consumer: the empty record plus the drain) */
    uint64_t q_native[MK8_CHN_Q_SITES];   /* 0x148 ... kept on the native clamp (switch, foreign scene, p >= N or p > 7) */
    uint32_t q_init_mask;         /* 0x170 bit 0 / 1: the sidecar queues of Chara M6 / M8 are set up */
    uint32_t q_used_mask;         /* 0x174 bit k: player 4 + k's sidecar queue got an event */
    uint64_t drain_events[4];     /* 0x178 events the drain popped */
    uint64_t drain_preview[4];    /* 0x198 0x13D234 calls the drain made */
    uint32_t drain_last_chara[4]; /* 0x1B8 the latest popped event (character id, 0xFFFFFFFF = reset) */
    uint32_t drain_no_table;      /* 0x1C8 events popped while the scene root had no table */
    uint32_t q_last_site;         /* 0x1CC */
    uint32_t q_last_p;            /* 0x1D0 */
    uint32_t q_last_index;        /* 0x1D4 the latest answer */
    uint64_t q_last_scene;        /* 0x1D8 */
} mk8_chn_block;

_Static_assert(sizeof(mk8_chn_block) == MK8_CHN_BLOCK_SIZE, "chn block size");
_Static_assert(offsetof(mk8_chn_block, tbl_skip) == MK8_CHN_TBL_SKIP_OFFSET, "chn tbl_skip");
_Static_assert(offsetof(mk8_chn_block, tbl_pass) == MK8_CHN_TBL_PASS_OFFSET, "chn tbl_pass");
_Static_assert(offsetof(mk8_chn_block, tbl_entry) == MK8_CHN_TBL_ENTRY_OFFSET, "chn tbl_entry");
_Static_assert(offsetof(mk8_chn_block, q_calls) == 0x0F8, "chn q_calls");
_Static_assert(offsetof(mk8_chn_block, q_last_scene) == 0x1D8, "chn last field");
_Static_assert(MK8_CHN_Q_NATIVE + MK8_CHN_Q_STRIDE * (4 + MK8_CHN_Q_VSHIFT) == MK8_CHN_Q_BASE, "chn virtual index");
_Static_assert(MK8_CHN_Q_NATIVE + MK8_CHN_Q_STRIDE * MK8_CHN_Q_DUMMY + MK8_CHN_Q_STRIDE <= MK8_CHN_Q_INIT, "chn dummy");
_Static_assert(MK8_CHN_Q_INIT + 4 <= 0xB88, "chn init word inside the 0xB88-byte object");

EXPORT mk8_chn_block mk8_chn;
EXPORT volatile uint32_t mk8_chn_queue_off;
EXPORT volatile uint32_t mk8_chn_preview_off;

#define HF(f) (uint32_t)offsetof(mk8_chn_block, f)
EXPORT const uint32_t mk8_chn_layout[MK8_CHN_LAYOUT_WORDS] = {
    MK8_CHN_VERSION, (uint32_t)sizeof(mk8_chn_block),
    HF(magic), HF(version), HF(last_r), HF(tbl_skip), HF(tbl_pass), HF(tbl_entry), HF(bc_calls), HF(bc_skip),
    HF(bc_last_count), HF(bc_last_index), HF(preview_pass), HF(preview_guard), HF(q_calls), HF(q_redirect), HF(q_native),
    HF(q_init_mask), HF(q_used_mask), HF(drain_events), HF(drain_preview), HF(drain_last_chara), HF(drain_no_table),
    HF(q_last_site), HF(q_last_p), HF(q_last_index), HF(q_last_scene),
};

extern volatile uintptr_t mk8_global_owner;
extern volatile uint32_t mk8_extra_selection[5][4];
extern uint8_t mk8_scm[MK8_SCM_BLOCK_SIZE];
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern uint32_t mk8_extend_player_table(void *table, unsigned index) __attribute__((visibility("hidden")));
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
extern uint32_t mk8_p8_extend(void *table, uint32_t index) __attribute__((visibility("hidden")));
extern uint32_t __real_mk8_s2_guard(uint32_t p, uintptr_t scene, uint32_t which) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void put_ptr(uintptr_t base, uint32_t offset, uintptr_t value) {
    *(volatile uintptr_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

#define NATIVE(type, offset) ((type)(main_base() + (offset)))

static mk8_chn_block *block(void) {
    mk8_chn_block *b = &mk8_chn;
    if (b->magic != CHN_MAGIC) {
        b->version = MK8_CHN_VERSION;
        b->magic = CHN_MAGIC;
    }
    return b;
}

static uint32_t owner_r(mk8_chn_block *b) {
    uintptr_t owner = mk8_global_owner;
    uint32_t r = ok(owner) ? u32_at(owner, 0x1fa4) : NONE;
    b->last_r = r;
    return r;
}

/* 0 / 1: the Chara M6 / M8 object of SCM; 2: any other scene. */
static uint32_t chara_m(uintptr_t scene) {
    if (!ok(scene)) {
        return 2;
    }
    if (scene == ptr_at((uintptr_t)mk8_scm, SCM_OBJ + 8 * MK8_SCM_CHARA6)) {
        return 0;
    }
    return scene == ptr_at((uintptr_t)mk8_scm, SCM_OBJ + 8 * MK8_SCM_CHARA8) ? 1 : 2;
}

/* ---- T2: 0x13D2BC(table, p, &chara) for 4 <= p <= 7 ---------------------------------------------------------------- */

/* Builds entry p the way the 0x13D234 stub does and answers whether it exists: 1 runs the native setter, 0 returns. */
EXPORT uint32_t mk8_chn_bc(void *table_pointer, uint32_t index) {
    mk8_chn_block *b = block();
    uintptr_t table = (uintptr_t)table_pointer;
    uint32_t k = index - 4u, count;
    if (k > 3u) {
        return 1;
    }
    b->bc_calls[k]++;
    b->bc_last_index = index;
    if (!ok(table)) {
        b->bc_skip[k]++;
        return 0;
    }
    if (index == 4) {
        mk8_extend_player_table(table_pointer, 4);
    } else {
        mk8_p8_extend(table_pointer, index);
    }
    count = u32_at(table, 0xc0);
    b->bc_last_count = count;
    if (index < count && ok(ptr_at(table, 0xc8))) {
        return 1;
    }
    b->bc_skip[k]++;
    return 0;
}

/* ---- Q: the per-player preview queues ---------------------------------------------------------------------------------- */

static uintptr_t queue(uintptr_t scene, uint32_t p) {
    return scene + MK8_CHN_Q_BASE + MK8_CHN_Q_STRIDE * (p - 4);
}

/* The four sidecar records as the base constructor 0x4BC6D8 sets up the native ones (0x4BC7B8..0x4BC800): the pointer to the
 * inline storage at +0x14, capacity 2, head and count 0. The SCM factory zeroed 0xA68..0xB88, so the init word is 0 until here. */
static void queue_init(mk8_chn_block *b, uintptr_t scene, uint32_t m) {
    if (u32_at(scene, MK8_CHN_Q_INIT) == MK8_CHN_Q_MAGIC) {
        return;
    }
    for (uint32_t p = 4; p < 8; ++p) {
        uintptr_t q = queue(scene, p);
        put_ptr(q, 0, q + 0x14);
        put_u32(q, 0x8, 2);
        put_u32(q, 0xc, 0);
        put_u32(q, 0x10, 0);
    }
    put_u32(scene, MK8_CHN_Q_INIT, MK8_CHN_Q_MAGIC);
    b->q_init_mask |= 1u << m;
}

/* The table the consumer hands the writer: [[root + 0x1B0] + 0x238] (0x4B9024, `local_68 = 4`, 0x190 + 8 * 4). */
static uintptr_t preview_table(void) {
    uintptr_t root = NATIVE(uintptr_t (*)(void), SCENE_ROOT)(), seq;
    if (!ok(root)) {
        return 0;
    }
    seq = ptr_at(root, 0x1b0);
    return ok(seq) ? ptr_at(seq, 0x238) : 0;
}

/* What 0x4207DC(p, record) does for a Mii without an amiibo suit, on player p's own seat: suit colour and body from the Mii, its size
 * class, then the setter 0x420188. The native resolves the seat and the suit through player 1 for p >= 4. Only while the player is
 * still on the Mii cell and the seat is the one the model update reads for entry p (v3_preview.c), with a filled Mii record. */
typedef struct { uint32_t size, rest[7]; } mii_size;   /* 0x82006C writes one word through x8; above 16 bytes the ABI passes x8 */

static void mii_seat(uint32_t p) {
    uintptr_t players, records, seat, mii, faces;
    uint32_t chara = CHARA_MII, body, colour;
    int32_t rec;
    if (mk8_extra_selection[0][p - 4] != CHARA_MII) {
        return;
    }
    players = NATIVE(uintptr_t (*)(void), 0x8bd33cu)();
    rec = NATIVE(int32_t (*)(void *), 0x8ce550u)(mk8_extended_get_handle(p));
    if (!ok(players) || rec < 0 || rec != (int32_t)u32_at(players, 0x1cc + 4 * p) || (uint32_t)rec >= u32_at(players, 0x50)) {
        return;
    }
    records = ptr_at(players, 0x58);
    seat = ok(records) ? ptr_at(records, 8 * (uint32_t)rec) : 0;
    if (!ok(seat) || u32_at(seat, 0x23c) != 1) {
        return;
    }
    faces = NATIVE(uintptr_t (*)(void), 0x820f68u)();
    if (!ok(faces)) {
        return;
    }
    mii = seat + 0x240;
    body = NATIVE(uint32_t (*)(uintptr_t), 0x821b28u)(mii);
    colour = NATIVE(uint32_t (*)(uintptr_t), 0x821aacu)(mii);
    colour = NATIVE(uint32_t (*)(uint32_t, uint32_t), 0x86ff88u)(body, colour);
    NATIVE(void (*)(int32_t, const uint32_t *, uint32_t, uint32_t), 0x420188u)(
        rec, &chara, colour, NATIVE(mii_size (*)(uintptr_t, uintptr_t), 0x82006cu)(ptr_at(faces, 0x1f8), mii).size);
}

/* The consumer's work for player p's own queue, one event per call as 0x4B9024 does: the event at the head (an 8-byte record,
 * the character id in the low word, a busy byte at +4 that the native leaves queued), its preview write
 * 0x13D234(table, p, chara != -1), then head and count advance. */
static void drain(mk8_chn_block *b, uintptr_t scene, uint32_t p) {
    uintptr_t q = queue(scene, p), events = ptr_at(q, 0), table;
    uint32_t k = p - 4, cap = u32_at(q, 0x8), head = u32_at(q, 0xc), count = u32_at(q, 0x10), slot, chara;
    if ((int32_t)count <= 0 || !cap || cap > 2 || events != q + 0x14) {
        return;
    }
    b->q_used_mask |= 1u << k;
    slot = head >= cap ? head - cap : head;
    if (*(const volatile uint8_t *)(events + 8 * slot + 4)) {
        return;
    }
    chara = *(const volatile uint32_t *)(events + 8 * slot);
    b->drain_events[k]++;
    b->drain_last_chara[k] = chara;
    table = preview_table();
    if (chara == NONE) {
        mii_seat(p);
    }
    if (table) {
        NATIVE(void (*)(uintptr_t, uint32_t, uint32_t), ENTRY_WRITER)(table, p, chara != NONE);
        b->drain_preview[k]++;
    } else {
        b->drain_no_table++;
    }
    put_u32(q, 0xc, head + 1 < cap ? head + 1 : 0);
    put_u32(q, 0x10, count - 1);
}

/* The p >= 4 -> 0 clamp of a queue site: the index the site uses with stride 0x28 from scene + 0x928. */
EXPORT uint32_t mk8_chn_qindex(uint32_t p, uintptr_t scene, uint32_t site) {
    mk8_chn_block *b;
    uint32_t m, n, index;
    if (p < 4) {
        return p;
    }
    b = block();
    if (site >= MK8_CHN_Q_SITES) {
        return 0;
    }
    b->q_calls[site]++;
    b->q_last_site = site;
    b->q_last_p = p;
    b->q_last_scene = scene;
    m = chara_m(scene);
    n = m < 2 ? u32_at(scene, CHARA_N) : 0;
    if (p > 7 || m > 1 || p >= n || mk8_chn_queue_off) {
        b->q_native[site]++;
        b->q_last_index = 0;
        return 0;
    }
    queue_init(b, scene, m);
    b->q_redirect[site]++;
    if (site == MK8_CHN_Q_CONSUME) {
        drain(b, scene, p);
        index = MK8_CHN_Q_DUMMY;
    } else {
        if (site != MK8_CHN_Q_CELL && site != MK8_CHN_Q_ANY) {
            b->q_used_mask |= 1u << (p - 4);
        }
        index = p + MK8_CHN_Q_VSHIFT;
    }
    b->q_last_index = index;
    return index;
}

/* ---- P: the S2 guard, wrapped (link: --wrap=mk8_s2_guard) ------------------------------------------------------------ */

/* which 1 (the preview writes 0x13D234 / 0x13D2BC of 0x4BBBAC) for players 4..R-1 below the object's N on an M6/M8 object:
 * 0, the native runs. Everything else is the S2 guard, so mk8_scm_n_native = 1 (N = 4) keeps the measured m5-v25 behaviour. */
EXPORT uint32_t __wrap_mk8_s2_guard(uint32_t p, uintptr_t scene, uint32_t which) {
    mk8_chn_block *b;
    uint32_t r;
    if (p - 4u > 3u) {
        return __real_mk8_s2_guard(p, scene, which);
    }
    b = block();
    r = owner_r(b);
    if (which == 1 && !mk8_chn_preview_off && chara_m(scene) < 2 && r - 5u <= 3u && p < r && p < u32_at(scene, CHARA_N)) {
        b->preview_pass[p - 4]++;
        return 0;
    }
    b->preview_guard[p - 4]++;
    return __real_mk8_s2_guard(p, scene, which);
}
