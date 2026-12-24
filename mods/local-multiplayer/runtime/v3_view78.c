/* SPDX-License-Identifier: MIT */
/* V3-view78: race views 7 and 8 (P7 and P8) on two extra race view layers, ids 14 and 15. Linked after every other object
 * so that no earlier text entry moves.
 *
 * Why (static, m5-v73 research). v4.0.0 draws at most six of the race's 3D views on its own layers (2..5, 11 and 0, the last
 * two through C12 V2.0 and V3-view6). The layer table is not full: its default config 0x676EB0 gives it 0x20 slots (LT +
 * 0x40), the RLM init 0x3CA1DC registers only ids 0..13, and the manager scan 0x6774E0 walks every slot, so ids 14..31
 * draw like the others. The Switch 2 build does the same with more layers ("3D Sub4".."3D Sub7" in its RLM init 0x4331D0)
 * in a table that is still 0x20 slots; no layer is drawn twice.
 *
 * What it does.
 *  - Once, at the RLM init (hook 0x3CBA4C, after the ThumbnailHeap store and before LayerHeap's adjust at 0x3CBAEC): for
 *    ids 14 and 15, exactly as the init builds 3D Extra at 0x3CA688..0x3CA6F0: 0x60B234(0x1090, LayerHeap, 8), the Layer3D
 *    constructor 0x69D770, then 0x678120(LT, layer, id, &name, display 0, LayerHeap) (the name a sead::SafeString on the
 *    stack: [GOT 0x12FAE28] + 0x10 and "3D Sub6" / "3D Sub7", kept in this module's BSS). The camera [D + 0x68] is a copy
 *    of the LookAtCamera RLM + 0x838 and the projection [D + 0x70] a copy of region r7 (RLM + 0x778), both in BSS; the layer
 *    is left inactive and hidden (0x6757D0(D, 0), 0x675834(D, 0)), as the init leaves 3D Extra. LayerHeap owns the layers,
 *    so they go with it.
 *  - Every frame of a seven- or eight-player race (V3-view6's wrapper calls mk8_v3e_frame after its own work, under the
 *    same guard: V2.0 on, RLM layout 2 at scale 1.0, or the pause 0.05 since m5-v88): layer 14 shows P7 in cell 7 (640, 0, 960, 360), and with eight
 *    players layer 15 shows P8 in cell 8 (960, 0, 1280, 360). Each is bound once to the race render owner (0x69DB80, the
 *    first free record: V2c makes one per human), gets its racer's camera block (V3-view5's chain, doUpdateMatrix
 *    0x62A094), region r7's data and the racer's field of view (0x62C45C), its cell and bounds A, layer 5's +0xDE4 bit 2,
 *    and the active then visible bits. In any other frame, and at every layout event (C12's hooks A/B, through V3-view6's
 *    geometry chain), a layer this module showed is hidden again.
 *
 * FP code (the field of view is a float argument), reached only from stubs on a call boundary; no literal constants.
 * Switch (BSS): mk8_v3e_off (1 = the layers are still built but never shown). */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3E_MAGIC UINT64_C(0x4d4b385633453738) /* "MK8V3E78" */
#define CAMERA_VT 0x12b0d40u                   /* sead::LookAtCamera vptr */
#define LAYER_VT 0x12b5fb8u                    /* race view layer class */
#define BLOCK_VT 0x11b9c50u                    /* a racer's camera block vptr */
#define BLOCK_OFF 0x300448u                    /* the block inside [racer + 0x48] */
#define FIRST_ID 14u

/* refusal reasons of the frame part (skips[] index) */
#define FS_OFF 0      /* the switch, or V2.0 off */
#define FS_RLM 1      /* RLM unusable, not the race layout, or [RLM + 0xBE0] neither 1.0 nor the pause 0.05 */
#define FS_HUMANS 2   /* not seven or eight kind-0 humans */
#define FS_LAYER 3    /* a layer missing or not one this module built */
#define FS_BIND 4     /* a layer still has no owner after the bind */
#define FS_BLOCK 5    /* the racer's camera block unreachable or not one */

