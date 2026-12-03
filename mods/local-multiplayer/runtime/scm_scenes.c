// SPDX-License-Identifier: MIT
/* SCM: the 5..8 player character-select scenes built the way the Switch 2 build builds them. Linked after every other object,
 * so every earlier text entry keeps its module offset.
 *
 * Why. Every character-select scene object is built once, at boot, by the bulk registrar (0x4044FC: 0x8C41C4(owner, &id, seq)
 * -> 0x7369BC -> the registry slot 0x8CD0B8, which runs the factory [reg + 8 + 8 id], stores the self id at [scene + 0xE8] in
 * 0x8CA9FC and files the scene under that id); the selectors later fetch the page by id. v4.0.0 has one Multi set (Lyt
 * 0x16, Chara 0x2E, Parts 0x31) for two to four players. Switch 2 registers separate M6/M8 scenes (Lyt_CharaPartsM6/M8 with the
 * _6pl/_8pl layouts, CharaM6/M8 with N = 6/8, PartsM6/M8 with N = 6/8 whose init 0x571140 looks up Lyt M6, BgM4 and CharaM6)
 * and its selectors answer them for five to eight players. Earlier packages widened the one M4 set by R instead, but R is 1 when
 * the pages are built, so the M4 page stayed four wide (and P5's hover crashed, now guarded by CS2-G).
 *
 * What it does (MEASURED in the v4.0.0 listing unless marked):
 *   registration  0x404C04 (after CharaList3, before Chara S 0x2C) registers Lyt M6/M8 (0x8C/0x8D, the native Lyt factory
 *                 0x408E00) and Chara M6/M8 (0x8E/0x8F); 0x404DE4 (after Parts M4 0x31) registers Parts M6/M8 (0x90/0x91).
 *                 The registry clamps ids >= 0x88 to slot 0; the factory-select hook (0x8CD100) serves 0x88..0x93 from
 *                 mk8_fake_ui_table. The CharaList4..7 registrations (0x88..0x8B) run first, unchanged.
 *   Chara M6/M8   0xB88 bytes (the Switch 2 class size; the 0xA28 class plus the 0x40 sidecar the earlier packages give every
 *                 Chara scene, plus room), the M4 constructor 0x4BCAE0, then N [+0x8C0] = 6 / 8. The object keeps the native
 *                 CharaM4 vptr so every module path that recognises the character-select scene by vptr (C7-S1, C8, S2, C6)
 *                 serves it. Its init 0x4BCB18 looks up the Lyt by the literal the native instruction at 0x4BCB2C, which a record
 *                 answers with 0x8C/0x8D for these two objects (identity, not N) and 0x16 otherwise.
 *   Parts M6/M8   0x4C0 bytes, the M4 constructor 0x4C4A08, N [+0x39C] = 6 / 8, then the module's copy of the PartsM4 vtable
 *                 whose init slot (+0x248, natively 0x4C4B18) is mk8_scm_parts_init: Lyt 0x8C/0x8D -> +0x3A8, BgM4 0x19 ->
 *                 +0x3B0, Chara 0x8E/0x8F -> +0x3B8, each through 0x8CF600 and the class check the native init does, then the
 *                 shared init 0x4BFC64, as the Switch 2 init 0x571140 does.
 *   selectors     the four Chara and three Parts selectors (mode == 2 ? M2 : M4) answer 0x8E/0x90 for R 5..6 and 0x8F/0x91
 *                 for R 7..8 in place of the M4 id; R <= 4 (and no owner, R > 8) is the native answer.
 *   id ranges     fourteen `sub wD, wS, #0x2F / #0x2C` of the transition id ([[scene + 0x160/0x168] + 8], the page this one
 *                 came from) see 0x8E/0x8F as 0x2E and 0x90/0x91 as 0x31; the Lyt loader 0x4BE764 sees 0x8C/0x8D as 0x16.
 *   CS2           the picker and count helpers are wrapped (--wrap): the layout and N follow the Lyt scene id (0x8C -> _6pl /
 *                 6, 0x8D -> _8pl / 8), so the M4 Lyt is always native and the M6/M8 Lyt pages load their layouts at boot.
 *
 * Not done here (see the report): the Parts per-player array [+0x460] stays four wide; every native reader clamps p >= 4 to
 * slot 0 (`cmp xP, #4; csel xP, xP, xzr, lo`), so no index reaches the fields at 0x480..0x49F; the 0x20 bytes at 0x4A0 are
 * reserved, zeroed, for a later redirect. N = 6/8 on the 0xA28 Chara class makes native loops over N alias players 5..8 onto
 * player 1's four-wide arrays; mk8_scm_n_native = 1 makes every selector answer write N = 4 into the chosen object instead.
 *
 * Compiled with -mgeneral-regs-only; the stubs of scm_hooks.S keep every register but their result, and NZCV. */
