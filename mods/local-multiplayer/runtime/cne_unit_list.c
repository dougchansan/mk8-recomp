/* SPDX-License-Identifier: MIT */
/* CNE-units 2: the per-seat list the KartUnit update reads.
 *
 * The update 0x150A90 takes the scene's 3D view manager ([scene + 0x1B0]) and indexes its per-seat list
 * ([view + 0x240], count at +0xE0, array at +0xE8) with the unit's racer index. The menu builds that list from the
 * local-player pool, which still has four seats, so units 4..7 find a null record (m5-v32's fault at 0x150D2C). Skipping
 * those units is measured dead (m5-v33/v34/v35 stall the boot), so this helper gives the eager menu one eight-slot list
 * instead: the four real entries are kept and entries 4..7 alias entry 0, the way the seat borrow at 0x8B0194 already
 * hands unseated players player 1's record. The update then runs natively for every unit and keeps its bookkeeping.
 *
 * It only acts on the list of a build whose table was the eager one (mk8_cne.eager_table != 0), once per list, and
 * leaves every other list alone, so the four-player path and every race keep their native list.
 *
 * Compiled with -mgeneral-regs-only. */
#include <stddef.h>
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define CNE_MAGIC UINT64_C(0x4d4b38434e453638) /* "MK8CNE68" */
#define WIDE_COUNT 8u

/* The telemetry block (runtime/cne_boot.c). Only the two fields read here are named. */
extern volatile unsigned char mk8_cne[];

static uintptr_t wide_list[WIDE_COUNT];
static uintptr_t widened;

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

EXPORT void mk8_cne_unit_list(uintptr_t list) {
    uintptr_t array, first;
    uint32_t count, i;
    if (!ok(list) || widened == list) {
        return;
    }
    /* The eager table is the marker: its address is recorded at block + 0x28 (0 when the table was native). */
    if (*(const volatile uint64_t *)(mk8_cne + 0) != CNE_MAGIC ||
        *(const volatile uint64_t *)(mk8_cne + 0x28) == 0) {
        return;
    }
    count = u32_at(list, 0xe0);
    if (count == 0 || count >= WIDE_COUNT) {
        widened = list;
        return;
    }
    array = ptr_at(list, 0xe8);
    first = ok(array) ? ptr_at(array, 0) : 0;
    if (!ok(first)) {
        return;
    }
    for (i = 0; i < WIDE_COUNT; i++) {
        wide_list[i] = i < count ? ptr_at(array, 8 * i) : first;
    }
    put_ptr(list, 0xe8, (uintptr_t)wide_list);
    put_u32(list, 0xe0, WIDE_COUNT);
    widened = list;
}
