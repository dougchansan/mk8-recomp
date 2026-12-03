// SPDX-License-Identifier: MIT
/* C9: the local controllers 4..R-1 never had their input block attached to a pad. Measured live (Tasks 8-9):
 * with five players controller 5's input reaches local 4's pad object (main+0x6361C4 fires for it), but local
 * 4's controller input block (ctrl + 0x3D8) is never updated. The block is updated through the pad's
 * listener list (pad + 0x160): the pad's per-frame method 0x635BD0 calls vfunc +0x20 of every listener.
 *
 * Static facts this file relies on (tools/test_c9_attach.py pins the words):
 *   - The local-controller vtable (the ctor 0xCB3C4 stores GOT[0x12FCD68] + 0x10 = 0x11B8C50) has vt[0xA8] =
 *     0xCBE7C: 0x7D8D60(ctrl + 0x38, pad), then the tail call 0x7DE048(ctrl + 0x3D8, pad).
 *   - Both start with 0x8DF184(block, pad), which resets the block's transient input state (0x7DFC44) and
 *     calls 0xA89584(block, pad, 0). That function first unlinks the block from the pad it hangs on
 *     ([block + 0x158], node offset [pad + 0x174], count [pad + 0x170]) and then links it into the new pad's
 *     list. A repeated attach is therefore a detach plus attach: never a double registration.
 *   - The native SetPad 0x7DE8F4(ctrl, pad) (called by the assign virtual vt[0xC8] = 0xCBECC at 0xCBF1C) calls
 *     vt[0xA8] only when [ctrl + 0x760] or [ctrl + 0x73C] changes. The pool reset 0x7D5E20 rebinds the locals
 *     to the default pad through 0x7DE7F4 (which also ends in vt[0xA8]) for locals 0..3 only (unrolled).
 *
 * A1: after the native SetPad of a local 4..R-1, attach its input block to [ctrl + 0x760] through vt[0xA8],
 *     once per (ctrl, pad, scene). Telemetry records the pad the block hung on before and after, so a live run
 *     can tell an attach that changed something from a repeat.
 * A2: at both exits of the pool reset, rebind the locals 4..min(R, [pool + 0x50])-1 with the native 0x7DE7F4
 *     (release the pad claim, default pad, vt[0xA8]), like the native does for 0..3. A local that already has
 *     a pad state ([ctrl + 0x78C] not 0 or 1) keeps its assignment unless the host writes
 *     mk8_c9_rebind_assigned: the F0 assign only runs for a local in state 0.
 *
 * Every path needs 5 <= R <= 8 (R = [captured global owner + 0x1FA4]) and a local index of 4 or more. Separate
 * object, linked last, so that no existing symbol moves; the stubs are in c9_hooks.S. */
#include <stddef.h>
#include <stdint.h>
#include "c9_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define C9_MAGIC UINT64_C(0x4d4b384339415454) /* "MK8C9ATT" */

typedef struct {
    uint64_t magic;                  /* 0x000 */
    uint32_t version;                /* 0x008 */
    uint32_t reserved0;
    uint64_t set_calls[4];           /* 0x010 A1: SetPad hook slow path entries, local 4..7 */
    uint64_t attach_calls[4];        /* 0x030 vt[0xA8] calls made */
    uint64_t attach_dup[4];          /* 0x050 skipped: the same (ctrl, pad, scene) was attached already */
    uint64_t skip_local[4];          /* 0x070 ctrl is not the pool's local of that index */
    uint64_t skip_pad[4];            /* 0x090 [ctrl + 0x760] is not a usable pointer */
    uint64_t skip_vt[4];             /* 0x0B0 vt[0xA8] is not main+0xCBE7C */
    uint64_t last_ctrl[4];           /* 0x0D0 controller of the latest attach */
    uint64_t last_pad[4];            /* 0x0F0 pad of the latest attach */
    uint64_t pad_before[4];          /* 0x110 [ctrl + 0x530] = [block + 0x158], the pad the block hung on, before */
    uint64_t pad_after[4];           /* 0x130 ... and after */
    uint64_t key_ctrl[4];            /* 0x150 dedupe key: ctrl */
    uint64_t key_pad[4];             /* 0x170 dedupe key: pad */
    uint32_t lst_before[4];          /* 0x190 [pad + 0x170] listener count before */
    uint32_t lst_after[4];           /* 0x1A0 ... and after */
    uint32_t key_epoch[4];           /* 0x1B0 dedupe key: mk8_vld.scene_changes */
    uint64_t reset_tail_calls;       /* 0x1C0 A2: pool-reset exit 0x7D5F44 (R in 5..8) */
    uint64_t reset_ret_calls;        /* 0x1C8 A2: pool-reset exit 0x7D5F50 (R in 5..8) */
    uint64_t reset_skip_r;           /* 0x1D0 R outside 5..8 (the stub only calls with 5..8: defensive) */
    uint64_t reset_skip_locals;      /* 0x1D8 no pool or no locals array */
    uint64_t reset_extra_calls[4];   /* 0x1E0 0x7DE7F4 calls for local 4..7 */
    uint64_t reset_skip_null[4];     /* 0x200 locals[k] is NULL */
    uint64_t reset_skip_assigned[4]; /* 0x220 the local already has a pad state: left alone */
    uint64_t reset_last_local[4];    /* 0x240 */
    uint32_t reset_last_r;           /* 0x260 */
    uint32_t reset_last_count;       /* 0x264 min(R, [pool + 0x50], 8) at the latest reset */
    uint32_t reset_extra_mask;       /* 0x268 bit k: local 4 + k rebound by the latest reset */
    uint32_t reserved2;
} mk8_c9_block;