typedef struct {
    uint64_t magic;          /* 0x000 */
    uint32_t version;        /* 0x008 */
    uint32_t last_skip;      /* 0x00C 1 + FS_* of the latest refusal (0: the latest call drew) */
    uint64_t creates;        /* 0x010 layers built */
    uint64_t layer[2];       /* 0x018 the layers of ids 14 and 15 */
    uint32_t create_fail;    /* 0x028 latest create refusal: 1 table, 2 slot taken, 3 allocation, 4 camera/region */
    uint32_t humans;         /* 0x02C at the latest frame call */
    uint64_t calls;          /* 0x030 frame calls */
    uint64_t frames[2];      /* 0x038 frames each layer drew its player */
    uint64_t skips[6];       /* 0x048 by FS_* */
    uint64_t binds;          /* 0x078 0x69DB80 calls */
    uint64_t hides;          /* 0x080 layers hidden again */
    int32_t slot[2];         /* 0x088 owner slots after the latest bind */
    uint32_t shown;          /* 0x090 bit k: layer 14 + k is shown by this module */
    uint32_t reserved;       /* 0x094 */
    uint64_t names[2];       /* 0x098 "3D Sub6", "3D Sub7" */
    uint64_t layer2d;        /* 0x0A8 the 2D layer of id 16 (P7 and P8's HUD pages, drawn after layers 14 and 15) */
    uint8_t camera[2][0x60]; /* 0x0B0 LookAtCamera copies */
    uint8_t region[2][0xC0]; /* 0x170 projection copies */
    uint64_t name2d;         /* 0x2F0 "2D Sub4" */
    uint64_t reserved2;      /* 0x2F8 */
} mk8_v3e_block;
_Static_assert(sizeof(mk8_v3e_block) == 0x300, "mk8_v3e size");

EXPORT mk8_v3e_block mk8_v3e __attribute__((aligned(16)));
EXPORT volatile uint32_t mk8_v3e_off;

/* hidden: with -fno-plt a default-visibility external reference would go through a GOT slot, which nothing relocates here */
extern volatile uint32_t mk8_c12_v2_on __attribute__((visibility("hidden")));
extern volatile uint32_t mk8_v3g_race_cam_off __attribute__((visibility("hidden")));
extern uint32_t mk8_v3_native_views_bound(uintptr_t, uintptr_t) __attribute__((visibility("hidden")));
extern uintptr_t mk8_v3_spectator_camera(uintptr_t, uint32_t, uint32_t, uintptr_t, float *) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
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

