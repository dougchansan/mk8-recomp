// SPDX-License-Identifier: MIT
/* C12 V2.0b owner attachment, linked after S2 to preserve every earlier text offset. */
#include <stdint.h>
#include "c12_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define C12_MAGIC UINT64_C(0x4d4b384331325635) /* "MK8C12V5" */
#define NONE 0xffffffffu

extern volatile uint8_t mk8_c12[];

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

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline volatile uint64_t *counter(uint32_t offset) {
    return (volatile uint64_t *)(mk8_c12 + offset);
}

static void init_block(void) {
    volatile uint64_t *magic = (volatile uint64_t *)(mk8_c12 + 0x000);
    if (*magic != C12_MAGIC) {
        *(volatile uint32_t *)(mk8_c12 + 0x008) = MK8_C12_VERSION;
        *magic = C12_MAGIC;
    }
}

static void skip(uint32_t reason) {
    counter(MK8_C12_OWNER_BIND_SKIPS_OFFSET)[reason]++;
}

static uint32_t kind0_humans(uintptr_t main) {
    uintptr_t p = ptr_at(main, 0x12FC388);
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0);
    if (!ok(p)) return NONE;
    p = ptr_at(p, 0x28);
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

static void snapshot(uintptr_t d11) {
    *(volatile uint64_t *)(mk8_c12 + MK8_C12_D11_OWNER_OFFSET) = ptr_at(d11, 0x1020);
    *(volatile uint32_t *)(mk8_c12 + MK8_C12_D11_SLOT_OFFSET) = u8_at(d11, 0x1088);
}

/* V2c: what the owner allocated and what its record for layer 11's slot points at. Reads only. The owner holds
 * `count` = u32 [O + 0xF0] records of 0x3E0 bytes at u64 [O + 0xF8]; a bound layer is at +0x390 of its record. The
 * link is read only when the slot is below the count (the old 0xFF slot is not an index) and the array pointer is
 * usable; it is 0 otherwise. `owner` was checked usable by the caller. */
static void owner_records(uintptr_t owner, uintptr_t d11) {
    uint32_t count = u32_at(owner, 0xF0), slot = u8_at(d11, 0x1088);
    uintptr_t records = ptr_at(owner, 0xF8), link = 0;
    if (slot < count && ok(records)) {
        link = ptr_at(records, slot * 0x3E0u + 0x390u);
    }
    *(volatile uint32_t *)(mk8_c12 + MK8_C12_OWNER_COUNT_F0_OFFSET) = count;
    *(volatile uint64_t *)(mk8_c12 + MK8_C12_OWNER_RECORDS_F8_OFFSET) = records;
    *(volatile uint64_t *)(mk8_c12 + MK8_C12_REC_LINK_390_OFFSET) = link;
}

/* V2c, four humans: a race in layout 2 that V2c does not widen. Only the count and the array the game created the owner
 * with are recorded (a four-player run shows 4 records); there is no layer 11 bind and no link. */
static void owner_shape(uintptr_t owner) {
    *(volatile uint32_t *)(mk8_c12 + MK8_C12_OWNER_COUNT_F0_OFFSET) = u32_at(owner, 0xF0);
    *(volatile uint64_t *)(mk8_c12 + MK8_C12_OWNER_RECORDS_F8_OFFSET) = ptr_at(owner, 0xF8);
}

/* Called after native 0x3CCBE8. Binding alone does not show the layer: V2.0's frame hook
 * still owns the active/visible bits. A non-null owner is the dedupe gate because native
 * 0x69DB80 would otherwise unregister and re-register the layer, changing its owner slot. */
EXPORT void mk8_c12_owner_bind(void *rlm_pointer, void *owner_pointer) {
    uintptr_t rlm = (uintptr_t)rlm_pointer, owner = (uintptr_t)owner_pointer;
    uintptr_t main = main_base(), d11, current;
    uint32_t humans;
    init_block();
    *(volatile uint64_t *)(mk8_c12 + MK8_C12_OWNER_EXPECTED_OFFSET) = owner;
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        skip(MK8_C12_OBS_RLM);
        return;
    }
    if (u32_at(rlm, 0xBD8) != 2) {
        skip(MK8_C12_OBS_LAYOUT);
        return;
    }
    humans = kind0_humans(main);
    if (humans == NONE) {
        skip(MK8_C12_OBS_ROOT);
        return;
    }
    if (humans < 5 || humans > 8) {   /* 5..8 (m5-v73) */
        if (ok(owner)) {
            owner_shape(owner);
        }
        skip(MK8_C12_OBS_HUMANS);
        return;
    }
    if (!ok(owner)) {
        skip(MK8_C12_OBS_OWNER);
        return;
    }
    d11 = layer11(main);
    if (!ok(d11)) {
        skip(MK8_C12_OBS_LAYER);
        return;
    }
    if (u32_at(d11, 0x84) != 11) {
        snapshot(d11);
        skip(MK8_C12_OBS_TYPE);
        return;
    }
    current = ptr_at(d11, 0x1020);
    snapshot(d11);
    if (current) {
        owner_records(owner, d11);
        skip(MK8_C12_OBS_ALREADY_OWNED);
        return;
    }
    ((void (*)(void *, void *))(main + UINT64_C(0x3ccd18)))((void *)rlm, (void *)owner);
    (*counter(MK8_C12_OWNER_BIND_CALLS_OFFSET))++;
    snapshot(d11);
    owner_records(owner, d11);
}
