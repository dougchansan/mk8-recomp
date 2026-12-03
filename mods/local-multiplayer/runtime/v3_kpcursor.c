/* SPDX-License-Identifier: MIT */
/* V3-kart cursors: players 5..8 get their own cursor in the five- to eight-player kart select, as players 1..4 have (Switch 2's
 * builder 0x53F740 makes eight). Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v58, and coordination/research/parts-cursor-2026-10-27.md K1..K7):
 *  - The KPSlotCursor page (kind 14, getter 0x8CF7DC) holds four cursors at page + 0x1D0..0x1E8. Its builder 0x49AB70 makes
 *    slots 0..3 and only hides the parts cm_L_KPSlotCursor_04..07, which the running page does have (eight parts, flag 0x12).
 *    So players 5..8 had no kart-select cursor at all.
 *  - Every per-player lookup clamps p >= 4 to 0: the cursor Calc's row (0x44342C), the show at the page's entry (0x4C2688 ->
 *    0x49ACB0: player 5's status showed or hid player 1's cursor), the bind (0x49ADEC, four slots) and the decide and cancel
 *    animations (0x4C2E34, 0x4C2A38: player 5's Ready played Out on player 1's cursor).
 *
 * What it does (every path is for players 5..R on a module PartsM6/M8 scene, R = 5..8):
 *  - mk8_v3k_bind (both BLs into 0x49ADEC: 0x4C1700 binds the page to the parts scene, 0x4C3AD0 unbinds it) runs the native
 *    bind, makes the missing sidecar cursors of slots 4..R-1 with the builder's recipe (FindPane of cm_L_KPSlotCursor_0N,
 *    0x5A095C(200, 4), the constructor 0x4432A0, the attach 0x8CC418, the slot at + 0xC0 after the attach, the colour frame
 *    0x4435CC, hidden), and binds them too ([cursor + 0xB8] = the scene). Unbinding hides them. They are allocated in the first
 *    heap of the page heap's chain with room, as C7-S1's character-select sidecars (c7s1.c, CX9): the page's own FrameHeap is
 *    trimmed, and its parent outlives the page.
 *  - mk8_v3k_show (0x4C2688) shows or hides player i's own sidecar for i >= 4 and never touches player 1's cursor.
 *  - mk8_v3k_row (the Calc stub at 0x44342C) gives a sidecar its player's parts row (mk8_v3_parts_row, v3_parts_row.c), so the
 *    native Calc moves it onto that player's cell with the cell's global matrix, as for players 1..4.
 *  - mk8_v3k_anim_base (0x4C2E34, 0x4C2A38) points the decide/cancel animation at player 5..8's own sidecar.
 *  - mk8_v3k_phase (0x49ADD8) gives the visible sidecars the page's glow phase, as 0x49AD24 does for slots 0..3.
 * Compiled with -mgeneral-regs-only. Switches (BSS): mk8_v3k_off = 1 leaves every site native; mk8_v3k_colour[k] != 0 is the
 * ColorChange frame of player 5 + k's cursor instead of slot + 1. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3K_MAGIC UINT64_C(0x4d4b3856334b4355) /* "MK8V3KCU" */
#define KP_NAME_OFFSET 0xeeaff3u               /* "cm_L_KPSlotCursor_00", the string of the builder 0x49AB70 */
#define KP_NAME_SIZE 21u                       /* NUL included */
#define KP_NAME_DIGIT 19u                      /* index of the slot digit */
#define KEY_VT_GOT 0x12fae28u                  /* [GOT] + 0x10: the name key's vptr, as the builder passes it */
#define HEAP_MGR_SLOT_GOT 0x12fae48u           /* the constants below are C7-S1's (c7s1.c) */
#define ALLOC_FN_SLOT_GOT 0x130c918u
#define FREE_FN_SLOT_GOT 0x130c920u
#define ALLOC_CTX_SLOT_GOT 0x130c928u
#define FRAME_HEAP_VT_GOT 0x130d2d8u
#define EXP_HEAP_VT_GOT 0x130d2a0u
#define HEAP_SIZE 0x38u
#define HEAP_PARENT 0x40u
#define HEAP_DIRECTION 0x88u
#define FRAME_FRONT 0xd8u
#define FRAME_BACK 0xe0u
#define EXP_MAX_FN 0x617590
#define HEAP_CHAIN_MAX 4
#define HEAP_NEED 0x4000u
#define MAKE_TRIES 4                           /* failed creation passes per page instance */

