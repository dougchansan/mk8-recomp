/* SPDX-License-Identifier: MIT */
/* C12 V2.2 (race cameras for five and six humans: P5's and P6's chase cameras keep their racer, the five-player race cam is
 * made at race state 1) telemetry constants, shared by c12_v22.c, the stub of c12_v22_hooks.S and, through build.py's
 * V22_SPECS, the manifest section "v22". c12_v22.c static-asserts every offset against `mk8_v22_block` and publishes the
 * compiled field offsets as `mk8_v22_layout`; build.py compares those words with its own table, so a drift fails the build.
 * Append-only: a later step adds fields after the last one and raises the version, nothing moves. */
#ifndef MK8_V22_LAYOUT_H
#define MK8_V22_LAYOUT_H

#define MK8_V22_VERSION 1
#define MK8_V22_BLOCK_SIZE 0x1C8
#define MK8_V22_LAYOUT_WORDS 38  /* version, size, then one offset per V22_SPECS entry (36) */

/* The mk8_v21 field V2.2 writes: the once-per-M key of V2.1's early race cam (runtime/c12_v21.c, spec_m). */
#define MK8_V22_V21_SPEC_M_OFFSET 0x248

/* race_skips[]: why the 0x87CF9C helper wrote nothing (one reason per call, first match in this order). */
#define MK8_V22_RS_OFF 0         /* mk8_v22_on == 0 */
#define MK8_V22_RS_RANGE 1       /* the human count w8 is not 5..6 */
#define MK8_V22_RS_ROOT 2        /* R = [[main + 0x12FC388]] unusable */
#define MK8_V22_RS_CHAIN 3       /* R -> X -> Y -> M failed or M's vptr is not main + 0x11B8DB0 */
#define MK8_V22_RS_SHAPE 4       /* count > capacity, capacity > 16 or the array unusable */
#define MK8_V22_RS_COUNT 5       /* M has fewer than six view directors */
#define MK8_V22_RS_Z 6           /* Z_4 or Z_5 failed its pointer / vptr / index check */
#define MK8_V22_RS_RESERVED 7
#define MK8_V22_RS_COUNT_SLOTS 8

/* frame_skips[]: why a frame did no V2.2 work (one reason per frame, first match in this order). */
#define MK8_V22_FS_OFF 0         /* mk8_v22_on == 0 */
#define MK8_V22_FS_RLM 1         /* the RLM pointer is unusable or [RLM + 0x18] != RLM */
#define MK8_V22_FS_ROOT 2        /* the kind-0 human count chain is unreadable */
#define MK8_V22_FS_HUMANS 3      /* the kind-0 human count is not 5..6 */
#define MK8_V22_FS_CHAIN 4       /* the camera director chain failed */
#define MK8_V22_FS_SHAPE 5       /* M's view-director array is implausible */
#define MK8_V22_FS_COUNT 6       /* M has fewer than six view directors */
#define MK8_V22_FS_Z 7           /* Z_4 failed its pointer / vptr / index check */
#define MK8_V22_FS_COUNT_SLOTS 8

/* lod_skips[] */
#define MK8_V22_LS_G 0           /* P or G = [P + 0x1A0] unusable */
#define MK8_V22_LS_G_RLM 1       /* [G + 0x420] is not the RLM of this frame */
#define MK8_V22_LS_OWNER 2       /* the owner [G + 0x298] or its record array [owner + 0xF8] unusable */
#define MK8_V22_LS_RECORDS 3     /* the owner has fewer than five or more than sixteen records */
#define MK8_V22_LS_COUNT 4

/* diag_fail[]: the crash diagnostic (read-only, while mk8_c12_v2_on == 1) */
#define MK8_V22_DF_G 0           /* R, P or G = [P + 0x1A0] unusable */
#define MK8_V22_DF_OWNER 1       /* the race render owner [G + 0x298] unusable */
#define MK8_V22_DF_FACTORY 2     /* the model factory [owner + 0x5660] unusable: no view byte */
#define MK8_V22_DF_RESERVED 3
#define MK8_V22_DF_COUNT 4

#define MK8_V22_NONE 0xFFFFFFFFu  /* a value that could not be read */

#endif
