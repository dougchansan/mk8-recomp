// SPDX-License-Identifier: MIT
/* C7-S1 (P5-P8 character-select cursors, steps S1a..S1c): the sidecar rows, the sidecar cursors, the
 * poll and tick drivers, the three redirects of the cursor update and their telemetry block. Separate
 * object, linked last, so that no existing symbol moves; the stubs are in c7s1_hooks.S.
 *
 * Players 0..3 never move: the native rows (mgr+0x28+0x20*p), focus owners (registry+0xC68+8*p) and
 * cursors (owner+0x1D0+8*p) stay byte-identical. Players 4..7 live in module sidecars keyed by the
 * owning object: rows by manager pointer, cursors by cursor-owner pointer, focus by player. Every
 * path is gated on 5 <= R <= 8 (R = [captured global owner + 0x1FA4]), on the character-select scene
 * class (vptr main+0x1278940) and on a player index of 4 or more.
 *
 * What is deliberately not done (S2, pick): the pane enter/leave events (vt[0x58]) and the profile
 * table store of 0x8BF908, and the input-consumed mask (0x8CF5B0()+0x30). Eligibility of a cell
 * for player p is evaluated as for player p & 3 (the native cell masks are 0x8000000F).
 *
 * S2-D appends mk8_c7s1_lock at the end of this file: the decide lock of Cell::Decide (0x435A84) for
 * a sidecar row. It is last so that every function above keeps its offset. */
#include <stddef.h>
#include <stdint.h>
#include "c7s1_layout.h"
#include "cs2_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define CS1_MAGIC UINT64_C(0x4d4b384353313031) /* "MK8CS101" */
#define M4_VPTR UINT64_C(0x1278940)            /* the character-select scene class */
#define HI_MGRS 8
#define HI_CURS 4
#define SNAP_RETRY 30                          /* ticks before a cursor that stays hidden is snapped again */
/* C11: the character-select cursors are the cm_Page_Cursor page's (registry kind 13, getter 0x8CF73C, builder
 * 0x49A790, panes cm_L_BtnCursor_0N), not the kart-parts page's (kind 14, 0x8CF7DC, 0x49AB70, cm_L_KPSlotCursor_0N). */
#define BTN_NAME_OFFSET 0xeeafcdu              /* "cm_L_BtnCursor_00", the string of the builder 0x49A790 */
#define BTN_NAME_SIZE 18                       /* NUL included */
#define BTN_NAME_DIGIT 16                      /* index of the slot digit */
#define CLS_A_VTABLE_GOT 0x130a0e8u            /* [GOT] + 0x10 is the vptr the constructor 0x49A758 stores */
#define HEAP_MGR_SLOT_GOT 0x12fae48u            /* GOT -> sead HeapMgr singleton slot */
#define ALLOC_FN_SLOT_GOT 0x130c918u            /* GOT -> global allocation callback slot (main+0x13488F0) */
#define FREE_FN_SLOT_GOT 0x130c920u             /* GOT -> global free callback slot (main+0x13488F8) */
#define ALLOC_CTX_SLOT_GOT 0x130c928u            /* GOT -> global allocator context slot (main+0x1348900) */
#define MAKE_RETRY_MAX 8                       /* incomplete creation passes per page instance */
#define MAKE_RETRY_GAP 30                      /* evaluations between two incomplete passes */
/* CX9: the heap the sidecar cursors are made in (see pick_heap). The page's own heap [page+0x98] is a sead FrameHeap that its
 * creator (0x7369BC) trims with adjust() to exactly what the page used, so it has no free byte; its parent is an ExpHeap. */