_Static_assert(sizeof(mk8_c9_block) == MK8_C9_BLOCK_SIZE, "c9 block size");
_Static_assert(offsetof(mk8_c9_block, set_calls) == 0x010, "c9 set_calls");
_Static_assert(offsetof(mk8_c9_block, pad_before) == 0x110, "c9 pad_before");
_Static_assert(offsetof(mk8_c9_block, key_pad) == 0x170, "c9 key_pad");
_Static_assert(offsetof(mk8_c9_block, lst_before) == 0x190, "c9 lst_before");
_Static_assert(offsetof(mk8_c9_block, reset_tail_calls) == 0x1c0, "c9 reset_tail_calls");
_Static_assert(offsetof(mk8_c9_block, reset_extra_calls) == 0x1e0, "c9 reset_extra_calls");
_Static_assert(offsetof(mk8_c9_block, reset_last_r) == 0x260, "c9 reset_last_r");

EXPORT mk8_c9_block mk8_c9;
/* Host switch, BSS so the initial value is 0: the pool reset leaves a local that already has a pad state
 * ([ctrl + 0x78C] not 0 or 1) alone. Write 1 to rebind it to the default pad like the native does for 0..3. */
EXPORT volatile uint32_t mk8_c9_rebind_assigned;

/* The compiled schema: version, block size, then the field offsets in build.py's C9_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_c9_block, f)
EXPORT const uint32_t mk8_c9_layout[MK8_C9_LAYOUT_WORDS] = {
    MK8_C9_VERSION, (uint32_t)sizeof(mk8_c9_block),
    CF(magic), CF(version), CF(set_calls), CF(attach_calls), CF(attach_dup), CF(skip_local),
    CF(skip_pad), CF(skip_vt), CF(last_ctrl), CF(last_pad), CF(pad_before), CF(pad_after),
    CF(key_ctrl), CF(key_pad), CF(lst_before), CF(lst_after), CF(key_epoch), CF(reset_tail_calls),
    CF(reset_ret_calls), CF(reset_skip_r), CF(reset_skip_locals), CF(reset_extra_calls),
    CF(reset_skip_null), CF(reset_skip_assigned), CF(reset_last_local), CF(reset_last_r),
    CF(reset_last_count), CF(reset_extra_mask),
};

/* Declarations: the compile flags make them hidden, so the references are direct (build.py asserts that the
 * link has no GOT). mk8_vld is only read, at a fixed offset. */
extern volatile uintptr_t mk8_global_owner;
extern const volatile uint8_t mk8_vld[];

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

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

#define NATIVE(type, offset) ((type)(main_base() + UINT64_C(offset)))

static mk8_c9_block *block(void) {
    mk8_c9_block *b = &mk8_c9;
    if (b->magic != C9_MAGIC) {
        b->version = MK8_C9_VERSION;
        b->magic = C9_MAGIC;
    }
    return b;
}

/* R = [captured global owner + 0x1FA4]; 0xFFFFFFFF with no owner. */
static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok((const void *)owner) ? u32_at(owner, 0x1fa4) : 0xffffffffu;
}

