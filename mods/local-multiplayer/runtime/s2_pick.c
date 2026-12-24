// SPDX-License-Identifier: MIT
/* S2: player 5 (local 4) picks and confirms its own character with its own cursor on the character-select grid, natively,
 * instead of the C6 scaffold picking for it. Design source: the S23 pick research (addresses and words only). Separate
 * object, linked last, so that no existing symbol, stub or record moves; the stubs are in s2_hooks.S.
 *
 * What it adds (every path needs `mk8_s2_off` == 0, 5 <= R <= 8 with R = [captured global owner + 0x1FA4], the character-select
 * scene class (vptr main+0x1278940) and a player index of 4..R-1; index 0..3 is always the native path):
 *
 *   - Hover events. The C7-S1 poll moves the sidecar row of player 4+k but emits none of the pane events 0x8BF908 emits.
 *     After the whole poll wrapper 0x8C0598 (record 0x8CC970) mk8_s2_post_poll reads the sidecar row from the C7-S1 mirror
 *     (mk8_cs1.row_state / row_sel, kept up to date by every sidecar poll) and, when the selection changed, builds the same
 *     events 0x8BF908 builds (0x8C4484 for the defaults, then +0x20 manager, +0x28 mode, +0x2C player, +0x30 bits, +0x34
 *     toggle) and sends them through pane->vt[0x58]: the first placement is an enter with toggle 1, a move is a leave (mode 1)
 *     on the old pane and an enter (mode 0) on the new one followed by `[0x8CF5B0() + 0x30] |= 1 << p`. The scene handler
 *     0x4BBBAC turns the enter into the owner-array stores (the C8/M5a shims put them into mk8_extra_selection for p >= 4).
 *   - Descriptor reroutes: for 4 <= p <= 7 the UI input getter 0x8CF66C returns the Invalid sentinel (p = 4) or player 1's
 *     descriptor (5..7). The five BL sites that read it for the pad (Hotkey::Update 0x8C46A8, the touch helpers 0x8C4AA0 and
 *     0x8C4DF0, Button::Update 0x8C527C, and the scene handler 0x4BBBAC at 0x4BBC7C) get mk8_extended_get_handle(p) instead;
 *     the IsSelected clamp 0x8BE730 in Hotkey::Update is answered from the sidecar row. The 0x4BBC7C site also taps the event
 *     (mode, player) into ev_hist.
 *   - Guards: the mode 2 / mode 0 side effects of 0x4BBBAC that cannot serve p >= 4 are skipped and counted: the special
 *     character page push 0x4BC4DC, the record setter 0x420274, the 3D preview writes 0x13D234 / 0x13D2BC.
 *   - S2b, the ready machine: mk8_hi_status_step ports the cases 4 to 7 of the scene status loop 0x4B985C for the sidecar
 *     status slots (scene + 0xA28 + 8k). It runs from the existing 0x4BA6B0 hook (the ready-count bound of 0x4BA610): the
 *     link wraps mk8_autoready_bound (--wrap), so the hook stub of C6 is untouched and every earlier record stays
 *     byte-identical. Around the C6 scaffold the wrapper holds mk8_dev_autoready at 0 and applies the scaffold's own writes
 *     itself for a slot that has not reached status 7 within 600 frames after players 1..4 are all at status 7 (the timed
 *     fallback), only for a player without a placed cursor (one who has a cursor is still choosing) and only while the master switch mk8_dev_autoready is nonzero.
 *   - The C11 make_cursors call `0x8BE5AC(cursor + 0x30, 0)` hides the sidecar cursor it just made; the native builder makes
 *     no such call. Deleting it from c7s1.c would move every later stub, so this object undoes it: once per cursor, the
 *     first post-poll sets the visible bit again (`0x8BE5AC(cursor + 0x30, 1)`).
 *   - S2-D, the decide: two gates and a side effect stood between player 5's A and the native decide. (G1) Hotkey::UpdateAll
 *     0x8C454C asks the pane gate 0x8BE5E4(pane, 4) before Hotkey::Update(hk, 4), and every cell pane is built with the player
 *     mask 0x8000000F, so for p = 4 it is false for every cell (p = 5..7 are not dispatched at all): mk8_s2d_gate, at the BL
 *     0x8C4660, serves the cell panes of the M4 scene for 5 <= R <= 8: it calls Hotkey::Update(hk, p) for p = 5..R-1 when its
 *     own gate holds (the bit of player p & 3 of the mask stands in for the missing bit) and answers the p = 4 gate the same
 *     way, so the native tail runs Update(hk, 4). (G2) The descriptor and IsSelected reroutes asked whether the M4 scene is the
 *     top page of the registry list; that list is sorted by page priority (M4 4, the Chara pages 7, the cursor page 12), so in
 *     character select it never is, and every reroute was inert. They now ask whether the object's own scene is the M4 scene
 *     (the trigger's [+0x10], else its pane's [+0x20]); the old answer is kept as top_is_m4_false, telemetry only. (G5) Cell::
 *     Decide then calls the row lock 0x8C04B8(mgr, p) at 0x435A84, which clamps p >= 4 to row 0 and would lock player 1's row:
 *     mk8_s2d_lock locks the sidecar row instead (mk8_c7s1_lock) and skips the native for p = 4..7.
 *
 * Switches (BSS, 0 = default behaviour): mk8_s2_off (1: every S2 path is the untouched earlier behaviour, including the C6
 * scaffold acting at once), mk8_s2_emit_off (1: no hover events), mk8_s2_tick_native_off (1: the native cursor update
 * 0x8C074C is skipped for p >= 4, the module tick keeps its state). */
#include <stddef.h>
#include <stdint.h>
#include "s2_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define S2_MAGIC UINT64_C(0x4d4b385332303031) /* "MK8S2001" */
#define M4_VPTR UINT64_C(0x1278940)            /* the character-select scene class */
#define FALLBACK_FRAMES 600u                   /* frames after players 1..4 are ready before the scaffold may act */
#define PAD_CANCEL 4u                          /* B in the pad's newly pressed bits ([descriptor + 0x10]) */
#define AUX_FRAMES 10                          /* status 6 lasts this many aux increments, then 7 */
#define CELL_PANE_VPTR UINT64_C(0x12688e8)     /* vptr of the pane part (cell + 0x30) of the M4 character cells (ctor 0x43AAF8) */