#define FRAME_HEAP_VT_GOT 0x130d2d8u           /* GOT -> FrameHeap vtable symbol; the object's vptr is [GOT] + 0x10 */
#define EXP_HEAP_VT_GOT 0x130d2a0u             /* GOT -> ExpHeap vtable symbol */
#define HEAP_START 0x30u                       /* sead Heap base (ctor 0x618FC4): start address */
#define HEAP_SIZE 0x38u                        /* size of the block */
#define HEAP_PARENT 0x40u                      /* the heap this one was carved from */
#define HEAP_DIRECTION 0x88u                   /* 1 = front to back */
#define FRAME_FRONT 0xd8u                      /* FrameHeap: start of the free span (debug text "head_ptr") */
#define FRAME_BACK 0xe0u                       /* FrameHeap: end of the free span ("tail_ptr") */
#define EXP_FREE_FN 0x6174f8                  /* ExpHeap::getFreeSize (vtable +0x78) */
#define EXP_MAX_FN 0x617590                   /* ExpHeap::getMaxAllocatableSize(alignment) (vtable +0x80) */
#define HEAP_CHAIN_MAX 4                       /* the page heap and up to three ancestors are considered */
#define HEAP_NEED 0x4000u                      /* largest free block required: a cursor takes 16 blocks and about 1.6 KiB, four about 6.5 KiB */
#define HEAP_CLASS_FRAME 1u
#define HEAP_CLASS_EXP 2u

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t reserved0;
    uint64_t poll_tail_calls;     /* 0x010 S1a: poll-tail hook entries (any manager) */
    uint64_t poll_gate_r;         /* 0x018 skipped: R outside 5..8 */
    uint64_t poll_gate_scene;     /* 0x020 skipped: not the character-select scene class */
    uint64_t poll_last_mgr;       /* 0x028 */
    uint64_t poll_calls[4];       /* 0x030 sidecar polls, player 4..7 */
    uint64_t gate_focus[4];       /* 0x050 focus owner is not this scene */
    uint64_t gate_scene[4];       /* 0x070 0x8CAB48(scene, p) said no */
    uint64_t gate_state[4];       /* 0x090 row state 5..7 */
    uint64_t no_desc[4];          /* 0x0B0 no input descriptor */
    uint64_t no_input[4];         /* 0x0D0 no bit of the state's mask in the descriptor bits */
    uint64_t bits_nz[4];          /* 0x0F0 polls that saw nonzero descriptor bits */
    uint64_t sel_calls[4];        /* 0x110 sidecar select calls */
    uint64_t sel_true[4];         /* 0x130 selects that changed the selected cell */
    uint64_t activated[4];        /* 0x150 dev activations of the row (state 0 -> 1 -> 2/3/4) */
    uint64_t focus_hi[4];         /* 0x170 the sidecar focus owner */
    uint64_t focus_changes[4];    /* 0x190 */
    uint32_t bits_last[4];        /* 0x1B0 [descriptor + 0x14] at the latest poll */
    uint32_t bits_or[4];          /* 0x1C0 OR of every value seen */
    uint32_t row_state[4];        /* 0x1D0 sidecar row state (latest) */
    uint32_t row_sel[4];          /* 0x1E0 sidecar row selected cell */
    uint32_t act_status[4];       /* 0x1F0 sidecar status word seen at the latest activation check */
    uint64_t reset_calls;         /* 0x200 S1a: the BL-wrap of 0x8BF81C at 0x4B5DE4 */
    uint64_t reset_rows;          /* 0x208 sidecar entries reset */
    uint64_t reset_skip;          /* 0x210 R outside 5..8 */
    uint64_t build_calls;         /* 0x218 S1b: builder-tail hook entries */
    uint64_t build_skip_r;        /* 0x220 R outside 5..8 */
    uint64_t build_dup;           /* 0x228 same builder instance again: nothing created */
    uint64_t build_owner;         /* 0x230 */
    uint64_t cursor_ptr[4];       /* 0x238 sidecar cursor objects, player 4..7 */
    uint32_t find_ok_mask;        /* 0x258 panes cm_L_KPSlotCursor_04..07 found by the latest build */
    uint32_t created_mask;        /* 0x25C cursors created by the latest build */
    uint32_t build_last_r;        /* 0x260 */
    uint32_t alloc_fail_mask;     /* 0x264 */
    uint64_t tick_calls[4];       /* 0x268 S1c: tick hook, player 4..7 */
    uint64_t tick_native[4];      /* 0x288 native 0x8C074C calls */
    uint64_t tick_skip_focus[4];  /* 0x2A8 */
    uint64_t tick_skip_cursor[4]; /* 0x2C8 no valid sidecar cursor */
    uint64_t tick_skip_idle[4];   /* 0x2E8 row still in state 0 */
    uint64_t hk_focus[4];         /* 0x308 redirect 0x8C0798 hits, p >= 4 */
    uint64_t hk_cursor[4];        /* 0x328 redirect 0x8C07E4 */
    uint64_t hk_row[4];           /* 0x348 redirect 0x8C0800 */
    uint64_t snaps[4];            /* 0x368 visibility snaps ([mgr + 0xB0] |= 1 << p) */
    uint32_t cur_vis_mask;        /* 0x388 bit k: 0x8BE498(cursor + 0x30) & 1 after the latest tick */
    uint32_t target_valid_mask;   /* 0x38C */
    uint32_t target_xy[4][2];     /* 0x390 float bits of the selected cell's anchor (x, y) */
    uint64_t lazy_calls;          /* 0x3B0 C9 lazy creation: evaluations that needed cursors */
    uint64_t lazy_builds;         /* 0x3B8 creations run by the lazy path */
    uint64_t lazy_skip_owner;     /* 0x3C0 no cursor owner */
    uint64_t lazy_skip_dup;       /* 0x3C8 this builder instance already had its cursors */
    uint64_t lazy_skip_cursor0;   /* 0x3D0 the native cursors do not exist yet */
    uint64_t lazy_owner;          /* 0x3D8 the owner the latest evaluation used */
    uint32_t lazy_from_poll;      /* 0x3E0 creations triggered by the poll */
    uint32_t lazy_from_tick;      /* 0x3E4 creations triggered by the tick */
    uint32_t lazy_last_r;         /* 0x3E8 R at the latest evaluation */
    uint32_t lazy_src_builder;    /* 0x3EC retired (C11): the builder owner is no longer a fallback, stays 0 */
    uint32_t lazy_owner_diff;     /* 0x3F0 evaluations whose owner differs from the builder-time owner */
    uint32_t reserved1;
    uint64_t find_owner;          /* 0x3F8 C11: the object FindPane ran on in the latest pass */
    uint64_t native_owner;        /* 0x400 C11: the 0x8CF73C value at the latest evaluation */
    uint32_t owner_shape_ok;      /* 0x408 C11: bit k (0..3): native cursor k is a cm_Page_Cursor cursor; bit 4: its vptr */
    uint32_t make_attempts;       /* 0x40C C11: creation passes run */
    uint32_t make_retry_skips;    /* 0x410 C11: evaluations skipped by the retry gap or after the bound */
    uint32_t make_shape_fail;     /* 0x414 C11: evaluations stopped by the owner shape check */
    uint32_t make_done_r;         /* 0x418 C11: R of the latest complete pass, 0 while the instance is not complete */
    uint32_t reserved2;
    uint64_t heap_used;           /* 0x420 CX5: heap installed (sead current heap and ui2d allocator) around the latest pass; CX9: the chosen heap */
    uint64_t heap_previous;       /* 0x428 CX5: previous sead current heap restored after that pass */
    uint32_t heap_found;          /* 0x430 CX5: a usable heap was installed for the latest pass (CX9: one was chosen) */
    uint32_t heap_skip_no_heap;   /* 0x434 CX5: creation passes skipped because none was (CX9: no heap of a known class in the chain) */
    /* CX9: appended, nothing above moves. The page's own heap ([page+0x98]) is a FrameHeap that its creator trimmed to the used
     * size, so the 200-byte allocation failed (alloc_fail_mask 1, heap_used = page - 0xE8 in Task 17). The sidecar cursors are
     * made in the first heap of its parent chain with room: its parent is the heap the page heap was carved from. */
    uint64_t page_heap;           /* 0x438 [page+0x98] at the latest evaluation */
    uint64_t page_heap_front;     /* 0x440 its FrameHeap free-span start [+0xD8] (0 unless it is a FrameHeap) */
    uint64_t page_heap_back;      /* 0x448 its FrameHeap free-span end [+0xE0]; equal to the front = no room */
    uint64_t page_heap_size;      /* 0x450 its block size [+0x38] (0 unless a known class) */
    uint64_t parent_heap;         /* 0x458 [page_heap+0x40], the heap it was carved from */
    uint64_t heap_free_before;    /* 0x460 free bytes of the chosen heap before the pass */
    uint64_t heap_free_after;     /* 0x468 and after it */
    uint64_t heap_max_before;     /* 0x470 its largest allocatable block (alignment 8) before the pass; with no heap chosen, the most any candidate had */
    uint64_t alloc_result;        /* 0x478 latest 0x5A095C(200, 4) return value, 0 = failed */
    uint64_t page_heap_vptr;      /* 0x480 the vptr of the page heap (its class, whatever it is) */
    uint64_t parent_heap_vptr;    /* 0x488 the vptr of [page_heap+0x40], read only when the page heap is of a known class */
    uint32_t page_heap_class;     /* 0x490 0 unknown, 1 FrameHeap, 2 ExpHeap */
    uint32_t parent_heap_class;   /* 0x494 */
    uint32_t heap_class;          /* 0x498 class of the chosen heap */
    uint32_t heap_choice;         /* 0x49C 0 none; 1 the page heap, 2 its parent, 3 and 4 further up the chain */
    uint32_t heap_skip_no_room;   /* 0x4A0 evaluations where heaps of a known class were found and none had the room */
    uint32_t reserved3;
} mk8_cs1_block;

_Static_assert(sizeof(mk8_cs1_block) == MK8_CS1_BLOCK_SIZE, "cs1 block size");
_Static_assert(offsetof(mk8_cs1_block, poll_calls) == 0x030, "cs1 poll_calls");
_Static_assert(offsetof(mk8_cs1_block, bits_last) == 0x1b0, "cs1 bits_last");
_Static_assert(offsetof(mk8_cs1_block, reset_calls) == 0x200, "cs1 reset_calls");
_Static_assert(offsetof(mk8_cs1_block, cursor_ptr) == 0x238, "cs1 cursor_ptr");
_Static_assert(offsetof(mk8_cs1_block, tick_calls) == 0x268, "cs1 tick_calls");
_Static_assert(offsetof(mk8_cs1_block, cur_vis_mask) == 0x388, "cs1 cur_vis_mask");
_Static_assert(offsetof(mk8_cs1_block, target_xy) == 0x390, "cs1 target_xy");
_Static_assert(offsetof(mk8_cs1_block, lazy_calls) == 0x3b0, "cs1 lazy_calls");
_Static_assert(offsetof(mk8_cs1_block, lazy_from_poll) == 0x3e0, "cs1 lazy_from_poll");
_Static_assert(offsetof(mk8_cs1_block, reserved1) == 0x3f4, "cs1 reserved1");
_Static_assert(offsetof(mk8_cs1_block, find_owner) == 0x3f8, "cs1 find_owner");
_Static_assert(offsetof(mk8_cs1_block, native_owner) == 0x400, "cs1 native_owner");
_Static_assert(offsetof(mk8_cs1_block, owner_shape_ok) == 0x408, "cs1 owner_shape_ok");
_Static_assert(offsetof(mk8_cs1_block, make_done_r) == 0x418, "cs1 make_done_r");
_Static_assert(offsetof(mk8_cs1_block, heap_used) == 0x420, "cs1 heap_used");
_Static_assert(offsetof(mk8_cs1_block, heap_previous) == 0x428, "cs1 heap_previous");
_Static_assert(offsetof(mk8_cs1_block, heap_found) == 0x430, "cs1 heap_found");
_Static_assert(offsetof(mk8_cs1_block, heap_skip_no_heap) == 0x434, "cs1 heap_skip_no_heap");
_Static_assert(offsetof(mk8_cs1_block, page_heap) == 0x438, "cs1 page_heap");
_Static_assert(offsetof(mk8_cs1_block, parent_heap) == 0x458, "cs1 parent_heap");
_Static_assert(offsetof(mk8_cs1_block, heap_free_before) == 0x460, "cs1 heap_free_before");
_Static_assert(offsetof(mk8_cs1_block, alloc_result) == 0x478, "cs1 alloc_result");
_Static_assert(offsetof(mk8_cs1_block, page_heap_vptr) == 0x480, "cs1 page_heap_vptr");
_Static_assert(offsetof(mk8_cs1_block, page_heap_class) == 0x490, "cs1 page_heap_class");
_Static_assert(offsetof(mk8_cs1_block, heap_choice) == 0x49c, "cs1 heap_choice");
_Static_assert(offsetof(mk8_cs1_block, heap_skip_no_room) == 0x4a0, "cs1 heap_skip_no_room");