static inline void put_u64(uintptr_t base, uint32_t offset, uint64_t value) {
    *(volatile uint64_t *)(base + offset) = value;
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

static mk8_v3e_block *block(void) {
    mk8_v3e_block *b = &mk8_v3e;
    if (b->magic != V3E_MAGIC) {
        b->magic = V3E_MAGIC;
        b->version = 1;
    }
    return b;
}

/* The init's own steps for one layer (0x3CA688..0x3CA6F0); 0 when anything is refused. */
static uintptr_t create(mk8_v3e_block *b, uintptr_t rlm, uintptr_t heap, uintptr_t lt, uintptr_t ss_base, uint32_t k) {
    uintptr_t main = main_base(), arr, layer, cam = (uintptr_t)b->camera[k], reg = (uintptr_t)b->region[k];
    uintptr_t name[2];
    uint32_t id = FIRST_ID + k, off;
    if (!ok(lt) || u32_at(lt, 0x40) <= id || !ok(arr = ptr_at(lt, 0x48))) {
        b->create_fail = 1;
        return 0;
    }
    if (ptr_at(arr, 8 * id)) {
        b->create_fail = 2;
        return 0;
    }
    if (ptr_at(rlm + 0x838, 0) != main + CAMERA_VT || !ok(ptr_at(rlm + 0x778, 0))) {
        b->create_fail = 4;
        return 0;
    }
    for (off = 0; off < 0x60; off += 4) {
        put_u32(cam, off, u32_at(rlm + 0x838, off));                  /* a LookAtCamera like 3D Back's */
    }
    for (off = 0; off < 0xc0; off += 4) {
        put_u32(reg, off, u32_at(rlm + 0x778, off));                  /* a projection like 3D Extra's */
    }
    b->names[k] = opaque(k ? UINT64_C(0x0037627553204433) : UINT64_C(0x0036627553204433));   /* "3D Sub7" : "3D Sub6" */
    name[0] = ss_base + 0x10;
    name[1] = (uintptr_t)&b->names[k];
    layer = NATIVE(uintptr_t (*)(uint32_t, uintptr_t, uint32_t), 0x60b234)(0x1090, heap, 8);
    if (!ok(layer)) {
        b->create_fail = 3;
        return 0;
    }
    NATIVE(void (*)(uintptr_t), 0x69d770)(layer);                    /* Layer3D */
    NATIVE(void (*)(uintptr_t, uintptr_t, uint32_t, uintptr_t *, uint32_t, uintptr_t), 0x678120)(lt, layer, id, name, 0, heap);
    put_u64(layer, 0x68, cam);
    put_u64(layer, 0x70, reg);
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(layer, 0);        /* inactive */
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(layer, 0);        /* hidden */
    b->creates++;
    return layer;
}

static uintptr_t own_layer(uintptr_t main, uint32_t k);

/* Id 16: a full-screen 2D layer for P7 and P8's HUD pages (V3-hudp). The scan draws by id, so 2D Front (12), where P5 and
 * P6's HUD pages are, draws before layers 14 and 15 and P7 and P8's views would cover their HUDs; id 16 draws after them.
 * Built as the init builds 2D Front at 0x3CB594..0x3CB778 (0x60B234(0x1678, LayerHeap, 8), the 2D layer ctor 0x3C84C4,
 * 0x678120(LT, layer, id, &name, 0, LayerHeap), [+0x83] = 0, 0x3C88C4(layer, 0x2D)), but sharing 2D Front's camera and
 * projection (both full screen) instead of building its own; it is left active and visible (no page draws on it outside a
 * seven- or eight-player race). */
static void create_2d(mk8_v3e_block *b, uintptr_t heap, uintptr_t lt, uintptr_t ss_base) {
    uintptr_t arr, l12, layer, name[2];
    if (!ok(lt) || u32_at(lt, 0x40) <= 16 || !ok(arr = ptr_at(lt, 0x48)) || ptr_at(arr, 16 * 8) || !ok(l12 = ptr_at(arr, 12 * 8))
        || !ok(ptr_at(l12, 0x68)) || !ok(ptr_at(l12, 0x70))) {
        return;
    }
    name[0] = ss_base + 0x10;
    name[1] = (uintptr_t)&b->name2d;
    b->name2d = opaque(UINT64_C(0x0034627553204432));                     /* "2D Sub4" */
    layer = NATIVE(uintptr_t (*)(uint32_t, uintptr_t, uint32_t), 0x60b234)(0x1678, heap, 8);
    if (!ok(layer)) {
        return;
    }
    NATIVE(void (*)(uintptr_t), 0x3c84c4)(layer);                    /* the 2D layer */
    NATIVE(void (*)(uintptr_t, uintptr_t, uint32_t, uintptr_t *, uint32_t, uintptr_t), 0x678120)(lt, layer, 16, name, 0, heap);
    put_u64(layer, 0x70, ptr_at(l12, 0x70));
    put_u64(layer, 0x68, ptr_at(l12, 0x68));
    *(volatile uint8_t *)(layer + 0x83) = 0;
    NATIVE(void (*)(uintptr_t, uint32_t), 0x3c88c4)(layer, 0x2d);
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(layer, 1);        /* active */
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(layer, 1);        /* visible */
    b->layer2d = layer;
}

/* Hook 0x3CBA4C (the RLM init, LayerHeap still open). */
EXPORT void mk8_v3e_layers(uintptr_t rlm, uintptr_t heap, uintptr_t lt, uintptr_t ss_base) {
    mk8_v3e_block *b = block();
    uint32_t k;
    if (!ok(rlm) || !ok(heap) || !ok(ss_base)) {
        b->create_fail = 1;
        return;
    }
    for (k = 0; k < 2; ++k) {
        if (!own_layer(main_base(), k)) {   /* first init, or a new LayerHeap whose teardown cleared the old slot */
            b->shown &= ~(1u << k);
            b->layer[k] = create(b, rlm, heap, lt, ss_base, k);
        }
    }
    create_2d(b, heap, lt, ss_base);
}

/* Layer 14 + k as this module built it, still registered in its slot; else 0. */
static uintptr_t own_layer(uintptr_t main, uint32_t k) {
    uintptr_t lt = ptr_at(main, 0x12fb5e0), arr, d = mk8_v3e.layer[k];
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(d) || !ok(lt) || u32_at(lt, 0x40) <= FIRST_ID + k || !ok(arr = ptr_at(lt, 0x48)) || ptr_at(arr, 8 * (FIRST_ID + k)) != d
        || ptr_at(d, 0) != main + LAYER_VT || u32_at(d, 0x84) != FIRST_ID + k) {
        return 0;
    }
    return d;
}

