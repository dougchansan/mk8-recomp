/* SPDX-License-Identifier: MIT */
/* C7-S0 cursor telemetry layout, shared by guest.c and c7_hooks.S.
 *
 * Only preprocessor constants live here so that the assembly stubs reach the counters without
 * importing C structure offsets by hand. guest.c static-asserts every offset against
 * `mk8_cur_block`, and build.py copies the compiled layout words (mk8_cur_layout) into the
 * manifest under "cur" after comparing them with its own table, so a drift fails the build.
 *
 * mk8_cur is module-owned BSS written only by the entry guards and the getter census in
 * c7_hooks.S. Its magic and version are written by the first counted call (the module has no
 * startup writes), so an all-zero block means nothing has been counted. */
#ifndef MK8_C7_LAYOUT_H
#define MK8_C7_LAYOUT_H

#define MK8_CUR_VERSION 1
#define MK8_CUR_GUARDS 7        /* guarded manager natives; slot order is build.py C7_GUARDS */
#define MK8_CUR_RING_CAP 16     /* caller-LR ring entries */
#define MK8_CUR_HIST_CAP 32     /* getter LR histogram entries */
#define MK8_CUR_LAYOUT_WORDS 20

#define MK8_CUR_MAGIC 0x000           /* u64 "MK8CUR01" */
#define MK8_CUR_VERSION_OFF 0x008     /* u32 */
#define MK8_CUR_G_CALLS 0x010         /* u64 [7][4]: per guard slot, per player index 4..7 */
#define MK8_CUR_G_LAST_LR 0x0f0       /* u64 [7]: caller LR of the latest counted call */
#define MK8_CUR_G_LAST_P 0x128        /* u32 [7]: its player index */
#define MK8_CUR_RING_TOTAL 0x148      /* u64: counted guard calls, all slots */
#define MK8_CUR_RING_POS 0x150        /* u32: next ring slot to write (0..15) */
#define MK8_CUR_RING 0x158            /* {u64 lr; u32 guard; u32 p} [16] */
#define MK8_CUR_GETTER_HI 0x258       /* u64 [4]: 0x8CF66C calls with index 4..7 */
#define MK8_CUR_GETTER_OTHER 0x278    /* u64: index >= 8 (unsigned) */
#define MK8_CUR_GETTER_OVERFLOW 0x280 /* u64: index >= 4 calls whose LR did not fit the histogram */
#define MK8_CUR_GETTER_N 0x288        /* u32: histogram entries in use */
#define MK8_CUR_GETTER_HIST 0x290     /* {u64 lr; u64 count} [32] */
#define MK8_CUR_BLOCK_SIZE 0x490

#endif