EXPORT mk8_cs1_block mk8_cs1;
/* Dev scaffold, BSS so the initial value is 0 = ON: a sidecar row that is still idle is activated by
 * the poll as soon as its manager has cells (the P1..P4 rows of the same scene are). Write 1 to leave
 * activation to the (S3) status machine, which activates on the sidecar status word being 3. */
EXPORT volatile uint32_t mk8_c7s1_dev_off;
/* Host switch, BSS so the initial value is 0 = ON: the lazy creation of the sidecar cursors by the poll and the tick
 * (C9, lazy_cursors; since C11 the only creation, the builder tail records only). Write 1 to switch it off. */
EXPORT volatile uint32_t mk8_c7s1_lazy_off;

/* The compiled schema: version, block size, then the field offsets in build.py's CS1_SPECS order. */
#define CF(f) (uint32_t)offsetof(mk8_cs1_block, f)
EXPORT const uint32_t mk8_cs1_layout[MK8_CS1_LAYOUT_WORDS] = {
    MK8_CS1_VERSION, (uint32_t)sizeof(mk8_cs1_block),
    CF(magic), CF(version), CF(poll_tail_calls), CF(poll_gate_r), CF(poll_gate_scene),
    CF(poll_last_mgr), CF(poll_calls), CF(gate_focus), CF(gate_scene), CF(gate_state), CF(no_desc),
    CF(no_input), CF(bits_nz), CF(sel_calls), CF(sel_true), CF(activated), CF(focus_hi),
    CF(focus_changes), CF(bits_last), CF(bits_or), CF(row_state), CF(row_sel), CF(act_status),
    CF(reset_calls), CF(reset_rows), CF(reset_skip), CF(build_calls), CF(build_skip_r), CF(build_dup),
    CF(build_owner), CF(cursor_ptr), CF(find_ok_mask), CF(created_mask), CF(build_last_r),
    CF(alloc_fail_mask), CF(tick_calls), CF(tick_native), CF(tick_skip_focus), CF(tick_skip_cursor),
    CF(tick_skip_idle), CF(hk_focus), CF(hk_cursor), CF(hk_row), CF(snaps), CF(cur_vis_mask),
    CF(target_valid_mask), CF(target_xy), CF(lazy_calls), CF(lazy_builds), CF(lazy_skip_owner),
    CF(lazy_skip_dup), CF(lazy_skip_cursor0), CF(lazy_owner), CF(lazy_from_poll), CF(lazy_from_tick),
    CF(lazy_last_r), CF(lazy_src_builder), CF(lazy_owner_diff), CF(find_owner), CF(native_owner),
    CF(owner_shape_ok), CF(make_attempts), CF(make_retry_skips), CF(make_shape_fail), CF(make_done_r),
    CF(heap_used), CF(heap_previous), CF(heap_found), CF(heap_skip_no_heap),
    CF(page_heap), CF(page_heap_front), CF(page_heap_back), CF(page_heap_size), CF(parent_heap),
    CF(heap_free_before), CF(heap_free_after), CF(heap_max_before), CF(alloc_result),
    CF(page_heap_vptr), CF(parent_heap_vptr), CF(page_heap_class), CF(parent_heap_class), CF(heap_class), CF(heap_choice), CF(heap_skip_no_room),
};

/* A sidecar row mirrors the native row at mgr + 0x28 + 0x20 * p, word for word. */
typedef struct {
    uint32_t state;    /* 0x00 0 idle, 1, 2 joined, 3/4 choosing, 5/6 moving/picking, 7 ready */
    uint32_t flag;     /* 0x04 */
    uint32_t selected; /* 0x08 the selected cell */
    int32_t aux;       /* 0x0C cursor size of the cell, -1 none */
    int32_t prev;      /* 0x10 the cell being left, -1 none */
    uint32_t pos[3];   /* 0x14 last cursor position (float bits) */
} hi_row;
_Static_assert(sizeof(hi_row) == 0x20, "hi_row size");

typedef struct {
    uintptr_t mgr;
    uintptr_t scene;
    uint32_t vis_pending;  /* bit k: snap the cursor of player 4 + k visible on the next tick */
    uint32_t snap_age[4];
    hi_row row[4];
} hi_mgr;

typedef struct {
    uintptr_t owner;
    uintptr_t cur0;        /* [owner + 0x1D0] when the cursors were made: identifies the page instance */
    uintptr_t cursor[4];
    uint32_t r_done;       /* R for which every slot 4..R-1 has its cursor; 0 = none */
    uint32_t fails;        /* incomplete passes since the last complete one (bounded by MAKE_RETRY_MAX) */
    uint32_t gap;          /* evaluations still to skip before the next pass */
    uint32_t pad;
} hi_cur;

/* Hidden declarations: with -fno-plt a default-visibility function would be called through a GOT slot,
 * and the module has none (build.py asserts it). */
extern volatile uintptr_t mk8_global_owner;
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
extern void mk8_c7s1_phase_sync(void *owner, void *cursor) __attribute__((visibility("hidden")));

static hi_mgr hi_mgrs[HI_MGRS];
static hi_cur hi_curs[HI_CURS];
static uintptr_t hi_focus[4];
static hi_row null_row;   /* stays all zero: a redirect for a manager without a sidecar reads state 0 */
static uint32_t hi_evict;
static uint32_t cur_evict;
static void lazy_cursors(mk8_cs1_block *b, uint32_t r, int from_tick);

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

#define NATIVE(type, offset) ((type)(main_base() + UINT64_C(offset)))