typedef struct {
    uint64_t magic;                    /* 0x000 */
    uint32_t version;                  /* 0x008 */
    uint32_t reserved0;
    uint32_t ev_hist[3][8];            /* 0x010 events at the 0x4BBC7C tap: [mode 0 enter, 1 leave, 2 decide][player 0..7] */
    uint32_t ev_other;                 /* 0x070 events with a mode above 2 or a player above 7 */
    uint32_t tap_gate_fail;            /* 0x074 tap events of players 4..7 that S2 did not serve (off, R, scene) */
    uint64_t hk_desc_calls[4];         /* 0x078 Hotkey::Update getter reroutes (0x8C46A8), player 4..7 */
    uint64_t btn_desc_calls[4];        /* 0x098 Button::Update and touch helper reroutes (0x8C527C, 0x8C4AA0, 0x8C4DF0) */
    uint64_t ev_desc_calls[4];         /* 0x0B8 scene handler getter reroutes (0x4BBC7C) */
    uint32_t hk_bits_or[4];            /* 0x0D8 OR of the trigger bits Hotkey::Update tests ([desc+0x10] or [desc+0x14]) */
    uint32_t hk_bits_last[4];          /* 0x0E8 */
    uint64_t hk_isel_calls[4];         /* 0x0F8 IsSelected (0x8C472C) answered from the sidecar row */
    uint64_t hk_isel_true[4];          /* 0x118 ... of which true */
    uint64_t emit_enter[4];            /* 0x138 enter events (mode 0), first placements included */
    uint64_t emit_leave[4];            /* 0x158 leave events (mode 1) */
    uint64_t emit_first[4];            /* 0x178 first placements (enter with toggle 1) */
    uint64_t emit_skip[4];             /* 0x198 selection changes not emitted (switch, pane or handler unusable) */
    uint64_t decide_seen[4];           /* 0x1B8 mode 2 events at the tap */
    uint64_t push_calls[4];            /* 0x1D8 page pushes (0x4BC4DC) of player 4..7 */
    uint64_t push_skipped[4];          /* 0x1F8 ... skipped (their record was player 1's) */
    uint64_t guard_skip_420274[4];     /* 0x218 record setter 0x420274 skipped */
    uint64_t guard_skip_13d[4];        /* 0x238 3D preview writes 0x13D234 / 0x13D2BC skipped */
    uint32_t pick_char[4];             /* 0x258 [cell + 0x3CC] of the latest enter event of player 4 + k */
    uint32_t status_after[4];          /* 0x268 sidecar status word after the latest poll wrapper */
    uint32_t bit1a8_after[4];          /* 0x278 bit p of [scene + 0x1A8] after the latest poll wrapper */
    uint64_t st_calls;                 /* 0x288 status step runs (M4 scene, 5 <= R <= 8, phase 4 or 6) */
    uint32_t st_hist[4][8];            /* 0x290 status word seen by the step, per slot (7 = 7 or more) */
    uint32_t st_aux[4];                /* 0x310 aux word (scene + 0xA2C + 8k) after the step */
    uint32_t st_case5_state[4];        /* 0x320 [page 0x88 + k + 0x120] at the latest case 5 */
    uint64_t st_page_missing[4];       /* 0x330 case 5 or fallback with page 0x88 + k missing or not castable */
    uint64_t st_14a704[4];             /* 0x350 case 4 -> 1 transitions */
    uint32_t ready_mask;               /* 0x370 bit i (< 8): status(i) == 7 at the latest ready hook */
    uint32_t humans_ready_frames;      /* 0x374 consecutive ready hooks with players 1..4 all at status 7 */
    uint64_t native_ready[4];          /* 0x378 status 6 -> 7 done by the step */
    uint64_t scaffold_fallbacks[4];    /* 0x398 timed fallback writes (the C6 auto-ready acting after 600 frames) */
    uint64_t fb_skip_master[4];        /* 0x3B8 fallback due but mk8_dev_autoready is 0 */
    uint64_t tick_native_calls[4];     /* 0x3D8 native 0x8C074C calls for p >= 4 that ran */
    uint64_t tick_native_skipped[4];   /* 0x3F8 ... skipped by mk8_s2_tick_native_off */
    uint64_t rb_calls;                 /* 0x418 ready hook entries with S2 on */
    uint64_t rb_off;                   /* 0x420 reserved, always 0 (a switched-off wrapper reads and writes nothing of S2) */
    uint64_t rb_gate;                  /* 0x428 ... with R, the scene or the owner failing the gate */
    uint32_t last_r;                   /* 0x430 */
    uint32_t emit_last_sel[4];         /* 0x434 the cell player 4 + k was last entered on (0xFFFFFFFF none) */
    uint64_t unhide_calls[4];          /* 0x448 sidecar cursors shown again (0x8BE5AC(cursor + 0x30, 1)) */
    uint32_t unhide_mask;              /* 0x468 */
    uint32_t reserved1;
    /* S2-D (version 2), appended: nothing above moves. Index k of the [4] arrays is player 4 + k. */
    uint64_t gate_calls;               /* 0x470 gate helper entries with S2 on (the stub tail-branches to the native for R outside 5..8) */
    uint64_t gate_serve;               /* 0x478 ... served: 5 <= R <= 8 and a cell pane of the M4 scene */
    uint64_t gate_true[4];             /* 0x480 served gate(p) evaluations that were true (p = 4 is the answer the native tail acts on) */
    uint64_t hi_updates[4];            /* 0x4A0 Hotkey::Update(hk, p) this gate caused: p >= 5 called here, p = 4 released by the answer */
    uint64_t lock_calls[4];            /* 0x4C0 decide row locks (0x435A84) served from the sidecar row */
    uint64_t lock_native;              /* 0x4E0 ... locks of p >= 4 left to the native 0x8C04B8 (R outside 5..8 or another scene) */
    uint64_t top_is_m4_false;          /* 0x4E8 served reroutes for which the old test "the M4 scene is the top page" said no */
} mk8_s2_block;

