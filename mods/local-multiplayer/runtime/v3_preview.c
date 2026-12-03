/* SPDX-License-Identifier: MIT */
/* V3-preview: players 5..8's character-select preview model follows the character they hover, as players 1..4's does.
 * Linked after every other object so that no earlier text entry moves.
 *
 * Why (MEASURED, runs m5-v52/m5-v53). A hover is the enter event of the scene handler 0x4BBBAC. For an available character
 * it sets the player's seat record with 0x420274(p, &chara): the record is 0x8CE550(0x8CF66C(p)), and the setter 0x420188
 * writes the character id to record + 0x21C. It then asks for the preview with 0x13D234(table, p, 0), which sets
 * entry + 0x350. The menu's model update 0x3DEC78 compares each requesting entry's loaded model with its seat record
 * ([P + 0x1CC + 4 i], P = 0x8BD33C()). When they differ, the menu player manager loads player i and reloads entry i through
 * the KartDirector callback 0x13E0F8.
 *
 * For player 5, S2's guard skipped the record setter: 0x8CF66C(4) is the Invalid descriptor, so the native setter would find
 * no record. Seat 4 therefore kept its first character, and entry 4 never reloaded (m5-v52: hover Luigi, pick Rosalina,
 * entry 4 unchanged). With seat 4's character id written and entry 4's request raised by hand, entry 4 reloaded with that
 * character (m5-v53). The CHN preview queue is not this path: its consumer commits a Mii record.
 *
 * What it does. The scene handler's BL at 0x4BC124 is re-pointed to mk8_hook_v3_preview_rec (v3_preview_hooks.S).
 * - For players 4..7 that this helper allows, the native setter runs with the player's own descriptor
 *   (mk8_extended_get_handle). The patched 0x8CE550 accepts its id 5..8, and mk8_extended_map_id maps it to the player's
 *   record.
 * - Everything else goes to S2's guard stub as before.
 * - The preview write that follows (0x13D234, already allowed by CHN for these players) then reloads the entry natively.
 *
 * The helper allows a call only for a Chara M6/M8 object (SCM), 5 <= R <= 8, p < R, p < the object's N, and a record equal
 * to the seat the model update reads for entry p, so the setter can only write that seat. Switch mk8_v3_preview_off (BSS,
 * 0 = on): 1 sends every call to S2's guard. Compiled with -mgeneral-regs-only. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3V_MAGIC UINT64_C(0x4d4b385633505256) /* "MK8V3PRV" */
#define NONE 0xffffffffu
#define SCM_OBJ 0x30u                          /* mk8_scm.obj[6] */
#define SCM_CHARA6 2u
#define SCM_CHARA8 3u
#define CHARA_N 0x8c0u

/* refusal reasons (skips[] index) */
#define VR_OFF 0
#define VR_COUNT 1      /* R outside 5..8 or p >= R */
#define VR_SCENE 2      /* not a Chara M6/M8 object, or p >= its N */
#define VR_RECORD 3     /* no record for the descriptor, or not the seat the model update reads */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_p;            /* 0x0C */
    uint64_t calls;             /* 0x10 helper entries (players 4..7) */
    uint64_t runs;              /* 0x18 native setter runs with the player's own descriptor */
    uint64_t skips[4];          /* 0x20 refusals by VR_* (S2's guard ran instead) */
    int32_t last_rec;           /* 0x40 the descriptor's record (0x8CE550) at the latest call that got that far */
    int32_t last_seat;          /* 0x44 [P + 0x1CC + 4 p] at the latest call that got that far */
    uint32_t last_chara;        /* 0x48 the hovered character at the latest call */
    uint32_t last_reason;       /* 0x4C 1 + VR_* of the latest refusal (0: the latest call ran) */
} mk8_v3v_block;
_Static_assert(sizeof(mk8_v3v_block) == 0x50, "mk8_v3v size");

EXPORT mk8_v3v_block mk8_v3v;
EXPORT volatile uint32_t mk8_v3_preview_off;

extern volatile uintptr_t mk8_global_owner;
extern uint8_t mk8_scm[];
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));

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

static mk8_v3v_block *block(void) {
    mk8_v3v_block *b = &mk8_v3v;
    if (b->magic != V3V_MAGIC) {
        b->magic = V3V_MAGIC;
        b->version = 1;
    }
    return b;
}

static uint32_t refuse(mk8_v3v_block *b, uint32_t reason) {
    b->skips[reason]++;
    b->last_reason = reason + 1;
    return 0;
}

static int chara_scene(uintptr_t scene) {
    uintptr_t objects = (uintptr_t)mk8_scm + SCM_OBJ;
    return ok(scene) && (scene == ptr_at(objects, 8 * SCM_CHARA6) || scene == ptr_at(objects, 8 * SCM_CHARA8));
}

/* Called by mk8_hook_v3_preview_rec for 4 <= p <= 7: 1 runs the native record setter with p's own descriptor. */
EXPORT uint32_t mk8_v3_preview_rec(uint32_t p, uintptr_t scene, const uint32_t *chara) {
    mk8_v3v_block *b = block();
    uintptr_t owner = mk8_global_owner, players, main = main_base();
    uint32_t r;
    int32_t rec, seat;
    b->calls++;
    b->last_p = p;
    b->last_chara = ok((uintptr_t)chara & ~(uintptr_t)7) ? *chara : NONE;
    if (mk8_v3_preview_off) {
        return refuse(b, VR_OFF);
    }
    r = ok(owner) ? u32_at(owner, 0x1fa4) : 0;
    if (r - 5u > 3u || p >= r) {
        return refuse(b, VR_COUNT);
    }
    if (!chara_scene(scene) || p >= u32_at(scene, CHARA_N)) {
        return refuse(b, VR_SCENE);
    }
    players = ((uintptr_t (*)(void))(main + 0x8bd33c))();
    rec = ((int32_t (*)(void *))(main + 0x8ce550))(mk8_extended_get_handle(p));
    seat = ok(players) ? (int32_t)u32_at(players, 0x1cc + 4 * p) : -1;
    b->last_rec = rec;
    b->last_seat = seat;
    if (rec < 0 || rec != seat || (uint32_t)rec >= u32_at(players, 0x50)) {
        return refuse(b, VR_RECORD);
    }
    b->runs++;
    b->last_reason = 0;
    return 1;
}
