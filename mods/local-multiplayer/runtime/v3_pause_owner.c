/* SPDX-License-Identifier: MIT */
/* V3-pause-owner: players 5..8 pause a race with + and drive the Resume/Quit menu (static research pause58, private notes).
 * Linked after every other object so that no earlier text entry, data or BSS symbol moves; the stubs are in
 * v3_pause_owner.S.
 *
 * Why (static, v4.0.0): the race page (vptr main+0x1287160, subclass main+0x1287A48) asks its scene Hotkey at +0x2B8 for +
 * through Hotkey::UpdateAll 0x8C454C, which dispatches players 0..4 only, and player 4 reads the system descriptor (the
 * getter 0x8CF66C clamps); so P5..P8 never pause. If one did, the pause page open 0x53DF34 would store owner 4..7 in
 * [pp + 0x51C]: its owner loop (players 0..3) would give no menu child the owner's bit, place no cursor, and the event filter
 * 0x53E898 would accept only the owner's events, which no native loop produces (the cursor manager has four slots), a soft
 * lock.
 *
 * Stage 1 (P5..P8 pause; a proxy slot 0..3 owns the menu):
 *  A. __wrap_mk8_v3h_gate (the link wraps V3-hotkey's helper, called by the unchanged stub at 0x8C4648, player 5's scene
 *     gate): for the race page's own +0x2B8 Hotkey and n = 5..8 kind-0 humans, runs the gate 0x8CAB48 and Hotkey::Update
 *     0x8C4688 for players 6..n (q = 5..n-1) as UpdateAll does for 1..5, then V3-hotkey's helper as before.
 *  B. mk8_v3po_desc (stub mk8_hook_v3po_desc_hk, re-pointed BL at 0x8C46A8, which hands every other call to S2's stub):
 *     that Hotkey reads pad p + 1 (mk8_extended_get_handle(p)) for p = 4..n-1, not the system descriptor (p = 4) or player
 *     1's (p = 5..7, so P1's + never fires as P6..P8).
 *  C. 0x53E06C (mk8_hook_v3po_owner, the owner decrement of the pause open): an owner 4..7 is recorded as the real owner and
 *     the menu is given to the proxy slot k = owner & 3; any other owner clears the proxy.
 * Stage 2 (the real pauser drives the menu through slot k): while the proxy is active, player k's descriptor reads of the
 *  recorded pause page return the real owner's pad: the cursor poll 0x8C05F4 (new BL at 0x8C0660, scene = the page), the
 *  page's own Hotkey (page + 0x4E8, its close) and the Hotkeys/Buttons whose pane is one of the page's menu children
 *  ([pp + 0x1F0], count [pp + 0x1E8]; the guide panes are not in that list). Every other read is untouched.
 * Stage 2 dialog (static research quitdlg): the page's Quit opens the system page 7, cm_Page_Dialog (vptr main+0x12723E0),
 *  whose owner [dlg + 0x1E4] is the open's owner byte, i.e. slot k, and whose request holds the requester's page id
 *  [dlg + 0x1D0] and the page's own dialog key [dlg + 0x1E0] (the pause page's [pp + 0xE8] and [pp + 0x3D0]; the page's
 *  own result handler matches its dialog by exactly these two). While that dialog is up, slot k's reads of it return the
 *  real owner's pad: its cursor poll (scene = the dialog), its two window buttons [dlg + 0x15D0] / [dlg + 0x15D8] (pane
 *  = button + 0x30, [pane + 0x20] = the dialog) through the re-pointed Button/Hotkey reads, and its B cancel, a direct
 *  descriptor read in the dialog's input virtual (new BL at 0x49DE38, x19 = the dialog, w0 = its owner).
 *
 * Guards: mk8_v3po_off or mk8_v3w_off set: nothing is served and the owner hook records none. Stage 1 A/B need the race page
 * class, the exact Hotkey and n = 5..8; Stage 2 needs the proxy (only set by an owner 4..7, which needs scene bit 4 of the
 * race page, which needs five or more humans), n = 5..8 with real owner < n, and an object whose own back-pointer is the
 * recorded page (so the page is live when it is read), whose vptr must still be the one recorded at the open; a changed
 * vptr clears the proxy. The race page's own Hotkey pass clears the proxy once [race + 0x3F3] is no longer positive (resume
 * sets it negative); every Stage 2 match also requires the recorded race page to still be of the race class with
 * [race + 0x3F3] positive, and clears the proxy (counted in `gone`) when it is not, so a race left by Quit leaves no proxy.
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3PO_MAGIC UINT64_C(0x4d4b385633504f31) /* "MK8V3PO1" */
#define RACE_VPTR UINT64_C(0x1287160)
#define RACE_SUB_VPTR UINT64_C(0x1287a48)
#define DIALOG_VPTR UINT64_C(0x12723e0)   /* cm_Page_Dialog, system page 7 */