_Static_assert(sizeof(mk8_s2_block) == MK8_S2_BLOCK_SIZE, "s2 block size");
_Static_assert(offsetof(mk8_s2_block, ev_hist) == 0x010, "s2 ev_hist");
_Static_assert(offsetof(mk8_s2_block, hk_desc_calls) == 0x078, "s2 hk_desc_calls");
_Static_assert(offsetof(mk8_s2_block, emit_enter) == 0x138, "s2 emit_enter");
_Static_assert(offsetof(mk8_s2_block, pick_char) == 0x258, "s2 pick_char");
_Static_assert(offsetof(mk8_s2_block, st_calls) == 0x288, "s2 st_calls");
_Static_assert(offsetof(mk8_s2_block, st_hist) == 0x290, "s2 st_hist");
_Static_assert(offsetof(mk8_s2_block, ready_mask) == 0x370, "s2 ready_mask");
_Static_assert(offsetof(mk8_s2_block, native_ready) == 0x378, "s2 native_ready");
_Static_assert(offsetof(mk8_s2_block, tick_native_calls) == 0x3d8, "s2 tick_native_calls");
_Static_assert(offsetof(mk8_s2_block, rb_calls) == 0x418, "s2 rb_calls");
_Static_assert(offsetof(mk8_s2_block, emit_last_sel) == 0x434, "s2 emit_last_sel");
_Static_assert(offsetof(mk8_s2_block, unhide_calls) == 0x448, "s2 unhide_calls");
_Static_assert(offsetof(mk8_s2_block, unhide_mask) == 0x468, "s2 unhide_mask");
_Static_assert(offsetof(mk8_s2_block, gate_calls) == 0x470, "s2 gate_calls");
_Static_assert(offsetof(mk8_s2_block, gate_serve) == 0x478, "s2 gate_serve");
_Static_assert(offsetof(mk8_s2_block, gate_true) == 0x480, "s2 gate_true");
_Static_assert(offsetof(mk8_s2_block, hi_updates) == 0x4a0, "s2 hi_updates");
_Static_assert(offsetof(mk8_s2_block, lock_calls) == 0x4c0, "s2 lock_calls");
_Static_assert(offsetof(mk8_s2_block, lock_native) == 0x4e0, "s2 lock_native");
_Static_assert(offsetof(mk8_s2_block, top_is_m4_false) == 0x4e8, "s2 top_is_m4_false");

EXPORT mk8_s2_block mk8_s2;
/* Host switches, BSS so the initial value is 0. */
EXPORT volatile uint32_t mk8_s2_off;              /* 1: S2 is off, everything is the earlier behaviour */
EXPORT volatile uint32_t mk8_s2_emit_off;         /* 1: no hover events */
EXPORT volatile uint32_t mk8_s2_tick_native_off;  /* 1: skip the native cursor update 0x8C074C for p >= 4 */

/* The compiled schema: version, block size, then the field offsets in build.py's S2_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_s2_block, f)
EXPORT const uint32_t mk8_s2_layout[MK8_S2_LAYOUT_WORDS] = {
    MK8_S2_VERSION, (uint32_t)sizeof(mk8_s2_block),
    CF(magic), CF(version), CF(ev_hist), CF(ev_other), CF(tap_gate_fail), CF(hk_desc_calls), CF(btn_desc_calls),
    CF(ev_desc_calls), CF(hk_bits_or), CF(hk_bits_last), CF(hk_isel_calls), CF(hk_isel_true), CF(emit_enter), CF(emit_leave),
    CF(emit_first), CF(emit_skip), CF(decide_seen), CF(push_calls), CF(push_skipped), CF(guard_skip_420274),
    CF(guard_skip_13d), CF(pick_char), CF(status_after), CF(bit1a8_after), CF(st_calls), CF(st_hist), CF(st_aux),
    CF(st_case5_state), CF(st_page_missing), CF(st_14a704), CF(ready_mask), CF(humans_ready_frames), CF(native_ready),
    CF(scaffold_fallbacks), CF(fb_skip_master), CF(tick_native_calls), CF(tick_native_skipped), CF(rb_calls), CF(rb_off),
    CF(rb_gate), CF(last_r), CF(emit_last_sel), CF(unhide_calls), CF(unhide_mask),
    CF(gate_calls), CF(gate_serve), CF(gate_true), CF(hi_updates), CF(lock_calls), CF(lock_native), CF(top_is_m4_false),
};

/* Hidden declarations: with -fno-plt a default-visibility function would be called through a GOT slot, and the module has
 * none (build.py asserts it). */
extern volatile uintptr_t mk8_global_owner;
extern volatile uint32_t mk8_extra_selection[5][4];
extern volatile uint32_t mk8_dev_autoready;
extern volatile uint32_t mk8_v3pg[16]; /* v3_pause_page.c: [0] Ounce pause page humans (0 = native page) */
extern volatile uint32_t mk8_autoready_pick[4][4];
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
/* The sidecar row lock of S2-D (c7s1.c): the row of player p (4..7) of the manager, as the native 0x8C04B8 locks row p for p < 4. */
extern uint32_t mk8_c7s1_lock(void *manager, uint32_t p) __attribute__((visibility("hidden")));
/* The address of player p's sidecar row minus 0x28 (c7s1.c); an all-zero row when the manager has none. */
extern uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));
/* The C6 ready-count bound and scaffold: the link wraps it (--wrap=mk8_autoready_bound), so the unchanged hook stub of
 * 0x4BA6B0 calls mk8_s2_ready_bound and this is the original. */
extern uint32_t __real_mk8_autoready_bound(void *scene, void *owner, uint32_t n) __attribute__((visibility("hidden")));
/* The C7-S1 block, read through its symbol (the offsets are pinned by MK8_S2_CS1_* and asserted by build.py). */
extern volatile uint8_t mk8_cs1_bytes[] __asm__("mk8_cs1") __attribute__((visibility("hidden")));

/* Per-player memory of the latest pane event (not part of the block): the manager it was for and the cell entered. */
static struct {
    uintptr_t mgr;
    int32_t sel;
    uint32_t activated;            /* low word of the row's activation count at the latest step */
} em[4];
static uintptr_t unhide_ptr[4];

static inline int ok(const void *pointer) {
    uintptr_t address = (uintptr_t)pointer;
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint32_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline uint32_t cs1_u32(uint32_t offset) {
    return *(const volatile uint32_t *)((uintptr_t)mk8_cs1_bytes + offset);
}

static inline uintptr_t cs1_ptr(uint32_t offset) {
    return *(const volatile uintptr_t *)((uintptr_t)mk8_cs1_bytes + offset);
}

#define NATIVE(type, offset) ((type)(main_base() + UINT64_C(offset)))

static mk8_s2_block *block(void) {
    mk8_s2_block *b = &mk8_s2;
    if (b->magic != S2_MAGIC) {
        b->version = MK8_S2_VERSION;
        b->emit_last_sel[0] = b->emit_last_sel[1] = b->emit_last_sel[2] = b->emit_last_sel[3] = 0xffffffffu;
        b->magic = S2_MAGIC;
    }
    return b;
}

/* R = [captured global owner + 0x1FA4]; 0xFFFFFFFF with no owner. */
static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok((const void *)owner) ? u32_at(owner, 0x1fa4) : 0xffffffffu;
}