#include <stddef.h>
#include <stdint.h>
#include "scm_layout.h"

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define SCM_MAGIC UINT64_C(0x4d4b3853434d3638) /* "MK8SCM68" */
#define NONE 0xffffffffu

/* main-relative natives */
#define REGISTER_PAGE 0x8c41c4u       /* (owner, &id, seq) */
#define UI_TABLE 0x8cd170u            /* () -> the registrar's factory table */
#define REGISTRY 0x8ce1a0u            /* () -> the scene registry */
#define REGISTRY_LOOKUP 0x8cd5fcu     /* (registry, &id) -> scene or 0 */
#define PAGE_LOOKUP 0x8cf600u         /* (&id) -> scene or 0 (the module's mk8_get_ui_page behind the record) */
#define OP_NEW 0x60afecu              /* (size) -> memory on the current heap */
#define LYT_FACTORY 0x408e00u         /* the shared Lyt_CharaParts factory: 0x200 bytes, ctor 0x4BE724 */
#define CHARA_M4_CTOR 0x4bcae0u
#define PARTS_M4_CTOR 0x4c4a08u
#define PARTS_M4_INIT 0x4c4b18u
#define PARTS_INIT_TAIL 0x4bfc64u     /* the shared tail of the Parts inits */
#define GUARD_ACQUIRE 0xb52720u
#define GUARD_RELEASE 0xb52730u
#define PARTS_VT_GOT 0x130a448u       /* [GOT] = the PartsM4 vtable object (offset-to-top, typeinfo, 93 slots) */
#define CLASS_TOKEN_SRC_GOT 0x1307060u
#define LYT_GUARD_GOT 0x1309d00u
#define LYT_TOKEN_GOT 0x1309d08u
#define BG_GUARD_GOT 0x130a348u
#define BG_TOKEN_GOT 0x130a350u
#define CHARA_GUARD_GOT 0x130a310u
#define CHARA_TOKEN_GOT 0x130a318u

#define CHARA_SIZE 0xb88u
#define CHARA_ZERO_FROM 0xa68u        /* 0xA28..0xA68 is zeroed by mk8_hook_chara_init in the base constructor */
#define CHARA_N 0x8c0u
#define PARTS_SIZE 0x4c0u
#define PARTS_ZERO_FROM 0x4a0u
#define PARTS_N 0x39cu
#define PARTS_VT_WORDS 95u            /* 2 header words + 93 slots (0x127A0F0..0x127A3E8) */
#define PARTS_VT_INIT 75u             /* word index of the init slot: 0x127A348 - 0x127A0F0 = 0x258 */
#define ID_BGM4 0x19u
#define ID_LYT_M4 0x16u
#define ID_CHARA_M4 0x2eu
#define ID_PARTS_M4 0x31u

