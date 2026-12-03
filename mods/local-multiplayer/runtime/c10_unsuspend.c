// SPDX-License-Identifier: MIT
/* C10: the local controllers 4..R-1 stayed suspended after the applet-result round trip. Measured live (Task 11):
 * in a five-player race the input block of local 4 (ctrl + 0x3D8) has flags [block + 0x238] (= ctrl + 0x610) = 8
 * while the locals 0..3 have 0, and the per-frame input update 0x7DFF74 tests that word first and takes its
 * early-out on bit 3. Local 4 never gets input, so pad 5 cannot drive P5's kart or cursor.
 *
 * Static facts this file relies on (tools/test_c10_unsuspend.py pins the words):
 *   - The applet-result handler calls the native setter 0x7D68A4(pool) at 0x872348. Unrolled over
 *     [pool + 0x58][0..3] it ORs 8 into the flags at +0x270 and +0x610 of the locals 0..3. The F2 mirror
 *     (mk8_applet_mirror in guest.c) does the same for the locals 4..R-1.
 *   - The native inverse 0x7D6948(pool) ANDs ~8 into the same two fields, again for the locals 0..3 only. Its
 *     sole caller is the native instruction at 0x87B650. Nothing mirrored it, so the locals 4..7 kept the bit for good.
 *
 * mk8_hook_c10_unsuspend (c10_hooks.S) runs the native inverse first, with the original arguments, and then calls
 * mk8_c10_unsuspend(pool): for each local k in 4..min([pool + 0x50], 8)-1 whose pointer is usable and that has
 * bit 3 in [local + 0x270] or [local + 0x610], clear the bit in each of those two fields that has it (`&= ~8`).
 * A field without the bit is not written, so a local without the bit costs two loads and no store, and the locals
 * 0..3 are never touched here. There is no R gate: the F2 mirror sets the bit on the locals 4..R-1 only, so
 * with four players (R <= 4) no local 4..7 has it and nothing is ever written.
 *
 * Separate object, linked last, so that no existing symbol moves. The telemetry block mk8_c10 is module BSS. */
#include <stddef.h>
#include <stdint.h>
#include "c10_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define C10_MAGIC UINT64_C(0x4d4b38433130554e) /* "MK8C10UN" */
#define SUSPEND_BIT 8u                          /* bit 3 of [local + 0x270] and [local + 0x610] */

typedef struct {
    uint64_t magic;            /* 0x00 */
    uint32_t version;          /* 0x08 */
    uint32_t reserved0;
    uint64_t calls;            /* 0x10 hook entries (the native inverse had just run for the locals 0..3) */
    uint32_t cleared_mask;     /* 0x18 bit k: local 4 + k had bit 3 cleared by the latest call */
    uint32_t reserved1;
    uint64_t cleared_count[4]; /* 0x20 local 4 + k: calls that cleared bit 3 in at least one of its two fields */
} mk8_c10_block;

_Static_assert(sizeof(mk8_c10_block) == MK8_C10_BLOCK_SIZE, "c10 block size");
_Static_assert(offsetof(mk8_c10_block, calls) == 0x10, "c10 calls");
_Static_assert(offsetof(mk8_c10_block, cleared_mask) == 0x18, "c10 cleared_mask");
_Static_assert(offsetof(mk8_c10_block, cleared_count) == 0x20, "c10 cleared_count");

EXPORT mk8_c10_block mk8_c10;

/* The compiled schema: version, block size, then the field offsets in build.py's C10_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_c10_block, f)
EXPORT const uint32_t mk8_c10_layout[MK8_C10_LAYOUT_WORDS] = {
    MK8_C10_VERSION, (uint32_t)sizeof(mk8_c10_block),
    CF(magic), CF(version), CF(calls), CF(cleared_mask), CF(cleared_count),
};

static inline int ok(const void *pointer) {
    uintptr_t address = (uintptr_t)pointer;
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void set_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static mk8_c10_block *block(void) {
    mk8_c10_block *b = &mk8_c10;
    if (b->magic != C10_MAGIC) {
        b->version = MK8_C10_VERSION;
        b->magic = C10_MAGIC;
    }
    return b;
}

/* Called by mk8_hook_c10_unsuspend after the native inverse 0x7D6948(pool) returned. */
EXPORT void mk8_c10_unsuspend(void *pool_pointer) {
    mk8_c10_block *b = block();
    uintptr_t pool = (uintptr_t)pool_pointer, locals, local;
    uint32_t count, k, first, second, mask = 0;
    b->calls++;
    b->cleared_mask = 0;
    if (!ok(pool_pointer)) {
        return;
    }
    count = u32_at(pool, 0x50);
    if (count > 8) {
        count = 8;
    }
    if (count <= 4) {
        return;
    }
    locals = ptr_at(pool, 0x58);
    if (!ok((const void *)locals)) {
        return;
    }
    for (k = 4; k < count; ++k) {
        local = ptr_at(locals, 8u * k);
        if (!ok((const void *)local)) {
            continue;
        }
        first = u32_at(local, 0x270);
        second = u32_at(local, 0x610);
        if (!((first | second) & SUSPEND_BIT)) {
            continue;
        }
        if (first & SUSPEND_BIT) {
            set_u32(local, 0x270, first & ~SUSPEND_BIT);
        }
        if (second & SUSPEND_BIT) {
            set_u32(local, 0x610, second & ~SUSPEND_BIT);
        }
        b->cleared_count[k - 4]++;
        mask |= 1u << (k - 4);
    }
    b->cleared_mask = mask;
}
