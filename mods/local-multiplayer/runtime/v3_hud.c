/* SPDX-License-Identifier: MIT */
/* V3-hud: the race HUD's divider lines and course map for five to eight players. Linked after every other object so that
 * no earlier text entry moves.
 *
 * Why (static, m5-v75 research). The race HUD (stock render layer 10, layout rc_RaceView_Cmn_00) draws the four-player cross for
 * any player count, and the map sits where four players have it. v4.0.0's copy of that layout is byte-identical to the
 * Switch 2 build's: besides the cross (P_Partition_x 1280 x 2, P_Partition_y 2 x 720, both at the centre) it already has
 * P_Partition_y3l / y3r at x = -/+213.33 and P_Partition_y4l / y4r at x = -/+320, hidden. Those are exactly the 3x2 and 4x2
 * column borders (centre origin, y-up, 1280 x 720), so no translate is needed. Switch 2's 0x5ED990 shows x, y3l and y3r
 * for class 3 (five or six players) and x, y, y4l and y4r for class 4 (seven or eight). The map placement table
 * (Common/Mush/UI.bin, identical in both builds; 11 columns per course of {scale, tx, ty, icon ratio, alpha}) has Switch 2's
 * 3x2 and 4x2 columns 7 and 8; v4.0.0's lookup 0x5331E0 only ever picks 0..6.
 *
 * What it does (each a BL in place of the native one, which it calls first):
 *  - 0x532244, the native instruction at the end of the HUD setup 0x531804 (after it set the cross for the player count): with five
 *    to eight kind-0 humans the panes are looked up (0x8BDDFC on [this + 0x320] + 0x30) and set with 0x8BE388:
 *    five or six: x, y3l, y3r shown, y hidden; seven or eight: x, y, y4l, y4r shown.
 *  - 0x532AB4 and 0x536338, the native instruction (the map placement; both callers then apply this + 0x338 scale, + 0x33C/0x340
 *    translate): in a race (not battle, mode [ctx + 8] not 2 or 3, [this + 0x3F6] clear) with five to eight humans the
 *    placement uses column 7 for the 3x2 grid and 8 for 4x2. In odd-player races the last cell is the spectator view,
 *    and the course map remains centered, as on Switch 2.
 *
 * Switch (BSS): mk8_v3u_off (1 = the native HUD). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3U_MAGIC UINT64_C(0x4d4b385633485544) /* "MK8V3HUD" */

typedef struct {
    uint64_t magic;          /* 0x00 */
    uint32_t version;        /* 0x08 */
    uint32_t humans;         /* 0x0C at the latest call */
    uint64_t setups;         /* 0x10 HUD setups seen */
    uint64_t lines;          /* 0x18 setups whose divider panes were set */
    uint32_t missing;        /* 0x20 bit k: pane k (x, y, y3l, y3r, y4l, y4r) not found at the latest setup */
    uint32_t last_col;       /* 0x24 the map column of the latest placement */
    uint64_t maps;           /* 0x28 placement calls seen */
    uint64_t placed;         /* 0x30 placements redone */
    uint32_t place[5];       /* 0x38 the latest placement written: scale, tx, ty, icon ratio, alpha (bits) */
    uint32_t map_skip;       /* 0x4C reason of the latest native placement: 1 switch, 2 humans, 3 mode, 4 table */
} mk8_v3u_block;
_Static_assert(sizeof(mk8_v3u_block) == 0x50, "mk8_v3u size");

EXPORT mk8_v3u_block mk8_v3u;
EXPORT volatile uint32_t mk8_v3u_off;

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline int ok4(uintptr_t address) {
    return address && !(address & 3) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uint16_t u16_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint16_t *)(base + offset);
}

static inline uint8_t u8_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint8_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