static int scene_is_m4(uintptr_t scene) {
    return ok((const void *)scene) && ptr_at(scene, 0) == main_base() + M4_VPTR;
}

/* The scene on top of the registry scene stack ([registry + 0xB50] count, [+ 0xB58] array) is the M4 scene. The trigger
 * sites (Hotkey::Update, Button::Update) have no scene in a register. */
static int top_is_m4(void) {
    uintptr_t registry = NATIVE(uintptr_t (*)(void), 0x8ce1a0)();
    int32_t count;
    uintptr_t vector;
    if (!ok((const void *)registry)) {
        return 0;
    }
    count = (int32_t)u32_at(registry, 0xb50);
    vector = ptr_at(registry, 0xb58);
    if (count <= 0 || count > 32 || !ok((const void *)vector)) {
        return 0;
    }
    return scene_is_m4(ptr_at(vector, 8u * (uint32_t)(count - 1)));
}

/* Player p (4..7) is served by S2 when S2 is on, 5 <= R <= 8, p < R and the scene is the M4 scene. */
static int gate_scene(uintptr_t scene, uint32_t p) {
    uint32_t r;
    if (mk8_s2_off) {
        return 0;
    }
    r = owner_r();
    return r >= 5 && r <= 8 && p < r && scene_is_m4(scene);
}

/* S2-D: the scene a trigger (Hotkey or Button; both keep the scene sink at +0x10 and the pane at +0x18, see Hotkey::UpdateAll
 * 0x8C454C and Button::UpdateAll 0x8C5130) belongs to: [obj + 0x10] when it is set, else the pane's scene [[obj + 0x18] + 0x20].
 * 0 when neither is usable. This replaces the old test "the M4 scene is the top page of the registry list", which is never true
 * in character select (the list is sorted by priority and the Chara and cursor pages sit above the grid). */
static uintptr_t object_scene(uintptr_t obj) {
    uintptr_t scene, pane;
    if (!ok((const void *)obj)) {
        return 0;
    }
    scene = ptr_at(obj, 0x10);
    if (scene) {
        return scene;
    }
    pane = ptr_at(obj, 0x18);
    return ok((const void *)pane) ? ptr_at(pane, 0x20) : 0;
}

/* ---- descriptor reroutes ---------------------------------------------------------------------------- */

/* 0x8C46A8 (site 0: obj = the Hotkey) and the Button sites 0x8C527C, 0x8C4AA0, 0x8C4DF0 (site 1: obj = the Button). Returns
 * the sidecar descriptor of player p (4..7), or 0: the stub then calls the native getter. Served when the trigger's own scene is
 * the M4 scene (S2-D: not when the M4 scene is the top page of the registry list), 5 <= R <= 8 and p < R. */
EXPORT void *mk8_s2_desc(uint32_t p, uintptr_t obj, uint32_t site) {
    mk8_s2_block *b = block();
    void *desc;
    uint32_t k = p - 4, bits;
    if (p < 4 || p > 7 || !gate_scene(object_scene(obj), p)) {
        return 0;
    }
    desc = mk8_extended_get_handle(p);
    if (!desc) {
        return 0;
    }
    if (!top_is_m4()) {                /* telemetry only: the old gate would have refused this call */
        b->top_is_m4_false++;
    }
    if (site == 0) {
        b->hk_desc_calls[k]++;
        bits = u32_at((uintptr_t)desc, u8_at(obj, 0x2c) ? 0x14 : 0x10);   /* what Hotkey::Update tests */
        b->hk_bits_last[k] = bits;
        b->hk_bits_or[k] |= bits;
    } else {
        b->btn_desc_calls[k]++;
    }
    return desc;
}

/* 0x4BBC7C inside 0x4BBBAC (x19 = the event, x20 = the scene, w0 = [ev + 0x2C]). Every event that reaches the site is
 * tapped (mode, player), then players 4..7 get their sidecar descriptor. */
EXPORT void *mk8_s2_desc_ev(uint32_t p, uintptr_t ev, uintptr_t scene) {
    mk8_s2_block *b = block();
    uint32_t mode, k;
    int32_t index;
    uintptr_t cell;
    mode = u32_at(ev, 0x28);
    if (mode < 3 && p < 8) {
        b->ev_hist[mode][p]++;
    } else {
        b->ev_other++;
    }
    if (p < 4 || p > 7) {
        return 0;
    }
    k = p - 4;
    if (!gate_scene(scene, p)) {
        b->tap_gate_fail++;
        return 0;
    }
    b->ev_desc_calls[k]++;
    if (mode == 2) {
        b->decide_seen[k]++;
    } else if (mode == 0) {
        index = (int32_t)u32_at(ev, 8);
        cell = (index >= 0 && index <= 0x2f) ? ptr_at(scene, 0x740 + 8u * (uint32_t)index) : 0;
        if (ok((const void *)cell)) {
            b->pick_char[k] = u32_at(cell, 0x3cc);
        }
    }
    return mk8_extended_get_handle(p);
}

/* 0x8C472C: IsSelected(pane, p) for p >= 4, answered from the sidecar row of the pane's manager (state >= 3 and selected ==
 * [pane + 0x68]; the native clamps p to row 0). 0: not served (the stub calls the native), 1: false, 2: true. Served when the
 * pane's own scene [pane + 0x20] is the M4 scene (S2-D), 5 <= R <= 8, p < R and the pane's manager has sidecar rows (every
 * manager without them shares one idle row, so rows 4 and 5 are then not 0x20 apart).
 * The live rows are read, not C7-S1's telemetry of the latest polled manager: character select polls a second manager between
 * the grid's poll and the grid's triggers, so that test refused every call and the native answered from player 1's row. Player
 * 5's A then ran the decide of player 1's cell: the white plate appeared on player 1's character (MEASURED, native runtime). */
EXPORT uint32_t mk8_s2_isel(uintptr_t pane, uint32_t p) {
    mk8_s2_block *b = block();
    uintptr_t mgr, row;
    uint32_t k = p - 4, result;
    if (p < 4 || p > 7 || !ok((const void *)pane) || !gate_scene(ptr_at(pane, 0x20), p)) {
        return 0;
    }
    mgr = ptr_at(pane, 0x60);
    if (!ok((const void *)mgr) || mk8_c7s1_row((void *)mgr, 5, 0) - mk8_c7s1_row((void *)mgr, 4, 0) != 0x20) {
        return 0;
    }
    row = mk8_c7s1_row((void *)mgr, p, 0) + 0x28;
    result = (int32_t)u32_at(row, 0) >= 3 && u32_at(row, 8) == u32_at(pane, 0x68);
    if (!top_is_m4()) {                /* telemetry only: the old gate would have refused this call */
        b->top_is_m4_false++;
    }
    b->hk_isel_calls[k]++;
    b->hk_isel_true[k] += result;
    return 1 + result;
}