/* Hides layer 14 + k if this module showed it (inactive, then hidden, as 0x3CCD98 orders it for full-screen layers). */
static void hide(mk8_v3e_block *b, uintptr_t main, uint32_t k) {
    uintptr_t d;
    if (!(b->shown & (1u << k))) {
        return;
    }
    b->shown &= ~(1u << k);
    if (!(d = own_layer(main, k))) {
        return;
    }
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(d, 0);
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(d, 0);
    b->hides++;
}

/* Both layers; also called by V3-view6's geometry chain at every layout event. */
EXPORT void mk8_v3e_hide(void) {
    mk8_v3e_block *b = block();
    hide(b, main_base(), 0);
    hide(b, main_base(), 1);
}

static void skip(mk8_v3e_block *b, uint32_t reason) {
    b->skips[reason]++;
    b->last_skip = reason + 1;
    mk8_v3e_hide();
}

/* A refusal for one layer hides only that one. */
static void skip_one(mk8_v3e_block *b, uintptr_t main, uint32_t reason, uint32_t k) {
    b->skips[reason]++;
    b->last_skip = reason + 1;
    hide(b, main, k);
}

/* Racer i's camera block (V3-view5's chain); 0 when any link fails. */
#include "v3_rear_camera.h"

static uintptr_t camera_block(uintptr_t r, uint32_t i) {
    uintptr_t x = ok(r) ? ptr_at(r, 0x20) : 0, y, tbl, racer, q;
    if (!ok(x) || !ok(x = ptr_at(x, 8)) || !(u8_at(x, 0x180) & 4) || !ok(y = ptr_at(x, 0x1b0)) || !ok(tbl = ptr_at(y, 0x238))
        || !ok(racer = ptr_at(tbl, 0x50 + 8 * i)) || !ok(q = ptr_at(racer, 0x48))) {
        return 0;
    }
    return q + BLOCK_OFF;
}