typedef struct {
    uint64_t magic;             /* 0x00 */
    uint32_t version;           /* 0x08 */
    uint32_t active;            /* 0x0C 1 while a pause by P5..P8 is proxied (written by the owner stub) */
    uint64_t page;              /* 0x10 the pause page recorded at the open */
    uint64_t page_vt;           /* 0x18 its vptr at the open */
    uint64_t race;              /* 0x20 the race page of that open */
    uint32_t real;              /* 0x28 the real owner, 4..7 (player 5..8) */
    uint32_t slot;              /* 0x2C the proxy slot k = real & 3 */
    uint32_t opens_proxy;       /* 0x30 opens with owner 4..7 */
    uint32_t opens_native;      /* 0x34 opens with any other owner (proxy cleared) */
    uint32_t clears;            /* 0x38 proxy cleared because [race + 0x3F3] was no longer positive */
    uint32_t stale;             /* 0x3C proxy cleared because the recorded page's vptr changed */
    uint32_t last_owner;        /* 0x40 owner byte at the latest open (0xFFFFFFFF: switched off) */
    uint32_t race_calls;        /* 0x44 race-page Hotkey passes served (n = 5..8) */
    uint64_t race_updates[4];   /* 0x48 Stage 1 A: Updates run for player 4 + i (i = 1..3; [0] stays 0) */
    uint64_t race_refused[4];   /* 0x68 ... skipped because the gate 0x8CAB48 refused */
    uint64_t race_desc[4];      /* 0x88 Stage 1 B: race Hotkey descriptor reads of player 4 + i given pad 5 + i */
    uint64_t poll_reroutes;     /* 0xA8 Stage 2: cursor poll reads of slot k given the real owner's pad */
    uint64_t hk_reroutes;       /* 0xB0 ... Hotkey reads (page + 0x4E8 or a menu child's pane) */
    uint64_t btn_reroutes;      /* 0xB8 ... Button reads (a menu child's pane) */
    uint64_t refused;           /* 0xC0 Stage 2 matches refused (n outside 5..8, real >= n or no descriptor) */
    uint64_t dlg_poll;          /* 0xC8 Stage 2 dialog: cursor poll reads of slot k on the pause page's dialog */
    uint64_t dlg_btn;           /* 0xD0 ... Button/Hotkey reads of its two window buttons */
    uint64_t dlg_b;             /* 0xD8 ... B cancel reads (0x49DE38) */
    uint32_t gone;              /* 0xE0 proxy cleared because the recorded race page was gone or no longer paused */
    uint32_t reserved;          /* 0xE4 */
} mk8_v3po_block;
_Static_assert(sizeof(mk8_v3po_block) == 0xE8, "mk8_v3po size");
_Static_assert(offsetof(mk8_v3po_block, active) == 0x0C, "mk8_v3po active (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, page) == 0x10, "mk8_v3po page (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, page_vt) == 0x18, "mk8_v3po page_vt (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, race) == 0x20, "mk8_v3po race (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, real) == 0x28, "mk8_v3po real (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, slot) == 0x2C, "mk8_v3po slot (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, opens_proxy) == 0x30, "mk8_v3po opens_proxy (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, opens_native) == 0x34, "mk8_v3po opens_native (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, last_owner) == 0x40, "mk8_v3po last_owner (owner stub)");
_Static_assert(offsetof(mk8_v3po_block, poll_reroutes) == 0xA8, "mk8_v3po poll_reroutes");
_Static_assert(offsetof(mk8_v3po_block, dlg_poll) == 0xC8 && offsetof(mk8_v3po_block, gone) == 0xE0, "mk8_v3po dialog");

EXPORT mk8_v3po_block mk8_v3po;   /* BSS: magic and version are set by the first C helper call */
EXPORT volatile uint32_t mk8_v3po_off;

extern volatile uint32_t mk8_v3w_off __attribute__((visibility("hidden")));
extern uint32_t mk8_v3w_humans(uintptr_t main) __attribute__((visibility("hidden")));
extern void *mk8_extended_get_handle(uint32_t player_index) __attribute__((visibility("hidden")));
extern uint32_t __real_mk8_v3h_gate(uintptr_t scene, uint32_t p, uintptr_t hk) __attribute__((visibility("hidden")));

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

