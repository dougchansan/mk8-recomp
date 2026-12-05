/* SPDX-License-Identifier: MIT */
/* V3-dialog-layer: the system dialog page draws above the page that opened it when that page is on a mod layer (static
 * research quitdlg, private notes). Linked after every other object so that no earlier text entry, data or BSS symbol
 * moves; the stub is in v3_dialog_layer.S.
 *
 * Why (static, v4.0.0). The dialog page (cm_Page_Dialog, system page 7, vptr main+0x12723E0) is registered on layer 12
 * (2D Front). Pages draw per layer, in layer id order (the page draw 0x8CE104 draws the active pages whose layer byte
 * [page + 0xDC] equals the layer being drawn). The mod registers the race pause page 0x6F (and 0x69, 0x70, 0x72, 0x76) on
 * V3-view78's full-screen 2D layer 16, at every player count, so a dialog opened by the pause page's Quit draws under the
 * pause page's buttons, and at seven or eight players also under the views of layers 14 and 15.
 *
 * What it does.
 *  - Layer 18 ("2D Sub5"): a second full-screen 2D layer built exactly as V3-view78 builds layer 16 (allocated from
 *    LayerHeap, the 2D layer ctor 0x3C84C4, registered by 0x678120 at id 18, [+0x83] = 0, 0x3C88C4(layer, 0x2D), 2D
 *    Front's camera and projection, active and visible). The link wraps V3-view78's mk8_v3e_layers (the unchanged RLM init
 *    stub at 0x3CBA4C calls __wrap_mk8_v3e_layers): V3-view78 runs first, then layer 18 is built when its slot is free.
 *    The layer table has 0x20 slots and its scan draws every slot by id, so 18 draws after 14, 15, 16 and 17 (2D Overlay).
 *    Nothing else is registered on 18.
 *  - 0x49D418 (new BL record; the dialog page open 0x49D404 calls a getter there whose result it does not use): for the
 *    dialog class only, the requester page [dlg + 0x1D0] is looked up (0x8CF600); the dialog goes to layer 18 when the
 *    requester's layer is 13..0xFE, layer 18 is built and the switch is clear, else back to 12 (every dialog opened by a
 *    native menu page on 10 or 12 stays on 12). The runtime layer setter 0x7360A8 is called only when [dlg + 0xDC]
 *    differs. Then the stub tail-branches to the native getter.
 *
 * Switch (BSS): mk8_v3dl_off (1 = every dialog open puts the dialog back on 12; layer 18 is still built). Compiled with
 * -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3DL_MAGIC UINT64_C(0x4d4b385633444c31) /* "MK8V3DL1" */
#define DIALOG_VPTR UINT64_C(0x12723e0)         /* cm_Page_Dialog, system page 7 */
#define LAYER_ID 18u
#define FRONT_ID 12u

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t last_want;         /* 0x0C the layer chosen at the latest dialog open (12 or 18) */
    uint64_t layer;             /* 0x10 the layer of id 18 built by this module (0: none yet) */
    uint32_t creates;           /* 0x18 layers built */
    uint32_t create_fail;       /* 0x1C latest refusal: 1 table/args, 2 slot taken, 3 2D Front unusable, 4 allocation */
    uint64_t opens;             /* 0x20 dialog opens seen (dialog class) */
    uint64_t raised;            /* 0x28 dialog moved to 18 */
    uint64_t lowered;           /* 0x30 dialog moved to another layer (12) */
    uint64_t kept;              /* 0x38 dialog already on the chosen layer */
    int32_t last_req;           /* 0x40 requester page id [dlg + 0x1D0] at the latest open */
    uint32_t last_req_layer;    /* 0x44 its layer byte (0xFFFFFFFF: no requester page) */
    uint64_t name;              /* 0x48 "2D Sub5" */
} mk8_v3dl_block;
_Static_assert(sizeof(mk8_v3dl_block) == 0x50, "mk8_v3dl size");

EXPORT mk8_v3dl_block mk8_v3dl;   /* BSS: magic and version are set by the first helper call */
EXPORT volatile uint32_t mk8_v3dl_off;

extern void __real_mk8_v3e_layers(uintptr_t rlm, uintptr_t heap, uintptr_t lt, uintptr_t ss_base)
    __attribute__((visibility("hidden")));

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

static mk8_v3dl_block *block(void) {
    mk8_v3dl_block *b = &mk8_v3dl;
    if (b->magic != V3DL_MAGIC) {
        b->magic = V3DL_MAGIC;
        b->version = 1;
    }
    return b;
}

