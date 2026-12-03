/* SPDX-License-Identifier: MIT */
/* SCM (the 5..8 player character-select scenes built as the Switch 2 build builds them) telemetry constants, shared by
 * scm_scenes.c, the stubs of scm_hooks.S and, through build.py's SCM_SPECS, the manifest section "scm". scm_scenes.c
 * static-asserts every offset against `mk8_scm_block` and publishes the compiled field offsets as `mk8_scm_layout`; build.py
 * compares those words with its own table, so a drift fails the build. Append-only: a later step adds fields after the last
 * one and raises the version. */
#ifndef MK8_SCM_LAYOUT_H
#define MK8_SCM_LAYOUT_H

#define MK8_SCM_VERSION 1
#define MK8_SCM_BLOCK_SIZE 0x2C0
#define MK8_SCM_LAYOUT_WORDS 34  /* version, size, then one offset per SCM_SPECS entry (32) */

/* The six registered scenes: index k of obj[], factory_calls[], ... and the fake registry id 0x8C + k. */
#define MK8_SCM_LYT6 0           /* Lyt_CharaParts M6 (id 0x8C, native factory 0x408E00) */
#define MK8_SCM_LYT8 1           /* Lyt_CharaParts M8 (id 0x8D) */
#define MK8_SCM_CHARA6 2         /* Chara M6 (id 0x8E, CharaM4 class, N = 6) */
#define MK8_SCM_CHARA8 3         /* Chara M8 (id 0x8F, N = 8) */
#define MK8_SCM_PARTS6 4         /* Parts M6 (id 0x90, PartsM4 class with the module vtable, N = 6) */
#define MK8_SCM_PARTS8 5         /* Parts M8 (id 0x91, N = 8) */
#define MK8_SCM_SCENES 6
#define MK8_SCM_ID_BASE 0x8Cu

/* Selector sites (sel_* index): the four Chara and three Parts scene selectors. */
#define MK8_SCM_SEL_CHARA 4
#define MK8_SCM_SEL_SITES 7

/* Id-range sites (range_* index): seven Parts-base (id - 0x2F), seven Chara-base (id - 0x2C), the Lyt loader's self id. */
#define MK8_SCM_RANGE_SITES 15

/* lyt_id_calls[] / cs2 answers */
#define MK8_SCM_ANSWER_NATIVE 0
#define MK8_SCM_ANSWER_M6 1
#define MK8_SCM_ANSWER_M8 2

#endif