typedef struct {
    uint64_t magic;               /* 0x000 */
    uint32_t version;             /* 0x008 */
    uint32_t n_native;            /* 0x00C mk8_scm_n_native at the latest rewritten selector answer */
    uint64_t reg_calls[2];        /* 0x010 registration hooks 0x404C04, 0x404DE4 */
    uint64_t reg_last_owner;      /* 0x020 */
    uint32_t reg_ok_mask;         /* 0x028 bit k: the registry holds scene k (id 0x8C + k) after its registration */
    uint32_t alloc_fail_mask;     /* 0x02C bit k: factory k got no memory */
    uint64_t obj[MK8_SCM_SCENES]; /* 0x030 the scene objects (factories for 2..5, the registry for 0..1) */
    uint32_t factory_calls[MK8_SCM_SCENES]; /* 0x060 (0..1 stay 0: the native Lyt factory) */
    uint32_t n_set[4];            /* 0x078 N the factories wrote: Chara M6, M8, Parts M6, M8 */
    uint32_t sel_last_r;          /* 0x088 R at the latest selector call (0xFFFFFFFF: no owner) */
    uint32_t vt_clone_words;      /* 0x08C words in the Parts vtable copy (0: not made, the object kept the native vptr) */
    uint64_t vt_parts_native;     /* 0x090 the native PartsM4 vptr */
    uint64_t vt_parts_clone;      /* 0x098 the module vptr */
    uint64_t init_calls[2];       /* 0x0A0 mk8_scm_parts_init for Parts M6, M8 */
    uint64_t init_lyt[2];         /* 0x0B0 what the init stored at +0x3A8 */
    uint64_t init_bg[2];          /* 0x0C0 ... +0x3B0 */
    uint64_t init_chara[2];       /* 0x0D0 ... +0x3B8 */
    uint64_t init_foreign;        /* 0x0E0 the clone's init on another object: ran the native init */
    uint64_t lyt_id_calls[3];     /* 0x0E8 the CharaM4 init's Lyt id (0x4BCB2C) by answer: 0x16, 0x8C, 0x8D */
    uint64_t sel_calls[MK8_SCM_SEL_SITES];   /* 0x100 */
    uint64_t sel_fake[MK8_SCM_SEL_SITES];    /* 0x138 answers rewritten to an M6/M8 id */
    uint32_t sel_last[MK8_SCM_SEL_SITES];    /* 0x170 the latest answer */
    uint32_t n_writes;            /* 0x18C N stores made by rewritten selector answers */
    uint64_t range_calls[MK8_SCM_RANGE_SITES];    /* 0x190 */
    uint64_t range_rewrites[MK8_SCM_RANGE_SITES]; /* 0x208 calls that saw an M6/M8 id */
    uint32_t range_last_id;       /* 0x280 the latest rewritten id */
    uint32_t range_last_site;     /* 0x284 */
    uint64_t cs2_pick[3];         /* 0x288 the wrapped CS2 picker by answer: native, _6pl, _8pl */
    uint64_t cs2_count[3];        /* 0x2A0 the wrapped CS2 count by answer: 4, 6, 8 */
    uint32_t cs2_last_id;         /* 0x2B8 the latest Lyt self id */
    uint32_t cs2_last_n;          /* 0x2BC */
} mk8_scm_block;

_Static_assert(sizeof(mk8_scm_block) == MK8_SCM_BLOCK_SIZE, "scm block size");
_Static_assert(offsetof(mk8_scm_block, obj) == 0x30, "scm obj");
_Static_assert(offsetof(mk8_scm_block, sel_calls) == 0x100, "scm sel_calls");
_Static_assert(offsetof(mk8_scm_block, range_calls) == 0x190, "scm range_calls");
_Static_assert(offsetof(mk8_scm_block, cs2_last_n) == 0x2BC, "scm last field");

EXPORT mk8_scm_block mk8_scm;
/* 1: the factories (if poked before boot) and every rewritten selector answer store N = 4 in the Chara/Parts M6/M8 object
 * (the four-wide arrays are never aliased by a native loop over N); 0 (default): N = 6 / 8 as on Switch 2. BSS. */
EXPORT volatile uint32_t mk8_scm_n_native;
/* The module copy of the PartsM4 vtable object; the vptr is &mk8_scm_parts_vt[2]. */
EXPORT uint64_t mk8_scm_parts_vt[PARTS_VT_WORDS];

#define CF(f) (uint32_t)offsetof(mk8_scm_block, f)
EXPORT const uint32_t mk8_scm_layout[MK8_SCM_LAYOUT_WORDS] = {
    MK8_SCM_VERSION, (uint32_t)sizeof(mk8_scm_block),
    CF(magic), CF(version), CF(n_native), CF(reg_calls), CF(reg_last_owner), CF(reg_ok_mask), CF(alloc_fail_mask), CF(obj),
    CF(factory_calls), CF(n_set), CF(sel_last_r), CF(vt_clone_words), CF(vt_parts_native), CF(vt_parts_clone),
    CF(init_calls), CF(init_lyt), CF(init_bg), CF(init_chara), CF(init_foreign), CF(lyt_id_calls), CF(sel_calls),
    CF(sel_fake), CF(sel_last), CF(n_writes), CF(range_calls), CF(range_rewrites), CF(range_last_id), CF(range_last_site),
    CF(cs2_pick), CF(cs2_count), CF(cs2_last_id), CF(cs2_last_n),
};

