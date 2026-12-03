/* SPDX-License-Identifier: MIT */
/* V3-group: the race's shared player group takes eight members, as Switch 2's does. Linked after every other object so
 * that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v78..m5-v85: crash 2, every eight-player boot that passed character select). Every racer object
 * (class vtable main + 0x11B76C0) registers, when its flag +0x1640 is set, with the group object [[self + 0x60] + 0x850]
 * (0xAC0FC, 0xAC1B4..0xAC210): member pointer at group + 0xA0 + 8 count, self + 0x162C = count, an int at group + 0xE0 +
 * 4 min(count, 3 → 0), 0x8E2E8([[group + 0x28] + 0x878], self), count + 1 at group + 0x104. The member array has room for
 * four: + 0xC0 is the first member's own field and + 0xE0 the int array. A fifth to eighth member landed on those, and
 * the group's flag method 0xAB314 (vt + 0x30, from the update loop 0x9E148) read a member pointer that other code had
 * zeroed: faults at 0x164B..0x1650. Switch 2's layout is 0x40 bigger (eight members at + 0xA0, first + 0xE0, ints + 0x100,
 * count + 0x144: 0xC3930 / 0xC28E0).
 *
 * What it does: the native list keeps at most four members, so no native reader sees more; members 5..8 go to a side
 * block from the same allocator (0x60AFEC, the race's heap), made when a group gets its first member:
 *   0xAC1B4 (the native instruction, the start of the registration): mk8_hook_v3x_register. Below four members the native
 *            path runs. From the fifth on the member gets self + 0x162C = its index and the 0x8E2E8 call as the native
 *            path gives them, its pointer goes to the side block, and the stub returns past the native block (0xAC214).
 *   0xAB314 (the flag method's entry, `b`): mk8_v3x_flags, the native OR of each member's bytes + 0x164B / + 0x164C /
 *            + 0x164F / + 0x1650 into + 0x11D..+ 0x120, then the side members' too when the side block is this group's.
 * The int array (+ 0xE0) keeps the first four, as the native clamp left it for the fifth on.
 *
 * Integer code only. BSS: mk8_v3x_side (the latest side block). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE_MEMBERS 4u
#define EXTRA_MEMBERS 4u

typedef struct {
    uint64_t group;          /* 0x00 the group it belongs to */
    uint32_t extra;          /* 0x08 members 5.. held here */
    uint32_t dropped;        /* 0x0C members past eight (not held) */
    uint64_t member[EXTRA_MEMBERS]; /* 0x10 */
} side_block;

EXPORT uintptr_t mk8_v3x_side;

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static side_block *new_side(uintptr_t main, uintptr_t group) {
    side_block *s = (side_block *)((uintptr_t (*)(uint64_t))(main + UINT64_C(0x60afec)))(sizeof(side_block));
    uint32_t k;
    if (!ok((uintptr_t)s)) {
        mk8_v3x_side = 0;
        return 0;
    }
    s->group = group;
    s->extra = 0;
    s->dropped = 0;
    for (k = 0; k < EXTRA_MEMBERS; ++k) {
        s->member[k] = 0;
    }
    mk8_v3x_side = (uintptr_t)s;
    return s;
}

/* 0xAC1B4: 0 = the native registration runs; 1 = handled here (the stub returns to 0xAC214). */
EXPORT uint32_t mk8_v3x_register(uintptr_t self) {
    uintptr_t main = main_base(), owner, group;
    side_block *s;
    uint32_t count;
    if (!ok(owner = ptr_at(self, 0x60)) || !ok(group = ptr_at(owner, 0x850))) {
        return 0;
    }
    count = u32_at(group, 0x104);
    if (count == 0) {
        new_side(main, group);                                 /* a fresh group: a fresh side block */
    }
    if (count < NATIVE_MEMBERS) {
        return 0;
    }
    s = (side_block *)mk8_v3x_side;
    if (!ok((uintptr_t)s) || s->group != group) {
        s = new_side(main, group);
        if (!s) {
            return 1;
        }
    }
    if (s->extra >= EXTRA_MEMBERS) {
        s->dropped++;
        return 1;
    }
    *(volatile uint32_t *)(self + 0x162c) = NATIVE_MEMBERS + s->extra;
    s->member[s->extra] = self;
    ((void (*)(uintptr_t, uintptr_t))(main + UINT64_C(0x8e2e8)))(ptr_at(ptr_at(group, 0x28), 0x878), self);
    s->extra++;
    return 1;
}

/* 0xAB314 (b at the entry, x0 = the object): the OR of its members' flag bytes, the side members included. */
EXPORT void mk8_v3x_flags(uintptr_t obj) {
    side_block *s = (side_block *)mk8_v3x_side;
    uint8_t f0 = 0, f1 = 0, f2 = 0, f3 = 0;
    int32_t n = (int32_t)u32_at(obj, 0x104), k;
    for (k = 0; k < n; ++k) {
        uintptr_t m = ptr_at(obj, 0xa0 + 8 * (uint32_t)k);
        f0 |= u8_at(m, 0x164b);
        f1 |= u8_at(m, 0x164c);
        f2 |= u8_at(m, 0x164f);
        f3 |= u8_at(m, 0x1650);
    }
    if (n >= (int32_t)NATIVE_MEMBERS && ok((uintptr_t)s) && s->group == obj) {
        for (k = 0; k < (int32_t)s->extra && k < (int32_t)EXTRA_MEMBERS; ++k) {
            uintptr_t m = s->member[k];
            if (ok(m)) {
                f0 |= u8_at(m, 0x164b);
                f1 |= u8_at(m, 0x164c);
                f2 |= u8_at(m, 0x164f);
                f3 |= u8_at(m, 0x1650);
            }
        }
    }
    *(volatile uint8_t *)(obj + 0x11d) = f0;
    *(volatile uint8_t *)(obj + 0x11e) = f1;
    *(volatile uint8_t *)(obj + 0x11f) = f2;
    *(volatile uint8_t *)(obj + 0x120) = f3;
}