/* ---- guards on the side effects of 0x4BBBAC ---------------------------------------------------------- */

/* 0x4BC4DC: 8CAB10(scene, rec) with rec = scene + 0x660 + 0x28 * clamp(p) (player 1's record for p >= 4) or scene + 0x248
 * (untouched). Returns 1 to skip the call. x2 = the event register x19 (valid unless rec is scene + 0x248, which the stub
 * and this function both test first). */
EXPORT uint32_t mk8_s2_push(uintptr_t scene, uintptr_t rec, uintptr_t ev) {
    mk8_s2_block *b = block();
    uint32_t p, k;
    if (rec == scene + 0x248) {
        return 0;
    }
    p = u32_at(ev, 0x2c);
    if (p < 4 || p > 7 || !gate_scene(scene, p)) {
        return 0;
    }
    k = p - 4;
    b->push_calls[k]++;
    if (rec >= scene + 0x660 && rec < scene + 0x700) {
        b->push_skipped[k]++;
        return 1;
    }
    return 0;
}

/* 0x4BC124 (which 0: the record setter 0x420274), 0x4BC554 and 0x4BC574 (which 1: the 3D preview writes 0x13D234 and
 * 0x13D2BC, which index a four-entry table). x20 = the scene of 0x4BBBAC. Returns 1 to skip the call. */
EXPORT uint32_t mk8_s2_guard(uint32_t p, uintptr_t scene, uint32_t which) {
    mk8_s2_block *b = block();
    if (p < 4 || p > 7 || !gate_scene(scene, p)) {
        return 0;
    }
    if (which == 0) {
        b->guard_skip_420274[p - 4]++;
    } else {
        b->guard_skip_13d[p - 4]++;
    }
    return 1;
}

/* Entry of the native cursor update 0x8C074C(mgr, p), called for p >= 4 only (index 0..3 replays the displaced word). Returns
 * 1 to skip the native body. */
EXPORT uint32_t mk8_s2_curtick(uintptr_t mgr, uint32_t p) {
    mk8_s2_block *b = block();
    (void)mgr;
    if (p < 4 || p > 7) {
        return 0;
    }
    if (mk8_s2_tick_native_off) {
        b->tick_native_skipped[p - 4]++;
        return 1;
    }
    b->tick_native_calls[p - 4]++;
    return 0;
}

/* ---- hover events (the emission half of 0x8BF908) ---------------------------------------------------- */

/* One pane event as 0x8BF908 builds it: 0x8C4484 fills the defaults, then +0x20 manager, +0x28 mode, +0x2C player, +0x30
 * bits, +0x34 toggle, and pane->vt[0x58](pane, &event). Returns 0 when the pane or its handler is unusable. */
static int emit_event(uintptr_t mgr, uintptr_t pane, uint32_t mode, uint32_t p, uint32_t bits, uint32_t toggle) {
    uint64_t event[8];
    uintptr_t base, vtable, handler;
    uint32_t i;
    if (!ok((const void *)pane)) {
        return 0;
    }
    vtable = ptr_at(pane, 0);
    handler = ok((const void *)vtable) ? ptr_at(vtable, 0x58) : 0;
    if (!handler) {
        return 0;
    }
    for (i = 0; i < 8; ++i) {
        ((volatile uint64_t *)event)[i] = 0;
    }
    NATIVE(void (*)(void *), 0x8c4484)(event);
    base = (uintptr_t)event;
    *(volatile uint64_t *)(base + 0x20) = mgr;
    *(volatile uint32_t *)(base + 0x28) = mode;
    *(volatile uint32_t *)(base + 0x2c) = p;
    *(volatile uint32_t *)(base + 0x30) = bits;
    *(volatile uint8_t *)(base + 0x34) = (uint8_t)toggle;
    ((void (*)(uintptr_t, void *))handler)(pane, event);
    return 1;
}

static void emit_step(mk8_s2_block *b, uintptr_t mgr, uint32_t k, uint32_t p, uint32_t state, uint32_t sel, uint32_t count,
                      uintptr_t vector) {
    uintptr_t new_pane, old_pane, table;
    uint32_t bits = cs1_u32(MK8_S2_CS1_BITS_LAST + 4 * k);
    uint32_t activated = cs1_u32(MK8_S2_CS1_ACTIVATED + 8 * k);
    /* A new visit to the screen resets and activates the row within one poll, so its idle state is never seen here. Without the
     * count, a player whose cell is the one of the last visit sent no enter event and kept the racer a CPU had in that seat. */
    if (em[k].mgr != mgr || em[k].activated != activated) {
        em[k].mgr = mgr;
        em[k].activated = activated;
        em[k].sel = -1;
        b->emit_last_sel[k] = 0xffffffffu;
    }
    if (state < 3) {                   /* idle or not placed yet: the next placement is a first placement again */
        em[k].sel = -1;
        b->emit_last_sel[k] = 0xffffffffu;
        return;
    }
    if (state > 5 || (int32_t)sel == em[k].sel) {   /* picking or ready (no more moves), or nothing changed */
        return;
    }
    if (mk8_s2_emit_off || sel >= count) {
        b->emit_skip[k]++;
        return;
    }
    new_pane = ptr_at(vector, 8u * sel);
    if (em[k].sel < 0) {               /* the first placement: an enter with toggle 1, no input-consumed bit */
        if (!emit_event(mgr, new_pane, 0, p, 0, 1)) {
            b->emit_skip[k]++;
            return;
        }
        b->emit_first[k]++;
        b->emit_enter[k]++;
    } else {                           /* a move: leave the old cell, enter the new one, mark the input consumed */
        old_pane = (uint32_t)em[k].sel < count ? ptr_at(vector, 8u * (uint32_t)em[k].sel) : 0;
        if (emit_event(mgr, old_pane, 1, p, bits, 0)) {
            b->emit_leave[k]++;
        }
        if (!emit_event(mgr, new_pane, 0, p, bits, 0)) {
            b->emit_skip[k]++;
            return;
        }
        b->emit_enter[k]++;
        table = NATIVE(uintptr_t (*)(void), 0x8cf5b0)();
        if (ok((const void *)table)) {
            put_u32(table, 0x30, u32_at(table, 0x30) | (1u << p));
        }
    }
    em[k].sel = (int32_t)sel;
    b->emit_last_sel[k] = sel;
}