static const char layout_6pl[] = "mn_Page_Lyt_CharaParts_6pl";
static const char layout_8pl[] = "mn_Page_Lyt_CharaParts_8pl";

extern volatile uintptr_t mk8_global_owner;
extern uint8_t mk8_fake_ui_table[0x4a8];
/* hidden: with -fno-plt a default-visibility external call would go through a GOT slot, which nothing relocates here */
extern void *mk8_register_extra_chara(void *owner, uint32_t sequence_type) __attribute__((visibility("hidden")));

static inline int ok(uintptr_t address) {
    return address && !(address & 7) && address < (UINT64_C(1) << 40);
}

static inline uint32_t u32_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uint32_t *)(base + offset);
}

static inline uintptr_t ptr_at(uintptr_t base, uint32_t offset) {
    return *(const volatile uintptr_t *)(base + offset);
}

static inline void put_u32(uintptr_t base, uint32_t offset, uint32_t value) {
    *(volatile uint32_t *)(base + offset) = value;
}

static inline void put_ptr(uintptr_t base, uint32_t offset, uintptr_t value) {
    *(volatile uintptr_t *)(base + offset) = value;
}

static inline uintptr_t main_base(void) {
    uintptr_t guest_base;
    __asm__ volatile("adr %0, _start" : "=r"(guest_base));
    return guest_base - MAIN_TO_GUEST_STRIDE;
}

#define NATIVE(type, offset) ((type)(main_base() + (offset)))

static mk8_scm_block *block(void) {
    mk8_scm_block *b = &mk8_scm;
    if (b->magic != SCM_MAGIC) {
        b->version = MK8_SCM_VERSION;
        b->magic = SCM_MAGIC;
    }
    return b;
}

static uint32_t owner_r(void) {
    uintptr_t owner = mk8_global_owner;
    return ok(owner) ? u32_at(owner, 0x1fa4) : NONE;
}

static void zero(uintptr_t base, uint32_t from, uint32_t to) {
    for (uint32_t offset = from; offset < to; offset += 8) {
        put_ptr(base, offset, 0);
    }
}

/* ---- factories (called by the registry slot 0x8CD0B8 through mk8_fake_ui_table; no arguments) ------------------------- */

static uintptr_t make_chara(uint32_t k, uint32_t n) {
    mk8_scm_block *b = block();
    uintptr_t self = NATIVE(uintptr_t (*)(uint32_t), OP_NEW)(CHARA_SIZE);
    b->factory_calls[k]++;
    if (!self) {
        b->alloc_fail_mask |= 1u << k;
        return 0;
    }
    zero(self, CHARA_ZERO_FROM, CHARA_SIZE);
    NATIVE(void (*)(uintptr_t), CHARA_M4_CTOR)(self);
    n = mk8_scm_n_native ? 4 : n;
    put_u32(self, CHARA_N, n);
    b->n_set[k - MK8_SCM_CHARA6] = n;
    b->obj[k] = self;
    return self;
}

/* The module copy of the PartsM4 vtable with the init slot replaced; 0 when the native table is not the one measured. */
static uintptr_t parts_vptr(mk8_scm_block *b) {
    extern void mk8_scm_parts_init(uintptr_t self);
    uintptr_t base = main_base(), native = ptr_at(base + PARTS_VT_GOT, 0);
    if (!b->vt_clone_words) {
        if (!ok(native) || ptr_at(native, 8 * PARTS_VT_INIT) != base + PARTS_M4_INIT) {
            return 0;
        }
        for (uint32_t i = 0; i < PARTS_VT_WORDS; ++i) {
            mk8_scm_parts_vt[i] = ptr_at(native, 8 * i);
        }
        mk8_scm_parts_vt[PARTS_VT_INIT] = (uint64_t)(uintptr_t)mk8_scm_parts_init;
        b->vt_parts_native = native + 0x10;
        b->vt_parts_clone = (uintptr_t)&mk8_scm_parts_vt[2];
        b->vt_clone_words = PARTS_VT_WORDS;
    }
    return (uintptr_t)&mk8_scm_parts_vt[2];
}

