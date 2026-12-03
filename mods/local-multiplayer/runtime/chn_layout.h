/* SPDX-License-Identifier: MIT */
/* CHN (character select with N = 6 / 8: the player-table guards and the per-player preview queues of players 5..8) telemetry
 * constants, shared by chn_chara.c, the stubs of chn_hooks.S (the table stub counts in assembly) and, through build.py's
 * CHN_SPECS, the manifest section "chn". chn_chara.c static-asserts every offset against `mk8_chn_block` and publishes the
 * compiled field offsets as `mk8_chn_layout`; build.py compares those words with its own table, so a drift fails the build.
 * Append-only. Per-player arrays of four are [p - 4] for p = 4..7. */
#ifndef MK8_CHN_LAYOUT_H
#define MK8_CHN_LAYOUT_H

#define MK8_CHN_VERSION 1
#define MK8_CHN_BLOCK_SIZE 0x1E0
#define MK8_CHN_LAYOUT_WORDS 27  /* version, size, then one offset per CHN_SPECS entry (25) */

/* The fields the table stub (assembly) writes, u64[4] each, [index - 4]. */
#define MK8_CHN_TBL_SKIP_OFFSET 0x010   /* 0x13D238: index >= the table count after the P8 helpers: the writer returned */
#define MK8_CHN_TBL_PASS_OFFSET 0x030   /* 0x13D238: index < count: the native writer ran */
#define MK8_CHN_TBL_ENTRY_OFFSET 0x050  /* 0x13D238: the entry [[table + 0xC8] + 8 * index] at the latest pass */

/* Queue sites (q_* index), in record order. */
#define MK8_CHN_Q_PUSH 0       /* 0x4B4DA4, the queue push 0x4B4D9C(scene, p, chara) */
#define MK8_CHN_Q_RESET 1      /* 0x4BC388, the -1 push of the scene handler 0x4BBBAC */
#define MK8_CHN_Q_CONSUME 2    /* 0x4B907C, the consumer loop 0x4B9024 */
#define MK8_CHN_Q_CELL 3       /* 0x4B5260, the panel's pending check 0x4B51D0 */
#define MK8_CHN_Q_ANY 4        /* 0x4BB124, the scene's any-pending loop in 0x4BAC44 */
#define MK8_CHN_Q_SITES 5

/* The sidecar queues of players 5..8 inside the 0xB88-byte Chara M6/M8 objects (zeroed by the SCM factories). The native
 * queue of player p is the 0x28-byte record at scene + 0x928 + 0x28 p (pointer +0, capacity +8, head +0xC, count +0x10, the
 * two 8-byte events inline at +0x14), so the virtual index p + 4 lands on scene + 0xA68 + 0x28 (p - 4) and index 12 on an
 * always-empty record at 0xB08. */
#define MK8_CHN_Q_BASE 0xA68u
#define MK8_CHN_Q_STRIDE 0x28u
#define MK8_CHN_Q_NATIVE 0x928u
#define MK8_CHN_Q_VSHIFT 4u      /* virtual index = p + 4 */
#define MK8_CHN_Q_DUMMY 12u      /* virtual index of the empty record */
#define MK8_CHN_Q_INIT 0xB30u    /* u32: MK8_CHN_Q_MAGIC once the four sidecar queues are set up */
#define MK8_CHN_Q_MAGIC 0x4E48434Du /* "MCHN" */

#endif