typedef struct {
    uint64_t magic;            /* 0x00 */
    uint32_t version;          /* 0x08 */
    uint32_t last_p;           /* 0x0C the latest player 5..8 shown or hidden */
    uint64_t binds;            /* 0x10 binds to a module parts scene with R = 5..8 */
    uint64_t unbinds;          /* 0x18 binds to no scene or another scene */
    uint64_t made;             /* 0x20 sidecar cursors made */
    uint64_t make_fails;       /* 0x28 creation passes that left a slot without its cursor */
    uint32_t last_fail;        /* 0x30 1 no heap, 2 no pane, 3 no memory */
    uint32_t r_done;           /* 0x34 R of the latest complete creation pass */
    uint64_t page;             /* 0x38 the KPSlotCursor page the sidecars belong to */
    uint64_t cursor[4];        /* 0x40 the sidecar cursors of players 5..8 (the animation bases point here) */
    uint64_t heap;             /* 0x60 the heap they were made in */
    uint64_t shows[4];         /* 0x68 */
    uint64_t hides[4];         /* 0x88 */
    uint64_t rows[4];          /* 0xA8 Calc rows answered with the player's parts row */
    uint64_t anims[4];         /* 0xC8 decide/cancel animations played on the player's own sidecar */
    uint64_t anim_native;      /* 0xE8 ... on the native cursor because the player has no sidecar */
    uint64_t phase_syncs;      /* 0xF0 */
    uint64_t cur0;             /* 0xF8 [page + 0x1D0] when the sidecars were made: identifies the page instance */
    uint64_t scene;            /* 0x100 the module parts scene they are bound to, 0 when unbound */
    uint64_t show_none;        /* 0x108 shows or hides of players 5..8 without a sidecar */
} mk8_v3k_block;
_Static_assert(sizeof(mk8_v3k_block) == 0x110, "mk8_v3k size");

EXPORT mk8_v3k_block mk8_v3k;
EXPORT volatile uint32_t mk8_v3k_off;
EXPORT volatile uint32_t mk8_v3k_colour[4];

extern uint64_t mk8_scm_parts_vt[] __attribute__((visibility("hidden")));
extern volatile uintptr_t mk8_global_owner;
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern uintptr_t mk8_v3_parts_row(uintptr_t mgr, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));
extern void mk8_v3k_phase_sync(uintptr_t page, uintptr_t cursor) __attribute__((visibility("hidden")));