static mk8_cs1_block *block(void) {
    mk8_cs1_block *b = &mk8_cs1;
    if (b->magic != CS1_MAGIC) {
        b->version = MK8_CS1_VERSION;
        b->magic = CS1_MAGIC;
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

/* ---- sidecar rows, keyed by manager pointer ------------------------------------------------------ */

static void hi_init(hi_mgr *h, uintptr_t mgr) {
    uint32_t k;
    h->mgr = mgr;
    h->scene = ptr_at(mgr, 8);
    h->vis_pending = 0;
    for (k = 0; k < 4; ++k) {
        hi_row *row = &h->row[k];
        h->snap_age[k] = 0;
        row->state = 0;
        row->flag = 0;
        row->selected = 0;
        row->aux = -1;
        row->prev = -1;
        row->pos[0] = u32_at(mgr, 0x3c);   /* the default position the native reset just wrote */
        row->pos[1] = u32_at(mgr, 0x40);
        row->pos[2] = u32_at(mgr, 0x44);
    }
}

static hi_mgr *hi_find(uintptr_t mgr, int create) {
    uint32_t i;
    for (i = 0; i < HI_MGRS; ++i) {
        if (hi_mgrs[i].mgr == mgr) {
            return &hi_mgrs[i];
        }
    }
    if (!create) {
        return 0;
    }
    for (i = 0; i < HI_MGRS; ++i) {
        if (!hi_mgrs[i].mgr) {
            return &hi_mgrs[i];
        }
    }
    i = hi_evict++ & (HI_MGRS - 1);
    hi_mgrs[i].mgr = 0;
    return &hi_mgrs[i];
}

/* The entry of a manager whose scene is `scene`; created (rows reset) when missing, reset when the
 * manager now belongs to another scene. */
static hi_mgr *hi_get(uintptr_t mgr, uintptr_t scene) {
    hi_mgr *h = hi_find(mgr, 0);
    if (!h) {
        h = hi_find(mgr, 1);
        hi_init(h, mgr);
        return h;
    }
    if (h->scene != scene) {
        if (!h->scene) {
            h->scene = scene;
        } else {
            hi_init(h, mgr);
        }
    }
    return h;
}

static void mirror(mk8_cs1_block *b, hi_mgr *h, uint32_t k) {
    b->row_state[k] = h->row[k].state;
    b->row_sel[k] = h->row[k].selected;
}

/* ---- focus: P1's owner, borrowed, and kept while the scene stays in the scene stack -------------- */

static int in_stack(uintptr_t registry, uintptr_t scene) {
    int32_t count = (int32_t)u32_at(registry, 0xb50);
    uintptr_t vector = ptr_at(registry, 0xb58);
    int32_t i;
    if (count <= 0 || count > 32 || !ok((const void *)vector)) {
        return 0;
    }
    for (i = 0; i < count; ++i) {
        if (ptr_at(vector, 8u * (uint32_t)i) == scene) {
            return 1;
        }
    }
    return 0;
}

/* The native poll and cursor update clamp the index to 0 and so borrow P1's owner; that is right while
 * P1 is on this scene. Once P1 has moved on (its parts page above this scene in the stack) the
 * player keeps the scene for as long as it stays in the stack. Never a scene other than `scene`. */
static void focus_update(mk8_cs1_block *b, uint32_t k, uintptr_t registry, uintptr_t scene) {
    uintptr_t candidate = ptr_at(registry, 0xc68);
    uintptr_t next;
    if (candidate == scene) {
        next = scene;
    } else if (hi_focus[k] == scene && in_stack(registry, scene)) {
        next = scene;
    } else {
        next = candidate;
    }
    if (next != hi_focus[k]) {
        hi_focus[k] = next;
        b->focus_changes[k]++;
    }
    b->focus_hi[k] = next;
}

/* ---- the select (0x8BF908) for a sidecar row: states 1..4; no events, no profile store -------------- */

static uint32_t hi_select(mk8_cs1_block *b, hi_mgr *h, uintptr_t mgr, uint32_t k, uint32_t p,
                          int32_t cell, uint32_t bits) {
    hi_row *row = &h->row[k];
    uint32_t count = u32_at(mgr, 0x10);
    uintptr_t scene = ptr_at(mgr, 8);
    uint32_t pa = p & 3;
    uint32_t mask, old;
    int32_t cur, old_aux, next, aux;
    uintptr_t vector, pane, child;
    b->sel_calls[k]++;
    if (!count || !scene) {
        return 0;
    }
    mask = u32_at(scene, 0x1a8);
    if (!(mask >> 31) || !(mask & (1u << p))) {   /* the player's own bit: the scene sets bits 0..R-1 */
        return 0;
    }
    old = row->state;
    if (old == 0 || old >= 5) {        /* 0: pre-join (not ported); 5, 6, 7: moving, picking, ready */
        return 0;
    }
    if (cell == -1 || (uint32_t)cell >= count) {
        return 0;
    }
    cur = (int32_t)row->selected;
    old_aux = row->aux;
    vector = ptr_at(mgr, 0x18);
    if (old == 1) {                    /* the first placement: the cell if it is eligible for the player */
        pane = ptr_at(vector, 8u * (uint32_t)cell);
        next = cur;
        if (ok((const void *)pane) && u8_at(pane, 0x78) && (int32_t)u32_at(pane, 0x58) < 0 &&
            (u32_at(pane, 0x58) & (1u << pa))) {
            next = cell;
        }
    } else {
        next = NATIVE(int32_t (*)(uintptr_t, uint32_t, int32_t, uint32_t), 0x8bfd90)(mgr, pa, cell, bits);
        if (next == -1) {
            return 0;
        }
        if (cur == next && old != 2) {
            return 0;
        }
    }
    row->selected = (uint32_t)next;
    pane = (uint32_t)next < count ? ptr_at(vector, 8u * (uint32_t)next) : 0;
    if (!ok((const void *)pane)) {
        return cur != next;
    }
    NATIVE(void (*)(uintptr_t), 0x8be614)(pane);
    aux = (int32_t)u32_at(pane, 0x80);
    row->aux = aux;
    if (aux == -1) {                   /* no size on the cell: the anchor child's "cursor size" property */
        child = ptr_at(pane, 0x70);
        if (!ok((const void *)child) || !(u8_at(child, 0x58) & 1)) {
            row->state = 3;
            return cur != next;
        }
        uintptr_t blob = NATIVE(uintptr_t (*)(uintptr_t, uintptr_t), 0x5a37fc)(child,
                                                                              main_base() + UINT64_C(0xf0d467));
        if (!ok((const void *)blob) || u8_at(blob, 0xa) != 1) {
            aux = 0;
        } else {
            aux = (int32_t)u32_at(blob, u32_at(blob, 4));
        }
        row->aux = aux;
        if (aux == -1) {
            row->state = 3;
            return cur != next;
        }
    }
    if (cur != -1 && old == 4 && old_aux == aux) {
        row->state = 5;
        row->prev = cur;
    } else {
        row->state = 4;
    }
    return cur != next;
}

/* Dev activation: the row leaves state 0 as the R6 plan says: state 1, a placement select, and state 2
 * when nothing moved it on. The cursor is snapped visible on the next tick. */
static void hi_activate(mk8_cs1_block *b, hi_mgr *h, uintptr_t mgr, uint32_t k, uint32_t p) {
    hi_row *row = &h->row[k];
    b->activated[k]++;
    row->state = 1;
    hi_select(b, h, mgr, k, p, (int32_t)row->selected, 0);
    if (row->state == 1) {
        row->state = 2;
    }
    h->vis_pending |= 1u << k;
}

/* ---- S1a: the sidecar poll (a C copy of 0x8C05F4 for p >= 4) ------------------------------------- */

static void poll_one(mk8_cs1_block *b, hi_mgr *h, uintptr_t mgr, uintptr_t scene, uintptr_t registry,
                     uint32_t p) {
    uint32_t k = p - 4;
    hi_row *row = &h->row[k];
    uint32_t state, bits, wanted;
    uintptr_t desc, strategy;
    int32_t cell;
    b->poll_calls[k]++;
    focus_update(b, k, registry, scene);
    if (hi_focus[k] != scene) {
        b->gate_focus[k]++;
        return;
    }
    if (row->state == 0) {
        b->act_status[k] = u32_at(scene, 0xa28 + 8u * k);
        if (!mk8_c7s1_dev_off || b->act_status[k] == 3) {
            hi_activate(b, h, mgr, k, p);
        }
    }
    /* The player's own bit, not that of player p & 3. The gate also reads the scene's "may choose" bit, which a pick clears,
     * and the input-consumed bit, which a move sets: with the shared bit player 6 could not move once player 2 had picked, and
     * lost a press made in the same frame as player 2's. */
    if (!(NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, p) & 1)) {
        b->gate_scene[k]++;
        return;
    }
    state = row->state;
    if (state - 5 < 3) {
        b->gate_state[k]++;
        return;
    }
    desc = (uintptr_t)mk8_extended_get_handle(p);
    if (!desc) {
        b->no_desc[k]++;
        return;
    }
    bits = u32_at(desc, 0x14);
    b->bits_last[k] = bits;
    b->bits_or[k] |= bits;
    if (bits) {
        b->bits_nz[k]++;
    }
    if (state == 2) {
        if (!(u32_at(mgr, 0xac) & bits)) {
            b->no_input[k]++;
            return;
        }
        cell = (int32_t)row->selected;
    } else if (state == 3 || state == 4) {
        wanted = u32_at(mgr, 0xa8) & bits;
        strategy = ptr_at(mgr, 0x20);
        if (!wanted || !ok((const void *)strategy)) {
            b->no_input[k]++;
            return;
        }
        cell = ((int32_t(*)(uintptr_t, uint32_t, uint32_t))ptr_at(ptr_at(strategy, 0), 0))(
            strategy, row->selected, bits);
    } else {
        return;                        /* states 0 and 1 take no input */
    }
    if (hi_select(b, h, mgr, k, p, cell, bits)) {
        b->sel_true[k]++;
    }
}

/* The tail of the poll wrapper 0x8C0598, after the native p = 3: sidecar polls for p = 4..R-1. */
EXPORT void mk8_c7s1_poll_high(void *manager) {
    mk8_cs1_block *b = block();
    uintptr_t mgr = (uintptr_t)manager;
    uintptr_t scene, registry;
    uint32_t r = owner_r();
    uint32_t p;
    hi_mgr *h;
    b->poll_tail_calls++;
    b->poll_last_mgr = mgr;
    if (r < 5 || r > 8) {
        b->poll_gate_r++;
        return;
    }
    if (!ok(manager) || !u32_at(mgr, 0x10)) {
        return;
    }
    scene = ptr_at(mgr, 8);
    if (!scene_is_m4(scene)) {
        b->poll_gate_scene++;
        return;
    }
    registry = NATIVE(uintptr_t (*)(void), 0x8ce1a0)();
    if (!ok((const void *)registry)) {
        return;
    }
    lazy_cursors(b, r, 0);
    h = hi_get(mgr, scene);
    for (p = 4; p < r; ++p) {
        poll_one(b, h, mgr, scene, registry, p);
        mirror(b, h, p - 4);
    }
}

/* The BL-wrap of the Chara manager reset (0x4B5DE4), after the native reset. */
EXPORT void mk8_c7s1_reset(void *manager) {
    mk8_cs1_block *b = block();
    uint32_t r = owner_r();
    hi_mgr *h;
    b->reset_calls++;
    if (r < 5 || r > 8 || !ok(manager)) {
        b->reset_skip++;
        return;
    }
    h = hi_find((uintptr_t)manager, 1);
    hi_init(h, (uintptr_t)manager);
    b->reset_rows++;
}

/* ---- S1b: sidecar cursors, keyed by the cursor-owner pointer ---------------------------------------- */

static hi_cur *cur_find(uintptr_t owner, int create) {
    uint32_t i;
    for (i = 0; i < HI_CURS; ++i) {
        if (hi_curs[i].owner == owner) {
            return &hi_curs[i];
        }
    }
    if (!create) {
        return 0;
    }
    for (i = 0; i < HI_CURS; ++i) {
        if (!hi_curs[i].owner) {
            return &hi_curs[i];
        }
    }
    return &hi_curs[cur_evict++ & (HI_CURS - 1)];
}

/* The cursor of player 4 + k, or 0 unless it belongs to the builder instance now in the owner. */
static uintptr_t cur_valid(hi_cur *c, uintptr_t owner, uint32_t k) {
    uintptr_t cursor;
    if (!c || c->owner != owner || !c->cur0 || c->cur0 != ptr_at(owner, 0x1d0)) {
        return 0;
    }
    cursor = c->cursor[k];
    return ok((const void *)cursor) ? cursor : 0;
}

/* Bit k (k = 0..3): the native cursor k of the page is a cm_Page_Cursor cursor (a pointer whose [cursor + 0xB4] is k, the
 * slot its constructor 0x442918 stores and nothing else writes); bit 4: the page's vptr is the cm_Page_Cursor vtable
 * ([GOT 0x130A0E8] + 0x10, as its constructor 0x49A758 stores it). Only the low four bits gate the creation. */
static uint32_t owner_shape(uintptr_t owner, uint32_t *good) {
    uint32_t mask = 0, k;
    uintptr_t cursor;
    *good = 0;
    for (k = 0; k < 4; ++k) {
        cursor = ptr_at(owner, 0x1d0 + 8u * k);
        if (ok((const void *)cursor) && u32_at(cursor, 0xb4) == k) {
            mask |= 1u << k;
            ++*good;
        }
    }
    if (ptr_at(owner, 0) == ptr_at(main_base(), CLS_A_VTABLE_GOT) + 0x10) {
        mask |= 0x10;
    }
    return mask;
}

/* The page framework stores the heap passed to its initializer 0x734764 at page+0x98. The outer framework
 * installs it with 0x74A9C8 before construction work; the builder wrapper 0x8CB20C also installs it as sead's current
 * heap through 0x61A634, calls the virtual builder at vtable+0x248, then restores the previous heap. The allocator
 * callbacks dereference vtable slots +0x30/+0x38, so reject anything without that complete shape before changing
 * either context. Function pointers are instruction-aligned, not necessarily eight-byte aligned.
 *
 * CX9: that heap is a FrameHeap the page creator 0x7369BC makes for each page (0x618134 with size 0: all the free room of
 * the heap it is carved from), builds the page in, and then trims with adjust() (vtable +0x28, 0x618444) so that the parent
 * gets the unused tail back. Nothing is left in it: FrameHeap::tryAlloc (0x6185A4) fails for every size when front == back,
 * which is why 0x5A095C(200, 4) returned 0 under it. Its parent ([heap+0x40]) is the heap the page heaps are carved from: it
 * outlives them, and pick_heap only takes one of a known class (the UI root's 80 MiB ExpHeap, made by 0x40266C, is the
 * expected one) with room. The page's element lists (page+0x38) link the sidecar cursors like the native ones; the page
 * destructor 0x7344D0 only calls their vt+0x10 and frees nothing of them, so nothing is freed twice and, as the parent
 * outlives the page, nothing the page still reaches is gone. */
static int allocator_shape(uintptr_t heap) {
    uintptr_t vt, alloc, free_fn;
    if (!ok((const void *)heap)) {
        return 0;
    }
    vt = ptr_at(heap, 0);
    if (!ok((const void *)vt)) {
        return 0;
    }
    alloc = ptr_at(vt, 0x30);
    free_fn = ptr_at(vt, 0x38);
    return alloc && !(alloc & 3) && alloc < (UINT64_C(1) << 40)
        && free_fn && !(free_fn & 3) && free_fn < (UINT64_C(1) << 40);
}

/* The two sead heap classes whose layout is known here: the object's vptr is the vtable symbol the GOT slot holds + 0x10.
 * Both share the base heap fields (start, size, parent, direction: the constructor 0x618FC4). 0 = anything else. */
static uint32_t heap_class(uintptr_t heap) {
    uintptr_t vptr, base;
    if (!ok((const void *)heap)) {
        return 0;
    }
    vptr = ptr_at(heap, 0);
    if (!vptr) {
        return 0;
    }
    base = main_base();
    if (vptr == ptr_at(base, FRAME_HEAP_VT_GOT) + 0x10) {
        return HEAP_CLASS_FRAME;
    }
    if (vptr == ptr_at(base, EXP_HEAP_VT_GOT) + 0x10) {
        return HEAP_CLASS_EXP;
    }
    return 0;
}

/* Free bytes (getFreeSize, vtable +0x78) and largest allocatable block at alignment 8 (getMaxAllocatableSize, +0x80). A
 * forward FrameHeap: the span [front, back) the two slots (0x618970, 0x6189C0) measure; an ExpHeap: its native methods. A
 * result above the block size, or a FrameHeap that does not run forward, reads as 0. */
static uint64_t heap_free(uintptr_t heap, uint32_t cls) {
    uint64_t front, back, bytes = 0;
    if (cls == HEAP_CLASS_FRAME) {
        if (u32_at(heap, HEAP_DIRECTION) != 1) {
            return 0;
        }
        front = ptr_at(heap, FRAME_FRONT);
        back = ptr_at(heap, FRAME_BACK);
        bytes = back >= front ? back - front : 0;
    } else if (cls == HEAP_CLASS_EXP) {
        bytes = NATIVE(uint64_t (*)(uintptr_t), EXP_FREE_FN)(heap);
    }
    return bytes <= ptr_at(heap, HEAP_SIZE) ? bytes : 0;
}

static uint64_t heap_max(uintptr_t heap, uint32_t cls) {
    uint64_t front, back, bytes = 0;
    if (cls == HEAP_CLASS_FRAME) {
        if (u32_at(heap, HEAP_DIRECTION) != 1) {
            return 0;
        }
        front = (ptr_at(heap, FRAME_FRONT) + 7) & ~UINT64_C(7);
        back = ptr_at(heap, FRAME_BACK);
        bytes = back >= front ? back - front : 0;
    } else if (cls == HEAP_CLASS_EXP) {
        bytes = NATIVE(uint64_t (*)(uintptr_t, uint32_t), EXP_MAX_FN)(heap, 8);
    }
    return bytes <= ptr_at(heap, HEAP_SIZE) ? bytes : 0;
}

/* Which heap the sidecar cursors are made in: the first of the page heap ([page+0x98]), its parent and up to two more
 * ancestors that is of a known class, has the allocator shape and a free block of HEAP_NEED bytes. Each step up must land
 * on a heap whose block holds the one below (the page heap object lies inside its parent's [start, start + size)), and a
 * heap of an unknown class ends the walk, so a wrong pointer is never followed. Every ancestor outlives the heap below it,
 * so the cursors never outlive their heap. Returns 0 (the telemetry counts which way it failed) when there is none. */
static uintptr_t pick_heap(mk8_cs1_block *b, uintptr_t owner, uint32_t *choice, uint32_t *klass,
                           uint64_t *free_bytes, uint64_t *max_bytes) {
    uintptr_t page_heap = ptr_at(owner, 0x98), heap, parent, start;
    uint32_t level, cls, seen = 0;
    uint64_t room, best = 0;
    b->page_heap = page_heap;
    b->page_heap_vptr = ok((const void *)page_heap) ? ptr_at(page_heap, 0) : 0;
    b->page_heap_class = heap_class(page_heap);
    b->page_heap_front = 0;
    b->page_heap_back = 0;
    b->page_heap_size = 0;
    b->parent_heap = 0;
    b->parent_heap_vptr = 0;
    b->parent_heap_class = 0;
    if (b->page_heap_class) {
        b->page_heap_size = ptr_at(page_heap, HEAP_SIZE);
        b->parent_heap = ptr_at(page_heap, HEAP_PARENT);
        b->parent_heap_vptr = ok((const void *)b->parent_heap) ? ptr_at(b->parent_heap, 0) : 0;
        b->parent_heap_class = heap_class(b->parent_heap);
        if (b->page_heap_class == HEAP_CLASS_FRAME) {
            b->page_heap_front = ptr_at(page_heap, FRAME_FRONT);
            b->page_heap_back = ptr_at(page_heap, FRAME_BACK);
        }
    }
    heap = page_heap;
    for (level = 0; level < HEAP_CHAIN_MAX; ++level) {
        cls = heap_class(heap);
        if (!cls) {
            break;
        }
        if (allocator_shape(heap)) {
            seen = 1;
            room = heap_max(heap, cls);
            if (room > best) {
                best = room;
            }
            if (room >= HEAP_NEED) {
                *choice = level + 1;
                *klass = cls;
                *free_bytes = heap_free(heap, cls);
                *max_bytes = room;
                return heap;
            }
        }
        parent = ptr_at(heap, HEAP_PARENT);
        if (heap_class(parent) == 0) {
            break;
        }
        start = ptr_at(parent, HEAP_START);
        if (heap < start || heap - start >= ptr_at(parent, HEAP_SIZE)) {
            break;
        }
        heap = parent;
    }
    *max_bytes = best;                         /* the most room any candidate had: why it failed */
    if (seen) {
        b->heap_skip_no_room++;
    } else {
        b->heap_skip_no_heap++;
    }
    return 0;
}

/* Creates the sidecar cursors of the players 5..R for the character-select cursor page `owner`: the object 0x8CF73C
 * returns, the one the native update reads [owner + 0x1D0 + 8 * p] from (0x8C07D8). It is the create branch of the
 * builder 0x49A790 for the slots 4..R-1 (which that builder hides): FindPane of the page's own pane cm_L_BtnCursor_0N,
 * bit 0 of pane+0x58 set, then the cursor class of the native slots (0x5A095C(200, 4), 0x442918(cursor, slot), 0x8CC418,
 * 0x442B34(cursor, MK8_CS2_CURSOR_FRAME(slot)): frame slot + 3, P5..P8 7..10 as on Switch 2), left visible by 0x8BE5AC(cursor + 0x30, 1) (the kind-13 builder never hides the cursors it makes; the hide, flag 0, came
 * from the kart-parts builder and hid the sidecar cursor. The call keeps its place and size: deleting it would move every later stub). The instance (owner and [owner + 0x1D0]) is done for R once
 * every slot 4..R-1 has its cursor; a pass that found no pane or failed an allocation is not done, and is repeated after
 * MAKE_RETRY_GAP evaluations, at most MAKE_RETRY_MAX times. Returns 0 when the instance is already done for R, 1 when
 * this pass completed it, 2 when it did not (or was skipped: shape check, gap, bound); the block counts every case.
 *
 * CX9: the whole sequence runs with one heap (pick_heap) installed as both the ui2d allocator context (0x74A9C8: the
 * 200-byte cursor, and the 0x68-byte animation objects 0x742430 makes) and sead's current heap (0x61A634: the animation
 * arrays and groups 0x8BECC8, 0x8BED9C and 0x74A3C0 allocate with 0x60AFEC/0x60B3FC). That is every allocation inside
 * 0x442918, 0x8CC418 (through the attach virtual 0x442B58) and 0x442B34: 16 blocks, about 1.6 KiB per cursor. Without a
 * heap with room nothing is asked of FindPane or the allocator, the pass counts as incomplete (the gap and bound apply),
 * and both contexts stay as they were. */
static int make_cursors(mk8_cs1_block *b, uintptr_t owner, uint32_t r) {
    uintptr_t base, cur0, pane, cursor, vt, heap;
    uintptr_t heap_mgr_slot, heap_mgr, alloc_slot, free_slot, ctx_slot;
    uintptr_t previous_alloc, previous_free, previous_ctx, previous_heap;
    uint32_t slot, k, i, shape, good, incomplete = 0, choice = 0, heap_cls = 0;
    uint64_t free_before = 0, max_before = 0;
    hi_cur *c;
    char name[24];
    struct {
        uintptr_t vt;
        const char *name;
    } key;
    int32_t mode;
    base = main_base();
    shape = owner_shape(owner, &good);
    b->owner_shape_ok = shape;
    if (good != 4) {
        b->make_shape_fail++;
        return 2;
    }
    cur0 = ptr_at(owner, 0x1d0);
    c = cur_find(owner, 1);
    if (c->owner != owner || c->cur0 != cur0) {    /* a new page instance: nothing of the old one is used */
        c->owner = owner;
        c->cur0 = cur0;
        c->r_done = 0;
        c->fails = 0;
        c->gap = 0;
        for (k = 0; k < 4; ++k) {
            c->cursor[k] = 0;
            b->cursor_ptr[k] = 0;
        }
        b->find_ok_mask = 0;
        b->created_mask = 0;
        b->make_done_r = 0;
    }
    if (c->r_done >= r) {
        return 0;
    }
    if (c->gap || c->fails >= MAKE_RETRY_MAX) {
        if (c->gap) {
            c->gap--;
        }
        b->make_retry_skips++;
        return 2;
    }
    b->heap_used = 0;
    b->heap_previous = 0;
    b->heap_found = 0;
    b->heap_choice = 0;
    b->heap_class = 0;
    b->heap_free_before = 0;
    b->heap_free_after = 0;
    b->heap_max_before = 0;
    b->alloc_result = 0;
    heap = pick_heap(b, owner, &choice, &heap_cls, &free_before, &max_before);
    b->heap_max_before = max_before;           /* the chosen heap's largest block; with none, the best any candidate had */
    heap_mgr_slot = ptr_at(base, HEAP_MGR_SLOT_GOT);
    alloc_slot = ptr_at(base, ALLOC_FN_SLOT_GOT);
    free_slot = ptr_at(base, FREE_FN_SLOT_GOT);
    ctx_slot = ptr_at(base, ALLOC_CTX_SLOT_GOT);
    heap_mgr = ok((const void *)heap_mgr_slot) ? ptr_at(heap_mgr_slot, 0) : 0;
    if (!heap || !ok((const void *)heap_mgr) || !ok((const void *)alloc_slot)
        || !ok((const void *)free_slot) || !ok((const void *)ctx_slot)) {
        if (heap) {                            /* a heap was chosen but the native contexts cannot be reached */
            b->heap_skip_no_heap++;
        }
        c->fails++;                            /* fail closed before FindPane or any allocation; retried after the gap */
        c->gap = MAKE_RETRY_GAP;
        return 2;
    }
    previous_alloc = ptr_at(alloc_slot, 0);
    previous_free = ptr_at(free_slot, 0);
    previous_ctx = ptr_at(ctx_slot, 0);
    b->heap_used = heap;
    b->heap_found = 1;
    b->heap_choice = choice;
    b->heap_class = heap_cls;
    b->heap_free_before = free_before;
    b->make_attempts++;
    b->alloc_fail_mask = 0;
    vt = ptr_at(base, 0x12fae28) + 0x10;
    NATIVE(void (*)(uintptr_t), 0x74a9c8)(heap);
    previous_heap = NATIVE(uintptr_t (*)(uintptr_t, uintptr_t), 0x61a634)(heap_mgr, heap);
    b->heap_previous = previous_heap;
    for (slot = 4; slot < r; ++slot) {
        k = slot - 4;
        if (c->cursor[k]) {
            continue;                          /* made by an earlier pass */
        }
        for (i = 0; i < BTN_NAME_SIZE; ++i) {  /* "cm_L_BtnCursor_0N", NUL included, from the builder's own string */
            name[i] = (char)u8_at(base, BTN_NAME_OFFSET + i);
        }
        name[BTN_NAME_DIGIT] = (char)('0' + slot);
        b->find_owner = owner;
        pane = NATIVE(uintptr_t (*)(uintptr_t, const char *), 0x73615c)(owner, name);
        if (!ok((const void *)pane)) {
            incomplete = 1;
            continue;
        }
        b->find_ok_mask |= 1u << k;
        *(volatile uint8_t *)(pane + 0x58) = (uint8_t)(u8_at(pane, 0x58) | 1);
        cursor = NATIVE(uintptr_t (*)(uint64_t, uint32_t), 0x5a095c)(200, 4);
        b->alloc_result = cursor;
        if (!cursor) {
            b->alloc_fail_mask |= 1u << k;
            incomplete = 1;
            continue;
        }
        NATIVE(void (*)(uintptr_t, uint32_t), 0x442918)(cursor, slot);
        key.vt = vt;
        key.name = name;
        mode = 0;
        NATIVE(void (*)(uintptr_t, uintptr_t, void *, int32_t *), 0x8cc418)(owner, cursor + 0x30, &key,
                                                                             &mode);
        /* The colour frame of BtnCursor slot: P1..P4 1..4, P5..P8 7..10 as the Switch 2 build's 0x53EF80 (cs2_layout.h). */
        NATIVE(void (*)(uintptr_t, uint32_t), 0x442b34)(cursor, MK8_CS2_CURSOR_FRAME(slot));
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8be5ac)(cursor + 0x30, 1);   /* S2: flag 1 (visible), was the stray hide 0 */
        c->cursor[k] = cursor;
        b->cursor_ptr[k] = cursor;
        b->created_mask |= 1u << k;
    }
    if (previous_heap != 1) { /* the native wrappers treat 1 as "no restoration required" */
        NATIVE(uintptr_t (*)(uintptr_t, uintptr_t), 0x61a634)(heap_mgr, previous_heap);
    }
    NATIVE(void (*)(uintptr_t, uintptr_t, uintptr_t), 0x5a0934)(previous_alloc, previous_free, previous_ctx);
    b->heap_free_after = heap_free(heap, heap_cls);
    if (incomplete) {
        c->fails++;
        c->gap = MAKE_RETRY_GAP;
        return 2;
    }
    c->r_done = r;
    c->fails = 0;
    b->make_done_r = r;
    return 1;
}