static mk8_v3po_block *block(void) {
    mk8_v3po_block *b = &mk8_v3po;
    if (b->magic != V3PO_MAGIC) {
        b->magic = V3PO_MAGIC;
        b->version = 1;
    }
    return b;
}

static int switched_off(void) {
    return mk8_v3po_off || mk8_v3w_off;
}

/* n (5..8) kind-0 humans, else 0. */
static uint32_t humans(void) {
    uint32_t n = mk8_v3w_humans(main_base());
    return n - 5u <= 3u ? n : 0;
}

static int is_race_page(uintptr_t scene) {
    uintptr_t vt;
    if (!ok(scene)) {
        return 0;
    }
    vt = ptr_at(scene, 0);
    return vt == main_base() + RACE_VPTR || vt == main_base() + RACE_SUB_VPTR;
}

/* The race page's own + Hotkey (registered at page + 0x2B8, so [hk + 0x10] is the page). */
static int is_race_hotkey(uintptr_t scene, uintptr_t hk) {
    return ok(hk) && is_race_page(scene) && hk == scene + 0x2b8;
}

/* True when obj (a Hotkey or Button) belongs to one of the menu children of the recorded pause page: its pane [obj + 0x18]
 * is child + 0x30 for a child in [page + 0x1F0] (count [page + 0x1E8]). The pane's own scene [pane + 0x20] must be the page
 * first, so the page is live before its list is read. Guide panes are not in that list. */
static int is_menu_object(uintptr_t obj, uintptr_t page) {
    uintptr_t pane, list, child;
    int32_t count, i;
    if (!ok(obj) || !ok(pane = ptr_at(obj, 0x18)) || ptr_at(pane, 0x20) != page) {
        return 0;
    }
    count = (int32_t)u32_at(page, 0x1e8);
    list = ptr_at(page, 0x1f0);
    if (count <= 0 || count > 8 || !ok(list)) {
        return 0;
    }
    for (i = 0; i < count; ++i) {
        child = ptr_at(list, 8u * (uint32_t)i);
        if (ok(child) && child + 0x30 == pane) {
            return 1;
        }
    }
    return 0;
}

/* True when dlg is the dialog opened by the recorded pause page's Quit for slot k: the dialog class, owner [dlg + 0x1E4] =
 * slot, and the request that the page itself recognises ([dlg + 0x1D0] = [page + 0xE8], [dlg + 0x1E0] = [page + 0x3D0]).
 * The page must still hold its recorded vptr before its fields are read; a dialog of slot k whose page changed clears the
 * proxy (counted in `stale`). */
static int is_pause_dialog(mk8_v3po_block *b, uintptr_t dlg) {
    uintptr_t page = b->page;
    if (!ok(dlg) || !ok(page) || ptr_at(dlg, 0) != main_base() + DIALOG_VPTR || u32_at(dlg, 0x1e4) != b->slot) {
        return 0;
    }
    if (ptr_at(page, 0) != b->page_vt) {
        b->active = 0;
        b->stale++;
        return 0;
    }
    return u32_at(dlg, 0x1d0) == u32_at(page, 0xe8) && u32_at(dlg, 0x1e0) == u32_at(page, 0x3d0);
}

/* True when obj (a Button or a pane Hotkey) belongs to one of that dialog's two window buttons: its pane [obj + 0x18] is
 * [dlg + 0x15D0] + 0x30 or [dlg + 0x15D8] + 0x30, where dlg = [pane + 0x20]. */
static int is_dialog_object(mk8_v3po_block *b, uintptr_t obj) {
    uintptr_t pane, dlg, l, r;
    if (!ok(obj) || !ok(pane = ptr_at(obj, 0x18)) || !ok(dlg = ptr_at(pane, 0x20)) || !is_pause_dialog(b, dlg)) {
        return 0;
    }
    l = ptr_at(dlg, 0x15d0);
    r = ptr_at(dlg, 0x15d8);
    return (ok(l) && l + 0x30 == pane) || (ok(r) && r + 0x30 == pane);
}