static uint32_t tries;

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u8_at(uintptr_t base, uint32_t offset) {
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

static mk8_v3k_block *block(void) {
    mk8_v3k_block *b = &mk8_v3k;
    if (b->magic != V3K_MAGIC) {
        b->magic = V3K_MAGIC;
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

/* Player 5 + k's sidecar on this page instance, or 0. */
static uintptr_t sidecar(mk8_v3k_block *b, uintptr_t page, uint32_t k) {
    uintptr_t cursor;
    if (k > 3 || !ok(page) || b->page != page || b->cur0 != ptr_at(page, 0x1d0)) {
        return 0;
    }
    cursor = b->cursor[k];
    return ok(cursor) ? cursor : 0;
}

/* sead FrameHeap or ExpHeap (c7s1.c's heap_class): 1, 2; 0 for anything else. */
static uint32_t heap_class(uintptr_t heap) {
    uintptr_t vptr, base = main_base();
    if (!ok(heap) || !(vptr = ptr_at(heap, 0))) {
        return 0;
    }
    if (vptr == ptr_at(base, FRAME_HEAP_VT_GOT) + 0x10) {
        return 1;
    }
    return vptr == ptr_at(base, EXP_HEAP_VT_GOT) + 0x10 ? 2 : 0;
}

/* Allocation and free slots in the heap's vtable (+0x30, +0x38), as the allocator callbacks call them. */
static int allocator_shape(uintptr_t heap) {
    uintptr_t vt = ptr_at(heap, 0), alloc, free_fn;
    if (!ok(vt)) {
        return 0;
    }
    alloc = ptr_at(vt, 0x30);
    free_fn = ptr_at(vt, 0x38);
    return alloc && !(alloc & 3) && alloc < (UINT64_C(1) << 40) && free_fn && !(free_fn & 3) && free_fn < (UINT64_C(1) << 40);
}

/* The largest block allocatable at alignment 8 (a forward FrameHeap's free span; an ExpHeap's own method), 0 when unknown. */
static uint64_t heap_max(uintptr_t heap, uint32_t cls) {
    uint64_t front, back, bytes = 0;
    if (cls == 1) {
        if (u32_at(heap, HEAP_DIRECTION) != 1) {
            return 0;
        }
        front = (ptr_at(heap, FRAME_FRONT) + 7) & ~UINT64_C(7);
        back = ptr_at(heap, FRAME_BACK);
        bytes = back >= front ? back - front : 0;
    } else if (cls == 2) {
        bytes = NATIVE(uint64_t (*)(uintptr_t, uint32_t), EXP_MAX_FN)(heap, 8);
    }
    return bytes <= ptr_at(heap, HEAP_SIZE) ? bytes : 0;
}

/* The first heap of the page heap ([page + 0x98]) and its ancestors with HEAP_NEED free; each step up must land on the heap
 * whose block holds the one below, and a heap of an unknown class ends the walk (c7s1.c's pick_heap). */
static uintptr_t pick_heap(uintptr_t page) {
    uintptr_t heap = ptr_at(page, 0x98), parent;
    uint32_t level, cls;
    for (level = 0; level < HEAP_CHAIN_MAX; ++level) {
        cls = heap_class(heap);
        if (!cls) {
            return 0;
        }
        if (allocator_shape(heap) && heap_max(heap, cls) >= HEAP_NEED) {
            return heap;
        }
        parent = ptr_at(heap, HEAP_PARENT);
        if (!heap_class(parent) || heap < ptr_at(parent, 0x30) || heap - ptr_at(parent, 0x30) >= ptr_at(parent, HEAP_SIZE)) {
            return 0;
        }
        heap = parent;
    }
    return 0;
}

static uint32_t colour_frame(uint32_t slot) {
    uint32_t forced = mk8_v3k_colour[slot - 4];
    return forced ? forced : slot + 1;
}

/* Makes the missing sidecars of slots 4..r-1 on `page`, bound to `scene`, with the builder 0x49AB70's recipe for slots 0..3.
 * The heap is installed as both the ui2d allocator (0x74A9C8) and sead's current heap (0x61A634) around the whole sequence,
 * then both contexts are put back. A pass that leaves a slot without its cursor is counted and retried at the next bind, at
 * most MAKE_TRIES times per page instance. */
static void make(mk8_v3k_block *b, uintptr_t page, uint32_t r, uintptr_t scene) {
    uintptr_t base = main_base(), heap, pane, cursor, heap_mgr_slot, heap_mgr, alloc_slot, free_slot, ctx_slot;
    uintptr_t previous_alloc, previous_free, previous_ctx, previous_heap;
    uint32_t slot, i, missing = 0, fail = 0;
    struct {
        uintptr_t vt;
        const char *name;
    } key;
    int32_t mode;
    char name[KP_NAME_SIZE];
    if (b->page != page || b->cur0 != ptr_at(page, 0x1d0)) {
        b->page = page;                        /* a new page instance: nothing of an older one is used */
        b->cur0 = ptr_at(page, 0x1d0);
        for (i = 0; i < 4; ++i) {
            b->cursor[i] = 0;
        }
        b->r_done = 0;
        tries = 0;
    }
    for (slot = 4; slot < r; ++slot) {
        if (!b->cursor[slot - 4]) {
            missing = 1;
        }
    }
    if (!missing || tries >= MAKE_TRIES) {
        return;
    }
    heap = pick_heap(page);
    heap_mgr_slot = ptr_at(base, HEAP_MGR_SLOT_GOT);
    alloc_slot = ptr_at(base, ALLOC_FN_SLOT_GOT);
    free_slot = ptr_at(base, FREE_FN_SLOT_GOT);
    ctx_slot = ptr_at(base, ALLOC_CTX_SLOT_GOT);
    heap_mgr = ok(heap_mgr_slot) ? ptr_at(heap_mgr_slot, 0) : 0;
    if (!heap || !ok(heap_mgr) || !ok(alloc_slot) || !ok(free_slot) || !ok(ctx_slot)) {
        tries++;
        b->make_fails++;
        b->last_fail = 1;
        return;
    }
    previous_alloc = ptr_at(alloc_slot, 0);
    previous_free = ptr_at(free_slot, 0);
    previous_ctx = ptr_at(ctx_slot, 0);
    b->heap = heap;
    NATIVE(void (*)(uintptr_t), 0x74a9c8)(heap);
    previous_heap = NATIVE(uintptr_t (*)(uintptr_t, uintptr_t), 0x61a634)(heap_mgr, heap);
    for (slot = 4; slot < r; ++slot) {
        if (b->cursor[slot - 4]) {
            continue;
        }
        for (i = 0; i < KP_NAME_SIZE; ++i) {   /* "cm_L_KPSlotCursor_0N", NUL included, from the builder's own string */
            name[i] = (char)u8_at(base, KP_NAME_OFFSET + i);
        }
        name[KP_NAME_DIGIT] = (char)('0' + slot);
        pane = NATIVE(uintptr_t (*)(uintptr_t, const char *), 0x73615c)(page, name);
        if (!ok(pane)) {
            fail = 2;
            continue;
        }
        cursor = NATIVE(uintptr_t (*)(uint64_t, uint32_t), 0x5a095c)(200, 4);
        if (!cursor) {
            fail = 3;
            continue;
        }
        NATIVE(void (*)(uintptr_t), 0x4432a0)(cursor);
        key.vt = ptr_at(base, KEY_VT_GOT) + 0x10;
        key.name = name;
        mode = 0;
        NATIVE(void (*)(uintptr_t, uintptr_t, void *, int32_t *), 0x8cc418)(page, cursor + 0x30, &key, &mode);
        *(volatile uint32_t *)(cursor + 0xc0) = slot;   /* after the attach: its init 0x4432F4 zeroes the slot */
        NATIVE(void (*)(uintptr_t, uint32_t), 0x4435cc)(cursor, colour_frame(slot));
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8be5ac)(cursor + 0x30, 0);
        *(volatile uint8_t *)(cursor + 0xa8) = 0;
        *(volatile uintptr_t *)(cursor + 0xb8) = scene;
        b->cursor[slot - 4] = cursor;
        b->made++;
    }
    if (previous_heap != 1) {                  /* the native wrappers treat 1 as "no restoration required" */
        NATIVE(uintptr_t (*)(uintptr_t, uintptr_t), 0x61a634)(heap_mgr, previous_heap);
    }
    NATIVE(void (*)(uintptr_t, uintptr_t, uintptr_t), 0x5a0934)(previous_alloc, previous_free, previous_ctx);
    if (fail) {
        tries++;
        b->make_fails++;
        b->last_fail = fail;
    } else {
        b->r_done = r;
    }
}

static void hide(uintptr_t cursor) {
    NATIVE(void (*)(uintptr_t, uint32_t), 0x8be5ac)(cursor + 0x30, 0);
    *(volatile uint8_t *)(cursor + 0xa8) = 0;
}

/* 0x4C1700 / 0x4C3AD0, the native instruction (x0 = the KPSlotCursor page, x1 = the parts scene or 0). */
EXPORT void mk8_v3k_bind(uintptr_t page, uintptr_t scene) {
    mk8_v3k_block *b;
    uintptr_t cursor, target = 0;
    uint32_t r, k;
    NATIVE(void (*)(uintptr_t, uintptr_t), 0x49adec)(page, scene);
    if (mk8_v3k_off || !ok(page)) {
        return;
    }
    b = block();
    r = owner_r();
    if (scene && r - 5u <= 3u && is_module_parts(scene)) {
        target = scene;
        b->binds++;
        make(b, page, r, scene);
    } else {
        b->unbinds++;
    }
    b->scene = target;
    for (k = 0; k < 4; ++k) {
        cursor = sidecar(b, page, k);
        if (!cursor) {
            continue;
        }
        *(volatile uintptr_t *)(cursor + 0xb8) = target;
        if (!target) {
            hide(cursor);
        }
    }
}

/* 0x4C2688, the native instruction (x0 = the page, w1 = player i, w2 = show): players 1..4 native; player 5..8's own sidecar. */
EXPORT void mk8_v3k_show(uintptr_t page, uint32_t i, uint32_t show) {
    mk8_v3k_block *b;
    uintptr_t cursor, groups;
    if (i < 4 || i > 7 || mk8_v3k_off) {
        NATIVE(void (*)(uintptr_t, uint32_t, uint32_t), 0x49acb0)(page, i, show);
        return;
    }
    b = block();
    b->last_p = i;
    if (b->scene && owner_r() - 5u <= 3u) {
        make(b, page, owner_r(), b->scene);
    }
    cursor = sidecar(b, page, i - 4);
    if (!cursor) {
        b->show_none++;
        return;
    }
    if (show & 1) {
        groups = ptr_at(cursor, 0x70);
        if (ok(groups) && ok(ptr_at(groups, 0))) {
            NATIVE(void (*)(uintptr_t, uint32_t), 0x8bd988)(ptr_at(groups, 0), 0);   /* In, from the start */
        }
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8be5ac)(cursor + 0x30, 1);
        *(volatile uint8_t *)(cursor + 0xa8) = 1;
        b->shows[i - 4]++;
    } else {
        hide(cursor);
        b->hides[i - 4]++;
    }
}

/* The Calc stub at 0x44342C, for a cursor of slot 4..7: its player's parts row on a module parts scene, else the native. */
EXPORT uintptr_t mk8_v3k_row(uintptr_t mgr, uint32_t slot, uintptr_t scene, uintptr_t native) {
    if (slot - 4u > 3u || mk8_v3k_off || !is_module_parts(scene)) {
        return native;
    }
    block()->rows[slot - 4]++;
    return mk8_v3_parts_row(mgr, slot, native);
}

/* The animation stubs at 0x4C2E34 / 0x4C2A38, for p = 4..7: a base whose + 0x1D0 holds player p's own sidecar. */
EXPORT uintptr_t mk8_v3k_anim_base(uintptr_t page, uint32_t p, uintptr_t native) {
    mk8_v3k_block *b = block();
    if (p - 4u > 3u || mk8_v3k_off || !sidecar(b, page, p - 4)) {
        b->anim_native++;
        return native;
    }
    b->anims[p - 4]++;
    return (uintptr_t)&b->cursor[p - 4] - 0x1d0;
}

/* The phase stub at 0x49ADD8 (after the page stored its new glow phase): the visible sidecars take it. */
EXPORT void mk8_v3k_phase(uintptr_t page) {
    mk8_v3k_block *b = &mk8_v3k;
    uintptr_t cursor;
    uint32_t k;
    if (mk8_v3k_off || b->magic != V3K_MAGIC) {
        return;                                /* no sidecar was ever made */
    }
    for (k = 0; k < 4; ++k) {
        cursor = sidecar(b, page, k);
        if (cursor && (NATIVE(uint32_t (*)(uintptr_t), 0x8be498)(cursor + 0x30) & 1)) {
            mk8_v3k_phase_sync(page, cursor);
            b->phase_syncs++;
        }
    }
}
