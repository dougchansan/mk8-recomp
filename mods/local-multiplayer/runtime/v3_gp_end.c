/* SPDX-License-Identifier: MIT */
/* V3-GP-end: the end-of-Grand-Prix limits of package 431 lifted for 5..8 humans (static research gpend58, private notes).
 * Linked after every other object so that no earlier text entry, data or BSS symbol moves; the stubs and their contracts are
 * in v3_gp_end.S. This file holds the telemetry block (with the award evaluator's status shadow for humans 5..8), the off
 * switch and the replay-voice check. Compiled with -mgeneral-regs-only.
 *
 * Replay voice (5..8 humans only; stub mk8_hook_v3ge_voice_d, BL in place of the RecorderVoice playback's call 0x142574):
 * per voice event the playback resolves the racer's view slot in the CURRENT sequence's KartDirector table KD
 * (slot = [KD + 0x50 + 8 idx]), takes the slot's sound object D = [[[slot + 0x48] + 8] + 0x28] and calls 0xB135C(D, ...),
 * which first calls vt+0x50 of [D + 0x258], the view slot D cached at its own init (0xAC0FC). At the end of a cup the Award
 * is current while the last race's replay director still runs, so idx can name a slot past the Award KD's built count
 * [KD + 0xC0] (measured crash: vt+0x50 == 4 through [D + 0x258]). The event is played only when the sequence is a Race
 * ([X + 0x184] == 4) or idx < [KD + 0xC0], every pointer of the chain is sane, [D + 0x258] is this very slot, and the slot's
 * vt+0x50 lies in main's text; else 0 and mk8_hook_v3ge_voice_play skips the event. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define MAIN_TEXT_SIZE UINT64_C(0xb55750)
#define NATIVE(type, offset) ((type)(main_base() + (offset)))
#define V3GE_MAGIC UINT64_C(0x4d4b385633474531) /* "MK8V3GE1" */
#define SEQUENCE_RACE 4u

