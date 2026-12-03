/* SPDX-License-Identifier: MIT */
/* V3-hotkey: players 6..8's buttons reach the kart-parts scene, so their A confirms their parts as players 1..5's does
 * (research H4, coordination/research/parts-cursor-2026-10-27.md). Linked after every other object so that no earlier
 * text entry moves.
 *
 * Why (MEASURED, m5-v58): in six-player kart select P6's cursor moved with pad 6 (the C7-S1 parts poll), but its A on the
 * glider never decided (`v3k` anims 0). Hotkey::UpdateAll 0x8C454C calls Update 0x8C4688(hk, p) for p = 0..4 only, each
 * behind the scene gate 0x8CAB48(scene, p); Switch 2's 0xB386C0 makes nine calls (p 0..7 and the system descriptor 8).
 * Update holds nothing per player: it reads p's descriptor (0x8CF66C at 0x8C46A8, which S2's wrap already answers with
 * pad 5..8's for a module parts scene) and hands the event with p to the scene's handler 0x4C3B70, whose per-player state,
 * row and cursor reads are V3-parts' and V3-kart cursors'.
 *
 * What it does: the BL at 0x8C4648 (mk8_hook_v3h_gate, player 5's gate) runs, on a module PartsM6/M8 scene with R = 6..8,
 * the gate and Update for players 6..R as UpdateAll does for 1..5, then answers player 5's gate natively.
 * Compiled with -mgeneral-regs-only. Switch mk8_v3h_off (BSS): 1 = UpdateAll serves players 1..5 only, as natively. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3H_MAGIC UINT64_C(0x4d4b385633484b59) /* "MK8V3HKY" */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_p;            /* 0x0C the latest player 6..8 whose Update ran */
    uint64_t calls;             /* 0x10 UpdateAll passes on a module parts scene with R = 6..8 */
    uint64_t updates[4];        /* 0x18 Updates run for player 5 + k (k = 1..3; [0] stays 0) */
    uint64_t refused[4];        /* 0x38 ... skipped because 0x8CAB48 refused */
} mk8_v3h_block;
_Static_assert(sizeof(mk8_v3h_block) == 0x58, "mk8_v3h size");

EXPORT mk8_v3h_block mk8_v3h;
EXPORT volatile uint32_t mk8_v3h_off;

extern uint64_t mk8_scm_parts_vt[] __attribute__((visibility("hidden")));
extern volatile uintptr_t mk8_global_owner;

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

static mk8_v3h_block *block(void) {
    mk8_v3h_block *b = &mk8_v3h;
    if (b->magic != V3H_MAGIC) {
        b->magic = V3H_MAGIC;
        b->version = 1;
    }
    return b;
}

static int is_module_parts(uintptr_t scene) {
    return ok(scene) && ptr_at(scene, 0) == (uintptr_t)&mk8_scm_parts_vt[2];
}

static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok(owner) ? u32_at(owner, 0x1fa4) : 0;
}

/* 0x8C4648 (x0 = scene, w1 = 4, x2 = the Hotkey from the stub): players 6..R first, then player 5's gate. */
EXPORT uint32_t mk8_v3h_gate(uintptr_t scene, uint32_t p, uintptr_t hk) {
    mk8_v3h_block *b;
    uint32_t r, q;
    if (!mk8_v3h_off && ok(hk) && is_module_parts(scene) && (r = owner_r()) - 6u <= 2u) {
        b = block();
        b->calls++;
        for (q = 5; q < r; ++q) {
            if (NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, q) & 1) {
                NATIVE(void (*)(uintptr_t, uint32_t), 0x8c4688)(hk, q);
                b->updates[q - 4]++;
                b->last_p = q;
            } else {
                b->refused[q - 4]++;
            }
        }
    }
    return NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, p);
}