/* The tail of the cursor builder 0x49AB70. That builder belongs to the kart-parts page (registry kind 14, getter
 * 0x8CF7DC, panes cm_L_KPSlotCursor_0N), a different object from the one the character-select cursor update reads
 * (cm_Page_Cursor, kind 13, 0x8CF73C, builder 0x49A790): measured, the object 0x8CF73C returns is not this builder's
 * `this`, and FindPane of cm_L_KPSlotCursor_04 on it fails. So it only records itself; the character-select sidecar
 * cursors are made by lazy_cursors. */
EXPORT void mk8_c7s1_build(void *cursor_owner) {
    mk8_cs1_block *b = block();
    uint32_t r = owner_r();
    b->build_calls++;
    b->build_owner = (uintptr_t)cursor_owner;
    b->build_last_r = r;
    if (r < 5 || r > 8 || !ok(cursor_owner)) {
        b->build_skip_r++;
    }
}

/* Lazy creation (C9, C11). The first poll or tick that sees 5 <= R <= 8 on the live grid (the M4 scene class, a
 * nonempty cell list; both are gated by the callers) makes the sidecar cursors on the cursor page 0x8CF73C returns,
 * with make_cursors, and again for a newer page instance or a larger R. The tick and the redirects look the cursors up
 * by that same object. The native cursors must exist and have the cm_Page_Cursor shape ([owner + 0x1D0] nonzero, then
 * owner_shape): a scene whose own cursors are not built yet is not live. Once the instance is done for R this returns
 * before counting anything. */