/* One layer: P(7 + k) in cell 7 + k. */
static void view(mk8_v3e_block *b, uintptr_t main, uintptr_t rlm, uintptr_t r, uintptr_t owner, uintptr_t layers, uint32_t k, uint32_t spectator) {
    uintptr_t d = own_layer(main, k), blk, cam, reg;
    const uintptr_t d5 = ptr_at(layers, 8 * 5);
    uint32_t i, type;
    float fov;
    if (!d) {
        skip_one(b, main, FS_LAYER, k);
        return;
    }
    if (!ptr_at(d, 0x1020) && mk8_v3_native_views_bound(layers, owner)) {   /* after players 1 to 4: see v3_view6.c */
        NATIVE(void (*)(uintptr_t, uintptr_t), 0x69db80)(d, owner);   /* the first free record of the race render owner */
        b->binds++;
        b->slot[k] = (int8_t)u8_at(d, 0x1088);
    }
    if (!ptr_at(d, 0x1020)) {
        skip_one(b, main, FS_BIND, k);
        return;
    }
    reg = ptr_at(d, 0x70);
    if (spectator) {
        cam = mk8_v3_spectator_camera(r, 7, u32_at(rlm, 0xbe0) == 0x3f800000u, (uintptr_t)b->camera[k], &fov);
        if (!cam) {
            skip_one(b, main, FS_BLOCK, k);
            return;
        }
    } else {
        blk = camera_block(r, 6 + k);
        type = blk ? u32_at(blk, 8) : 0;
        if (!blk || ptr_at(blk, 0) != main + BLOCK_VT || type - 1u > 1u) {
            skip_one(b, main, FS_BLOCK, k);
            return;
        }
        blk = rear_camera_block(main, blk, 6 + k);
        fov = *(const volatile float *)(blk + 0x30);
        cam = (uintptr_t)b->camera[k];
        for (i = 0; i < 9; ++i) {
            put_u32(cam, 0x38 + 4 * i, u32_at(blk, 0xc + 4 * i));
        }
        NATIVE(void (*)(uintptr_t, uintptr_t), 0x62a094)(cam, cam + 8);
    }
    put_u64(d, 0x68, cam);
    for (i = 0x10; i < 0xc0; i += 4) {
        put_u32(reg, i, u32_at(rlm + 0x778, i));                       /* layer 11's region data (the 320 x 360 cell) */
    }
    if (fov > 0.0f) NATIVE(void (*)(uintptr_t, float), 0x62c45c)(reg, fov);
    *(volatile uint8_t *)(reg + 8) = 1;
    put_u32(d, 0x30, k ? 0x44700000u : 0x44200000u);                  /* cell 7 (640..960) or 8 (960..1280), y 0..360 */
    put_u32(d, 0x34, 0);
    put_u32(d, 0x38, k ? 0x44a00000u : 0x44700000u);
    put_u32(d, 0x3c, 0x43b40000u);
    for (i = 0; i < 0x10; i += 4) {
        put_u32(d, 0x50 + i, u32_at(d, 0x30 + i));                      /* bounds A = the rect */
    }
    put_u32(d, 0x60, u32_at(d, 0x40));
    put_u32(d, 0xde4, (u32_at(d, 0xde4) & ~4u) | (u32_at(d5, 0xde4) & 4u));
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(d, 1);              /* active */
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(d, 1);              /* visible */
    b->shown |= 1u << k;
    b->frames[k]++;
}

/* Every frame, from V3-view6's wrapper of V3-view5's camera helper (RLM, G). */
EXPORT void mk8_v3e_frame(uintptr_t rlm, uintptr_t g) {
    mk8_v3e_block *b = block();
    uintptr_t main = main_base(), r, p, lt, d5;
    uint32_t n;
    b->calls++;
    if (mk8_v3e_off || !mk8_c12_v2_on) {
        skip(b, FS_OFF);
        return;
    }
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm || u32_at(rlm, 0xbd8) != 2
        || (u32_at(rlm, 0xbe0) != 0x3f800000u && u32_at(rlm, 0xbe0) != 0x3d4ccccdu)) {  /* 1.0, or 0.05 while paused */
        skip(b, FS_RLM);
        return;
    }
    r = ptr_at(main, 0x12fc388);
    r = ok(r) ? ptr_at(r, 0) : 0;
    p = ok(r) ? ptr_at(r, 0x28) : 0;
    n = (ok(p) && ok(p = ptr_at(p, 0x248)) && ok(p = ptr_at(p, 0x10))) ? u32_at(p, 0x188) : 0xffffffffu;
    b->humans = n;
    if (n - 7u > 1u) {
        skip(b, FS_HUMANS);
        return;
    }
    lt = ptr_at(main, 0x12fb5e0);
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(lt) || !ok(p = ptr_at(lt, 0x48)) || !ok(d5 = ptr_at(p, 8 * 5)) || ptr_at(d5, 0) != main + LAYER_VT) {
        skip(b, FS_LAYER);
        return;
    }
    if (!(*(const volatile uint16_t *)(d5 + 0x78) & 1u)) {   /* native views hidden (quit teardown, see c12_view5.c): hide ours too */
        skip(b, FS_RLM);
        return;
    }
    b->last_skip = 0;
    view(b, main, rlm, r, ok(g) ? ptr_at(g, 0x298) : 0, p, 0, 0);
    if (n == 8 || !mk8_v3g_race_cam_off) {
        view(b, main, rlm, r, ok(g) ? ptr_at(g, 0x298) : 0, p, 1, n == 7);
    } else {
        hide(b, main, 1);
    }
}