/* Hides a constant from the optimizer, so it stays an immediate instead of a .rodata entry. */
static inline uint64_t opaque(uint64_t value) {
    __asm__("" : "+r"(value));
    return value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

static mk8_v3u_block *block(void) {
    mk8_v3u_block *b = &mk8_v3u;
    if (b->magic != V3U_MAGIC) {
        b->magic = V3U_MAGIC;
        b->version = 1;
    }
    return b;
}

/* The race settings' kind-0 human count [S + 0x188], S = [[[R + 0x28] + 0x248] + 0x10], R = [[main + 0x12FC388]]. */
static uint32_t humans(uintptr_t main) {
    uintptr_t p = ptr_at(main, 0x12fc388);
    if (!ok(p) || !ok(p = ptr_at(p, 0)) || !ok(p = ptr_at(p, 0x28)) || !ok(p = ptr_at(p, 0x248)) || !ok(p = ptr_at(p, 0x10))) {
        return 0xffffffffu;
    }
    return u32_at(p, 0x188);
}

/* Pane k of the layout: x, y, y3l, y3r, y4l, y4r ("P_Partition_" + suffix), looked up as 0x531804 does. */
static uintptr_t pane(uintptr_t main, uintptr_t layout, uint32_t k) {
    uint64_t name[2];
    uintptr_t ss[2];
    name[0] = opaque(UINT64_C(0x7469747261505f50));                         /* "P_Partit" */
    name[1] = k == 0 ? opaque(UINT64_C(0x0000785f6e6f69)) :                  /* "ion_x" */
              k == 1 ? opaque(UINT64_C(0x0000795f6e6f69)) :                  /* "ion_y" */
              k == 2 ? opaque(UINT64_C(0x6c33795f6e6f69)) :                  /* "ion_y3l" */
              k == 3 ? opaque(UINT64_C(0x7233795f6e6f69)) :                  /* "ion_y3r" */
              k == 4 ? opaque(UINT64_C(0x6c34795f6e6f69)) :                  /* "ion_y4l" */
                       opaque(UINT64_C(0x7234795f6e6f69));                   /* "ion_y4r" */
    ss[0] = ptr_at(main, 0x12fae28) + 0x10;                                 /* sead::SafeString vtable */
    ss[1] = (uintptr_t)name;
    return NATIVE(uintptr_t (*)(uintptr_t, uintptr_t *), 0x8bddfc)(layout + 0x30, ss);
}

/* Site 0x532244: the HUD setup's map builder call. */
EXPORT void mk8_v3u_setup(uintptr_t self) {
    mk8_v3u_block *b = block();
    uintptr_t main = main_base(), layout, p;
    uint32_t n, k, show, missing = 0;
    NATIVE(void (*)(uintptr_t), 0x532a04)(self);
    b->setups++;
    n = humans(main);
    b->humans = n;
    if (mk8_v3u_off || n - 5u > 3u || !ok(self) || !ok(layout = ptr_at(self, 0x320))) {
        return;
    }
    /* five, six: x, y3l, y3r; seven, eight: x, y, y4l, y4r (bit k: pane k shown) */
    show = n <= 6 ? 0x0du : 0x33u;
    for (k = 0; k < 6; ++k) {
        p = pane(main, layout, k);
        if (!ok(p)) {
            missing |= 1u << k;
            continue;
        }
        NATIVE(void (*)(uintptr_t, uint32_t), 0x8be388)(p, (show >> k) & 1);
    }
    b->missing = missing;
    b->lines++;
}

/* Sites 0x532AB4 and 0x536338: the map placement 0x5331E0(this), which writes this + 0x338..0x348. */
EXPORT void mk8_v3u_map(uintptr_t self) {
    mk8_v3u_block *b = block();
    uintptr_t main = main_base(), ctx, t, data, e;
    uint32_t n, col, course;
    NATIVE(void (*)(uintptr_t), 0x5331e0)(self);
    b->maps++;
    n = humans(main);
    b->humans = n;
    if (mk8_v3u_off) {
        b->map_skip = 1;
        return;
    }
    if (n - 5u > 3u) {
        b->map_skip = 2;
        return;
    }
    ctx = NATIVE(uintptr_t (*)(void), 0x87fcd0)();
    if (!ok(self) || !ok(ctx) || u32_at(ctx, 8) - 2u <= 1u || u8_at(self, 0x3f6)) {
        b->map_skip = 3;
        return;
    }
    col = n <= 6 ? 7 : 8;
    course = u32_at(ctx, 0x1a0);
    t = ptr_at(main, 0x12fad98);
    if (!ok(t) || !ok(t = ptr_at(t, 0)) || !ok(t = ptr_at(t, 0xf8)) || !ptr_at(t, 0x20) || !ok4(data = ptr_at(t, 0x28))
        || course >= u16_at(t, 0x32) || col >= u16_at(t, 0x30)) {
        b->map_skip = 4;
        return;
    }
    e = data + (course * 11 + col) * 0x14;
    for (uint32_t i = 0; i < 5; ++i) {
        b->place[i] = u32_at(e, 4 * i);
        put_u32(self, 0x338 + 4 * i, b->place[i]);
    }
    b->last_col = col;
    b->map_skip = 0;
    b->placed++;
}
