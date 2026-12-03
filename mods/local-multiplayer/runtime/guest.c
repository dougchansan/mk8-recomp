/* SPDX-License-Identifier: MIT */
#include <stddef.h>
#include <stdint.h>
#include "m5a_layout.h"
#include "m5b_layout.h"
#include "vld_layout.h"
#include "c7_layout.h"

#define EXPORT __attribute__((visibility("default"), used))

/* R1c dedicated row-hook telemetry. This is a versioned, module-owned block
 * that the host reads directly at a stop. It never reuses module_state[16..20]
 * or the character-registration diagnostics, so a helper write and its hook
 * invocation stay structurally correlated instead of mixing last-seen globals.
 *
 * R1c separates the incoming index into three categories so a snapshot with no
 * 4..7 record can no longer be mistaken for "only ordinary indices": ordinary
 * 0..3 (positive control), high 4..7 (helper path), and invalid/other including
 * 0xFFFFFFFF. An invalid invocation is recorded with HELPER_NOT_CALLED and no
 * valid raw-helper-return value; it is never converted into a valid player.
 *
 * A record is only trustworthy once phase == COMPLETE. Zero-initialized storage
 * (phase EMPTY, outcome NONE) is never a success. A record left at OPEN or
 * HELPER_RETURNED means execution stopped before the hook finished. */
#define MK8_ROW_TRACE_MAGIC UINT64_C(0x4d4b38524f575432) /* "MK8ROWT2" */
#define MK8_ROW_TRACE_VERSION 2u
#define MK8_ROW_TRACE_CAPACITY 16u
/* Sentinel for raw_return on an invalid fall-through, where no helper was
 * called. It is not a pointer and not a real return value. */
#define MK8_ROW_RETURN_NOT_CALLED UINT64_MAX

enum {
    MK8_ROW_PHASE_EMPTY = 0,
    MK8_ROW_PHASE_OPEN = 0x52000001,
    MK8_ROW_PHASE_HELPER_RETURNED = 0x52000002,
    MK8_ROW_PHASE_COMPLETE = 0x52000003,
};

enum {
    MK8_ROW_OUTCOME_NONE = 0,
    MK8_ROW_OUTCOME_REJECTED_ARGUMENTS = 1,
    MK8_ROW_OUTCOME_ALLOCATOR_MISSING = 2,
    MK8_ROW_OUTCOME_ALLOCATION_FAILED = 3,
    MK8_ROW_OUTCOME_NEW_BACKING = 4,
    MK8_ROW_OUTCOME_CACHED = 5,
};

enum {
    MK8_ROW_HELPER_NOT_ENTERED = 0,
    MK8_ROW_HELPER_ENTERED = 1,
    MK8_ROW_HELPER_RETURNED = 2,
};

enum {
    MK8_ROW_CATEGORY_ORDINARY = 0, /* 0..3 */
    MK8_ROW_CATEGORY_HIGH = 1,     /* 4..7 */
    MK8_ROW_CATEGORY_INVALID = 2,  /* signed negative or 8+ including 0xffffffff */
};

typedef struct {
    uint64_t seq;
    uint64_t entry_sp;
    uint64_t entry_lr;
    uint64_t original;      /* entry x0 */
    uint64_t allocator;
    uint64_t allocated;
    uint64_t raw_return;
    uint64_t post_x0;
    uint64_t entry_x19;     /* caller context for the signed-index equation */
    uint32_t index;         /* entry w1, unsigned */
    uint32_t category;
    uint32_t phase;
    uint32_t helper_phase;
    uint32_t outcome;
    uint32_t post_w1;
    int32_t signed_index;   /* entry w1, signed */
    uint32_t invalid_fallthrough;
    uint32_t reserved[2];
} mk8_row_trace_record;

typedef struct {
    uint64_t magic;
    uint64_t hook_calls;
    uint64_t ordinary_index_calls;
    uint64_t high_index_calls;
    uint64_t invalid_index_calls;
    uint64_t records_used;
    uint64_t records_dropped;
    uint64_t helper_entered;
    uint64_t helper_returned;
    uint64_t sequence;
    uint64_t invalid_falls;
    uint32_t version;
    uint32_t capacity;
    uint32_t last_ordinary_index;
    uint32_t overlap_inconclusive;
    uint32_t invalid_records;
    uint32_t reserved0;
    mk8_row_trace_record records[MK8_ROW_TRACE_CAPACITY];
} mk8_row_trace_block;

_Static_assert(sizeof(mk8_row_trace_record) == 112, "row trace record layout");
_Static_assert(offsetof(mk8_row_trace_block, records) == 112,
               "row trace header layout");
_Static_assert(offsetof(mk8_row_trace_record, entry_x19) == 64,
               "record entry_x19 offset");
_Static_assert(offsetof(mk8_row_trace_record, phase) == 80, "record phase offset");
_Static_assert(offsetof(mk8_row_trace_record, post_w1) == 92, "record post_w1 offset");
_Static_assert(offsetof(mk8_row_trace_record, category) == 76,
               "record category offset");
_Static_assert(offsetof(mk8_row_trace_block, invalid_index_calls) == 32,
               "invalid_index_calls offset");
_Static_assert(offsetof(mk8_row_trace_block, invalid_falls) == 80,
               "invalid_falls offset");

EXPORT mk8_row_trace_block mk8_row_trace;
static mk8_row_trace_record *g_open_record;

/* Layout words are placed in read-only data so the build can copy the real
 * struct offsets into the manifest instead of trusting a hand-written copy. */
#define MK8_LAYOUT_HEAD(field) (uint32_t)offsetof(mk8_row_trace_block, field)
#define MK8_LAYOUT_REC(field) (uint32_t)offsetof(mk8_row_trace_record, field)
EXPORT const uint32_t mk8_row_trace_layout[42] = {
    MK8_ROW_TRACE_VERSION, MK8_ROW_TRACE_CAPACITY,
    (uint32_t)sizeof(mk8_row_trace_record),
    MK8_LAYOUT_HEAD(records),
    MK8_LAYOUT_HEAD(magic),
    MK8_LAYOUT_HEAD(hook_calls),
    MK8_LAYOUT_HEAD(ordinary_index_calls),
    MK8_LAYOUT_HEAD(high_index_calls),
    MK8_LAYOUT_HEAD(invalid_index_calls),
    MK8_LAYOUT_HEAD(records_used),
    MK8_LAYOUT_HEAD(records_dropped),
    MK8_LAYOUT_HEAD(helper_entered),
    MK8_LAYOUT_HEAD(helper_returned),
    MK8_LAYOUT_HEAD(sequence),
    MK8_LAYOUT_HEAD(invalid_falls),
    MK8_LAYOUT_HEAD(version),
    MK8_LAYOUT_HEAD(capacity),
    MK8_LAYOUT_HEAD(last_ordinary_index),
    MK8_LAYOUT_HEAD(overlap_inconclusive),
    MK8_LAYOUT_HEAD(invalid_records),
    MK8_LAYOUT_HEAD(reserved0),
    MK8_LAYOUT_REC(seq),
    MK8_LAYOUT_REC(entry_sp),
    MK8_LAYOUT_REC(entry_lr),
    MK8_LAYOUT_REC(original),
    MK8_LAYOUT_REC(allocator),
    MK8_LAYOUT_REC(allocated),
    MK8_LAYOUT_REC(raw_return),
    MK8_LAYOUT_REC(post_x0),
    MK8_LAYOUT_REC(entry_x19),
    MK8_LAYOUT_REC(index),
    MK8_LAYOUT_REC(category),
    MK8_LAYOUT_REC(phase),
    MK8_LAYOUT_REC(helper_phase),
    MK8_LAYOUT_REC(outcome),
    MK8_LAYOUT_REC(post_w1),
    MK8_LAYOUT_REC(signed_index),
    MK8_LAYOUT_REC(invalid_fallthrough),
    MK8_LAYOUT_REC(reserved),
    (uint32_t)(MK8_ROW_TRACE_MAGIC & 0xffffffff),
    (uint32_t)(MK8_ROW_TRACE_MAGIC >> 32),
    (uint32_t)sizeof(mk8_row_trace_block),
};

/* Reserved for later hooks; no startup writes or game dependencies. */
static volatile uint64_t module_state[33];
static void *sidecar_descriptors[4];
static uint8_t sidecar_storage[4][0x2d0] __attribute__((aligned(16)));
/* Assembly hooks share these zero-initialized, module-owned session fields. */
volatile uintptr_t mk8_global_owner;
volatile uint32_t mk8_extra_prefs[3][4];
volatile uint32_t mk8_extra_selection[5][4];
uint8_t mk8_fake_ui_table[0x4a8] __attribute__((aligned(16)));
volatile uint64_t mk8_ui_state[8];
EXPORT void *extra_race_backing;
EXPORT void *extra_race_parent;
static void *extra_table_entries[8];
static uint8_t extra_table_entry[0x370] __attribute__((aligned(16)));
volatile uintptr_t mk8_player_allocator;

/* M5a guest package v1 telemetry. The counters are module-owned BSS that the
 * assembly hooks update through the fixed offsets in m5a_layout.h; the C side
 * records the player-table allocator resolution. The block has no live header
 * because the module has no startup writes: its version and field offsets are
 * compiled into read-only data (mk8_m5a_layout) and copied into the manifest
 * under "m5a", which is bound to the module hash. All zero means no M5a path
 * has run. */
typedef struct {
    uint64_t p1_calls;         /* scene-count hook entries */
    uint32_t p1_last_r;        /* R read from the owner, or 0xFFFFFFFF if none */
    uint32_t p1_last_n;        /* N returned in w8 */
    uint64_t p1_widened;       /* calls that returned N in 5..8 */
    uint64_t p3_null_hits;     /* seat-join stores skipped for a NULL local */
    uint64_t d1_skips[6];      /* rows outside 0..3 stopped at each owner thunk */
    uint32_t d1_last_index;    /* row index of the latest skip */
    uint32_t reserved0;
    uint64_t layout_hits;      /* layout-kind lookups clamped to index 3 */
    uint32_t layout_last_n;    /* layout count of the latest clamp */
    uint32_t alloc_source;     /* 0 none, 1 table+0xD0, 2 injected */
    uint32_t alloc_table_e9;   /* table+0xE9 at the latest resolution */
    uint32_t reserved1;
    uint64_t alloc_heap;       /* allocator passed to the swap */
    uint64_t alloc_span;       /* table+0xD0 heap +0x38, when it was read */
    uint32_t ext_stage;        /* last completed step of mk8_extend_player_table */
    uint32_t ext_row;          /* row stored at view+0xC0, 0xFFFFFFFF if none */
    uint64_t ext_entry;        /* the constructed fifth entry */
    uint64_t ext_view;         /* [entry+0x30], the view slot descriptor */
    uint64_t ext_view_object;  /* the 0x60-byte object stored at table+0x50+8*index */
    uint64_t ext_entry_heap;   /* [entry+0x340], the entry's own heap */
} mk8_m5a_block;

_Static_assert(sizeof(mk8_m5a_block) == MK8_M5A_BLOCK_SIZE, "m5a block size");
_Static_assert(offsetof(mk8_m5a_block, p1_calls) == MK8_M5A_P1_CALLS, "m5a p1_calls");
_Static_assert(offsetof(mk8_m5a_block, p1_last_r) == MK8_M5A_P1_LAST_R, "m5a p1_last_r");
_Static_assert(offsetof(mk8_m5a_block, p1_last_n) == MK8_M5A_P1_LAST_N, "m5a p1_last_n");
_Static_assert(offsetof(mk8_m5a_block, p1_widened) == MK8_M5A_P1_WIDENED, "m5a p1_widened");
_Static_assert(offsetof(mk8_m5a_block, p3_null_hits) == MK8_M5A_P3_NULL_HITS,
               "m5a p3_null_hits");
_Static_assert(offsetof(mk8_m5a_block, d1_skips) == MK8_M5A_D1_SKIPS, "m5a d1_skips");
_Static_assert(offsetof(mk8_m5a_block, d1_last_index) == MK8_M5A_D1_LAST_INDEX,
               "m5a d1_last_index");
_Static_assert(offsetof(mk8_m5a_block, layout_hits) == MK8_M5A_LAYOUT_HITS, "m5a layout_hits");
_Static_assert(offsetof(mk8_m5a_block, layout_last_n) == MK8_M5A_LAYOUT_LAST_N,
               "m5a layout_last_n");