/* Layer 18, built as V3-view78's create_2d builds layer 16 (see v3_view78.c). */
static void create_18(mk8_v3dl_block *b, uintptr_t heap, uintptr_t lt, uintptr_t ss_base) {
    uintptr_t arr, l12, layer, name[2];
    if (!ok(heap) || !ok(ss_base) || !ok(lt) || u32_at(lt, 0x40) <= LAYER_ID || !ok(arr = ptr_at(lt, 0x48))) {
        b->create_fail = 1;
        return;
    }
    if (ptr_at(arr, 8 * LAYER_ID)) {
        b->create_fail = 2;
        return;
    }
    if (!ok(l12 = ptr_at(arr, 8 * FRONT_ID)) || !ok(ptr_at(l12, 0x68)) || !ok(ptr_at(l12, 0x70))) {
        b->create_fail = 3;
        return;
    }
    b->name = opaque(UINT64_C(0x0035627553204432));                       /* "2D Sub5" */
    name[0] = ss_base + 0x10;
    name[1] = (uintptr_t)&b->name;
    layer = NATIVE(uintptr_t (*)(uint32_t, uintptr_t, uint32_t), 0x60b234)(0x1678, heap, 8);
    if (!ok(layer)) {
        b->create_fail = 4;
        return;
    }
    NATIVE(void (*)(uintptr_t), 0x3c84c4)(layer);                    /* the 2D layer */
    NATIVE(void (*)(uintptr_t, uintptr_t, uint32_t, uintptr_t *, uint32_t, uintptr_t), 0x678120)(lt, layer, LAYER_ID, name, 0, heap);
    put_u64(layer, 0x70, ptr_at(l12, 0x70));
    put_u64(layer, 0x68, ptr_at(l12, 0x68));
    *(volatile uint8_t *)(layer + 0x83) = 0;
    NATIVE(void (*)(uintptr_t, uint32_t), 0x3c88c4)(layer, 0x2d);
    NATIVE(void (*)(uintptr_t, uint32_t), 0x6757d0)(layer, 1);        /* active */
    NATIVE(void (*)(uintptr_t, uint32_t), 0x675834)(layer, 1);        /* visible */
    b->layer = layer;
    b->creates++;
}

/* The RLM init stub's helper call (0x3CBA4C), wrapped: V3-view78 first, then layer 18. */
EXPORT void __wrap_mk8_v3e_layers(uintptr_t rlm, uintptr_t heap, uintptr_t lt, uintptr_t ss_base) {
    __real_mk8_v3e_layers(rlm, heap, lt, ss_base);
    create_18(block(), heap, lt, ss_base);
}

/* Layer 18 as this module built it, still registered in its slot with its id; else 0. */
static uintptr_t own_layer(mk8_v3dl_block *b) {
    uintptr_t lt = ptr_at(main_base(), 0x12fb5e0), arr, d = b->layer, l12;
    lt = ok(lt) ? ptr_at(lt, 0) : 0;
    if (!ok(d) || !ok(lt) || u32_at(lt, 0x40) <= LAYER_ID || !ok(arr = ptr_at(lt, 0x48)) || ptr_at(arr, 8 * LAYER_ID) != d
        || u32_at(d, 0x84) != LAYER_ID || !ok(l12 = ptr_at(arr, 8 * FRONT_ID)) || ptr_at(d, 0) != ptr_at(l12, 0)) {
        return 0;
    }
    return d;
}

/* The layer the dialog belongs on: 18 when its requester page is on a mod layer (13..0xFE) and layer 18 is live, else 12. */
static uint32_t wanted(mk8_v3dl_block *b, uintptr_t dlg) {
    int32_t req = (int32_t)u32_at(dlg, 0x1d0);
    uintptr_t rp;
    uint32_t layer;
    b->last_req = req;
    b->last_req_layer = 0xffffffffu;
    if (mk8_v3dl_off || req < 0 || !own_layer(b)) {
        return FRONT_ID;
    }
    rp = NATIVE(uintptr_t (*)(int32_t *), 0x8cf600)(&req);
    if (!ok(rp)) {
        return FRONT_ID;
    }
    layer = u8_at(rp, 0xdc);
    b->last_req_layer = layer;
    return layer - 13u <= 0xfeu - 13u ? LAYER_ID : FRONT_ID;
}

/* 0x49D418 (x0 = the page being opened). */
EXPORT void mk8_v3dl_open(uintptr_t dlg) {
    mk8_v3dl_block *b;
    uint32_t want;
    if (!ok(dlg) || ptr_at(dlg, 0) != main_base() + DIALOG_VPTR) {
        return;
    }
    b = block();
    b->opens++;
    want = wanted(b, dlg);
    b->last_want = want;
    if (u8_at(dlg, 0xdc) == want) {
        b->kept++;
        return;
    }
    NATIVE(void (*)(uintptr_t, uint32_t), 0x7360a8)(dlg, want);
    if (want == LAYER_ID) {
        b->raised++;
    } else {
        b->lowered++;
    }
}
