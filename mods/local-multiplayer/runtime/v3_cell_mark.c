/* SPDX-License-Identifier: MIT */
/* V3-cell-mark: the white plate of a chosen character, and the raised look of a pointed-at one, for players 5..8. Linked after every
 * other object.
 *
 * Why (static, v4.0.0, and measured on the native runtime). The plate is the character cell's own "Decide" animation; the cursor's
 * "Decide" only fades the cursor out. The cell drops the plate in 0x43B730 unless one of the four native rows has it locked
 * (0x8BE83C, asked for players 0..3), and drops the raised look in 0x43B640 and 0x43B6BC unless one of those rows is on it (0x8BE7B8).
 * Players 5..8 live in the module's rows, which neither test knows: a character chosen by player 5 showed no mark at all.
 *
 * What it does. The last of the four lock tests (player 3) and both hover tests ask the native function first, then the module rows of
 * players 5..R-1 of the same manager. The live row is read, not its telemetry copy, because the B undo unlocks the row and resets the
 * cell in one step. With four or fewer players the answer is always the native one.
 *
 * Switch (BSS): mk8_v3cm_off (1 = the native answers only; live). Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3CM_MAGIC UINT64_C(0x4d4b385633434d31) /* "MK8V3CM1" */

typedef struct {
    uint64_t magic;           /* 0x00 */
    uint32_t version;         /* 0x08 */
    uint32_t last_p;          /* 0x0C the player (4..7) of the latest kept look */
    uint32_t decide_calls;    /* 0x10 lock tests of player 3 */
    uint32_t decide_kept;     /* 0x14 ... answered yes for a module row */
    uint32_t hover_calls;     /* 0x18 hover tests */
    uint32_t hover_kept;      /* 0x1C ... answered yes for a module row */
} mk8_v3cm_block;
_Static_assert(sizeof(mk8_v3cm_block) == 0x20, "mk8_v3cm size");

EXPORT mk8_v3cm_block mk8_v3cm;   /* BSS: magic and version are set by the first call */
EXPORT volatile uint32_t mk8_v3cm_off;

extern volatile uintptr_t mk8_global_owner;
/* c7s1.c: the row base of player p (base + 0x28 = state, + 0x30 = selected cell); a manager without module rows gives an idle row. */
extern uintptr_t mk8_c7s1_row(void *manager, uint32_t p, uintptr_t native) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3cm_block *block(void) {
    mk8_v3cm_block *b = &mk8_v3cm;
    if (b->magic != V3CM_MAGIC) {
        b->magic = V3CM_MAGIC;
        b->version = 1;
    }
    return b;
}

/* 1 when a module row of players 5..R-1 is on this cell with at least this state (3 = pointing at it, 6 = has it locked). */
static uint32_t module_row_on(mk8_v3cm_block *b, uintptr_t pane, uint32_t least) {
    uintptr_t owner = mk8_global_owner, manager, row;
    uint32_t r = ok(owner) ? u32_at(owner, 0x1fa4) : 0, p;
    if (mk8_v3cm_off || r - 5u > 3u) {
        return 0;
    }
    manager = *(const volatile uintptr_t *)(pane + 0x60);
    if (!ok(manager)) {
        return 0;
    }
    for (p = 4; p < r; ++p) {
        row = mk8_c7s1_row((void *)manager, p, 0);
        if (u32_at(row, 0x28) >= least && u32_at(row, 0x30) == u32_at(pane, 0x68)) {
            b->last_p = p;
            return 1;
        }
    }
    return 0;
}

/* 0x43B77C, in place of 0x8BE83C(pane, 3): has anybody locked this cell? (players 0..2 were asked just before) */
EXPORT uint32_t mk8_v3cm_decided(uintptr_t pane, uint32_t p) {
    mk8_v3cm_block *b = block();
    b->decide_calls++;
    if (NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8be83c)(pane, p) & 1) {
        return 1;
    }
    if (!module_row_on(b, pane, 6)) {
        return 0;
    }
    b->decide_kept++;
    return 1;
}

/* 0x43B654 and 0x43B6D0, in place of 0x8BE7B8(pane): does anybody point at this cell? */
EXPORT uint32_t mk8_v3cm_hovered(uintptr_t pane) {
    mk8_v3cm_block *b = block();
    b->hover_calls++;
    if (NATIVE(uint32_t (*)(uintptr_t), 0x8be7b8)(pane) & 1) {
        return 1;
    }
    if (!module_row_on(b, pane, 3)) {
        return 0;
    }
    b->hover_kept++;
    return 1;
}