_Static_assert(offsetof(mk8_m5a_block, alloc_source) == MK8_M5A_ALLOC_SOURCE,
               "m5a alloc_source");
_Static_assert(offsetof(mk8_m5a_block, alloc_table_e9) == MK8_M5A_ALLOC_TABLE_E9,
               "m5a alloc_table_e9");
_Static_assert(offsetof(mk8_m5a_block, alloc_heap) == MK8_M5A_ALLOC_HEAP, "m5a alloc_heap");
_Static_assert(offsetof(mk8_m5a_block, alloc_span) == MK8_M5A_ALLOC_SPAN, "m5a alloc_span");
_Static_assert(offsetof(mk8_m5a_block, ext_stage) == MK8_M5A_EXT_STAGE, "m5a ext_stage");
_Static_assert(offsetof(mk8_m5a_block, ext_row) == MK8_M5A_EXT_ROW, "m5a ext_row");
_Static_assert(offsetof(mk8_m5a_block, ext_entry) == MK8_M5A_EXT_ENTRY, "m5a ext_entry");
_Static_assert(offsetof(mk8_m5a_block, ext_view) == MK8_M5A_EXT_VIEW, "m5a ext_view");
_Static_assert(offsetof(mk8_m5a_block, ext_view_object) == MK8_M5A_EXT_VIEW_OBJECT,
               "m5a ext_view_object");
_Static_assert(offsetof(mk8_m5a_block, ext_entry_heap) == MK8_M5A_EXT_ENTRY_HEAP,
               "m5a ext_entry_heap");

EXPORT mk8_m5a_block mk8_m5a;

/* The compiled schema: version, block size and field offsets, in this order. */
EXPORT const uint32_t mk8_m5a_layout[23] = {
    MK8_M5A_VERSION, (uint32_t)sizeof(mk8_m5a_block),
    (uint32_t)offsetof(mk8_m5a_block, p1_calls),
    (uint32_t)offsetof(mk8_m5a_block, p1_last_r),
    (uint32_t)offsetof(mk8_m5a_block, p1_last_n),
    (uint32_t)offsetof(mk8_m5a_block, p1_widened),
    (uint32_t)offsetof(mk8_m5a_block, p3_null_hits),
    (uint32_t)offsetof(mk8_m5a_block, d1_skips),
    (uint32_t)sizeof(mk8_m5a.d1_skips[0]),
    (uint32_t)(sizeof(mk8_m5a.d1_skips) / sizeof(mk8_m5a.d1_skips[0])),
    (uint32_t)offsetof(mk8_m5a_block, d1_last_index),
    (uint32_t)offsetof(mk8_m5a_block, layout_hits),
    (uint32_t)offsetof(mk8_m5a_block, layout_last_n),
    (uint32_t)offsetof(mk8_m5a_block, alloc_source),
    (uint32_t)offsetof(mk8_m5a_block, alloc_table_e9),
    (uint32_t)offsetof(mk8_m5a_block, alloc_heap),
    (uint32_t)offsetof(mk8_m5a_block, alloc_span),
    (uint32_t)offsetof(mk8_m5a_block, ext_stage),
    (uint32_t)offsetof(mk8_m5a_block, ext_row),
    (uint32_t)offsetof(mk8_m5a_block, ext_entry),
    (uint32_t)offsetof(mk8_m5a_block, ext_view),
    (uint32_t)offsetof(mk8_m5a_block, ext_view_object),
    (uint32_t)offsetof(mk8_m5a_block, ext_entry_heap),
};

/* M5b race package telemetry (offsets in m5b_layout.h). The context-record
 * counters are updated by the assembly stub mk8_hook_ctx_record; the getter
 * counters by mk8_extended_get_handle. The schema is compiled into read-only
 * data (mk8_m5b_layout) and copied into the manifest under "m5b". All zero means
 * no M5b path has run. The last getter index and descriptor are module_state[7]
 * and [8]. */
typedef struct {
    uint64_t ctx_kept;         /* records 0..3 the loop wrote (positive control) */
    uint64_t viewless_marked;  /* record 4 skipped: the fifth human has no view */
    uint64_t d5_clamps;        /* records 5.. skipped instead of wrapping onto record 0 */
    uint32_t getter_calls[4];  /* mk8_extended_get_handle calls for player index 4..7 */
} mk8_m5b_block;

_Static_assert(sizeof(mk8_m5b_block) == MK8_M5B_BLOCK_SIZE, "m5b block size");
_Static_assert(offsetof(mk8_m5b_block, ctx_kept) == MK8_M5B_CTX_KEPT, "m5b ctx_kept");
_Static_assert(offsetof(mk8_m5b_block, viewless_marked) == MK8_M5B_VIEWLESS, "m5b viewless");
_Static_assert(offsetof(mk8_m5b_block, d5_clamps) == MK8_M5B_D5_CLAMPS, "m5b d5_clamps");
_Static_assert(offsetof(mk8_m5b_block, getter_calls) == MK8_M5B_GETTER_CALLS,
               "m5b getter_calls");

EXPORT mk8_m5b_block mk8_m5b;

/* The compiled schema: version, block size and field offsets, in this order. */
EXPORT const uint32_t mk8_m5b_layout[8] = {
    MK8_M5B_VERSION, (uint32_t)sizeof(mk8_m5b_block),
    (uint32_t)offsetof(mk8_m5b_block, ctx_kept),
    (uint32_t)offsetof(mk8_m5b_block, viewless_marked),
    (uint32_t)offsetof(mk8_m5b_block, d5_clamps),
    (uint32_t)offsetof(mk8_m5b_block, getter_calls),
    (uint32_t)sizeof(mk8_m5b.getter_calls[0]),
    (uint32_t)(sizeof(mk8_m5b.getter_calls) / sizeof(mk8_m5b.getter_calls[0])),
};

/* C7-S0 cursor telemetry (offsets in c7_layout.h). The entry guards and the getter census in
 * c7_hooks.S count into this block; no C code writes it. The magic and version are written by the
 * first counted call (the module has no startup writes), so all zero means nothing has been
 * counted. The schema is compiled into read-only data (mk8_cur_layout) and copied into the
 * manifest under "cur", which is bound to the module hash. */
typedef struct {
    uint64_t lr;     /* the native caller's return address (x30 at the guard entry) */
    uint32_t guard;  /* guard slot 0..6 */
    uint32_t p;      /* player index 4..7 */
} mk8_cur_ring_entry;

typedef struct {
    uint64_t lr;     /* caller LR of a 0x8CF66C call with index >= 4 */
    uint64_t count;
} mk8_cur_hist_entry;

typedef struct {
    uint64_t magic;                                   /* 0x000 "MK8CUR01" */
    uint32_t version;                                 /* 0x008 */
    uint32_t reserved0;
    uint64_t g_calls[MK8_CUR_GUARDS][4];              /* 0x010 per guard, per index 4..7 */
    uint64_t g_last_lr[MK8_CUR_GUARDS];               /* 0x0F0 */
    uint32_t g_last_p[MK8_CUR_GUARDS];                /* 0x128 */
    uint32_t reserved1;
    uint64_t ring_total;                              /* 0x148 */
    uint32_t ring_pos;                                /* 0x150 */
    uint32_t reserved2;
    mk8_cur_ring_entry ring[MK8_CUR_RING_CAP];        /* 0x158 */
    uint64_t getter_hi[4];                            /* 0x258 0x8CF66C calls, index 4..7 */
    uint64_t getter_other;                            /* 0x278 index >= 8 */
    uint64_t getter_overflow;                         /* 0x280 */
    uint32_t getter_n;                                /* 0x288 */
    uint32_t reserved3;
    mk8_cur_hist_entry getter_hist[MK8_CUR_HIST_CAP]; /* 0x290 */
} mk8_cur_block;

_Static_assert(sizeof(mk8_cur_block) == MK8_CUR_BLOCK_SIZE, "cur block size");
_Static_assert(offsetof(mk8_cur_block, magic) == MK8_CUR_MAGIC, "cur magic");
_Static_assert(offsetof(mk8_cur_block, version) == MK8_CUR_VERSION_OFF, "cur version");
_Static_assert(offsetof(mk8_cur_block, g_calls) == MK8_CUR_G_CALLS, "cur g_calls");
_Static_assert(offsetof(mk8_cur_block, g_last_lr) == MK8_CUR_G_LAST_LR, "cur g_last_lr");
_Static_assert(offsetof(mk8_cur_block, g_last_p) == MK8_CUR_G_LAST_P, "cur g_last_p");
_Static_assert(offsetof(mk8_cur_block, ring_total) == MK8_CUR_RING_TOTAL, "cur ring_total");
_Static_assert(offsetof(mk8_cur_block, ring_pos) == MK8_CUR_RING_POS, "cur ring_pos");
_Static_assert(offsetof(mk8_cur_block, ring) == MK8_CUR_RING, "cur ring");
_Static_assert(sizeof(mk8_cur_ring_entry) == 16, "cur ring entry");
_Static_assert(offsetof(mk8_cur_block, getter_hi) == MK8_CUR_GETTER_HI, "cur getter_hi");
_Static_assert(offsetof(mk8_cur_block, getter_other) == MK8_CUR_GETTER_OTHER, "cur getter_other");
_Static_assert(offsetof(mk8_cur_block, getter_overflow) == MK8_CUR_GETTER_OVERFLOW,
               "cur getter_overflow");
_Static_assert(offsetof(mk8_cur_block, getter_n) == MK8_CUR_GETTER_N, "cur getter_n");
_Static_assert(offsetof(mk8_cur_block, getter_hist) == MK8_CUR_GETTER_HIST, "cur getter_hist");
_Static_assert(sizeof(mk8_cur_hist_entry) == 16, "cur hist entry");

EXPORT mk8_cur_block mk8_cur;

/* The compiled schema: version, block size, the field offsets in build.py's CUR_SPECS order, then
 * the guard count, ring and histogram capacities and the two entry sizes. */
#define CUR_F(f) (uint32_t)offsetof(mk8_cur_block, f)
EXPORT const uint32_t mk8_cur_layout[MK8_CUR_LAYOUT_WORDS] = {
    MK8_CUR_VERSION, (uint32_t)sizeof(mk8_cur_block),
    CUR_F(magic), CUR_F(version), CUR_F(g_calls), CUR_F(g_last_lr), CUR_F(g_last_p),
    CUR_F(ring_total), CUR_F(ring_pos), CUR_F(ring), CUR_F(getter_hi), CUR_F(getter_other),
    CUR_F(getter_overflow), CUR_F(getter_n), CUR_F(getter_hist),
    MK8_CUR_GUARDS, MK8_CUR_RING_CAP, MK8_CUR_HIST_CAP,
    (uint32_t)sizeof(mk8_cur.ring[0]), (uint32_t)sizeof(mk8_cur.getter_hist[0]),
};

EXPORT uint64_t mk8_guest_self_test(void) {
    return UINT64_C(0x4d4b384447554553);
}

EXPORT uintptr_t mk8_guest_self_base(void) {
    uintptr_t base;
    __asm__ volatile("adr %0, _start" : "=r"(base));
    return base;
}

EXPORT volatile uint64_t *mk8_guest_state(void) {
    return module_state;
}

/* The memory-heap size main+0x7F3A28 hands the SDK (natively 0xC1C00000). M5a added 128 MB; CNE's eight-entry menu arena
 * (0x30C8000) aborted boot in MapAliasStack at that size (m5-v28), so another 256 MB. The rig runs suyu's 8 GB layout. */
EXPORT uint32_t mk8_expanded_heap_size(void) {
    return UINT32_C(0xe1c00000);   /* m5-v82: +128 MB for V3-pool16 (was 0xD9C00000) */
}

/* The NSO load stride is fixed by the verified ExeFS module layout. */
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define GET_PLAYER_POOL_OFFSET UINT64_C(0x8bd320)

static inline void *pointer_at(const void *base, uintptr_t offset) {
    return *(void *const *)((const uint8_t *)base + offset);
}

static inline uint32_t u32_at(const void *base, uintptr_t offset) {
    return *(const uint32_t *)((const uint8_t *)base + offset);
}

static inline void put_pointer(void *base, uintptr_t offset, void *value) {
    *(void **)((uint8_t *)base + offset) = value;
}

static inline void put_u32(void *base, uintptr_t offset, uint32_t value) {
    *(uint32_t *)((uint8_t *)base + offset) = value;
}

/* Native constructor builds four ordinary rows. Keep the original owner's
 * different auxiliary rows at +0xA48/+0xB30 out of the high-player path. */
