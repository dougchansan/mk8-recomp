/* SPDX-License-Identifier: MIT */
/* V3-parts: the six/eight-player parts scene (PartsM6/M8, runtime/scm_scenes.c) for players 5..8, as Switch 2 builds it.
 * Linked after every other object so that no earlier text entry moves.
 *
 * The parts scene asks the per-player descriptor getter 0x8CF66C for player i and then the descriptor's record 0x8CE57C.
 * v4.0.0's getter table has five entries: 0..3 are players 1..4 and 4 is the system ("any controller") descriptor, which
 * Switch 2 keeps at index 8 (its getter 0xB46FE0 is bounded at 9). So player 5 got the system descriptor, whose record is
 * null (0x87F10C maps its id 4 to -1), and the loop 0x4C0324 faulted at 0x4C0384; player 6 was clamped to player 1.
 *  - The seven getter calls with a player index (0x4C037C, 0x4C0508, 0x4C1AB8, 0x4C2714, 0x4C2868, 0x4C3778, 0x4C3FDC)
 *    are re-pointed at mk8_extended_get_handle (guest.c), as 0x3FDBB4 already is: native for players 1..4, the module's
 *    sidecar descriptors (ids 5..8) for players 5..8. The four calls with a constant (#4 at 0x4C1660/0x4C3B30, #0) stay.
 *  - The three record lookups whose result is used without a null check (0x4C0380, 0x4C050C, 0x4C377C) go through
 *    mk8_v3_desc_guard: the native result unchanged, except that a null record for a descriptor id 5..8 (a player 5..8
 *    whose controller has no record yet) answers a zeroed module record, so [record + 0x21C] / [+ 0x29C] read 0. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3P_MAGIC UINT64_C(0x4d4b385633504152) /* "MK8V3PAR" */

typedef struct {
    uint64_t magic;               /* 0x00 */
    uint32_t version;             /* 0x08 */
    uint32_t last_id;             /* 0x0C descriptor id of the latest dummy answer */
    uint64_t guard_calls;         /* 0x10 */
    uint64_t guard_null;          /* 0x18 null native records */
    uint64_t guard_dummies;       /* 0x20 answered with the dummy record */
} mk8_v3p_block;
_Static_assert(sizeof(mk8_v3p_block) == 0x28, "mk8_v3p size");

EXPORT mk8_v3p_block mk8_v3p;
EXPORT uint8_t mk8_v3_dummy_record[0x2D0] __attribute__((aligned(16)));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

EXPORT uintptr_t mk8_v3_desc_guard(uintptr_t descriptor) {
    mk8_v3p_block *b = &mk8_v3p;
    uintptr_t record = NATIVE(uintptr_t (*)(uintptr_t), 0x8ce57c)(descriptor);
    uint32_t id;
    if (b->magic != V3P_MAGIC) {
        b->magic = V3P_MAGIC;
        b->version = 1;
    }
    b->guard_calls++;
    if (record) {
        return record;
    }
    b->guard_null++;
    if (!ok(descriptor)) {
        return 0;
    }
    id = *(const volatile uint32_t *)(descriptor + 8);
    if (id - 5u > 3u) {
        return 0;                                /* players 1..4 and the system descriptor keep the native null */
    }
    b->guard_dummies++;
    b->last_id = id;
    return (uintptr_t)mk8_v3_dummy_record;
}

extern uint64_t mk8_scm_parts_vt[];

/* PartsM6/M8 use the same per-player Color animation as the Switch 2
 * layout. The shared v4.0.0 init tail otherwise allocates four slots. */
EXPORT void mk8_v3_parts_color_init(uintptr_t scene, uint32_t native_count) {
    uint32_t count = native_count;
    if (ok(scene) && *(const volatile uintptr_t *)scene == (uintptr_t)&mk8_scm_parts_vt[2]) {
        const uint32_t players = *(const volatile uint32_t *)(scene + 0x39c);
        if (players - 5u <= 3u) {
            count = players;
        }
    }
    NATIVE(void (*)(uintptr_t, uint32_t), 0x8cb5c0)(scene, count);
}
