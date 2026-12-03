/* SPDX-License-Identifier: MIT */
/* V3-models: a race model holder built for four views gets the race's view count, so the fifth view finds a record in every
 * model it draws. Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, run m5-v62). With the fifth view on (C12 V2.0: layer 11 draws view 4), the draw-record builder 0x6F19A8
 * faulted at 0x6F1A68 / 0x6F1AEC (m5-v46/47). Caught live, it was drawing view 4 of a model (vptr main + 0x12B63F0, the
 * class 0x6ABF6C constructs) whose g3d view count u8 [model + 0xE0] was 4:
 *  - 0x6EBDB8 allocates the model's per-view array [model + 0x60] (0x58-byte records, +0 the view's draw-record buffer) for
 *    the count the model's vfunc +0x1F8 gives, here 4;
 *  - the builder indexes that array with the pass's view, unchecked, so view 4 read past it and wrote a draw record through
 *    a null buffer.
 * Every holder-based model is built by 0x69F080, which takes the count from the holder byte [holder + 0x9A] (0x69F1F4) into
 * the ModelObj create argument (0x6AC198, CreateArg + 8). The holder constructor 0x69ED94 stores that byte from its third
 * argument (the native instruction at 0x69EE64). V3 (v3_views.c) widens the literal 4 of the two shared holder helpers
 * 0x890BD8 and 0x890CBC; holders built by other code still pass 4, and the caught model was one of them.
 *
 * What it does. The BL at 0x69EE64 goes to mk8_hook_v3m_holder (v3_models_hooks.S), which stores mk8_v3m_holder_views(w20)
 * there instead of w20. A holder built for exactly four views while the race settings count five to eight kind-0 humans
 * gets V3's count: 6 for five or six humans, 8 for seven or eight (the same chain and rule as v3_views.c). Any other count,
 * and any holder outside that range, keeps its own; holders from the two V3 helpers arrive with 6 or 8 and are untouched.
 *
 * Compiled with -mgeneral-regs-only: the stub saves x0..x15, x18 and x30, not the SIMD registers or NZCV (no flag is live
 * after 0x69EE64). Switch (BSS): mk8_v3m_off (1 = every holder keeps its count). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3M_MAGIC UINT64_C(0x4d4b3856334d444c) /* "MK8V3MDL" */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t last_humans;    /* 0x0C the kind-0 human count at the latest four-view holder (0xFFFFFFFF: unreadable) */
    uint64_t calls;          /* 0x10 */
    uint64_t widened;        /* 0x18 four-view holders given 6 or 8 */
    uint64_t kept;           /* 0x20 holders built for any other count */
    uint64_t native;         /* 0x28 four-view holders kept at 4 (switch, or not five to eight humans) */
    uint32_t last_in;        /* 0x30 */
    uint32_t last_out;       /* 0x34 */
    uint64_t counts[9];      /* 0x38 holders by the count they arrived with: 0..7, then 8 or more */
} mk8_v3m_block;
_Static_assert(sizeof(mk8_v3m_block) == 0x80, "mk8_v3m size");

EXPORT mk8_v3m_block mk8_v3m;
EXPORT volatile uint32_t mk8_v3m_off;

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

static mk8_v3m_block *block(void) {
    mk8_v3m_block *b = &mk8_v3m;
    if (b->magic != V3M_MAGIC) {
        b->magic = V3M_MAGIC;
        b->version = 1;
    }
    return b;
}

/* The race settings' kind-0 human count u32 [S + 0x188], S = [[[[main + 0x12FC388]] + 0x28] + 0x248] + 0x10] (v3_views.c). */
static uint32_t humans(void) {
    uintptr_t p = ptr_at(main_base(), 0x12FC388);
    if (!ok(p) || !ok(p = ptr_at(p, 0)) || !ok(p = ptr_at(p, 0x28)) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0xffffffffu;
    }
    return u32_at(p, 0x188);
}

EXPORT uint32_t mk8_v3m_holder_views(uint32_t views) {
    mk8_v3m_block *b = block();
    uint32_t n, out = views;
    b->calls++;
    b->counts[views < 8 ? views : 8]++;
    b->last_in = views;
    if (views != 4) {
        b->kept++;
    } else if (mk8_v3m_off || (n = humans(), b->last_humans = n, n - 5u > 3u)) {
        b->native++;
    } else {
        out = n <= 6 ? 6 : 8;
        b->widened++;
    }
    b->last_out = out;
    return out;
}