typedef struct {
    uint64_t magic;             /* 0x00 set by the count stub and by the voice check */
    uint32_t version;           /* 0x08 1 */
    uint32_t last_count;        /* 0x0C (a) the raw human count [mgr + 0x178] at the latest award setup */
    uint32_t setups;            /* 0x10 (a) award setups seen (0x5519E4) */
    uint32_t capped;            /* 0x14 (a) setups whose count was capped (above 8, or above 4 when switched off) */
    uint32_t ext_loads;         /* 0x18 (a) D[i] reads for i = 4..11 answered with A[i] */
    uint32_t ext_fallbacks;     /* 0x1C (a) ... answered with D[0] (A[i] negative or i >= 12) */
    uint32_t shadow_writes;     /* 0x20 (a) status-slot addresses for i = 4..7 in the setup */
    uint32_t shadow_reads;      /* 0x24 (a) ... in the evaluators */
    int32_t last_seat;          /* 0x28 (a) the latest A[i] used */
    uint32_t reserved;          /* 0x2C */
    uint32_t status[4][2];      /* 0x30 (a) the evaluator's status slots of humans 5..8 {status, zero} */
    uint32_t voice_entries;     /* 0x50 (b) playback frames run for 5..8 humans */
    uint32_t voice_skip_count;  /* 0x54 (b) frames skipped: event count above the recorder's capacity */
    uint32_t voice_played;      /* 0x58 (b) events played */
    uint32_t voice_skip_unbuilt;/* 0x5C (b) events skipped: not a Race and idx >= [KD + 0xC0] */
    uint32_t voice_skip_chain;  /* 0x60 (b) ... a null or misaligned pointer in KD, slot, D chain */
    uint32_t voice_skip_mismatch;/* 0x64 (b) ... [D + 0x258] is not the slot */
    uint32_t voice_skip_vtable; /* 0x68 (b) ... the slot's vtable or vt+0x50 is not in main */
    uint32_t voice_last_type;   /* 0x6C (b) the sequence type at the latest event (0xFFFFFFFF: none) */
    uint32_t voice_last_idx;    /* 0x70 (b) the racer index of the latest event */
    uint32_t voice_last_count;  /* 0x74 (b) the event count of the latest frame (5..8) */
    uint32_t view_fb_bad;       /* 0x78 (c) slot-0 fallbacks: null slot or vt+0x150 outside main (any player count) */
    uint32_t view_fb_count;     /* 0x7C (c) slot-0 fallbacks: idx >= [KD + 0xC0] (5..8 only) */
    uint32_t view_last_k;       /* 0x80 (c) idx of the latest fallback */
    uint32_t view_last_type;    /* 0x84 (c) the sequence type at the latest fallback */
    uint32_t view_kd_count;     /* 0x88 (c) [KD + 0xC0] at the latest count fallback */
    uint32_t replay_seats;      /* 0x8C (d) local seats lent to a replay's racers (8 humans, 12 racers: 4 per replay) */
} mk8_v3ge_block;
_Static_assert(sizeof(mk8_v3ge_block) == 0x90, "mk8_v3ge size");
_Static_assert(offsetof(mk8_v3ge_block, last_count) == 0x0C, "mk8_v3ge last_count (count stub)");
_Static_assert(offsetof(mk8_v3ge_block, capped) == 0x14, "mk8_v3ge capped (count stub)");
_Static_assert(offsetof(mk8_v3ge_block, last_seat) == 0x28, "mk8_v3ge last_seat (seat stubs)");
_Static_assert(offsetof(mk8_v3ge_block, status) == 0x30, "mk8_v3ge status (slot stubs: block + 0x10 + 8 i)");
_Static_assert(offsetof(mk8_v3ge_block, voice_entries) == 0x50, "mk8_v3ge voice_entries (voice stub)");
_Static_assert(offsetof(mk8_v3ge_block, voice_last_count) == 0x74, "mk8_v3ge voice_last_count (voice stub)");
_Static_assert(offsetof(mk8_v3ge_block, view_fb_bad) == 0x78, "mk8_v3ge view_fb_bad (view stub)");
_Static_assert(offsetof(mk8_v3ge_block, view_kd_count) == 0x88, "mk8_v3ge view_kd_count (view stub)");
_Static_assert(offsetof(mk8_v3ge_block, replay_seats) == 0x8C, "mk8_v3ge replay_seats (replay stub)");

EXPORT mk8_v3ge_block mk8_v3ge;   /* BSS */
EXPORT volatile uint32_t mk8_v3ge_off;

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

/* x0 = the view slot [KD + 0x50 + 8 idx], x1 = KD + 8 idx, x2 = idx (clamped < 12 by the caller). D or 0. */
EXPORT uintptr_t mk8_v3ge_voice_d(uintptr_t slot, uintptr_t entry, uint64_t idx) {
    mk8_v3ge_block *b = &mk8_v3ge;
    uintptr_t main = main_base(), x, kd, a, c, d, vt;
    uint32_t type;
    if (b->magic != V3GE_MAGIC) {
        b->magic = V3GE_MAGIC;
        b->version = 1;
    }
    x = NATIVE(uintptr_t (*)(void), 0x7f7ac0)();   /* the current sequence, or 0 */
    type = ok(x) ? u32_at(x, 0x184) : 0xffffffffu;
    b->voice_last_type = type;
    b->voice_last_idx = (uint32_t)idx;
    kd = entry - 8 * idx;
    if (!ok(kd)) {
        b->voice_skip_chain++;
        return 0;
    }
    if (type != SEQUENCE_RACE && idx >= u32_at(kd, 0xc0)) {
        b->voice_skip_unbuilt++;
        return 0;
    }
    if (!ok(slot) || !ok(a = ptr_at(slot, 0x48)) || !ok(c = ptr_at(a, 8)) || !ok(d = ptr_at(c, 0x28))) {
        b->voice_skip_chain++;
        return 0;
    }
    if (ptr_at(d, 0x258) != slot) {
        b->voice_skip_mismatch++;
        return 0;
    }
    vt = ptr_at(slot, 0);
    if (!ok(vt) || ptr_at(vt, 0x50) - main >= MAIN_TEXT_SIZE) {
        b->voice_skip_vtable++;
        return 0;
    }
    b->voice_played++;
    return d;
}