static uintptr_t make_parts(uint32_t k, uint32_t n) {
    mk8_scm_block *b = block();
    uintptr_t self = NATIVE(uintptr_t (*)(uint32_t), OP_NEW)(PARTS_SIZE), vptr;
    b->factory_calls[k]++;
    if (!self) {
        b->alloc_fail_mask |= 1u << k;
        return 0;
    }
    NATIVE(void (*)(uintptr_t), PARTS_M4_CTOR)(self);
    zero(self, PARTS_ZERO_FROM, PARTS_SIZE);
    n = mk8_scm_n_native ? 4 : n;
    put_u32(self, PARTS_N, n);
    b->n_set[k - MK8_SCM_CHARA6] = n;
    b->obj[k] = self;
    vptr = parts_vptr(b);
    if (vptr) {
        put_ptr(self, 0, vptr);
    }
    return self;
}

EXPORT uintptr_t mk8_scm_new_chara6(void) { return make_chara(MK8_SCM_CHARA6, 6); }
EXPORT uintptr_t mk8_scm_new_chara8(void) { return make_chara(MK8_SCM_CHARA8, 8); }
EXPORT uintptr_t mk8_scm_new_parts6(void) { return make_parts(MK8_SCM_PARTS6, 6); }
EXPORT uintptr_t mk8_scm_new_parts8(void) { return make_parts(MK8_SCM_PARTS8, 8); }

/* ---- registration (0x404C04, 0x404DE4: replaces the native instruction, whose result the registrar uses next) ------------------- */

static void register_scene(mk8_scm_block *b, uintptr_t owner, uint32_t k, uintptr_t factory, uint32_t seq) {
    uint32_t id = MK8_SCM_ID_BASE + k, slot = id - 0x88u, lookup_id = id;
    uintptr_t base = main_base(), scene;
    *(volatile uintptr_t *)(mk8_fake_ui_table + 8 + 8 * slot) = factory;
    *(volatile uintptr_t *)(mk8_fake_ui_table + 0x448 + 8 * slot) = owner;
    NATIVE(void (*)(uintptr_t, const uint32_t *, uint32_t), REGISTER_PAGE)(owner, &id, seq);
    scene = ((uintptr_t (*)(uintptr_t, const uint32_t *))(base + REGISTRY_LOOKUP))(
        ((uintptr_t (*)(void))(base + REGISTRY))(), &lookup_id);
    if (ok(scene)) {
        b->reg_ok_mask |= 1u << k;
        b->obj[k] = scene;
    }
}

EXPORT uintptr_t mk8_scm_register_a(void *owner, uint32_t seq) {
    mk8_scm_block *b = block();
    uintptr_t table = (uintptr_t)mk8_register_extra_chara(owner, seq), base = main_base();
    b->reg_calls[0]++;
    b->reg_last_owner = (uintptr_t)owner;
    if (!owner) {
        return table;
    }
    register_scene(b, (uintptr_t)owner, MK8_SCM_LYT6, base + LYT_FACTORY, seq);
    register_scene(b, (uintptr_t)owner, MK8_SCM_LYT8, base + LYT_FACTORY, seq);
    register_scene(b, (uintptr_t)owner, MK8_SCM_CHARA6, (uintptr_t)mk8_scm_new_chara6, seq);
    register_scene(b, (uintptr_t)owner, MK8_SCM_CHARA8, (uintptr_t)mk8_scm_new_chara8, seq);
    return NATIVE(uintptr_t (*)(void), UI_TABLE)();
}