/* The real owner's descriptor for a matched read of the (live) recorded page, or 0. */
static void *proxy_desc(mk8_v3po_block *b, uintptr_t page, uint64_t *counter) {
    uint32_t n = humans();
    void *desc;
    block();
    if (ptr_at(page, 0) != b->page_vt) {
        b->active = 0;
        b->stale++;
        return 0;
    }
    if (!is_race_page(b->race) || (int8_t)*(const volatile uint8_t *)(b->race + 0x3f3) <= 0) {
        b->active = 0;
        b->gone++;
        return 0;
    }
    if (!n || b->real >= n || b->real - 4u > 3u) {
        b->refused++;
        return 0;
    }
    desc = mk8_extended_get_handle(b->real);
    if (!desc) {
        b->refused++;
        return 0;
    }
    ++*counter;
    return desc;
}

/* 0x8C4648 through V3-hotkey's unchanged stub (x0 = the scene [hk + 0x10], w1 = 4, x2 = the Hotkey). */
EXPORT uint32_t __wrap_mk8_v3h_gate(uintptr_t scene, uint32_t p, uintptr_t hk) {
    mk8_v3po_block *b;
    uint32_t n, q;
    if (is_race_hotkey(scene, hk)) {
        b = block();
        if (b->active && scene == b->race && (int8_t)*(const volatile uint8_t *)(scene + 0x3f3) <= 0) {
            b->active = 0;
            b->clears++;
        }
        if (!switched_off() && (n = humans()) != 0) {
            b->race_calls++;
            for (q = 5; q < n; ++q) {
                if (NATIVE(uint32_t (*)(uintptr_t, uint32_t), 0x8cab48)(scene, q) & 1) {
                    NATIVE(void (*)(uintptr_t, uint32_t), 0x8c4688)(hk, q);
                    b->race_updates[q - 4]++;
                } else {
                    b->race_refused[q - 4]++;
                }
            }
        }
    }
    return __real_mk8_v3h_gate(scene, p, hk);
}

/* 0x8C46A8 (site 0, obj = the Hotkey) and the Button reads 0x8C527C, 0x8C4AA0, 0x8C4DF0 (site 1, obj = the Button): a
 * descriptor, or 0 and the stub hands the call to S2's stub unchanged. */
EXPORT void *mk8_v3po_desc(uint32_t p, uintptr_t obj, uint32_t site) {
    mk8_v3po_block *b = &mk8_v3po;
    uintptr_t page;
    uint32_t n;
    void *desc;
    if (switched_off() || !ok(obj)) {
        return 0;
    }
    if (p - 4u <= 3u) {
        if (site != 0 || !is_race_hotkey(ptr_at(obj, 0x10), obj) || !(n = humans()) || p >= n) {
            return 0;
        }
        desc = mk8_extended_get_handle(p);
        if (desc) {
            block()->race_desc[p - 4]++;
        }
        return desc;
    }
    if (!b->active || p != b->slot) {
        return 0;
    }
    page = b->page;
    if (!ok(page)) {
        return 0;
    }
    if (site == 0 && obj == page + 0x4e8) {
        return proxy_desc(b, page, &b->hk_reroutes);
    }
    if (is_menu_object(obj, page)) {
        return proxy_desc(b, page, site == 0 ? &b->hk_reroutes : &b->btn_reroutes);
    }
    if (is_dialog_object(b, obj)) {
        return proxy_desc(b, page, &b->dlg_btn);
    }
    return 0;
}

/* 0x8C0660 in the cursor poll 0x8C05F4 (w0 = p, x1 = the manager, x2 = its scene [mgr + 8]). */
EXPORT void *mk8_v3po_poll(uint32_t p, uintptr_t mgr, uintptr_t scene) {
    mk8_v3po_block *b = &mk8_v3po;
    (void)mgr;
    if (switched_off() || !b->active || p != b->slot || !ok(scene) || !ok(b->page)) {
        return 0;
    }
    if (scene == b->page) {
        return proxy_desc(b, scene, &b->poll_reroutes);
    }
    if (is_pause_dialog(b, scene)) {
        return proxy_desc(b, b->page, &b->dlg_poll);
    }
    return 0;
}

/* 0x49DE38, the B cancel read of the dialog's input virtual (w0 = p = [dlg + 0x1E4], x1 = the dialog). */
EXPORT void *mk8_v3po_dlgb(uint32_t p, uintptr_t dlg) {
    mk8_v3po_block *b = &mk8_v3po;
    if (switched_off() || !b->active || p != b->slot || !is_pause_dialog(b, dlg)) {
        return 0;
    }
    return proxy_desc(b, b->page, &b->dlg_b);
}