/* The wrap of the poll wrapper 0x8C0598 (record 0x8CC970; the stub calls the native first, x0 = the manager). Runs for
 * 5 <= R <= 8 only. First the sidecar cursors are shown once (the stray hide of make_cursors), then per player 4..R-1 the
 * status words are recorded and the selection change of the sidecar row is sent as pane events. The row is read from the
 * C7-S1 mirror, valid when the latest sidecar poll ran for this manager. */
EXPORT void mk8_s2_post_poll(uintptr_t mgr) {
    mk8_s2_block *b = block();
    uintptr_t scene, vector, cursor;
    uint32_t r = owner_r(), k, p, count;
    if (mk8_s2_off || r < 5 || r > 8 || !ok((const void *)mgr)) {
        return;
    }
    scene = ptr_at(mgr, 8);
    if (!scene_is_m4(scene)) {
        return;
    }
    for (k = 0; k + 4 < r; ++k) {
        cursor = cs1_ptr(MK8_S2_CS1_CURSOR_PTR + 8 * k);
        if (ok((const void *)cursor) && unhide_ptr[k] != cursor) {
            NATIVE(void (*)(uintptr_t, uint32_t), 0x8be5ac)(cursor + 0x30, 1);
            unhide_ptr[k] = cursor;
            b->unhide_calls[k]++;
            b->unhide_mask |= 1u << k;
        }
    }
    count = u32_at(mgr, 0x10);
    vector = ptr_at(mgr, 0x18);
    if (!count || !ok((const void *)vector) || cs1_ptr(MK8_S2_CS1_POLL_LAST_MGR) != mgr) {
        return;
    }
    for (p = 4; p < r; ++p) {
        k = p - 4;
        b->status_after[k] = u32_at(scene, 0xa28 + 8u * k);
        b->bit1a8_after[k] = (u32_at(scene, 0x1a8) >> p) & 1;
        emit_step(b, mgr, k, p, cs1_u32(MK8_S2_CS1_ROW_STATE + 4 * k), cs1_u32(MK8_S2_CS1_ROW_SEL + 4 * k), count, vector);
    }
}

/* ---- S2b: the ready machine ---------------------------------------------------------------------------- */

/* The Chara page 0x88 + k of the sidecar slot k: the registry lookup 0x8CD5FC and the class cast the native loop uses
 * (typeinfo slot [main+0x1309CE0], initialised behind the guard byte whose pointer is at [main+0x1309CD8]), as the C6
 * scaffold checks it. 0 when any step fails: the page is never dereferenced then. */
static uintptr_t chara_page(uint32_t k) {
    uintptr_t base = main_base(), guard = ptr_at(base, 0x1309cd8), typeinfo = ptr_at(base, 0x1309ce0);
    uintptr_t registry, page, vtable, is_kind;
    uint32_t id = 0x88 + k;
    if (!ok((const void *)guard) || !(u8_at(guard, 0) & 1) || !ok((const void *)typeinfo)) {
        return 0;
    }
    registry = NATIVE(uintptr_t (*)(void), 0x8ce1a0)();
    if (!ok((const void *)registry)) {
        return 0;
    }
    page = NATIVE(uintptr_t (*)(uintptr_t, const uint32_t *), 0x8cd5fc)(registry, &id);
    if (!ok((const void *)page)) {
        return 0;
    }
    vtable = ptr_at(page, 0);
    is_kind = ok((const void *)vtable) ? ptr_at(vtable, 0x10) : 0;
    if (!is_kind || !(((uint64_t(*)(uintptr_t, uintptr_t))is_kind)(page, typeinfo) & 1)) {
        return 0;
    }
    return page;
}

static uint32_t status_of(uintptr_t scene, uint32_t i) {
    return i < 4 ? u32_at(scene, 0x904 + 8u * i) : u32_at(scene, 0xa28 + 8u * (i - 4));
}

/* The reverse of the row lock: what the native cell cancel does for players 1..4 (0x8C0548 on the row, then the cell's own reset).
 * The native cancel clamps p >= 4 to row 0 and would unlock player 1, so the cell is called with player -1, which makes it leave the
 * rows alone, and the sidecar row is unlocked here: 6 -> 5, 7 -> 3 without a cursor size and 4 with one. */
static void unlock_row(uintptr_t mgr, uint32_t p) {
    uintptr_t row, vector, pane, vtable, cancel;
    uint32_t state, selected;
    if (!ok((const void *)mgr)) {
        return;
    }
    row = mk8_c7s1_row((void *)mgr, p, 0) + 0x28;
    state = u32_at(row, 0);
    if (state != 6 && state != 7) {
        return;
    }
    put_u32(row, 0, state == 6 ? 5 : (u32_at(row, 0xc) == 0xffffffffu ? 3 : 4));
    selected = u32_at(row, 8);
    vector = ptr_at(mgr, 0x18);
    pane = ok((const void *)vector) && selected < u32_at(mgr, 0x10) ? ptr_at(vector, 8u * selected) : 0;
    vtable = ok((const void *)pane) ? ptr_at(pane, 0) : 0;
    cancel = ok((const void *)vtable) ? ptr_at(vtable, 0x28) : 0;
    if (cancel) {
        ((void (*)(uintptr_t, uint32_t))cancel)(pane, 0xffffffffu);
    }
}

/* 0x4B93C4, in place of 0x8CAD28(scene, p): the "buy the Booster Course Pass" notice closed, and the player whose pick it refused may
 * choose again. The game's own answer about the racer is not touched: it has already put the status back to 3 and the "may choose" bit
 * on, for every player. Only its row unlock clamps p >= 4 to row 0, so the row that mk8_s2d_lock had locked stayed locked: the cell
 * kept its plate, the player could not move off it, and each new A ran the same refused pick. It also took player 1's plate away when
 * player 1 had already chosen. Players 1..4 and every other scene: the native call. */
EXPORT void mk8_s2_refused(uintptr_t scene, uint32_t p) {
    if (p < 4 || p > 7 || !gate_scene(scene, p)) {
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8cad28)(scene, p);
        return;
    }
    unlock_row(ptr_at(scene, 0x1b0), p);
}

/* Player p (4..7) takes the pick back with B, as case 7 of the native status loop does for players 1..4: status 3 (choosing), the
 * player's "may choose" bit, the row and its cell, the racer's animation (0x14B318, the reverse of 0x14B27C) and the cancel sound.
 * The native loop has this case only in phase 4 and while 0x4B1398 is false. */