EXPORT void *mk8_high_race_backing(void *original, unsigned player) {
    module_state[16]++;
    module_state[17] = (uintptr_t)original;
    module_state[18] = player;
    mk8_row_trace_block *trace = &mk8_row_trace;
    mk8_row_trace_record *record = g_open_record;
    trace->helper_entered++;
    if (record) {
        record->original = (uintptr_t)original;
        record->allocator = (uintptr_t)mk8_player_allocator;
        record->index = player;
        record->helper_phase = MK8_ROW_HELPER_ENTERED;
    }
    if (!original || player < 4 || player >= 8) {
        module_state[19] = 1;
        if (record) {
            record->outcome = MK8_ROW_OUTCOME_REJECTED_ARGUMENTS;
            record->helper_phase = MK8_ROW_HELPER_RETURNED;
        }
        trace->helper_returned++;
        return 0;
    }
    if (extra_race_backing && extra_race_parent == original) {
        if (record) {
            record->outcome = MK8_ROW_OUTCOME_CACHED;
            record->helper_phase = MK8_ROW_HELPER_RETURNED;
        }
        trace->helper_returned++;
        return extra_race_backing;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*allocate)(uint32_t) = (void *(*)(uint32_t))(main_base + 0x60afec);
    void (*construct)(void *) = (void (*)(void *))(main_base + 0x42fb18);
    void (*initialize)(void *) = (void (*)(void *))(main_base + 0x42ffe8);
    void *(*swap_allocator)(void *, void *) =
        (void *(*)(void *, void *))(main_base + 0x61a634);
    if (!mk8_player_allocator) {
        module_state[19] = 5;
        if (record) {
            record->outcome = MK8_ROW_OUTCOME_ALLOCATOR_MISSING;
            record->helper_phase = MK8_ROW_HELPER_RETURNED;
        }
        trace->helper_returned++;
        return 0;
    }
    void *previous_allocator = swap_allocator(0, (void *)mk8_player_allocator);
    void *backing = allocate(0xd30);
    if (record) {
        record->allocated = (uintptr_t)backing;
    }
    if (!backing) {
        swap_allocator(0, previous_allocator);
        module_state[19] = 2;
        if (record) {
            record->outcome = MK8_ROW_OUTCOME_ALLOCATION_FAILED;
            record->helper_phase = MK8_ROW_HELPER_RETURNED;
        }
        trace->helper_returned++;
        return 0;
    }
    construct(backing);
    initialize(backing);
    swap_allocator(0, previous_allocator);
    extra_race_parent = original;
    extra_race_backing = backing;
    module_state[19] = 0;
    module_state[20] = (uintptr_t)backing;
    if (record) {
        record->outcome = MK8_ROW_OUTCOME_NEW_BACKING;
        record->helper_phase = MK8_ROW_HELPER_RETURNED;
    }
    trace->helper_returned++;
    return backing;
}

/* Publish the versioned header on the first hook call, since the module has no
 * constructors and cannot assume initialized data. Returns the block. */
static mk8_row_trace_block *mk8_row_trace_publish(void) {
    mk8_row_trace_block *trace = &mk8_row_trace;
    if (trace->magic != MK8_ROW_TRACE_MAGIC) {
        trace->version = MK8_ROW_TRACE_VERSION;
        trace->capacity = MK8_ROW_TRACE_CAPACITY;
        trace->magic = MK8_ROW_TRACE_MAGIC;
    }
    return trace;
}

/* Open one bounded, sequence-tagged record. Never overwrites an earlier record;
 * a call beyond capacity is counted as dropped so the trace is inconclusive
 * rather than silently lossy. Returns NULL when no slot is available. */
static mk8_row_trace_record *mk8_row_trace_open(mk8_row_trace_block *trace,
                                                uint64_t x0, uint32_t w1,
                                                uint64_t sp, uint64_t lr,
                                                uint64_t x19, uint32_t category) {
    uint64_t seq = ++trace->sequence;
    if (trace->records_used >= trace->capacity) {
        trace->records_dropped++;
        return (mk8_row_trace_record *)0;
    }
    mk8_row_trace_record *record = &trace->records[trace->records_used++];
    record->seq = seq;
    record->entry_sp = sp;
    record->entry_lr = lr;
    record->original = x0;
    record->entry_x19 = x19;
    record->index = w1;
    record->category = category;
    record->signed_index = (int32_t)w1;
    record->allocator = (uintptr_t)mk8_player_allocator;
    record->phase = MK8_ROW_PHASE_OPEN;
    record->helper_phase = MK8_ROW_HELPER_NOT_ENTERED;
    record->outcome = MK8_ROW_OUTCOME_NONE;
    if (g_open_record) {
        /* A new record started while the previous one was still open:
         * attribution to a single invocation is not supported. */
        trace->overlap_inconclusive++;
    }
    g_open_record = record;
    return record;
}

/* Hook-entry telemetry, called from mk8_hook_row_lookup before any branching.
 * It classifies the incoming index into ordinary 0..3 (positive control), high
 * 4..7 (helper path), or invalid/other including 0xFFFFFFFF. High and invalid
 * indices open a bounded record so the following helper write or invalid
 * fall-through can be attributed to the same invocation. Ordinary indices only
 * update counters. Returns nothing; the assembly keeps its registers. */
EXPORT void mk8_row_trace_enter(uint64_t x0, uint32_t w1, uint64_t sp, uint64_t lr,
                                uint64_t x19) {
    mk8_row_trace_block *trace = mk8_row_trace_publish();
    trace->hook_calls++;
    if (w1 <= 3) {
        trace->ordinary_index_calls++;
        trace->last_ordinary_index = w1;
        return;
    }
    if (w1 <= 7) {
        trace->high_index_calls++;
        mk8_row_trace_open(trace, x0, w1, sp, lr, x19, MK8_ROW_CATEGORY_HIGH);
        return;
    }
    /* w1 >= 8 unsigned, including 0xFFFFFFFF (signed -1) and 0xFFFFFFFE. */
    trace->invalid_index_calls++;
    if (mk8_row_trace_open(trace, x0, w1, sp, lr, x19, MK8_ROW_CATEGORY_INVALID)) {
        trace->invalid_records++;
    }
}

/* Called from mk8_hook_row_lookup after the helper call and the assembly index
 * remap. Correlates the raw pre-cbz return, the post-remap x0/w1, and the
 * helper outcome onto the open high-index record, then seals it COMPLETE.
 * Ordinary and invalid indices are left untouched. */
EXPORT void mk8_row_trace_return(uint64_t raw_x0, uint32_t new_w1, uint64_t post_x0) {
    mk8_row_trace_record *record = g_open_record;
    if (!record) {
        return;
    }
    record->raw_return = raw_x0;
    record->post_x0 = post_x0;
    record->post_w1 = new_w1;
    record->phase = MK8_ROW_PHASE_COMPLETE;
    g_open_record = (mk8_row_trace_record *)0;
}

/* Called from mk8_hook_row_lookup on the invalid/other fall-through path, where
 * no helper is invoked. Records the outgoing x0/w1 (the entry values, since the
 * native resume is unchanged) and seals the record as HELPER_NOT_CALLED with a
 * sentinel raw_return that is not a valid helper return. It never fabricates a
 * valid player index or a usable pointer. */
EXPORT void mk8_row_trace_invalid(uint64_t out_x0, uint32_t out_w1) {
    mk8_row_trace_block *trace = mk8_row_trace_publish();
    mk8_row_trace_record *record = g_open_record;
    trace->invalid_falls++;
    if (!record) {
        return;
    }
    record->raw_return = MK8_ROW_RETURN_NOT_CALLED;
    record->post_x0 = out_x0;
    record->post_w1 = out_w1;
    record->invalid_fallthrough = 1;
    record->helper_phase = MK8_ROW_HELPER_NOT_ENTERED;
    record->outcome = MK8_ROW_OUTCOME_NONE;
    record->phase = MK8_ROW_PHASE_COMPLETE;
    g_open_record = (mk8_row_trace_record *)0;
}

/* Exposed for the host to confirm the trace block is mapped and readable. */
EXPORT uint32_t mk8_row_trace_check(void) {
    return mk8_row_trace.magic == MK8_ROW_TRACE_MAGIC
               ? mk8_row_trace.version
               : 0;
}

/* Extend the scene's owned entry vector only when index four is actually
 * requested. Increasing its boot-time source count constructs an entry before
 * the fifth local controller exists and crashes during startup. */
