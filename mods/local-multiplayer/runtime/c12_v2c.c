// SPDX-License-Identifier: MIT
/* C12 V2c: a fifth view slot in the race render owner. Linked after V2.0b (c12_v2b.o), so every earlier text entry keeps
 * its module offset.
 *
 * Why. The race's Main ModelScene (the render owner, [G + 0x298]) is created by 0x3C48E4 with a per-view record count of 4,
 * a literal (the native instruction at 0x3C49C4 on the default path, stored to the creation descriptor at 0x3C49C8). Its records
 * (0x3E0 bytes each at [O + 0xF8], count at [O + 0xF0]) hold the G-buffer, queries, shadow state and bounds of one view,
 * and every slot indexer clamps an index at or above the count to record 0. Layers 2..5 take the records 0..3, so the
 * layer 11 bind of V2.0b (the fifth view) gets slot 0xFF, shares record 0 with P1 and crashes the guest within seconds
 * (Task 17). With the count at 5 (or 6) the engine allocates those records itself, registration takes the first free
 * record in ascending order (0x6BB8AC) and the existing V2.0b bind lands layer 11 on slot 4.
 *
 * Two parts:
 *   1. mk8_c12_owner_count(G, &mode), called by the stub mk8_hook_c12_count (c12_v2c_hooks.S) in place of the literal:
 *      the kind-0 human count when it is 5 or 6 and mk8_c12_count_off == 0, else the native 4. It never writes game memory.
 *   2. the V2.0 interlock. The frame hook's C helper mk8_c12_frame (c12_view5.c) is wrapped at link time (`--wrap`, as S2
 *      wraps the C6 ready hook): the unchanged stub calls mk8_c12_v2c_frame, which lets the native helper run, unless V2.0
 *      is on and the guard of the helper holds and layer 11 is not bound to the owner of the race with a slot inside that
 *      owner's record count; then it counts the refusal and the layer is neither activated nor shown. The old 0xFF crash
 *      cannot happen any more. Editing mk8_c12_frame itself would have moved every later stub and helper.
 *
 * Nothing in this file writes game memory (the native helper that the wrapper lets run does, as before); the telemetry block is
 * module BSS. */
#include <stdint.h>
#include "c12_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define C12_MAGIC UINT64_C(0x4d4b384331325635) /* "MK8C12V5" */
#define NONE 0xffffffffu

extern volatile uint8_t mk8_c12[];
extern volatile uint32_t mk8_c12_v2_on; /* c12_view5.c: V2.0 switch */
/* With --wrap=mk8_c12_frame the stub's call of mk8_c12_frame resolves to __wrap_mk8_c12_frame (the alias below) and this
 * is the original. */
extern void __real_mk8_c12_frame(void *rlm) __attribute__((visibility("hidden")));

/* V2c switch, module BSS, 0 at load: 0 = the owner gets the human count (5 or 6), nonzero = it keeps the native count of 4.
 * The count is read when the race scene creates the owner, so a write only takes effect before a race loads. */
EXPORT volatile uint32_t mk8_c12_count_off;

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline int ok4(uintptr_t address) {
    return address && !(address & 3) && address < (UINT64_C(1) << 40);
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

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline volatile uint64_t *counter64(uint32_t offset) {
    return (volatile uint64_t *)(mk8_c12 + offset);
}

static inline volatile uint32_t *counter32(uint32_t offset) {
    return (volatile uint32_t *)(mk8_c12 + offset);
}

static void init_block(void) {
    volatile uint64_t *magic = (volatile uint64_t *)(mk8_c12 + 0x000);
    if (*magic != C12_MAGIC) {
        *(volatile uint32_t *)(mk8_c12 + 0x008) = MK8_C12_VERSION;
        *magic = C12_MAGIC;
    }
}

/* P = [[[main + 0x12FC388]] + 0x28] as 0x7F7AA8 computes it (0 if a link is null or unusable). The kind-0 human count is
 * [S + 0x188] with S = [[P + 0x248] + 0x10] (0x87FCE8), and G, the object whose [G + 0x420] is the render-layer manager
 * and [G + 0x298] the race owner, is [P + 0x1A0] (the frame function 0x3C46A8 loads both through it, and view_probe's
 * `g_obj` dump measured [G + 0x298] equal to the owner that layers 2..5 carry). */
static uintptr_t race_p(uintptr_t main) {
    uintptr_t p = ptr_at(main, 0x12FC388);
    if (!ok(p)) return 0;
    p = ptr_at(p, 0);
    if (!ok(p)) return 0;
    p = ptr_at(p, 0x28);
    return ok(p) ? p : 0;
}

static uint32_t kind0_humans_of(uintptr_t p) {
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0x248);
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0x10);
    if (!ok(p)) return NONE;
    return u32_at(p, 0x188);
}