/* A1: called by mk8_hook_c9_setpad after the native SetPad(ctrl, pad) of a local with index 4..R-1. */
EXPORT void mk8_c9_assigned(void *controller) {
    mk8_c9_block *b = block();
    uintptr_t ctrl = (uintptr_t)controller, pool, locals, pad, vt, fn;
    uint32_t r = owner_r(), idx, k, epoch;
    if (!ok(controller)) {
        return;
    }
    idx = u32_at(ctrl, 0x768);
    if (r < 5 || r > 8 || idx < 4 || idx >= r) {
        return;
    }
    k = idx - 4;
    b->set_calls[k]++;
    pool = NATIVE(uintptr_t (*)(void), 0x8bd320)();
    locals = ok((const void *)pool) && idx < u32_at(pool, 0x50) ? ptr_at(pool, 0x58) : 0;
    if (!ok((const void *)locals) || ptr_at(locals, 8u * idx) != ctrl) {
        b->skip_local[k]++;
        return;
    }
    pad = ptr_at(ctrl, 0x760);
    if (!ok((const void *)pad)) {
        b->skip_pad[k]++;
        return;
    }
    vt = ptr_at(ctrl, 0);
    fn = ok((const void *)vt) ? ptr_at(vt, 0xa8) : 0;
    if (fn != main_base() + UINT64_C(0xcbe7c)) {
        b->skip_vt[k]++;
        return;
    }
    epoch = *(const volatile uint32_t *)(mk8_vld + MK8_C9_VLD_SCENE_CHANGES);
    if (b->key_ctrl[k] == ctrl && b->key_pad[k] == pad && b->key_epoch[k] == epoch) {
        b->attach_dup[k]++;
        return;
    }
    b->last_ctrl[k] = ctrl;
    b->last_pad[k] = pad;
    b->pad_before[k] = ptr_at(ctrl, 0x530);
    b->lst_before[k] = u32_at(pad, 0x170);
    ((void (*)(uintptr_t, uintptr_t))fn)(ctrl, pad);
    b->pad_after[k] = ptr_at(ctrl, 0x530);
    b->lst_after[k] = u32_at(pad, 0x170);
    b->attach_calls[k]++;
    b->key_ctrl[k] = ctrl;
    b->key_pad[k] = pad;
    b->key_epoch[k] = epoch;
}

/* A2: called at the exits of the pool reset 0x7D5E20 (`tail`: 1 for 0x7D5F44, 0 for 0x7D5F50) with R in 5..8,
 * after locals 0..3 were rebound (the tail exit: after the stub called the native for local 3). */
EXPORT void mk8_c9_reset_extra(void *pool_pointer, uint32_t tail) {
    mk8_c9_block *b = block();
    uintptr_t pool = (uintptr_t)pool_pointer, locals, local;
    uint32_t r = owner_r(), count, k;
    if (tail) {
        b->reset_tail_calls++;
    } else {
        b->reset_ret_calls++;
    }
    b->reset_last_r = r;
    b->reset_extra_mask = 0;
    if (r < 5 || r > 8) {
        b->reset_skip_r++;
        return;
    }
    if (!ok(pool_pointer)) {
        b->reset_skip_locals++;
        return;
    }
    count = u32_at(pool, 0x50);
    if (count > r) {
        count = r;
    }
    if (count > 8) {
        count = 8;
    }
    b->reset_last_count = count;
    if (count <= 4) {
        return;
    }
    locals = ptr_at(pool, 0x58);
    if (!ok((const void *)locals)) {
        b->reset_skip_locals++;
        return;
    }
    for (k = 4; k < count; ++k) {
        local = ptr_at(locals, 8u * k);
        if (!ok((const void *)local)) {
            b->reset_skip_null[k - 4]++;
            continue;
        }
        if (u32_at(local, 0x78c) > 1 && !mk8_c9_rebind_assigned) {
            b->reset_skip_assigned[k - 4]++;
            continue;
        }
        b->key_ctrl[k - 4] = 0;        /* the rebind moves the block to the default pad: attach again on assign */
        NATIVE(void (*)(uintptr_t), 0x7de7f4)(local);
        b->reset_extra_calls[k - 4]++;
        b->reset_last_local[k - 4] = local;
        b->reset_extra_mask |= 1u << (k - 4);
    }
}
