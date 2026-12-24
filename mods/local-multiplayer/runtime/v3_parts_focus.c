/* SPDX-License-Identifier: MIT */
/* V3-parts-focus: at kart select, players 5..8 moving between body, tire and glider get what players 1..4 get: the name strip
 * of the cell, the glider opening and closing on the model, the stats and the move sound. Linked after every other object.
 *
 * Why (static, v4.0.0). The native move 0x8BF908 changes the cursor row and then sends the two cells an event: "leave" (mode
 * 1) to the old one, "enter" (mode 0) to the new one, through pane->vt[0x58]. A reel cell passes it to the parts scene's
 * handler 0x4C3B70, whose enter branch opens the model's glider on the glider cell and closes it elsewhere (0x13D28C, then
 * 0x149E48), names the strip after the cell (0x4C1E74) and refreshes the stats (0x4C3FB8). The poll of players 5..8
 * (parts_poll, v3_parts_row.c) changed only the row, so strip and model kept what the page's entry set: the body. A changed
 * part does reach the handler (the reel sends mode 2 itself, with the player's index), and the strip follows it when the
 * player's row is on that cell.
 *
 * What it does. parts_poll calls mk8_v3pf_moved after a move; it sends the same two events for the player's own index and marks
 * the player's input as used for this frame, as 0x8BF908 does and as S2 does at character select (s2_pick.c). The handler
 * needs the player's model, so nothing is sent when that chain is incomplete.
 *
 * Players 1..4 never come here. Switch (BSS): mk8_v3pf_off (1 = the row moves without events, as before; live).
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3PF_MAGIC UINT64_C(0x4d4b385633504631) /* "MK8V3PF1" */
#define NONE 0xffffffffu

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_p;            /* 0x0C */
    uint64_t moves;             /* 0x10 moves of players 5..8 */
    uint64_t leaves;            /* 0x18 leave events sent */
    uint64_t enters;            /* 0x20 enter events sent */
    uint64_t skips_off;         /* 0x28 moves without events: the switch, */
    uint64_t skips_model;       /* 0x30 ... no model for the player, */
    uint64_t skips_pane;        /* 0x38 ... an unusable cell */
    uint32_t kind[4];           /* 0x40 player 5..8's latest cell: 0 body, 1 tire, 2 glider */
    uint32_t glider[4];         /* 0x50 1 = the model's glider is open after that move */
} mk8_v3pf_block;
_Static_assert(sizeof(mk8_v3pf_block) == 0x60, "mk8_v3pf size");
_Static_assert(offsetof(mk8_v3pf_block, kind) == 0x40, "mk8_v3pf kind");

EXPORT mk8_v3pf_block mk8_v3pf;   /* BSS: magic and version are set by the first call */
EXPORT volatile uint32_t mk8_v3pf_off;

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

/* [base + offset] followed only when both are plausible pointers. */
static uintptr_t follow(uintptr_t base, uint32_t offset) {
    uintptr_t value = ok(base) ? *(const volatile uintptr_t *)(base + offset) : 0;
    return ok(value) ? value : 0;
}

static mk8_v3pf_block *block(void) {
    mk8_v3pf_block *b = &mk8_v3pf;
    uint32_t k;
    if (b->magic != V3PF_MAGIC) {
        b->magic = V3PF_MAGIC;
        b->version = 1;
        for (k = 0; k < 4; ++k) {
            b->kind[k] = NONE;
        }
    }
    return b;
}

/* Player p's model in the menu's player table, or 0 unless everything the handler's glider call reads is there. */
static uintptr_t model_of(uint32_t p) {
    uintptr_t root = follow(follow(main_base(), 0x12fc388), 0);
    uintptr_t table = follow(follow(follow(follow(root, 0x20), 8), 0x1b0), 0x238), model;
    uint32_t seat;
    if (!table || (int32_t)u32_at(table, 0xc0) <= (int32_t)p) {
        return 0;
    }
    model = follow(follow(follow(table, 0xc8), 8 * p), 0x30);
    if (!model) {
        return 0;
    }
    seat = u32_at(model, 0xc0);
    return follow(follow(follow(table, 0x50 + 8 * (seat > 0xbu ? 0 : seat)), 0x48), 0x50) ? model : 0;
}

static uintptr_t pane_at(uintptr_t mgr, uint32_t cell) {
    uintptr_t pane = cell < u32_at(mgr, 0x10) ? follow(follow(mgr, 0x18), 8 * cell) : 0, vtable = follow(pane, 0);
    return vtable && *(const volatile uintptr_t *)(vtable + 0x58) ? pane : 0;
}

/* One cell event as 0x8BF908 builds it: the defaults, manager, mode, player, buttons; toggle 0. */
static void send(uintptr_t mgr, uintptr_t pane, uint32_t mode, uint32_t p, uint32_t bits) {
    uint64_t event[8];
    uintptr_t e = (uintptr_t)event, vtable = *(const volatile uintptr_t *)pane;
    uint32_t i;
    for (i = 0; i < 8; ++i) {
        ((volatile uint64_t *)event)[i] = 0;
    }
    NATIVE(void (*)(void *), 0x8c4484)(event);
    *(volatile uint64_t *)(e + 0x20) = mgr;
    *(volatile uint32_t *)(e + 0x28) = mode;
    *(volatile uint32_t *)(e + 0x2c) = p;
    *(volatile uint32_t *)(e + 0x30) = bits;
    ((void (*)(uintptr_t, void *))(*(const volatile uintptr_t *)(vtable + 0x58)))(pane, event);
}

/* Called by parts_poll (v3_parts_row.c) after player p's (4..7) row moved from cell `from` to cell `to` of `mgr`. */
EXPORT void mk8_v3pf_moved(uintptr_t mgr, uint32_t p, uint32_t from, uint32_t to, uint32_t bits) {
    mk8_v3pf_block *b = block();
    uintptr_t model, before, after, input;
    b->moves++;
    b->last_p = p;
    if (mk8_v3pf_off || p - 4u > 3u) {
        b->skips_off++;
        return;
    }
    model = model_of(p);
    if (!model) {
        b->skips_model++;
        return;
    }
    before = pane_at(mgr, from);
    after = pane_at(mgr, to);
    if (!after) {
        b->skips_pane++;
        return;
    }
    if (before) {
        send(mgr, before, 1, p, bits);
        b->leaves++;
    }
    send(mgr, after, 0, p, bits);
    b->enters++;
    input = NATIVE(uintptr_t (*)(void), 0x8cf5b0)();
    if (ok(input)) {
        *(volatile uint32_t *)(input + 0x30) = u32_at(input, 0x30) | 1u << p;
    }
    b->kind[p - 4] = u32_at(after, 0x18);
    b->glider[p - 4] = *(const volatile uint8_t *)(model + 0xd7);
}