EXPORT uintptr_t mk8_scm_register_b(void *owner, uint32_t seq) {
    mk8_scm_block *b = block();
    b->reg_calls[1]++;
    b->reg_last_owner = (uintptr_t)owner;
    if (owner) {
        register_scene(b, (uintptr_t)owner, MK8_SCM_PARTS6, (uintptr_t)mk8_scm_new_parts6, seq);
        register_scene(b, (uintptr_t)owner, MK8_SCM_PARTS8, (uintptr_t)mk8_scm_new_parts8, seq);
    }
    return NATIVE(uintptr_t (*)(void), UI_TABLE)();
}

/* ---- inits ------------------------------------------------------------------------------------------------------------ */

/* 0x8CF600(&id) and the class check of the native inits: the token behind the guard is [GOT 0x1307060] + 0x10 (set once
 * under 0xB52720/0xB52730), and the page is kept only when page->vt[2](page, token) & 1. */
static uintptr_t lookup_cast(uint32_t id, uint32_t guard_got, uint32_t token_got) {
    uintptr_t base = main_base(), page = NATIVE(uintptr_t (*)(const uint32_t *), PAGE_LOOKUP)(&id);
    uintptr_t guard = ptr_at(base + guard_got, 0), token = ptr_at(base + token_got, 0);
    if (!(__atomic_load_n((const uint8_t *)guard, __ATOMIC_ACQUIRE) & 1) &&
        NATIVE(uint32_t (*)(uintptr_t), GUARD_ACQUIRE)(guard)) {
        put_ptr(token, 0, ptr_at(base + CLASS_TOKEN_SRC_GOT, 0) + 0x10);
        NATIVE(void (*)(uintptr_t), GUARD_RELEASE)(guard);
    }
    if (!page) {
        return 0;
    }
    uint64_t (*is_kind)(uintptr_t, uintptr_t) = (uint64_t (*)(uintptr_t, uintptr_t))ptr_at(ptr_at(page, 0), 0x10);
    return (is_kind(page, token) & 1) ? page : 0;
}

/* The init slot of the Parts vtable copy (Switch 2 0x571140 for PartsM6/M8). */
EXPORT void mk8_scm_parts_init(uintptr_t self) {
    mk8_scm_block *b = block();
    uint32_t m = self == b->obj[MK8_SCM_PARTS6] ? 0 : self == b->obj[MK8_SCM_PARTS8] ? 1 : 2;
    uintptr_t lyt, bg, chara;
    if (m == 2) {
        b->init_foreign++;
        NATIVE(void (*)(uintptr_t), PARTS_M4_INIT)(self);
        return;
    }
    b->init_calls[m]++;
    lyt = lookup_cast(MK8_SCM_ID_BASE + MK8_SCM_LYT6 + m, LYT_GUARD_GOT, LYT_TOKEN_GOT);
    put_ptr(self, 0x3a8, lyt);
    bg = lookup_cast(ID_BGM4, BG_GUARD_GOT, BG_TOKEN_GOT);
    put_ptr(self, 0x3b0, bg);
    chara = lookup_cast(MK8_SCM_ID_BASE + MK8_SCM_CHARA6 + m, CHARA_GUARD_GOT, CHARA_TOKEN_GOT);
    put_ptr(self, 0x3b8, chara);
    b->init_lyt[m] = lyt;
    b->init_bg[m] = bg;
    b->init_chara[m] = chara;
    NATIVE(void (*)(uintptr_t), PARTS_INIT_TAIL)(self);
}

/* 0x4BCB2C, the native instruction in the CharaM4 init 0x4BCB18 (x19 = the scene): the Lyt id for this Chara object. */
EXPORT uint32_t mk8_scm_chara_lyt(uintptr_t self) {
    mk8_scm_block *b = block();
    uint32_t a = self == b->obj[MK8_SCM_CHARA6] ? MK8_SCM_ANSWER_M6 :
                 self == b->obj[MK8_SCM_CHARA8] ? MK8_SCM_ANSWER_M8 : MK8_SCM_ANSWER_NATIVE;
    b->lyt_id_calls[a]++;
    return a == MK8_SCM_ANSWER_NATIVE ? ID_LYT_M4 : MK8_SCM_ID_BASE + MK8_SCM_LYT6 + (a - 1);
}

/* ---- selectors and id ranges ------------------------------------------------------------------------------------------ */

