/* SPDX-License-Identifier: MIT */
/* Pause guide for 5..8 players.
 * Stage A: select the existing Ounce parent page resource (rc_Page_RacePause_SgOunce, whose
 * rc_Pause_SgOunce_00 layout holds L_SwitchBtns8pl_00..07 under N_Multi8pl_00).
 * Stage B (v3_pause_guide.S) reads mk8_v3pg[0]: the human count this selection was made for,
 * 0 when the native Sg page was kept. Count/disable guards share V3-hudp's authoritative reader. */
#include <stdint.h>
#define EXPORT __attribute__((visibility("default"), used))
extern volatile uint32_t mk8_v3w_off __attribute__((visibility("hidden")));
extern uint32_t mk8_v3w_humans(uintptr_t main) __attribute__((visibility("hidden")));
static const char ounce_page[] = "rc_Page_RacePause_SgOunce";

/* [0] humans for the Ounce page (0 = native Sg page; read by the Stage B hooks)
 * [1] 1 = disable (keep the native page; write before the race loads)
 * [2] native guide count read at 0x53D1E4 (last)   [3] guide names replaced
 * [4] SingleMultiChange frames set                  [5] ownership bits added for players 4..7
 * [6] Ounce pages selected                          [7] native pages kept
 * [8] scene bits 4..n-1 added at pause init (count)  [9] the page+0x1A8 mask after it
 * [10] pause pane gates served (s2_pick.c)          [11] Hotkey updates run for players 5..8
 * [12] last player updated                          [13] guide descriptors rerouted (v3_parts_row.c)
 * [14..15] the Ounce pause page (u64, set when its guide is built; the scene the input hooks require)
 * [0] is cleared when the selector returns any page but Sg; see v3_pause_guide.S for why not elsewhere. */
EXPORT volatile uint32_t mk8_v3pg[16] __attribute__((aligned(8)));

EXPORT uintptr_t mk8_v3_pause_page(uintptr_t original, uintptr_t main) {
    if (original != main + UINT32_C(0xeef5d8)) {
        mk8_v3pg[0] = 0;        /* rc_Page_RacePause (battle) or anything else: native guide */
        return original;
    }
    uint32_t n = (mk8_v3w_off || mk8_v3pg[1]) ? 0 : mk8_v3w_humans(main);
    if (n - 5u <= 3u) {
        mk8_v3pg[0] = n;
        mk8_v3pg[6]++;
        return (uintptr_t)ounce_page;
    }
    mk8_v3pg[0] = 0;
    mk8_v3pg[7]++;
    return original;
}
