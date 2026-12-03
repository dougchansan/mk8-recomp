/* SPDX-License-Identifier: MIT */
/* M5a guest package v1 telemetry layout, shared by guest.c and hooks.S.
 *
 * Only preprocessor constants live here so that the assembly stubs can update
 * the counters without importing C structure offsets by hand. guest.c
 * static-asserts every offset against `mk8_m5a_block`, and build.py copies the
 * compiled layout into the manifest, so a drift fails the build. */
#ifndef MK8_M5A_LAYOUT_H
#define MK8_M5A_LAYOUT_H

#define MK8_M5A_VERSION 2

/* P1 scene-count hook at main+0x4BCB04. */
#define MK8_M5A_P1_CALLS 0x00
#define MK8_M5A_P1_LAST_R 0x08
#define MK8_M5A_P1_LAST_N 0x0c
#define MK8_M5A_P1_WIDENED 0x10
/* P3 null-local guard at main+0x875504. */
#define MK8_M5A_P3_NULL_HITS 0x18
/* D1 owner-thunk row skips: six u64 counters, then the last skipped index. */
#define MK8_M5A_D1_SKIPS 0x20
#define MK8_M5A_D1_LAST_INDEX 0x50
/* Layout-kind clamp at main+0x13E40C. */
#define MK8_M5A_LAYOUT_HITS 0x58
#define MK8_M5A_LAYOUT_LAST_N 0x60
/* Player-table allocator resolution in mk8_extend_player_table. */
#define MK8_M5A_ALLOC_SOURCE 0x64
#define MK8_M5A_ALLOC_TABLE_E9 0x68
#define MK8_M5A_ALLOC_HEAP 0x70
#define MK8_M5A_ALLOC_SPAN 0x78
/* Version 2: how far mk8_extend_player_table got, and what it built. */
#define MK8_M5A_EXT_STAGE 0x80
#define MK8_M5A_EXT_ROW 0x84
#define MK8_M5A_EXT_ENTRY 0x88
#define MK8_M5A_EXT_VIEW 0x90
#define MK8_M5A_EXT_VIEW_OBJECT 0x98
#define MK8_M5A_EXT_ENTRY_HEAP 0xa0
#define MK8_M5A_BLOCK_SIZE 0xa8

/* Allocator source codes recorded at MK8_M5A_ALLOC_SOURCE. */
#define MK8_M5A_ALLOC_NONE 0
#define MK8_M5A_ALLOC_TABLE_D0 1
#define MK8_M5A_ALLOC_INJECTED 2

/* Builder main+0x13D588 sizes the "KartWork" arena at 0x13D820..0x13D834: with
 * the 0x13D820 patch it is 0x2064000 (originally 0x1864000) when table+0xE9 is
 * nonzero and 0xC00000 larger (0x2C64000) otherwise. mk8_extend_player_table
 * requires the first, the span measured in the five-player flow; the other
 * span fails closed and is visible in the telemetry with table+0xE9. */
/* CNE: the menu arena is 0x30C8000 (Switch 2's value, eight entries; records 0x13D820..0x13D828). */
#define MK8_M5A_ARENA_SPAN 0x30C8000

#endif
