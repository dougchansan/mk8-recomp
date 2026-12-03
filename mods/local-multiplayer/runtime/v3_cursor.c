/* SPDX-License-Identifier: MIT */
/* V3-cursor: players 5..8's character-select cursors take their cell's size and place, as players 1..4's do. Linked after
 * every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, m5-v57, six players on rig 2):
 *  - The cursor update 0x8C074C calls the cell's virtual +0x70, 0x8BEB3C(cell, p), for every player not moving or ready. It
 *    copies the cell's global matrix (the character grid's scale, 0.58, with the position of the cell's N_Cursor_00) into the
 *    root pane of player p's cursor and sets its user-global-matrix flag (0x40). Players 1..4's cursor roots read scale 0.58
 *    at (-270, 217), Mario's N_Cursor_00.
 *  - It looks the cursor up as [page + 0x1D0 + 8 * p] with p >= 4 clamped to 0. The C7-S1 tick runs players 5..8's update
 *    after players 1..4's (0x8C0700, then the tick at 0x8C073C), so each of them rewrote player 1's cursor with their own
 *    cell, and their sidecar cursors (cm_L_BtnCursor_04..07) kept the identity: scale 1.0 at (0, 0), flag clear. On screen
 *    the sidecar corners were 1/0.58 = 1.7 times too big, sat at the screen centre until the player first moved (0x8C074C
 *    writes only the position while a cursor moves, onto the cursor's own scale 1 matrix), and player 1's bracket was drawn
 *    on the last sidecar's cell.
 *
 * What it does: the BL at 0x8BEB6C (mk8_hook_v3_cell_cursor) asks mk8_v3_cell_cursor for the cursor. Players 1..4 keep the
 * native value. Players 5..8 get their own sidecar cursor through mk8_c7s1_cursor, which answers only for a cursor made on
 * this page instance, and none otherwise, so 0x8BEB3C returns without touching player 1's cursor (mk8_cs1.hk_cursor now
 * counts these lookups too).
 * Compiled with -mgeneral-regs-only. Switch mk8_v3c_off (BSS): 1 = the native lookup (player 1's cursor) for players 5..8. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define V3C_MAGIC UINT64_C(0x4d4b385633435552) /* "MK8V3CUR" */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_p;            /* 0x0C the latest player 5..8 asked for */
    uint64_t native_calls;      /* 0x10 calls for players 1..4 (the native value) */
    uint64_t calls;             /* 0x18 calls for players 5..8 */
    uint64_t own[4];            /* 0x20 ... answered with player 5 + k's own sidecar cursor */
    uint64_t none[4];           /* 0x40 ... answered with none: no sidecar on this page instance */
    uint64_t off;               /* 0x60 ... answered natively because mk8_v3c_off is set */
} mk8_v3c_block;
_Static_assert(sizeof(mk8_v3c_block) == 0x68, "mk8_v3c size");

EXPORT mk8_v3c_block mk8_v3c;
EXPORT volatile uint32_t mk8_v3c_off;

/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern uintptr_t mk8_c7s1_cursor(void *cursor_owner, void *manager, uint32_t p, uintptr_t native)
    __attribute__((visibility("hidden")));

static mk8_v3c_block *block(void) {
    mk8_v3c_block *b = &mk8_v3c;
    if (b->magic != V3C_MAGIC) {
        b->magic = V3C_MAGIC;
        b->version = 1;
    }
    return b;
}

/* The cursor 0x8BEB3C gives the cell's transform to: `native` ([page + 0x1D0 + 8 * (p < 4 ? p : 0)]) for players 1..4;
 * player 5..8's own sidecar cursor, or 0 (none) when that player has none on this page. */
EXPORT uintptr_t mk8_v3_cell_cursor(uintptr_t page, uint32_t p, uintptr_t native) {
    mk8_v3c_block *b = block();
    uintptr_t cursor;
    if (p < 4) {
        b->native_calls++;
        return native;
    }
    b->calls++;
    b->last_p = p;
    if (mk8_v3c_off || p > 7) {
        b->off++;
        return native;
    }
    cursor = mk8_c7s1_cursor((void *)page, 0, p, native);
    if (cursor) {
        b->own[p - 4]++;
    } else {
        b->none[p - 4]++;
    }
    return cursor;
}