static void lazy_cursors(mk8_cs1_block *b, uint32_t r, int from_tick) {
    uintptr_t owner;
    hi_cur *c;
    int made;
    if (mk8_c7s1_lazy_off) {
        return;
    }
    owner = NATIVE(uintptr_t (*)(void), 0x8cf73c)();
    b->native_owner = owner;
    c = ok((const void *)owner) ? cur_find(owner, 0) : 0;
    if (c && c->cur0 && c->cur0 == ptr_at(owner, 0x1d0) && c->r_done >= r) {
        return;                        /* this page instance has its cursors for R */
    }
    b->lazy_calls++;
    b->lazy_last_r = r;
    b->lazy_owner = owner;
    if (!ok((const void *)owner)) {
        b->lazy_skip_owner++;
        return;
    }
    if (owner != b->build_owner) {
        b->lazy_owner_diff++;
    }
    if (!ptr_at(owner, 0x1d0)) {
        b->lazy_skip_cursor0++;
        return;
    }
    made = make_cursors(b, owner, r);
    if (!made) {
        b->lazy_skip_dup++;
        return;
    }
    if (made != 1) {
        return;                        /* not complete: counted by make_cursors, retried later */
    }
    b->lazy_builds++;
    if (from_tick) {
        b->lazy_from_tick++;
    } else {
        b->lazy_from_poll++;
    }
}