/* site 0..3: a Chara selector (native answer 0x2D or 0x2E); 4..6: a Parts selector (0x30 or 0x31). */
EXPORT uint32_t mk8_scm_select(uint32_t native, uint32_t site) {
    mk8_scm_block *b = block();
    uint32_t r = owner_r(), out = native, chara = site < MK8_SCM_SEL_CHARA, k, n;
    if (site >= MK8_SCM_SEL_SITES) {
        return native;
    }
    b->sel_calls[site]++;
    b->sel_last_r = r;
    if (native == (chara ? ID_CHARA_M4 : ID_PARTS_M4) && r - 5u <= 3u) {
        k = (chara ? MK8_SCM_CHARA6 : MK8_SCM_PARTS6) + (r >= 7);
        if (ok(b->obj[k])) {
            out = MK8_SCM_ID_BASE + k;
            b->sel_fake[site]++;
            n = mk8_scm_n_native ? 4 : r >= 7 ? 8 : 6;
            b->n_native = mk8_scm_n_native;
            if (u32_at(b->obj[k], chara ? CHARA_N : PARTS_N) != n) {
                put_u32(b->obj[k], chara ? CHARA_N : PARTS_N, n);
                b->n_writes++;
            }
        }
    }
    b->sel_last[site] = out;
    return out;
}

/* The M4-class id of a registered M6/M8 id (0x8C/0x8D -> Lyt Multi 0x16, 0x8E/0x8F -> Chara M4 0x2E, 0x90/0x91 -> Parts M4
 * 0x31), else the id itself. */
static uint32_t m4_class(uint32_t id) {
    uint32_t k = id - MK8_SCM_ID_BASE;
    if (k >= MK8_SCM_SCENES) {
        return id;
    }
    return k < MK8_SCM_CHARA6 ? ID_LYT_M4 : k < MK8_SCM_PARTS6 ? ID_CHARA_M4 : ID_PARTS_M4;
}

/* `sub wD, wS, #base` with wS = id (base 0 for the Lyt loader's self id). */
EXPORT uint32_t mk8_scm_range(uint32_t id, uint32_t base, uint32_t site) {
    mk8_scm_block *b = block();
    uint32_t m = m4_class(id);
    if (site < MK8_SCM_RANGE_SITES) {
        b->range_calls[site]++;
        if (m != id) {
            b->range_rewrites[site]++;
            b->range_last_id = id;
            b->range_last_site = site;
        }
    }
    return m - base;
}

/* ---- CS2 re-gated on the Lyt scene id (link: --wrap=mk8_cs2_pick, --wrap=mk8_cs2_count) -------------------------------- */

static uint32_t lyt_answer(mk8_scm_block *b, uintptr_t scene) {
    uint32_t id = ok(scene) ? u32_at(scene, 0xe8) : NONE;
    b->cs2_last_id = id;
    return id == MK8_SCM_ID_BASE + MK8_SCM_LYT6 ? MK8_SCM_ANSWER_M6 :
           id == MK8_SCM_ID_BASE + MK8_SCM_LYT8 ? MK8_SCM_ANSWER_M8 : MK8_SCM_ANSWER_NATIVE;
}

/* 0x4BE6E8: _6pl / _8pl for the Lyt M6 / M8 scene, else 0 (the stub runs the native picker). */
EXPORT const char *__wrap_mk8_cs2_pick(void *scene) {
    mk8_scm_block *b = block();
    uint32_t a = lyt_answer(b, (uintptr_t)scene);
    b->cs2_pick[a]++;
    return a == MK8_SCM_ANSWER_M6 ? layout_6pl : a == MK8_SCM_ANSWER_M8 ? layout_8pl : 0;
}

/* 0x4BE8EC (the Multi branch of the loader): N = 6 / 8 for the Lyt M6 / M8 scene, else the native 4. */
EXPORT uint32_t __wrap_mk8_cs2_count(void *scene) {
    mk8_scm_block *b = block();
    uint32_t a = lyt_answer(b, (uintptr_t)scene), n = a == MK8_SCM_ANSWER_M6 ? 6 : a == MK8_SCM_ANSWER_M8 ? 8 : 4;
    b->cs2_count[a]++;
    b->cs2_last_n = n;
    return n;
}