static void take_back(uintptr_t scene, uint32_t p) {
    uintptr_t desc = (uintptr_t)mk8_extended_get_handle(p);
    if (!desc || !(u32_at(desc, 0x10) & PAD_CANCEL) || (NATIVE(uint32_t (*)(void), 0x4b1398)() & 1)) {
        return;
    }
    put_u32(scene, 0xa28 + 8u * (p - 4), 3);
    put_u32(scene, 0x1a8, u32_at(scene, 0x1a8) | (1u << p));
    unlock_row(ptr_at(scene, 0x1b0), p);
    NATIVE(void (*)(uint32_t), 0x14b318)(p);
    NATIVE(void (*)(uintptr_t, uintptr_t, uint32_t), 0x8c78c)(main_base() + 0xed879f, main_base() + 0xeea07f, p);
}

/* A C port of the cases 4, 5, 6 and 7 (take_back) of the scene status loop 0x4B985C for the sidecar status slots (scene + 0xA28 + 8k, aux
 * word +4): 4 -> 1 when 0x14A704(p) holds; 5 -> 6 (aux 0, 0x14B27C(p)) when [page 0x88 + k + 0x120] is 2 or less or 8 or
 * more; 6: the aux word counts to 10, then 7. Status 3 arrives through 0x4B54A4 and status 5 through the 0x4BBEBC shim
 * (the decide event), as for players 1..4. Runs for M4 scene, 5 <= R <= 8 and [scene + 0x120] in {4, 6}, as the native loop
 * does. A missing page is counted, never dereferenced. */
EXPORT void mk8_hi_status_step(void *scene_pointer) {
    mk8_s2_block *b = block();
    uintptr_t scene = (uintptr_t)scene_pointer, page;
    uint32_t r, phase, k, p, status, aux, page_state;
    if (mk8_s2_off) {
        return;
    }
    r = owner_r();
    if (r < 5 || r > 8 || !scene_is_m4(scene)) {
        return;
    }
    phase = u32_at(scene, 0x120);
    if (phase != 4 && phase != 6) {
        return;
    }
    b->st_calls++;
    for (k = 0; k + 4 < r; ++k) {
        p = 4 + k;
        status = u32_at(scene, 0xa28 + 8u * k);
        b->st_hist[k][status < 7 ? status : 7]++;
        if (status == 4) {
            if (NATIVE(uint32_t (*)(uint32_t), 0x14a704)(p) & 1) {
                put_u32(scene, 0xa28 + 8u * k, 1);
                b->st_14a704[k]++;
            }
        } else if (status == 5) {
            page = chara_page(k);
            if (!page) {
                b->st_page_missing[k]++;
            } else {
                page_state = u32_at(page, 0x120);
                b->st_case5_state[k] = page_state;
                if (!((int32_t)page_state > 2 && (int32_t)page_state < 8)) {
                    put_u32(scene, 0xa28 + 8u * k, 6);
                    put_u32(scene, 0xa2c + 8u * k, 0);
                    NATIVE(void (*)(uint32_t), 0x14b27c)(p);
                }
            }
        } else if (status == 6) {
            aux = u32_at(scene, 0xa2c + 8u * k);
            if ((int32_t)aux < AUX_FRAMES) {
                put_u32(scene, 0xa2c + 8u * k, aux + 1);
            } else {
                put_u32(scene, 0xa28 + 8u * k, 7);
                b->native_ready[k]++;
            }
        } else if (status == 7 && phase == 4) {
            take_back(scene, p);
        }
        b->st_aux[k] = u32_at(scene, 0xa2c + 8u * k);
    }
}

/* The C6 auto-ready of slot k as the scaffold writes it (ar_apply in guest.c): the picks of mk8_autoready_pick[k], the aux
 * word, status 7. */
static void fallback_apply(mk8_s2_block *b, uintptr_t scene, uint32_t k) {
    uint32_t character = mk8_autoready_pick[k][0];
    mk8_extra_selection[0][k] = character;
    mk8_extra_selection[1][k] = character;
    mk8_extra_selection[2][k] = mk8_autoready_pick[k][1];
    mk8_extra_selection[3][k] = mk8_autoready_pick[k][2];
    mk8_extra_selection[4][k] = mk8_autoready_pick[k][3];
    put_u32(scene, 0xa2c + 8u * k, 0);
    put_u32(scene, 0xa28 + 8u * k, 7);
    b->scaffold_fallbacks[k]++;
}

/* One ready hook (once per frame of the ready check 0x4BA610, before the C6 scaffold): the status step, the count of frames
 * with players 1..4 all at status 7, the timed fallback for a slot still short of 7 after FALLBACK_FRAMES of them, and the
 * ready mask. `master` is the host's mk8_dev_autoready (0: no fallback). */
static void ready_frame(mk8_s2_block *b, uintptr_t scene, uint32_t r, uint32_t master) {
    uint32_t i, k, humans = 1, mask = 0;
    for (i = 0; i < 4; ++i) {
        if (u32_at(scene, 0x904 + 8u * i) != 7) {
            humans = 0;
        }
    }
    if (!humans) {
        b->humans_ready_frames = 0;
    } else if (b->humans_ready_frames != 0xffffffffu) {
        b->humans_ready_frames++;
    }
    mk8_hi_status_step((void *)scene);
    for (k = 0; k + 4 < r; ++k) {
        if (status_of(scene, 4 + k) == 7 || b->humans_ready_frames < FALLBACK_FRAMES) {
            continue;
        }
        if (cs1_u32(MK8_S2_CS1_ROW_STATE + 4 * k) >= 3) {   /* the player has a cursor and is still choosing: wait, as the game does */
            continue;
        }
        if (!master) {
            b->fb_skip_master[k]++;
        } else if (!chara_page(k)) {
            b->st_page_missing[k]++;
        } else {
            fallback_apply(b, scene, k);
        }
    }
    for (i = 0; i < r; ++i) {
        if (status_of(scene, i) == 7) {
            mask |= 1u << i;
        }
    }
    b->ready_mask = mask;
}

/* The wrap of mk8_autoready_bound (the C6 ready-count bound and scaffold, called by mk8_hook_ready_bound at 0x4BA6B0 with the
 * scene, the owner and N). With S2 off, or R outside 5..8, or another scene, it is the C6 function unchanged. Otherwise
 * the ready hook runs first, then the C6 function with the master switch held at 0 (so the scaffold does not act at once;
 * the value is put back right after), which still widens the loop bound and keeps its own telemetry. */