/* ---- S1c: tick and the three redirects of 0x8C074C -------------------------------------------------- */

EXPORT void mk8_c7s1_tick(void *manager) {
    mk8_cs1_block *b = block();
    uintptr_t mgr = (uintptr_t)manager;
    uintptr_t scene, registry, owner, cursor, pane, child, vector;
    uint32_t r = owner_r();
    uint32_t p, k, count, visible;
    hi_mgr *h;
    hi_cur *c;
    if (r < 5 || r > 8 || !ok(manager)) {
        return;
    }
    count = u32_at(mgr, 0x10);
    scene = ptr_at(mgr, 8);
    if (!count || !scene_is_m4(scene)) {
        return;
    }
    h = hi_find(mgr, 0);
    if (!h) {
        return;
    }
    registry = NATIVE(uintptr_t (*)(void), 0x8ce1a0)();
    owner = NATIVE(uintptr_t (*)(void), 0x8cf73c)();
    if (!ok((const void *)registry)) {
        return;
    }
    lazy_cursors(b, r, 1);
    c = ok((const void *)owner) ? cur_find(owner, 0) : 0;
    for (p = 4; p < r; ++p) {
        k = p - 4;
        b->tick_calls[k]++;
        focus_update(b, k, registry, scene);
        if (hi_focus[k] != scene) {
            b->tick_skip_focus[k]++;
            continue;
        }
        if (h->row[k].state == 0) {
            b->tick_skip_idle[k]++;
            continue;
        }
        cursor = cur_valid(c, owner, k);
        if (!cursor) {
            b->tick_skip_cursor[k]++;
            continue;
        }
        if (h->vis_pending & (1u << k)) {
            put_u32(mgr, 0xb0, u32_at(mgr, 0xb0) | (1u << p));
            h->vis_pending &= ~(1u << k);
            h->snap_age[k] = 0;
            b->snaps[k]++;
        }
        b->tick_native[k]++;
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8c074c)(mgr, p);
        visible = NATIVE(uint32_t (*)(uintptr_t), 0x8be498)(cursor + 0x30) & 1;
        if (visible) {
            b->cur_vis_mask |= 1u << k;
            h->snap_age[k] = 0;
            if (u8_at(cursor, 0xc0)) {     /* idle loop running; 0 after a pick, when a sync would wipe the "chosen" look (0x49A8B0) */
                mk8_c7s1_phase_sync((void *)owner, (void *)cursor);
            }
        } else {
            b->cur_vis_mask &= ~(1u << k);
            if (++h->snap_age[k] >= SNAP_RETRY) {
                h->snap_age[k] = 0;
                h->vis_pending |= 1u << k;
            }
        }
        vector = ptr_at(mgr, 0x18);
        pane = h->row[k].selected < count ? ptr_at(vector, 8u * h->row[k].selected) : 0;
        child = ok((const void *)pane) ? ptr_at(pane, 0x70) : 0;
        if (ok((const void *)child)) {
            b->target_xy[k][0] = u32_at(child, 0x7c);
            b->target_xy[k][1] = u32_at(child, 0x8c);
            b->target_valid_mask |= 1u << k;
        } else {
            b->target_valid_mask &= ~(1u << k);
        }
        mirror(b, h, k);
    }
}