EXPORT uint32_t mk8_extend_player_table(void *table, unsigned index) {
    module_state[21]++;
    if (!table || index != 4) {
        return 0;
    }
    uint32_t count = u32_at(table, 0xc0);
    if (count >= 5) {
        return 1;
    }
    void **original = pointer_at(table, 0xc8);
    if (count != 4 || !original) {
        module_state[22] = 1;
        return 0;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*get_manager)(void) = (void *(*)(void))(main_base + 0x8bd358);
    void (*prepare)(void *, unsigned) = (void (*)(void *, unsigned))(main_base + 0x8948bc);
    void (*construct)(void *, unsigned, unsigned) =
        (void (*)(void *, unsigned, unsigned))(main_base + 0x16e1ec);
    void (*initialize)(void *) = (void (*)(void *))(main_base + 0x16c838);
    void (*enable)(void *, unsigned) = (void (*)(void *, unsigned))(main_base + 0x119af4);
    void *(*swap_allocator)(void *, void *) =
        (void *(*)(void *, void *))(main_base + 0x61a634);
    void *(*allocate)(uint32_t) = (void *(*)(uint32_t))(main_base + 0x60afec);
    void (*construct_view)(void *, unsigned) =
        (void (*)(void *, unsigned))(main_base + 0x14186c);
    uint32_t flag = *((const uint8_t *)table + 0xe9);
    mk8_m5a.ext_stage = 0;
    mk8_m5a.ext_row = 0xFFFFFFFFu;
    mk8_m5a.ext_entry = 0;
    mk8_m5a.ext_view = 0;
    mk8_m5a.ext_view_object = 0;
    mk8_m5a.ext_entry_heap = 0;
    /* M5a: with no injected allocator, use the heap the native builder made for
     * this table. Builder main+0x13D588 creates the "KartWork" heap with
     * 0x6157B4 (0x13D860), stores it at table+0xD0 (0x13D868), makes it the
     * thread's current heap with 0x61A634 (0x13D880) and allocates every native
     * entry from it (0x13D8D4 -> 0x60AFEC, whose heap read is x0 at 0x60B010).
     * 0x619020 stores the size passed to 0x6157B4 at heap+0x38, which is
     * MK8_M5A_ARENA_SPAN when table+0xE9 != 0 (0x13D820..0x13D834). An injected
     * allocator keeps its unchanged, unchecked path. */
    uintptr_t allocator = mk8_player_allocator;
    mk8_m5a.alloc_table_e9 = flag;
    mk8_m5a.alloc_span = 0;
    if (allocator) {
        mk8_m5a.alloc_source = MK8_M5A_ALLOC_INJECTED;
    } else {
        void *arena = pointer_at(table, 0xd0);
        mk8_m5a.alloc_source = MK8_M5A_ALLOC_NONE;
        mk8_m5a.alloc_heap = (uintptr_t)arena;
        if (!arena) {
            module_state[22] = 6;
            return 0;
        }
        mk8_m5a.alloc_span = *(const uint64_t *)((const uint8_t *)arena + 0x38);
        if (mk8_m5a.alloc_span != MK8_M5A_ARENA_SPAN) {
            module_state[22] = 7;
            return 0;
        }
        allocator = (uintptr_t)arena;
        mk8_m5a.alloc_source = MK8_M5A_ALLOC_TABLE_D0;
    }
    mk8_m5a.alloc_heap = allocator;
    mk8_m5a.ext_stage = 1;
    /* The builder gives every index below the count a 0x60-byte view object in the
     * inline 12-slot array at table+0x50 (0x13DF18..0x13DF4C: 0x60AFEC, ctor
     * 0x14186C, store), allocating after it restored the previous heap. Allocate
     * ours the same way, under the heap that is current now, before the table is
     * touched so that a failure here leaves it unchanged. */
    /* m5-v26 (b6b90f1) retried this allocation under the KartWork arena; boot 4 then faulted in the entry init
     * 0x16C838 for the same reason (the scene heap is current at character select). CNE builds entries 4..7 at
     * boot inside the native builder, so this lazy path only runs with mk8_cne_off = 1 and the retry is gone. */
    void *view_object = allocate(0x60);
    if (!view_object) {
        module_state[22] = 9;
        return 0;
    }
    mk8_m5a.ext_stage = 2;
    void *previous_allocator = swap_allocator(0, (void *)allocator);
    module_state[27] = (uintptr_t)previous_allocator;
    mk8_m5a.ext_stage = 3;
    void **expanded = extra_table_entries;
    for (unsigned i = 0; i < 4; ++i) {
        expanded[i] = original[i];
    }
    expanded[4] = 0;
    void *manager = get_manager();
    if (!manager) {
        swap_allocator(0, previous_allocator);
        module_state[22] = 3;
        return 0;
    }
    prepare(manager, 4);
    void *entry = extra_table_entry;
    put_pointer(table, 0xc8, expanded);
    put_u32(table, 0xc0, 5);
    module_state[28] = u32_at(manager, 0x2e8);
    put_u32(manager, 0x2e8, 4);
    module_state[29] = u32_at(manager, 0x2e8);
    void *fifth_object = pointer_at(manager, 0xf8 + 4 * sizeof(void *));
    if (fifth_object) {
        void (*update)(void *, const uint32_t *) =
            (void (*)(void *, const uint32_t *))(main_base + 0x8a284c);
        /* Slot 4's own argument: the manager frame 0x892F30 passes manager + 0x4D1C + 0x1C * i with the
         * object [manager + 0xF8 + 8 * i] (0x8934E0, 0x89363C and
         * 0x893538 form that address), as mk8_p8_extend does for 5..7; 0x4D1C alone is slot 0's. */
        update(fifth_object, (const uint32_t *)((uint8_t *)manager + 0x4d1c + 0x1c * 4));
        module_state[30] = (uintptr_t)fifth_object;
        module_state[31] = (uintptr_t)pointer_at(fifth_object, 0x528);
        module_state[32] = (uintptr_t)pointer_at(fifth_object, 0x8d8);
    }
    mk8_m5a.ext_stage = 4;
    /* The native per-index sequence, builder 0x13D8C4..0x13D95C: the entry ctor
     * takes the table flag (0x13D8D8), the entry is stored, 0x16C838 runs with the
     * entry's own heap ([entry+0x340]) current (0x13D8FC..0x13D908), the entry's
     * state byte is set, [entry+0x20] is enabled (0x13D940..0x13D948), and the heap
     * is restored (0x13D94C..0x13D95C). */
    construct(entry, index, flag);
    expanded[index] = entry;
    mk8_m5a.ext_entry = (uintptr_t)entry;
    mk8_m5a.ext_stage = 5;
    void *entry_heap = pointer_at(entry, 0x340);
    mk8_m5a.ext_entry_heap = (uintptr_t)entry_heap;
    void *entry_previous = entry_heap ? swap_allocator(0, entry_heap) : 0;
    mk8_m5a.ext_stage = 6;
    initialize(entry);
    mk8_m5a.ext_stage = 7;
    /* Init builds the entry's view slot descriptor at +0x30 with the constructor
     * row -1; only the layout pass assigns 0..3. Give it its table index, so the
     * six owner thunks skip it (row > 3) and GetEntry(table, row) at 0x147FC4 and
     * the other consumers find this entry now that the count is five. */
    void *view = pointer_at(entry, 0x30);
    mk8_m5a.ext_view = (uintptr_t)view;
    if (view) {
        put_u32(view, 0xc0, index);
        mk8_m5a.ext_row = index;
        mk8_m5a.ext_stage = 8;
    }
    void *device = pointer_at(entry, 8);
    void *state = device ? pointer_at(device, 0x28) : 0;
    if (state) {
        *((uint8_t *)state + 0x27b) = 1;
    }
    void *component = pointer_at(entry, 0x20);
    if (component) {
        enable(component, 1);
    }
    mk8_m5a.ext_stage = 9;
    if (entry_heap) {
        swap_allocator(0, entry_previous);
    }
    swap_allocator(0, previous_allocator);
    mk8_m5a.ext_stage = 10;
    if (!view) {
        /* No view descriptor: leave the table as it was found. */
        put_pointer(table, 0xc8, original);
        put_u32(table, 0xc0, count);
        module_state[22] = 8;
        return 0;
    }
    construct_view(view_object, index);
    put_pointer(table, 0x50 + index * sizeof(void *), view_object);
    mk8_m5a.ext_view_object = (uintptr_t)view_object;
    mk8_m5a.ext_stage = 11;
    module_state[22] = 0;
    module_state[23] = (uintptr_t)entry;
    return 1;
}

/* Replaces main+0x87aaa8: choose the first available local player of eight. */
EXPORT void *mk8_find_free_local(void *mgr, unsigned exclude) {
    if (!mgr) {
        return 0;
    }
    void *records = pointer_at(mgr, 0x58);
    if (!records) {
        return 0;
    }

    uint32_t count = u32_at(mgr, 0x50);
    if (count > 16) {
        count = 16;
    }
    uint32_t used = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (i == exclude) {
            continue;
        }
        void *record = ((void *const *)records)[i];
        if (!record) {
            continue;
        }
        void *controller = pointer_at(record, 0x200);
        if (!controller) {
            continue;
        }
        uint32_t local = u32_at(controller, 0x768);
        if (local < 8) {
            used |= UINT32_C(1) << local;
        }
    }

    uint32_t free_local = 0;
    while (free_local < 8 && (used & (UINT32_C(1) << free_local))) {
        ++free_local;
    }
    if (free_local == 8) {
        return 0;
    }

    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*get_pool)(void) = (void *(*)(void))(main_base + GET_PLAYER_POOL_OFFSET);
    void *pool = get_pool();
    if (!pool || free_local >= u32_at(pool, 0x50)) {
        return 0;
    }
    void *players = pointer_at(pool, 0x58);
    return players ? ((void *const *)players)[free_local] : 0;
}

/* Called after the original pool initializer creates four local controllers. */
EXPORT void mk8_append_local_pool(void *pool) {
    module_state[0]++;
    module_state[1] = (uintptr_t)pool;
    module_state[3] = 0;
    module_state[4] = 0;
    module_state[5] = 0;
    if (!pool) {
        module_state[5] = 1;
        return;
    }

    uint32_t owning_cap = u32_at(pool, 0x38);
    uint32_t owning_count = u32_at(pool, 0x4c);
    uint32_t local_count = u32_at(pool, 0x50);
    uint32_t local_cap = u32_at(pool, 0x54);
    module_state[2] = ((uint64_t)owning_cap << 48) |
                      ((uint64_t)owning_count << 32) |
                      ((uint64_t)local_cap << 16) | local_count;
    if (owning_count == 9 && local_count == 8) {
        return;
    }
    if (owning_cap < 9 || owning_count != 5 || local_cap != 4 || local_count != 4) {
        module_state[5] = 2;
        return;
    }

    void *owning = pointer_at(pool, 0x40);
    void *old_locals = pointer_at(pool, 0x58);
    if (!owning || old_locals != (uint8_t *)pool + 0x60) {
        module_state[5] = 3;
        return;
    }
    void *locals = (uint8_t *)pool + 0x198;
    for (uint32_t index = 0; index < 4; ++index) {
        put_pointer(locals, (uintptr_t)index * 8,
                    ((void *const *)old_locals)[index]);
    }
    for (uint32_t index = 4; index < 8; ++index) {
        put_pointer(locals, (uintptr_t)index * 8, 0);
    }
    put_u32(pool, 0x54, 8);
    put_pointer(pool, 0x58, locals);

    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*alloc_object)(uint64_t, uint32_t) =
        (void *(*)(uint64_t, uint32_t))(main_base + UINT64_C(0x60b16c));
    void (*construct_object)(void *) =
        (void (*)(void *))(main_base + UINT64_C(0xcb3c4));
    void (*initialize_local)(void *, uint32_t) =
        (void (*)(void *, uint32_t))(main_base + UINT64_C(0x7de638));

    for (uint32_t index = 4; index < 8; ++index) {
        void *object = alloc_object(0x7b8, 8);
        module_state[4] = (uintptr_t)object;
        if (!object) {
            module_state[5] = 4;
            return;
        }
        construct_object(object);
        put_pointer(object, 0x28, pool);
        put_pointer(object, 0x30, pointer_at(pool, 0x30));
        put_pointer(owning, (uintptr_t)owning_count * 8, object);
        put_u32(pool, 0x4c, ++owning_count);
        initialize_local(object, index);
        put_pointer(locals, (uintptr_t)index * 8, object);
        put_u32(pool, 0x50, index + 1);
        module_state[3] = index - 3;
    }
}

/* Keep descriptor ID 4 as the original Invalid sentinel. */
EXPORT void *mk8_extended_get_handle(uint32_t player_index) {
    module_state[6]++;
    module_state[7] = player_index;
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*original_getter)(uint32_t) =
        (void *(*)(uint32_t))(main_base + UINT64_C(0x8cf66c));
    if (player_index >= 4 && player_index < 8) {
        /* M5b census of the rerouted call sites: index 4..7 is served by a sidecar. */
        mk8_m5b.getter_calls[player_index - 4]++;
    }
    if (player_index < 4 || player_index >= 8) {
        void *result = original_getter(player_index);
        module_state[8] = (uintptr_t)result;
        return result;
    }

    uint32_t sidecar_index = player_index - 4;
    void *descriptor = sidecar_descriptors[sidecar_index];
    if (!descriptor) {
        void (*construct)(void *) =
            (void (*)(void *))(main_base + UINT64_C(0x8ce338));
        descriptor = sidecar_storage[sidecar_index];
        construct(descriptor);
        put_u32(descriptor, 8, player_index + 1);
        sidecar_descriptors[sidecar_index] = descriptor;
        module_state[9]++;
    }
    module_state[8] = (uintptr_t)descriptor;
    return descriptor;
}