static uintptr_t layer11(uintptr_t main) {
    uintptr_t slot = ptr_at(main, 0x12FB5E0), table, array;
    if (!ok(slot)) return 0;
    table = ptr_at(slot, 0);
    if (!ok(table) || u32_at(table, 0x40) <= 11) return 0;
    array = ptr_at(table, 0x48);
    if (!ok(array)) return 0;
    return ptr_at(array, 8u * 11u);
}

static void count_skip(uint32_t reason) {
    counter64(MK8_C12_COUNT_SKIPS_OFFSET)[reason]++;
}

/* Called in place of the literal 4 in the owner creation 0x3C48E4 (default path): G = x19, &mode = x21. Returns the
 * number of per-view records the race owner is created with. Reasons it returns the native 4 (counted once per call in
 * count_skips, in this order): the switch is on, the kind-0 human count is unreadable, it is not 5..8. Four humans
 * therefore get exactly the native value; five to eight get one record per human (seven and eight since m5-v73). */
EXPORT uint32_t mk8_c12_owner_count(void *g_pointer, void *mode_pointer) {
    uintptr_t mode = (uintptr_t)mode_pointer;
    uint32_t humans, result = 4;
    (void)g_pointer;
    init_block();
    counter64(MK8_C12_COUNT_CALLS_OFFSET)[0]++;
    *counter32(MK8_C12_COUNT_MODE_OFFSET) = ok4(mode) ? u32_at(mode, 0) : NONE;
    humans = kind0_humans_of(race_p(main_base()));
    *counter32(MK8_C12_COUNT_HUMANS_OFFSET) = humans;
    if (mk8_c12_count_off) {
        count_skip(MK8_C12_CNS_SWITCH);
    } else if (humans == NONE) {
        count_skip(MK8_C12_CNS_UNREADABLE);
    } else if (humans < 5 || humans > 8) {   /* 5..8 (m5-v73): one record per human */
        count_skip(MK8_C12_CNS_RANGE);
    } else {
        result = humans;
        counter64(MK8_C12_COUNT_APPLIED_OFFSET)[0]++;
    }
    *counter32(MK8_C12_COUNT_LAST_OFFSET) = result;
    return result;
}

/* Layer 11 is usable by the renderer when it is registered with the owner of this race ([D11 + 0x1020] is the owner
 * [G + 0x298], set by 0x69DB80) and its slot ([D11 + 0x1088], a u8; 0xFF = none) is an index of that owner's records
 * (below the count [owner + 0xF0]). */
static int layer11_bound(uintptr_t p, uintptr_t d11, uint32_t slot) {
    uintptr_t g = ptr_at(p, 0x1A0), owner;
    if (!ok(g)) return 0;
    owner = ptr_at(g, 0x298);
    if (!ok(owner) || ptr_at(d11, 0x1020) != owner) return 0;
    return slot < u32_at(owner, 0xF0);
}

/* The frame hook's helper, in front of mk8_c12_frame(RLM). Only the V2.0 enable path is interlocked: the switch is on, the
 * guard of mk8_c12_frame holds (RLM self pointer, layout 2, five or six kind-0 humans) and layer 11 is the layer 11. With
 * four humans, V2.0 off or any other failed check the native helper runs as it always did. When the interlock refuses,
 * the native helper is not called (it would set both layer bits), so the hook's own counters are kept here: calls[2] and
 * guard_pass[2] advance exactly as they would have, d11 shows the layer, v2_skip_slot counts the refusal and v2_last_slot
 * keeps the slot. */
EXPORT void mk8_c12_v2c_frame(void *rlm_pointer) {
    uintptr_t rlm = (uintptr_t)rlm_pointer;
    if (mk8_c12_v2_on && ok(rlm) && ptr_at(rlm, 0x18) == rlm && u32_at(rlm, 0xBD8) == 2) {
        uintptr_t main = main_base(), p = race_p(main), d11;
        if (kind0_humans_of(p) - 5u <= 3u) { /* 5..8; the unreadable marker wraps to a large value */
            d11 = layer11(main);
            if (ok(d11) && u32_at(d11, 0x84) == 11) {
                uint32_t slot = u8_at(d11, 0x1088);
                if (!layer11_bound(p, d11, slot)) {
                    init_block();
                    counter64(MK8_C12_V2_SKIP_SLOT_OFFSET)[0]++;
                    *counter32(MK8_C12_V2_LAST_SLOT_OFFSET) = slot;
                    *counter64(MK8_C12_D11_LATEST_OFFSET) = d11;
                    counter64(MK8_C12_CALLS_OFFSET)[2]++;
                    counter64(MK8_C12_GUARD_PASS_OFFSET)[2]++;
                    return;
                }
            }
        }
    }
    __real_mk8_c12_frame(rlm_pointer);
}

EXPORT void __wrap_mk8_c12_frame(void *rlm_pointer) __attribute__((alias("mk8_c12_v2c_frame")));