/* 0x8C0798: the focus owner of player p. Any index outside 4..7 returns the native value. */
EXPORT uintptr_t mk8_c7s1_focus(void *manager, uint32_t p, uintptr_t native) {
    (void)manager;
    if (p < 4 || p > 7) {
        return native;
    }
    block()->hk_focus[p - 4]++;
    return hi_focus[p - 4];
}

/* 0x8C07E4: the cursor of player p in the cursor owner; a player without a valid sidecar cursor gets
 * none (the native code then skips the cursor), never player 1's. */
EXPORT uintptr_t mk8_c7s1_cursor(void *cursor_owner, void *manager, uint32_t p, uintptr_t native) {
    (void)manager;
    if (p < 4 || p > 7) {
        return native;
    }
    block()->hk_cursor[p - 4]++;
    return cur_valid(cur_find((uintptr_t)cursor_owner, 0), (uintptr_t)cursor_owner, p - 4);
}

/* 0x8C0800: the row base of player p, so that base + 0x28 is the row's state word. A manager without a
 * sidecar gets the idle null row, never row 0. */
EXPORT uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) {
    hi_mgr *h;
    if (p < 4 || p > 7) {
        return native;
    }
    block()->hk_row[p - 4]++;
    h = hi_find((uintptr_t)manager, 0);
    return (uintptr_t)(h ? &h->row[p - 4] : &null_row) - 0x28;
}

/* S2-D: the decide lock of Cell::Decide (0x435A84, `0x8C04B8(mgr, p)`) for a sidecar row. The native clamps p >= 4 to row 0, so
 * player 5's A would lock player 1's row; for p = 4..7 the row of this manager (mk8_s2d_lock in s2_pick.c calls this instead of the
 * native) is locked the way the native locks row p of players 1..4: with the row at state 4 or 5 and a valid sidecar cursor, the
 * cursor plays its decide animation (0x442DF0(cursor, 1), 0x4431B4(cursor)); then the state becomes 6 when it was 5 and 7 otherwise.
 * Nothing is changed for a manager without sidecar rows, without cells (the native does nothing then either) or for an idle row (no
 * player has joined it: nothing to lock); the native rows, and so player 1's, are never touched. Returns 1 when a row was locked. */
EXPORT uint32_t mk8_c7s1_lock(void *manager, uint32_t p) {
    mk8_cs1_block *b;
    uintptr_t mgr = (uintptr_t)manager, owner, cursor = 0;
    uint32_t k = p - 4;
    hi_mgr *h;
    hi_row *row;
    if (p < 4 || p > 7 || !ok(manager) || !u32_at(mgr, 0x10)) {
        return 0;
    }
    h = hi_find(mgr, 0);
    if (!h || !h->row[k].state) {
        return 0;
    }
    row = &h->row[k];
    owner = NATIVE(uintptr_t (*)(void), 0x8cf73c)();
    if (ok((const void *)owner)) {
        cursor = cur_valid(cur_find(owner, 0), owner, k);
    }
    if (cursor && (row->state & ~1u) == 4) {
        NATIVE(void (*)(uintptr_t, uint32_t), 0x442df0)(cursor, 1);
        NATIVE(void (*)(uintptr_t), 0x4431b4)(cursor);
    }
    row->state = row->state == 5 ? 6 : 7;
    b = block();
    mirror(b, h, k);
    return 1;
}
