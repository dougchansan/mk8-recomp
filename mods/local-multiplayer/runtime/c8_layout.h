/* SPDX-License-Identifier: MIT */
/* C8 (M5b race-binding fixes F1..F5) telemetry layout, shared by c8_bind.c and c8_hooks.S.
 *
 * Only the offsets the assembly stubs use are named here; c8_bind.c static-asserts every one of
 * them (and the whole block) against `mk8_bind_block`, and build.py copies the compiled layout
 * words (mk8_bind_layout) into the manifest under "bind" after comparing them with its own table,
 * so a drift fails the build. mk8_bind is module-owned BSS. Its magic and version are written by
 * the first counted diverted event (the module has no startup writes), so an all-zero block means
 * nothing was diverted, widened, rerouted or committed. */
#ifndef MK8_C8_LAYOUT_H
#define MK8_C8_LAYOUT_H

#define MK8_BIND_VERSION 1
#define MK8_BIND_LAYOUT_WORDS 32   /* version, size, then one offset per field of build.py BIND_SPECS */
#define MK8_BIND_BLOCK_SIZE 0x138

#define MK8_BIND_MAGIC 0x000            /* u64 "MK8BIND1" */
#define MK8_BIND_VERSION_OFF 0x008      /* u32 */
#define MK8_BIND_DMAP_HI_WRITES 0x010   /* u64 [4]: diverted D-map stores, index 4..7 */
#define MK8_BIND_DMAP_DROPPED 0x030     /* u64: D-map stores with index >= 8 (no sidecar slot) */
#define MK8_BIND_DMAP_HI 0x038          /* u32 [4]: the sidecar D-map (record id per index 4..7) */
#define MK8_BIND_DMAP_HI_MASK 0x048     /* u32: bit k = dmap_hi[k] written by the latest build */
#define MK8_BIND_DMAP_LAST_IDX 0x04C    /* u32 */
#define MK8_BIND_DMAP_LAST_VAL 0x050    /* u32 */
#define MK8_BIND_DMAP_LAST_LR 0x058     /* u64: x30 of the latest diverted store (names the site) */
#define MK8_BIND_GETTER_REROUTES 0x080  /* u64 [4]: 0x4BAFB8 calls with player index 4..7 */
#define MK8_BIND_GETTER_LAST_P 0x0A0    /* u32 */

#endif