EXPORT uint32_t mk8_s2_ready_bound(void *scene_pointer, void *owner, uint32_t n) {
    mk8_s2_block *b;
    uintptr_t scene = (uintptr_t)scene_pointer;
    uint32_t r, master, result;
    if (mk8_s2_off) {                  /* S2 off: the C6 function and nothing else, no read or write of the S2 block */
        return __real_mk8_autoready_bound(scene_pointer, owner, n);
    }
    b = block();
    b->rb_calls++;
    r = owner_r();
    b->last_r = r;
    if (r < 5 || r > 8 || !scene_is_m4(scene) || (uintptr_t)owner != mk8_global_owner) {
        b->rb_gate++;
        return __real_mk8_autoready_bound(scene_pointer, owner, n);
    }
    master = mk8_dev_autoready;
    ready_frame(b, scene, r, master);
    mk8_dev_autoready = 0;
    result = __real_mk8_autoready_bound(scene_pointer, owner, n);
    mk8_dev_autoready = master;
    return result;
}

/* What the link resolves the calls of `mk8_autoready_bound` to (--wrap=mk8_autoready_bound). */
EXPORT uint32_t __wrap_mk8_autoready_bound(void *scene, void *owner, uint32_t n) __attribute__((alias("mk8_s2_ready_bound")));

/* ---- S2-D: the decide ---------------------------------------------------------------------------------- */

/* 0x8BE5E4(pane, p) for p up to 7, with the scene read once: the pane is enabled ([pane + 0x78]), its player mask has bit 31 and
 * the bit of the player, and the scene gate 0x8CAB48(scene, p) holds ([scene + 0x1A8] bit 31 and bit p, phase 4, the input-consumed
 * bit clear, the page 0xB gate). The cell masks are 0x8000000F (players 1..4), so the bit of player p & 3 stands in for the
 * missing bits 4..7: players 5..8 are as eligible as the players 1..4 they borrow the bit from (the C7-S1 poll does the same). */
static int pane_gate(uintptr_t pane, uintptr_t scene, uint32_t p) {
    uint32_t mask;
    if (!u8_at(pane, 0x78)) {
        return 0;
    }
    mask = u32_at(pane, 0x58);
    if (!(mask >> 31) || !(mask & (1u << (p & 3)))) {
        return 0;
    }
    return NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, p) & 1;
}

/* 0x8C4660, the p = 4 pane gate the native instruction of Hotkey::UpdateAll 0x8C454C (x0 = the pane [hk + 0x18], w1 = 4, x19 = the Hotkey;
 * the stub has tail-branched to the native already for R outside 5..8). Returns 0: not served, the stub tail-branches to the native
 * 0x8BE5E4(pane, 4); 1: served, the gate is false; 2: served, the gate is true and the native tail runs Hotkey::Update(hk, 4).
 * Served when S2 is on, 5 <= R <= 8 and the pane is a cell pane of the M4 scene. When served, Hotkey::Update(hk, p) runs here for
 * p = 5..R-1 whose gate is true (they are in no loop of the native code), and then the p = 4 gate is answered the same way. */
EXPORT uint32_t mk8_s2d_gate(uintptr_t pane, uintptr_t hk) {
    mk8_s2_block *b;
    uintptr_t scene;
    uint32_t r, p;
    if (mk8_s2_off) {
        return 0;
    }
    b = block();
    b->gate_calls++;
    r = owner_r();
    if (r < 5 || r > 8 || !ok((const void *)pane) || !ok((const void *)hk)) {
        return 0;
    }
    /* Pause guide (v3_pause_guide.S): on the Ounce page the guide children of players 4..7 carry their own bit
     * 1 << p in the pane mask (only that hook sets bits 4..7). Run Hotkey::Update for p = 5..R-1 through the native
     * gate's own tests with the real bit; p = 4 is left to the native 0x8BE5E4, which tests bit 4 the same way. */
    if (mk8_v3pg[0] && (u32_at(pane, 0x58) & 0xF0u) &&
        ptr_at(pane, 0x20) == *(volatile uint64_t *)&mk8_v3pg[14]) {   /* the pane belongs to the Ounce pause page */
        uint32_t mask = u32_at(pane, 0x58);
        mk8_v3pg[10]++;
        scene = ptr_at(pane, 0x20);
        for (p = 5; p < r; ++p) {
            if (u8_at(pane, 0x78) && (mask >> 31) && (mask & (1u << p)) && ok((const void *)scene) &&
                (NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, p) & 1)) {
                mk8_v3pg[11]++;
                mk8_v3pg[12] = p;
                NATIVE(void (*)(uintptr_t, uint32_t), 0x8c4688)(hk, p);
            }
        }
        return 0;
    }
    if (ptr_at(pane, 0) != main_base() + CELL_PANE_VPTR) {
        return 0;
    }
    scene = ptr_at(pane, 0x20);
    if (!scene_is_m4(scene)) {
        return 0;
    }
    b->gate_serve++;
    for (p = 5; p < r; ++p) {
        if (pane_gate(pane, scene, p)) {
            b->gate_true[p - 4]++;
            b->hi_updates[p - 4]++;
            NATIVE(void (*)(uintptr_t, uint32_t), 0x8c4688)(hk, p);
        }
    }
    if (!pane_gate(pane, scene, 4)) {
        return 1;
    }
    b->gate_true[0]++;
    b->hi_updates[0]++;
    return 2;
}

/* 0x435A84, the row lock `0x8C04B8(mgr, p)` of Cell::Decide 0x435A34 (x0 = the manager [cell + 0x90], w1 = p, x20 = the cell;
 * the stub passes p 4..7 only). The native clamps p >= 4 to row 0, so player 5's A would lock player 1's row. Returns 1 (the stub
 * skips the native) when S2 is on, 5 <= R <= 8 and the cell's scene [cell + 0x50] is the M4 scene: the sidecar row of the manager is
 * locked instead (mk8_c7s1_lock). 0: the native runs (counted in lock_native). */
EXPORT uint32_t mk8_s2d_lock(uintptr_t mgr, uint32_t p, uintptr_t cell) {
    mk8_s2_block *b;
    uint32_t r;
    if (mk8_s2_off) {
        return 0;
    }
    b = block();
    r = owner_r();
    if (p < 4 || p > 7 || r < 5 || r > 8 || !ok((const void *)cell) || !scene_is_m4(ptr_at(cell, 0x50))) {
        b->lock_native++;
        return 0;
    }
    b->lock_calls[p - 4]++;
    mk8_c7s1_lock((void *)mgr, p);
    return 1;
}