/* Replaces main+0x8CF56C; refresh original five entries, then sidecars. */
EXPORT void mk8_update_handles(void *table) {
    if (!table) {
        return;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void (*refresh)(void *) =
        (void (*)(void *))(main_base + UINT64_C(0x8ceb88));
    put_u32(table, 0x30, 0);
    for (uint32_t index = 0; index < 5; ++index) {
        refresh(((void *const *)table)[index]);
    }
    for (uint32_t index = 0; index < 4; ++index) {
        void *descriptor = sidecar_descriptors[index];
        if (descriptor) {
            refresh(descriptor);
        }
    }
}

/* Hooked after the fourth original Chara page is registered. */
EXPORT void *mk8_register_extra_chara(void *owner, uint32_t sequence_type) {
    module_state[16]++;
    module_state[17] = (uintptr_t)owner;
    module_state[18] = 0;
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void (*register_page)(void *, const uint32_t *, uint32_t) =
        (void (*)(void *, const uint32_t *, uint32_t))(main_base + UINT64_C(0x8c41c4));
    void *(*get_ui_table)(void) =
        (void *(*)(void))(main_base + UINT64_C(0x8cd170));
    if (owner) {
        void *factory = (void *)(main_base + UINT64_C(0x408f1c));
        for (uint32_t index = 0; index < 4; ++index) {
            uint32_t id = 0x88 + index;
            put_pointer(mk8_fake_ui_table, 8 + index * 8, factory);
            put_pointer(mk8_fake_ui_table, 0x448 + index * 8, owner);
            register_page(owner, &id, sequence_type);
            module_state[18] = index + 1;
            mk8_ui_state[3]++;
        }
    }
    return get_ui_table();
}

/* Replaces main+0x8CF600. Only verified Chara callsites remap P5–P8. */
EXPORT void *mk8_get_ui_page(const uint32_t *id) {
    if (!id) {
        return 0;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    uint32_t local_id = *id;
    uintptr_t caller = (uintptr_t)__builtin_return_address(0) - main_base;
    mk8_ui_state[7] = caller;
    if (local_id >= 0x2c && local_id <= 0x2f) {
        static const uint32_t chara_callers[] = {
            0x4b48d4, 0x4b6ecc, 0x4b6fb0, 0x4b7014, 0x4b7238,
            0x4b766c, 0x4b7c10, 0x4b9da0, 0x4ba334, 0x4ba4d4,
            0x4ba720, 0x4baa4c, 0x4bacbc, 0x4bb08c, 0x4bb808,
            0x4bc1d0, 0x4bc440,
        };
        for (uint32_t i = 0; i < sizeof(chara_callers) / sizeof(chara_callers[0]); ++i) {
            if (caller == chara_callers[i]) {
                local_id += 0x5c;
                break;
            }
        }
    }
    void *(*get_registry)(void) =
        (void *(*)(void))(main_base + UINT64_C(0x8ce1a0));
    void *(*lookup)(void *, const uint32_t *) =
        (void *(*)(void *, const uint32_t *))(main_base + UINT64_C(0x8cd5fc));
    mk8_ui_state[6] = local_id;
    return lookup(get_registry(), &local_id);
}

/* Whole-function replacement for main+0x49AD24 after cursor relocation. */
EXPORT void mk8_update_eight_cursors(void *scene) {
    if (!scene) {
        return;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    uint64_t (*is_visible)(void *) =
        (uint64_t (*)(void *))(main_base + UINT64_C(0x8be498));
    void (*update_visible)(void *, float) =
        (void (*)(void *, float))(main_base + UINT64_C(0x4435f0));
    float (*finalize_cursor)(void *, float) =
        (float (*)(void *, float))(main_base + UINT64_C(0x443610));
    int any_visible = 0;
    void *first_cursor = pointer_at(scene, 0x1f8);
    for (uint32_t index = 0; index < 8; ++index) {
        void *cursor = pointer_at(scene, 0x1f8 + (uintptr_t)index * 8);
        if (cursor && (is_visible((uint8_t *)cursor + 0x30) & 1)) {
            float current = *(const float *)((const uint8_t *)scene + 0x1f0);
            update_visible(cursor, current);
            any_visible = 1;
        }
    }
    float current = *(const float *)((const uint8_t *)scene + 0x1f0);
    *(float *)((uint8_t *)scene + 0x1f0) =
        any_visible && first_cursor ? finalize_cursor(first_cursor, current) : 0.0f;
}

/* Whole-function replacement for main+0x49ADEC. */
EXPORT void mk8_set_eight_cursor_target(void *scene, void *target) {
    if (!scene) {
        return;
    }
    for (uint32_t index = 0; index < 8; ++index) {
        void *cursor = pointer_at(scene, 0x1f8 + (uintptr_t)index * 8);
        if (cursor) {
            put_pointer(cursor, 0xb8, target);
        }
    }
}

/* Replaces main+0x87F10C; never delegates to that patched entry. */
EXPORT int32_t mk8_extended_map_id(uint32_t descriptor_id) {
    module_state[10]++;
    module_state[11] = descriptor_id;
    module_state[12] = UINT64_MAX;
    module_state[13] = 0;
    module_state[14] = 0;
    module_state[15] = 0;
    if (descriptor_id == 4 || descriptor_id > 8) {
        return -1;
    }
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    uintptr_t main_base = guest_base - MAIN_TO_GUEST_STRIDE;
    void *(*get_manager)(void) =
        (void *(*)(void))(main_base + UINT64_C(0x8bd33c));
    void *manager = get_manager();
    module_state[13] = (uintptr_t)manager;
    if (!manager) {
        return -1;
    }
    if (descriptor_id < 4) {
        int32_t result = (int32_t)u32_at(manager, 0x17c + descriptor_id * 4);
        module_state[12] = (uint32_t)result;
        return result;
    }

    void *(*get_pool)(void) = (void *(*)(void))(main_base + GET_PLAYER_POOL_OFFSET);
    void *pool = get_pool();
    if (!pool || descriptor_id - 1 >= u32_at(pool, 0x50)) {
        return -1;
    }
    void *locals = pointer_at(pool, 0x58);
    if (!locals) {
        return -1;
    }
    void *target = ((void *const *)locals)[descriptor_id - 1];
    module_state[14] = (uintptr_t)target;
    if (!target) {
        return -1;
    }
    void *records = pointer_at(manager, 0x58);
    if (!records) {
        return -1;
    }
    uint32_t count = u32_at(manager, 0x50);
    if (count > 16) {
        count = 16;
    }
    module_state[15] = count;
    for (uint32_t i = 0; i < count; ++i) {
        void *record = ((void *const *)records)[i];
        if (record && pointer_at(record, 0x200) == target) {
            module_state[12] = i;
            return (int32_t)i;
        }
    }
    return -1;
}

/* ---- M5a-v2 package: validity telemetry, F0 direct assign, F2 mirror, ticks ------
 * The scene's per-player loop (main+0x4BA81C..0x4BA8A4; w22 = R, w23 = j, x19 = scene)
 * calls the validity function 0x8CE75C once per descriptor and stops at the first
 * false. R2 and R4 traced why descriptor 5 (j = 4) is false for five players: local 4
 * never gets a pad because every native assignment routine is bounded to seats 0..3.
 * mk8_hook_scene_valid (hooks.S) wraps that call. mk8_valid_pre observes and, for
 * j >= 4 with R >= 5, runs the F0 direct assign; the native function then runs with
 * unchanged arguments and its result is returned unchanged; mk8_valid_post records the
 * result. Apart from F0 and F2 nothing here writes game memory.
 *
 * mk8_vld is module-owned BSS with no startup writes: the first hook call publishes the
 * header, and the schema is compiled into rodata (mk8_vld_layout) and copied into the
 * manifest under "vld". All zero means no M5a-v2 path has run. Every game pointer is
 * checked (non-NULL, 8-aligned, below 2^40) before it is read, and objects are only
 * read at the offsets the native code itself reads. */
#define MK8_VLD_MAGIC UINT64_C(0x4d4b38564c443031) /* "MK8VLD01" */

typedef struct {
    uint64_t desc;          /* 0x00 descriptor passed to the validity function */
    uint64_t rec;           /* 0x08 manager record mapped for the descriptor id, or 0 */
    uint64_t ctrl;          /* 0x10 [rec+0x200] */
    uint64_t local;         /* 0x18 [pool+0x58][j]: the local this descriptor should reach */
    uint64_t pad;           /* 0x20 [ctrl+0x760] */
    uint64_t sel790;        /* 0x28 [ctrl+0x790] */
    uint32_t seq;           /* 0x30 hook call that wrote this record (0 = never) */
    uint32_t round;         /* 0x34 */
    uint32_t id;            /* 0x38 [desc+8] */
    uint32_t ok;            /* 0x3C native return (w0), written after the call */
    int32_t map;            /* 0x40 map result for id (pure copy of mk8_extended_map_id) */
    uint32_t flag;          /* 0x44 w1 as passed */
    uint32_t mgr_count;     /* 0x48 [mgr+0x50] */
    uint32_t rec_40;        /* 0x4C [rec+0x40] */
    uint32_t rec_44;        /* 0x50 [rec+0x44] */
    uint32_t rec_48;        /* 0x54 [rec+0x48] */
    uint32_t rec_4c;        /* 0x58 [rec+0x4C] */
    uint32_t st78c;         /* 0x5C [ctrl+0x78C] before F0 */
    uint32_t st78c_post;    /* 0x60 [ctrl+0x78C] after the native call */
    uint32_t req774;        /* 0x64 byte [ctrl+0x774] */
    uint32_t type73c;       /* 0x68 [ctrl+0x73C] */
    uint32_t idx768;        /* 0x6C [ctrl+0x768] */
    uint32_t pref744;       /* 0x70 [ctrl+0x744] */
    uint32_t tkt778;        /* 0x74 [ctrl+0x778] */
    uint32_t mask740;       /* 0x78 [ctrl+0x740] */
    uint32_t pos770;        /* 0x7C [ctrl+0x770] */
    uint32_t vt80;          /* 0x80 vt[0x80](ctrl) after the call, 0xFFFFFFFF if not called */
    uint32_t vta0;          /* 0x84 vt[0xA0](ctrl) after the call */
    int32_t pad_pos;        /* 0x88 index of pad in its manager's array; -2 no pad, -1 absent */
    int32_t pool98;         /* 0x8C [pool+0x98][pad_pos]; -2 when not read */
    int32_t poola8;         /* 0x90 [pool+0xA8][pad_pos]; -2 when not read */
    uint32_t poola0;        /* 0x94 byte [pool+0xA0][pad_pos] */
    uint32_t pad_id;        /* 0x98 [pad+0x178] for a kind-0x11 pad, else 0xFFFFFFFF */
    uint32_t flags;         /* 0x9C MK8_VLD_FLAG_* */
} mk8_vld_rec;

typedef struct {
    uint32_t round;         /* 0x00 round counter, 1 = first */
    uint8_t r;              /* 0x04 w22 at the call */
    uint8_t ok_mask;        /* 0x05 bit j = descriptor j returned true */
    uint8_t seen_mask;      /* 0x06 bit j = descriptor j was checked (the loop stops at the first false) */
    uint8_t desc0_1018;     /* 0x07 [desc 0 + 0x10] & 0x18 */
    uint8_t scene_9d0;      /* 0x08 byte [scene+0x9D0] */
    uint8_t reserved[3];
} mk8_vld_round;

typedef struct {
    int32_t id;             /* 0x00 [handler+0x178] for a kind-0x11 handler, else -1 */
    uint16_t kind;          /* 0x04 [handler+0x138] */
    uint16_t poola0;        /* 0x06 byte [pool+0xA0][k], k < 7 */
    uint32_t type;          /* 0x08 0x7DF70C(handler); 0 = not connected */
    int32_t pool98;         /* 0x0C [pool+0x98][k], k < 7; -2 when not read */
    int32_t poola8;         /* 0x10 [pool+0xA8][k], k < 7; -2 when not read */
} mk8_vld_pad;

typedef struct {
    uint64_t magic;
    uint32_t version;
    uint32_t capacity;              /* MK8_VLD_SLOTS */
    uint32_t ticks[8];              /* vt[0x30] entries per local index [x0+0x768] */
    uint64_t calls;                 /* hook entries */
    uint32_t rounds;                /* ++ on every call with j == 0 */
    uint32_t hook_r;                /* w22 at the latest call */
    uint32_t last_j;
    uint32_t last_id;
    uint32_t ok_mask;               /* current round: bit j = true */
    uint32_t seen_mask;             /* current round: bit j = checked */
    uint32_t fail_mask;             /* bit j = first_fail[j] holds a record */
    uint32_t j_bad;                 /* calls with j >= 8, not recorded */
    uint32_t desc0_1018;            /* [desc 0 + 0x10] & 0x18, latest */
    uint32_t scene_9d0;             /* byte [scene+0x9D0], latest */
    uint64_t scene;
    uint64_t pool;
    uint64_t mgr;
    uint64_t padmgr;
    uint64_t pool_locals_ptr;       /* [pool+0x58] */
    uint64_t padmgr_array;          /* [padmgr+0x190] */
    uint64_t pool_tab98;            /* [pool+0x98] */
    uint64_t pool_taba0;            /* [pool+0xA0] */
    uint64_t pool_taba8;            /* [pool+0xA8] */
    uint32_t pool_owning_cap;       /* [pool+0x38] */
    uint32_t pool_owning_count;     /* [pool+0x4C] */
    uint32_t pool_locals_count;     /* [pool+0x50] */
    uint32_t pool_locals_cap;       /* [pool+0x54] */
    int32_t pool_default_pad;       /* [pool+0xB0] */
    uint32_t mgr_count;             /* [mgr+0x50] */
    int32_t mgr_desc_map[4];        /* [mgr+0x17C..0x188] */
    uint32_t padmgr_count;          /* [padmgr+0x188] */
    uint32_t padmgr_cap;            /* [padmgr+0x18C] */
    uint32_t p1_last_r;             /* copy of mk8_m5a.p1_last_r */
    uint32_t scene_changes;
    uint32_t f0_done_mask;          /* bit j = F0 ran for j in this scene */
    uint32_t pads_first_valid;
    uint32_t f0_attempts[4];        /* native assign calls for j = 4..7 */
    uint32_t f0_state[4];           /* [local+0x78C] after the latest attempt */
    uint32_t f0_type[4];            /* req[0] passed */
    int32_t f0_pos[4];              /* pad position at the latest attempt */
    int32_t f0_pool98[4];           /* [pool+0x98][pos] after the latest attempt */
    uint32_t f0_skips[MK8_VLD_SKIP_COUNT];
    uint32_t f2_calls;              /* applet-result mirror entries */
    uint32_t f2_mirrored;           /* locals 4.. flagged */
    uint32_t f2_skipped;
    uint32_t f2_last_count;         /* min([pool+0x50], 8) at the latest call */
    uint32_t f2_mask;               /* locals flagged by the latest call */
    uint32_t f0_disable;            /* written by the host: nonzero turns F0 off (observe only) */
    mk8_vld_rec latest[MK8_VLD_SLOTS];      /* newest record per descriptor slot j */
    mk8_vld_rec first_fail[MK8_VLD_SLOTS];  /* write-once copy taken at j's first false */
    mk8_vld_round ring[MK8_VLD_ROUNDS];     /* [(round - 1) % 16] */
    mk8_vld_pad pads[MK8_VLD_PADS];         /* handler snapshot at the latest false */
    mk8_vld_pad pads_first[MK8_VLD_PADS];   /* ... and at the first false of any j */
} mk8_vld_block;

_Static_assert(sizeof(mk8_vld_rec) == 0xa0, "vld rec size");
_Static_assert(sizeof(mk8_vld_round) == 12, "vld round size");
_Static_assert(sizeof(mk8_vld_pad) == 20, "vld pad size");
_Static_assert(offsetof(mk8_vld_block, ticks) == MK8_VLD_TICKS, "vld ticks offset");
_Static_assert(offsetof(mk8_vld_block, latest) % 8 == 0, "vld latest alignment");
_Static_assert(offsetof(mk8_vld_block, pads) % 8 == 0 &&
                   sizeof(mk8_vld_pad[MK8_VLD_PADS]) % 8 == 0,
               "vld pad copy alignment");

EXPORT mk8_vld_block mk8_vld;

#define MK8_VLD_LAYOUT_WORDS 112
#define VLD_H(f) (uint32_t)offsetof(mk8_vld_block, f)
#define VLD_R(f) (uint32_t)offsetof(mk8_vld_rec, f)
#define VLD_D(f) (uint32_t)offsetof(mk8_vld_round, f)
#define VLD_P(f) (uint32_t)offsetof(mk8_vld_pad, f)
/* The compiled schema: 12 header words, then one offset per field in the order that
 * build.py's VLD_* tables name them (block, record, round, pad). */
EXPORT const uint32_t mk8_vld_layout[MK8_VLD_LAYOUT_WORDS] = {
    MK8_VLD_VERSION, MK8_VLD_LAYOUT_WORDS, (uint32_t)sizeof(mk8_vld_block),
    (uint32_t)sizeof(mk8_vld_rec), (uint32_t)sizeof(mk8_vld_round),
    (uint32_t)sizeof(mk8_vld_pad), MK8_VLD_SLOTS, MK8_VLD_ROUNDS, MK8_VLD_PADS,
    MK8_VLD_SKIP_COUNT, (uint32_t)(MK8_VLD_MAGIC & 0xffffffffu),
    (uint32_t)(MK8_VLD_MAGIC >> 32),
    VLD_H(magic), VLD_H(version), VLD_H(capacity), VLD_H(ticks), VLD_H(calls),
    VLD_H(rounds), VLD_H(hook_r), VLD_H(last_j), VLD_H(last_id), VLD_H(ok_mask),
    VLD_H(seen_mask), VLD_H(fail_mask), VLD_H(j_bad), VLD_H(desc0_1018),
    VLD_H(scene_9d0), VLD_H(scene), VLD_H(pool), VLD_H(mgr), VLD_H(padmgr),
    VLD_H(pool_locals_ptr), VLD_H(padmgr_array), VLD_H(pool_tab98), VLD_H(pool_taba0),
    VLD_H(pool_taba8), VLD_H(pool_owning_cap), VLD_H(pool_owning_count),
    VLD_H(pool_locals_count), VLD_H(pool_locals_cap), VLD_H(pool_default_pad),
    VLD_H(mgr_count), VLD_H(mgr_desc_map), VLD_H(padmgr_count), VLD_H(padmgr_cap),
    VLD_H(p1_last_r), VLD_H(scene_changes), VLD_H(f0_done_mask), VLD_H(pads_first_valid),
    VLD_H(f0_attempts), VLD_H(f0_state), VLD_H(f0_type), VLD_H(f0_pos),
    VLD_H(f0_pool98), VLD_H(f0_skips), VLD_H(f2_calls), VLD_H(f2_mirrored),
    VLD_H(f2_skipped), VLD_H(f2_last_count), VLD_H(f2_mask), VLD_H(f0_disable),
    VLD_H(latest), VLD_H(first_fail), VLD_H(ring), VLD_H(pads), VLD_H(pads_first),
    VLD_R(desc), VLD_R(rec), VLD_R(ctrl), VLD_R(local), VLD_R(pad), VLD_R(sel790),
    VLD_R(seq), VLD_R(round), VLD_R(id), VLD_R(ok), VLD_R(map), VLD_R(flag),
    VLD_R(mgr_count), VLD_R(rec_40), VLD_R(rec_44), VLD_R(rec_48), VLD_R(rec_4c),
    VLD_R(st78c), VLD_R(st78c_post), VLD_R(req774), VLD_R(type73c), VLD_R(idx768),
    VLD_R(pref744), VLD_R(tkt778), VLD_R(mask740), VLD_R(pos770), VLD_R(vt80),
    VLD_R(vta0), VLD_R(pad_pos), VLD_R(pool98), VLD_R(poola8), VLD_R(poola0),
    VLD_R(pad_id), VLD_R(flags),
    VLD_D(round), VLD_D(r), VLD_D(ok_mask), VLD_D(seen_mask), VLD_D(desc0_1018),
    VLD_D(scene_9d0),
    VLD_P(id), VLD_P(kind), VLD_P(poola0), VLD_P(type), VLD_P(pool98), VLD_P(poola8),
};

/* main+0x7DF70C(pad, 0) with the result buffer in x8; returns the buffer's word. Hidden, so
 * the call is a direct BL: a default-visibility extern is called through a GOT slot under
 * -fno-plt, and the module has no dynamic relocations to fix such a slot up. */
extern uint32_t mk8_call_pad_type(void *pad, uintptr_t function)
    __attribute__((visibility("hidden")));

static inline uint32_t vld_ok(const void *p) {
    uintptr_t v = (uintptr_t)p;
    return v != 0 && (v & 7) == 0 && (v >> 40) == 0;
}

static inline uint32_t vld_r32(const void *base, uintptr_t offset) {
    return vld_ok(base) ? u32_at(base, offset) : 0;
}

static inline uint32_t vld_r8(const void *base, uintptr_t offset) {
    return vld_ok(base) ? *((const uint8_t *)base + offset) : 0;
}

static inline void *vld_rp(const void *base, uintptr_t offset) {
    return vld_ok(base) ? pointer_at(base, offset) : 0;
}

/* Explicit word loops: the module links no memset/memcpy. The barrier keeps the
 * compiler from moving the plain field stores that follow across the volatile ones. */
static void vld_clear(void *dst, uint32_t bytes) {
    volatile uint64_t *d = (volatile uint64_t *)dst;
    for (uint32_t i = 0; i < bytes / 8; ++i) {
        d[i] = 0;
    }
    __asm__ volatile("" ::: "memory");
}

static void vld_copy(void *dst, const void *src, uint32_t bytes) {
    volatile uint64_t *d = (volatile uint64_t *)dst;
    const volatile uint64_t *s = (const volatile uint64_t *)src;
    for (uint32_t i = 0; i < bytes / 8; ++i) {
        d[i] = s[i];
    }
    __asm__ volatile("" ::: "memory");
}

static mk8_vld_block *vld_publish(void) {
    mk8_vld_block *b = &mk8_vld;
    if (b->magic != MK8_VLD_MAGIC) {
        b->version = MK8_VLD_VERSION;
        b->capacity = MK8_VLD_SLOTS;
        b->magic = MK8_VLD_MAGIC;
    }
    return b;
}

static inline uintptr_t vld_main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

/* Pure copy of mk8_extended_map_id (no module_state writes). */
static int32_t vld_map_id(uint32_t id, void *mgr, void *pool) {
    if (id == 4 || id > 8 || !vld_ok(mgr)) {
        return -1;
    }
    if (id < 4) {
        return (int32_t)u32_at(mgr, 0x17c + id * 4);
    }
    if (!vld_ok(pool) || id - 1 >= u32_at(pool, 0x50)) {
        return -1;
    }
    void **locals = (void **)pointer_at(pool, 0x58);
    void **records = (void **)pointer_at(mgr, 0x58);
    if (!vld_ok(locals) || !vld_ok(records) || !locals[id - 1]) {
        return -1;
    }
    uint32_t count = u32_at(mgr, 0x50);
    if (count > 16) {
        count = 16;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (vld_ok(records[i]) && pointer_at(records[i], 0x200) == locals[id - 1]) {
            return (int32_t)i;
        }
    }
    return -1;
}

/* Index of `pad` in its own manager's handler array (the native 0x6299D4 lookup:
 * owner = [pad+0x140], array = [owner+0x190], count = [owner+0x188]); -1 if absent. */
static int32_t vld_pad_pos(const void *pad) {
    void *owner = pointer_at(pad, 0x140);
    if (!vld_ok(owner)) {
        return -1;
    }
    int32_t count = (int32_t)u32_at(owner, 0x188);
    void **array = (void **)pointer_at(owner, 0x190);
    if (count <= 0 || count > 16 || !vld_ok(array)) {
        return -1;
    }
    for (int32_t i = 0; i < count; ++i) {
        if (array[i] == pad) {
            return i;
        }
    }
    return -1;
}

/* The pad manager: **(main+0x12FCCB0). The slot holds the address of the global that
 * holds the manager (0x7DEF50 reads it through the slot). */
static void *vld_padmgr(uintptr_t main_base) {
    const void *slot = (const void *)(main_base + UINT64_C(0x12fccb0));
    return vld_rp(vld_rp(slot, 0), 0);
}

static void vld_pads_snapshot(mk8_vld_pad *out, void *padmgr, void *pool,
                              uintptr_t main_base) {
    int32_t count = (int32_t)vld_r32(padmgr, 0x188);
    void **array = (void **)vld_rp(padmgr, 0x190);
    if (count < 0 || count > MK8_VLD_PADS || !vld_ok(array)) {
        count = 0;
    }
    int32_t *tab98 = (int32_t *)vld_rp(pool, 0x98);
    uint8_t *taba0 = (uint8_t *)vld_rp(pool, 0xa0);
    int32_t *taba8 = (int32_t *)vld_rp(pool, 0xa8);
    for (int32_t i = 0; i < MK8_VLD_PADS; ++i) {
        mk8_vld_pad *e = &out[i];
        e->id = -1;
        e->kind = 0;
        e->poola0 = 0;
        e->type = 0;
        e->pool98 = -2;
        e->poola8 = -2;
        if (i >= count || !vld_ok(array[i])) {
            continue;
        }
        void *handler = array[i];
        uint32_t kind = u32_at(handler, 0x138);
        e->kind = (uint16_t)kind;
        if (kind == 0x11) {
            e->id = (int32_t)u32_at(handler, 0x178);
        }
        e->type = mk8_call_pad_type(handler, main_base + UINT64_C(0x7df70c));
        if (i < 7) {
            if (vld_ok(tab98)) {
                e->pool98 = tab98[i];
            }
            if (vld_ok(taba0)) {
                e->poola0 = taba0[i];
            }
            if (vld_ok(taba8)) {
                e->poola8 = taba8[i];
            }
        }
    }
}

/* The two getters the validity function itself calls (pure), recorded only when the
 * vtable slots are the expected 0xCC1C0 (vt[0x80]) and 0xCBDE0 (vt[0xA0]). */
static void vld_vt(mk8_vld_rec *v, uintptr_t main_base, void *ctrl) {
    void **vt = (void **)vld_rp(ctrl, 0);
    if (!vld_ok(vt) || (uintptr_t)vt[0x80 / 8] != main_base + UINT64_C(0xcc1c0) ||
        (uintptr_t)vt[0xa0 / 8] != main_base + UINT64_C(0xcbde0)) {
        v->flags |= MK8_VLD_FLAG_VT_MISMATCH;
        return;
    }
    uint64_t (*state_getter)(void *) = (uint64_t (*)(void *))vt[0x80 / 8];
    uint64_t (*handheld_getter)(void *) = (uint64_t (*)(void *))vt[0xa0 / 8];
    v->vt80 = (uint32_t)state_getter(ctrl);
    v->vta0 = (uint32_t)handheld_getter(ctrl);
    v->flags |= MK8_VLD_FLAG_VT_CALLED;
}

/* F0: give local j >= 4 its pad through the native direct-assign chain, the same call
 * the reseat loop makes for seats 0..3 (main+0x87B0F4/0x87B104 -> 0x875980 -> 0x7DEF50
 * (ctrl, idx, req) -> ctrl->vt[0xC8] = 0xCBECC, req = {pad type, idx}). Only for R >= 5
 * and 4 <= j < R; every other case returns before touching anything, so R <= 4 and
 * locals 0..3 take exactly the original path. */
static void vld_f0(mk8_vld_block *b, mk8_vld_rec *v, uintptr_t main_base, void *pool,
                   void **locals, uint32_t local_count, void *padmgr, uint32_t r,
                   uint32_t j) {
    if (r < 5 || j < 4 || j >= r || j >= MK8_VLD_SLOTS || b->f0_disable) {
        return;
    }
    uint32_t *skip = b->f0_skips;
    uint32_t k = j - 4;
    if (!vld_ok(pool) || j >= local_count) {
        skip[MK8_VLD_SKIP_POOL]++;
        return;
    }
    void *local = locals[j];
    if (!vld_ok(local)) {
        skip[MK8_VLD_SKIP_LOCAL]++;
        return;
    }
    if (v->ctrl != (uintptr_t)local || !(v->flags & MK8_VLD_FLAG_CTRL_EXPECTED)) {
        skip[MK8_VLD_SKIP_LINK]++;
        return;
    }
    if (u32_at(local, 0x768) != j) {
        skip[MK8_VLD_SKIP_INDEX]++;
        return;
    }
    if (v->st78c != 0 || v->req774 != 0 || v->sel790 != 0) {
        skip[MK8_VLD_SKIP_BUSY]++;
        return;
    }
    int32_t handlers = (int32_t)vld_r32(padmgr, 0x188);
    void **array = (void **)vld_rp(padmgr, 0x190);
    if (handlers <= 0 || handlers > 16 || (int32_t)j >= handlers || !vld_ok(array)) {
        skip[MK8_VLD_SKIP_PADMGR]++;
        return;
    }
    void *(*get_pad)(void *, uint32_t, uint32_t) =
        (void *(*)(void *, uint32_t, uint32_t))(main_base + UINT64_C(0x6298f4));
    void *pad = get_pad(padmgr, 0x11, j);
    if (!vld_ok(pad)) {
        skip[MK8_VLD_SKIP_PAD]++;
        return;
    }
    uint32_t type = mk8_call_pad_type(pad, main_base + UINT64_C(0x7df70c));
    if (!type) {
        skip[MK8_VLD_SKIP_TYPE]++;
        return;
    }
    int32_t pos = vld_pad_pos(pad);
    int32_t *tab98 = (int32_t *)vld_rp(pool, 0x98);
    if (pos < 0 || pos >= 8 || !vld_ok(tab98)) {   /* 0..7: V3-pads gives the tables 16 entries */
        skip[MK8_VLD_SKIP_POS]++;
        return;
    }
    if ((b->f0_done_mask & (1u << j)) && tab98[pos] == (int32_t)j) {
        skip[MK8_VLD_SKIP_DONE]++;
        return;
    }
    uint32_t req[2] = {type, j};
    void (*assign)(void *, uint32_t, const uint32_t *) =
        (void (*)(void *, uint32_t, const uint32_t *))(main_base + UINT64_C(0x7def50));
    b->f0_attempts[k]++;
    b->f0_done_mask |= 1u << j;
    assign(local, j, req);
    b->f0_state[k] = u32_at(local, 0x78c);
    b->f0_type[k] = type;
    b->f0_pos[k] = pos;
    b->f0_pool98[k] = tab98[pos];
    v->flags |= MK8_VLD_FLAG_F0;
}

/* Before the native validity call: (desc, flag) are the call's own x0/w1, scene = x19,
 * r = w22 (the loop bound R), j = w23 (the loop index). */
EXPORT void mk8_valid_pre(void *desc, uint32_t flag, void *scene, uint32_t r, uint32_t j) {
    mk8_vld_block *b = vld_publish();
    uintptr_t main_base = vld_main_base();
    b->calls++;
    b->hook_r = r;
    b->last_j = j;
    if (j >= MK8_VLD_SLOTS) {
        b->j_bad++;
        return;
    }
    if (j == 0) {
        b->rounds++;
        b->ok_mask = 0;
        b->seen_mask = 0;
    }
    if (b->scene != (uintptr_t)scene) {
        b->scene = (uintptr_t)scene;
        b->scene_changes++;
        b->f0_done_mask = 0;
    }
    void *(*get_pool)(void) = (void *(*)(void))(main_base + GET_PLAYER_POOL_OFFSET);
    void *(*get_manager)(void) = (void *(*)(void))(main_base + UINT64_C(0x8bd33c));
    void *pool = get_pool();
    void *mgr = get_manager();
    void *padmgr = vld_padmgr(main_base);
    void **locals = 0;
    uint32_t local_count = 0;
    b->pool = (uintptr_t)pool;
    b->mgr = (uintptr_t)mgr;
    b->padmgr = (uintptr_t)padmgr;
    b->scene_9d0 = vld_r8(scene, 0x9d0);
    b->p1_last_r = mk8_m5a.p1_last_r;
    b->mgr_count = vld_r32(mgr, 0x50);
    for (uint32_t i = 0; i < 4; ++i) {
        b->mgr_desc_map[i] = (int32_t)vld_r32(mgr, 0x17c + i * 4);
    }
    b->padmgr_count = vld_r32(padmgr, 0x188);
    b->padmgr_cap = vld_r32(padmgr, 0x18c);
    b->padmgr_array = (uintptr_t)vld_rp(padmgr, 0x190);
    b->pool_owning_cap = vld_r32(pool, 0x38);
    b->pool_owning_count = vld_r32(pool, 0x4c);
    b->pool_locals_count = vld_r32(pool, 0x50);
    b->pool_locals_cap = vld_r32(pool, 0x54);
    b->pool_default_pad = (int32_t)vld_r32(pool, 0xb0);
    b->pool_locals_ptr = (uintptr_t)vld_rp(pool, 0x58);
    b->pool_tab98 = (uintptr_t)vld_rp(pool, 0x98);
    b->pool_taba0 = (uintptr_t)vld_rp(pool, 0xa0);
    b->pool_taba8 = (uintptr_t)vld_rp(pool, 0xa8);
    if (vld_ok(pool) && vld_ok((void *)b->pool_locals_ptr)) {
        locals = (void **)b->pool_locals_ptr;
        local_count = b->pool_locals_count > MK8_VLD_SLOTS ? MK8_VLD_SLOTS
                                                            : b->pool_locals_count;
    }

    mk8_vld_rec *v = &b->latest[j];
    vld_clear(v, sizeof(*v));
    v->seq = (uint32_t)b->calls;
    v->round = b->rounds;
    v->desc = (uintptr_t)desc;
    v->flag = flag;
    v->vt80 = 0xFFFFFFFFu;
    v->vta0 = 0xFFFFFFFFu;
    v->pad_pos = -2;
    v->pool98 = -2;
    v->poola8 = -2;
    v->pad_id = 0xFFFFFFFFu;
    uint32_t id = vld_r32(desc, 8);
    v->id = id;
    b->last_id = id;
    if (id == 0) {
        b->desc0_1018 = vld_r8(desc, 0x10) & 0x18;
    }
    int32_t map = vld_map_id(id, mgr, pool);
    v->map = map;
    v->mgr_count = b->mgr_count;
    void *rec = 0;
    if (map >= 0 && (uint32_t)map < b->mgr_count && vld_ok(mgr)) {
        void **records = (void **)pointer_at(mgr, 0x58);
        if (vld_ok(records) && vld_ok(records[map])) {
            rec = records[map];
        }
    }
    void *ctrl = 0;
    uint32_t fl = 0;
    v->rec = (uintptr_t)rec;
    if (rec) {
        fl |= MK8_VLD_FLAG_HAS_REC;
        v->rec_40 = u32_at(rec, 0x40);
        v->rec_44 = u32_at(rec, 0x44);
        v->rec_48 = u32_at(rec, 0x48);
        v->rec_4c = u32_at(rec, 0x4c);
        ctrl = pointer_at(rec, 0x200);
    }
    v->ctrl = (uintptr_t)ctrl;
    void *local = j < local_count ? locals[j] : 0;
    v->local = (uintptr_t)local;
    if (vld_ok(ctrl)) {
        for (uint32_t k = 0; k < local_count; ++k) {
            if (locals[k] == ctrl) {
                fl |= MK8_VLD_FLAG_CTRL_LOCAL;
                break;
            }
        }
    }
    if ((fl & MK8_VLD_FLAG_CTRL_LOCAL) && ctrl == local) {
        fl |= MK8_VLD_FLAG_CTRL_EXPECTED;
    }
    if (fl & MK8_VLD_FLAG_CTRL_LOCAL) {
        v->st78c = u32_at(ctrl, 0x78c);
        v->req774 = *((const uint8_t *)ctrl + 0x774);
        v->sel790 = *(const uint64_t *)((const uint8_t *)ctrl + 0x790);
        v->type73c = u32_at(ctrl, 0x73c);
        v->idx768 = u32_at(ctrl, 0x768);
        v->pref744 = u32_at(ctrl, 0x744);
        v->tkt778 = u32_at(ctrl, 0x778);
        v->mask740 = u32_at(ctrl, 0x740);
        v->pos770 = u32_at(ctrl, 0x770);
        if (v->st78c > 1) {
            fl |= MK8_VLD_FLAG_VT80_EXPECT;
        }
        void *pad = pointer_at(ctrl, 0x760);
        v->pad = (uintptr_t)pad;
        if (vld_ok(pad)) {
            if (u32_at(pad, 0x138) == 0x11) {
                v->pad_id = u32_at(pad, 0x178);
                if (v->type73c == 2 && v->pad_id == 8) {
                    fl |= MK8_VLD_FLAG_VTA0_EXPECT;
                }
            }
            int32_t pos = vld_pad_pos(pad);
            v->pad_pos = pos;
            if (pos >= 0) {
                fl |= MK8_VLD_FLAG_PAD_FOUND;
            }
            if (pos >= 0 && pos < 8) {
                int32_t *tab98 = (int32_t *)vld_rp(pool, 0x98);
                uint8_t *taba0 = (uint8_t *)vld_rp(pool, 0xa0);
                int32_t *taba8 = (int32_t *)vld_rp(pool, 0xa8);
                if (vld_ok(tab98) && vld_ok(taba0) && vld_ok(taba8)) {
                    v->pool98 = tab98[pos];
                    v->poola0 = taba0[pos];
                    v->poola8 = taba8[pos];
                    fl |= MK8_VLD_FLAG_POOL_TABLES;
                }
            } else {
                fl |= MK8_VLD_FLAG_PAD_OOB;
            }
        }
    }
    v->flags = fl;
    vld_f0(b, v, main_base, pool, locals, local_count, padmgr, r, j);
}

/* After the native validity call: `ok` is its return value (x0). */
EXPORT void mk8_valid_post(void *desc, uint32_t flag, uint32_t ok, void *scene, uint32_t r,
                           uint32_t j) {
    mk8_vld_block *b = &mk8_vld;
    (void)flag;
    (void)scene;
    if (b->magic != MK8_VLD_MAGIC || j >= MK8_VLD_SLOTS) {
        return;
    }
    mk8_vld_rec *v = &b->latest[j];
    uintptr_t main_base = vld_main_base();
    if (v->desc != (uintptr_t)desc) {
        return;
    }
    v->ok = ok;
    if (v->flags & MK8_VLD_FLAG_CTRL_LOCAL) {
        void *ctrl = (void *)(uintptr_t)v->ctrl;
        v->st78c_post = u32_at(ctrl, 0x78c);
        vld_vt(v, main_base, ctrl);
    }
    b->seen_mask |= 1u << j;
    if (ok & 1) {
        b->ok_mask |= 1u << j;
    }
    mk8_vld_round *e = &b->ring[(b->rounds - 1) & (MK8_VLD_ROUNDS - 1)];
    e->round = b->rounds;
    e->r = (uint8_t)r;
    e->ok_mask = (uint8_t)b->ok_mask;
    e->seen_mask = (uint8_t)b->seen_mask;
    e->desc0_1018 = (uint8_t)b->desc0_1018;
    e->scene_9d0 = (uint8_t)b->scene_9d0;
    if (!(ok & 1)) {
        /* The handler snapshot calls the native type getter once per handler, so it is
         * taken only for the five-or-more-player case under investigation; the
         * four-player path makes no native call beyond the pure getters. */
        if (r >= 5) {
            vld_pads_snapshot(b->pads, (void *)(uintptr_t)b->padmgr,
                              (void *)(uintptr_t)b->pool, main_base);
        }
        if (!(b->fail_mask & (1u << j))) {
            vld_copy(&b->first_fail[j], v, sizeof(*v));
            b->fail_mask |= 1u << j;
        }
        if (r >= 5 && !b->pads_first_valid) {
            vld_copy(b->pads_first, b->pads, sizeof(b->pads));
            b->pads_first_valid = 1;
        }
    }
}

/* F2: the native applet-result handler 0x872330 calls 0x7D68A4(pool), which sets bit 3
 * (`|= 8`) at +0x270 and +0x610 of locals 0..3 only (unrolled, no NULL checks). The
 * stub runs that original first; this mirrors exactly that store for locals 4..count-1
 * (count = [pool+0x50], at most 8). Locals 0..3 are never touched here. */
EXPORT void mk8_applet_mirror(void *pool) {
    mk8_vld_block *b = vld_publish();
    b->f2_calls++;
    b->f2_mask = 0;
    b->f2_last_count = 0;
    if (!vld_ok(pool)) {
        b->f2_skipped++;
        return;
    }
    /* Only for five or more requested players: R comes from the validity hook, which
     * runs for the scene before the applet it shows can return a result. With R <= 4
     * (or no validity round seen) the four-player path stays untouched. */
    uint32_t r = b->hook_r;
    if (r < 5) {
        b->f2_skipped++;
        return;
    }
    uint32_t count = u32_at(pool, 0x50);
    void **locals = (void **)pointer_at(pool, 0x58);
    if (count > r) {
        count = r;
    }
    if (count > MK8_VLD_SLOTS) {
        count = MK8_VLD_SLOTS;
    }
    b->f2_last_count = count;
    if (!vld_ok(locals)) {
        b->f2_skipped++;
        return;
    }
    for (uint32_t k = 4; k < count; ++k) {
        void *local = locals[k];
        if (!vld_ok(local)) {
            b->f2_skipped++;
            continue;
        }
        put_u32(local, 0x270, u32_at(local, 0x270) | 8);
        put_u32(local, 0x610, u32_at(local, 0x610) | 8);
        b->f2_mirrored++;
        b->f2_mask |= 1u << k;
    }
}

/* ---- C6 dev scaffold (TEST SCAFFOLD): ready-count bound and auto-ready players 5..R ---------
 * Measured live: the character-select scene constructor (0x4BCAE0) runs once, early, with R = 1,
 * so N = [scene+0x8C0] stays 4 while R = [owner+0x1FA4] later becomes 5..8, and the per-frame
 * ready count in 0x4BA610 (status == 7 over N slots) can never equal R. Writing N itself would
 * change all of its Chara-scene readers (init loops that will not rerun, page lookups
 * 0x8CF600(0x28+i) that dereference [page+0x120] without a NULL test); only the loop bound
 * loaded at main+0x4BA6B0 is widened here, and the scaffold below is what makes slots 4..R-1
 * reach status 7 until real cursors exist. mk8_hook_ready_bound (hooks.S) replaces that load.
 *
 * Storage map (verified in the listing, see runtime/README.md): statuses [scene+0x904+8*i]
 * (sidecar scene+0xA28+8*(i-4) for i >= 4, aux word +4); five 4-entry owner arrays
 * +0x1FB4 character id, +0x1FC4 last valid character id, +0x1FD4 body, +0x1FE4 tires,
 * +0x1FF4 glider (sidecar mk8_extra_selection[field][i-4] for i >= 4).
 *
 * The scaffold acts only when ALL hold: 5 <= R <= 8, the scene is the M4 class, the owner is
 * the captured global owner, mk8_dev_autoready != 0, slots 0..3 are all ready (status 7), and
 * the slot's Chara page 0x88+(k-4) exists and passes the class cast the native loop uses. It
 * writes only slots >= 4, is idempotent, and counts writes per slot. */
#define MK8_AR_MAGIC UINT64_C(0x4d4b384155544f31) /* "MK8AUTO1" */
#define MK8_AR_VERSION 1u
#define MK8_AR_SLOTS 4
#define MK8_AR_LAYOUT_WORDS 17

typedef struct {
    uint64_t magic;               /* 0x00 */
    uint32_t version;             /* 0x08 */
    uint32_t reserved0;           /* 0x0C */
    uint64_t calls;               /* 0x10 hook entries (one per frame of the ready check) */
    uint64_t widened;             /* 0x18 calls whose loop bound was raised above N */
    uint32_t last_r;              /* 0x20 R at the latest call (0xFFFFFFFF without an owner) */
    uint32_t last_n;              /* 0x24 N loaded from the scene */
    uint32_t last_bound;          /* 0x28 loop bound returned in w27 */
    uint32_t ready_mask;          /* 0x2C bit i (< 8): status(i) == 7, latest 5..8-player call */
    uint32_t applied[MK8_AR_SLOTS];   /* 0x30 auto-ready writes for slot 4..7 */
    uint32_t skip_scene;          /* 0x40 not the M4 scene class, or unreadable scene */
    uint32_t skip_off;            /* 0x44 mk8_dev_autoready == 0 */
    uint32_t skip_humans;         /* 0x48 a slot 0..3 was not ready */
    uint32_t skip_owner;          /* 0x4C owner is not the captured global owner */
    uint32_t skip_page[MK8_AR_SLOTS]; /* 0x50 the slot's Chara page is missing / fails the cast */
    uint32_t status[MK8_AR_SLOTS];    /* 0x60 sidecar status of slot 4..7 after the latest call */
} mk8_ar_block;

_Static_assert(sizeof(mk8_ar_block) == 0x70, "autoready block size");
_Static_assert(offsetof(mk8_ar_block, calls) == 0x10, "autoready calls");
_Static_assert(offsetof(mk8_ar_block, applied) == 0x30, "autoready applied");
_Static_assert(offsetof(mk8_ar_block, skip_page) == 0x50, "autoready skip_page");

EXPORT mk8_ar_block mk8_ar;
/* Build-time constants in .data (no startup writes): nonzero enables the auto-ready writes; the
 * picks are {character id, body, tire, glider} for slots 4..7. Characters 5, 6, 8, 9 are Toad,
 * Toadette, Bowser and Donkey Kong (base roster, no colour variants); body, tire and glider 0
 * are Standard Kart, Standard tires and Super Glider (the values 0x4B6348 resets invalid parts
 * to). The host may poke any of these before the scene runs. */
volatile uint32_t mk8_dev_autoready = 1;
volatile uint32_t mk8_autoready_pick[MK8_AR_SLOTS][4] = {
    {5, 0, 0, 0}, {6, 0, 0, 0}, {8, 0, 0, 0}, {9, 0, 0, 0},
};

#define AR_F(f) (uint32_t)offsetof(mk8_ar_block, f)
EXPORT const uint32_t mk8_ar_layout[MK8_AR_LAYOUT_WORDS] = {
    MK8_AR_VERSION, (uint32_t)sizeof(mk8_ar_block),
    AR_F(magic), AR_F(version), AR_F(calls), AR_F(widened), AR_F(last_r), AR_F(last_n),
    AR_F(last_bound), AR_F(ready_mask), AR_F(applied), AR_F(skip_scene), AR_F(skip_off),
    AR_F(skip_humans), AR_F(skip_owner), AR_F(skip_page), AR_F(status),
};

static inline uint32_t ar_status(const void *scene, uint32_t i) {
    return i < 4 ? u32_at(scene, 0x904 + 8u * i) : u32_at(scene, 0xa28 + 8u * (i - 4));
}

/* The lookup the native loop does for page 0x28+slot (main+0x8CF600 with the 0x2C.. -> 0x88..
 * remap): registry 0x8CE1A0, lookup 0x8CD5FC, then page->vt[0x10](page, typeinfo) & 1 with the
 * typeinfo slot the loop reads at main+0x1309CE0 (initialised behind the guard byte whose
 * pointer is at main+0x1309CD8). A page that fails any step is reported, never dereferenced. */
static int ar_page_ok(uintptr_t main_base, uint32_t slot) {
    uint32_t id = 0x88 + (slot - 4);
    const uint8_t *guard =
        (const uint8_t *)pointer_at((const void *)(main_base + UINT64_C(0x1309cd8)), 0);
    void *typeinfo = pointer_at((const void *)(main_base + UINT64_C(0x1309ce0)), 0);
    if (!vld_ok(guard) || !(*guard & 1) || !vld_ok(typeinfo)) {
        return 0;
    }
    void *(*registry)(void) = (void *(*)(void))(main_base + UINT64_C(0x8ce1a0));
    void *(*lookup)(void *, const uint32_t *) =
        (void *(*)(void *, const uint32_t *))(main_base + UINT64_C(0x8cd5fc));
    void *page = lookup(registry(), &id);
    if (!vld_ok(page)) {
        return 0;
    }
    void **vt = (void **)pointer_at(page, 0);
    if (!vld_ok(vt) || !vt[2]) {
        return 0;
    }
    uint64_t (*is_kind)(void *, void *) = (uint64_t (*)(void *, void *))vt[2];
    return (int)(is_kind(page, typeinfo) & 1);
}

static void ar_apply(mk8_ar_block *b, void *scene, void *owner, uintptr_t main_base,
                     uint32_t r) {
    if (!mk8_dev_autoready) {
        b->skip_off++;
        return;
    }
    for (uint32_t i = 0; i < 4; ++i) {
        if (u32_at(scene, 0x904 + 8u * i) != 7) {
            b->skip_humans++;
            return;
        }
    }
    if ((uintptr_t)owner != mk8_global_owner) {
        b->skip_owner++;
        return;
    }
    for (uint32_t k = 4; k < r; ++k) {
        uint32_t s = k - 4;
        uint32_t character = mk8_autoready_pick[s][0];
        uint32_t body = mk8_autoready_pick[s][1];
        uint32_t tire = mk8_autoready_pick[s][2];
        uint32_t glider = mk8_autoready_pick[s][3];
        if (u32_at(scene, 0xa28 + 8u * s) == 7 && mk8_extra_selection[0][s] == character &&
            mk8_extra_selection[1][s] == character && mk8_extra_selection[2][s] == body &&
            mk8_extra_selection[3][s] == tire && mk8_extra_selection[4][s] == glider) {
            continue;
        }
        if (!ar_page_ok(main_base, k)) {
            b->skip_page[s]++;
            continue;
        }
        mk8_extra_selection[0][s] = character;
        mk8_extra_selection[1][s] = character;
        mk8_extra_selection[2][s] = body;
        mk8_extra_selection[3][s] = tire;
        mk8_extra_selection[4][s] = glider;
        put_u32(scene, 0xa2c + 8u * s, 0);
        put_u32(scene, 0xa28 + 8u * s, 7);
        b->applied[s]++;
    }
}

/* Called by mk8_hook_ready_bound with the scene (x19), the owner (x8) and N (the replaced
 * load); returns the loop bound for the ready count. R <= 4 (and R > 8) returns N untouched. */
EXPORT uint32_t mk8_autoready_bound(void *scene, void *owner, uint32_t n) {
    mk8_ar_block *b = &mk8_ar;
    if (b->magic != MK8_AR_MAGIC) {
        b->version = MK8_AR_VERSION;
        b->magic = MK8_AR_MAGIC;
    }
    b->calls++;
    uint32_t r = vld_ok(owner) ? u32_at(owner, 0x1fa4) : 0xFFFFFFFFu;
    b->last_r = r;
    b->last_n = n;
    b->last_bound = n;
    if (r < 5 || r > 8) {
        return n;
    }
    uintptr_t main_base = vld_main_base();
    if (!vld_ok(scene) ||
        (uintptr_t)pointer_at(scene, 0) != main_base + UINT64_C(0x1278940)) {
        b->skip_scene++;
        return n;
    }
    uint32_t bound = n;
    if (n < r) {
        bound = r;
        b->widened++;
    }
    b->last_bound = bound;
    ar_apply(b, scene, owner, main_base, r);
    uint32_t mask = 0;
    for (uint32_t i = 0; i < 8; ++i) {
        if (ar_status(scene, i) == 7) {
            mask |= 1u << i;
        }
    }
    b->ready_mask = mask;
    for (uint32_t s = 0; s < MK8_AR_SLOTS; ++s) {
        b->status[s] = u32_at(scene, 0xa28 + 8u * s);
    }
    return bound;
}
