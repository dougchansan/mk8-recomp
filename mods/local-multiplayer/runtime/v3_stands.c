/* SPDX-License-Identifier: MIT */
/* V3-stands: the menus' 3D character stands in the five- to eight-player pages (coordination/research/menu-stands-*), as
 * Switch 2 lays them out. Linked after every other object so that no earlier text entry moves.
 *
 * Each stand is a preview camera bound to a screen-context cell. The RenderLayerManager (RLM) gives cell i the rect entry
 * [0x133FACC + 4 * (4 * layout + i)] of its table at RLM + 0xA38 (x0, y0, x1, y1 floats, 1280x720 y-up). The row writer
 * 0x147488 copies a 0x74-byte camera preset (main + 0x1320488 + 0x74 e) that frames the stand inside its cell. With five
 * to eight players the menu still runs the four-cell layout 3 (quadrants) with the quadrant presets E3..E6.
 *
 * The menu has four 3D views only, so a page with more slots gives some views two cells: the view keeps its upper cell's
 * framing and v3_layout.c draws a second player's character in its lower half. The rows are the page's 2D player slots
 * (see cell_bits), not equal parts of the screen.
 *  - Six-player page (R = 5..6): cells 0/1 are the top row; cells 2/3 span the middle and bottom rows (P3 + P5, P4 + P6).
 *  - Eight-player page (R = 7..8): every cell spans two rows: 0/1 rows 0-1 (P1 + P3, P2 + P4), 2/3 rows 2-3 (P5 + P7,
 *    P6 + P8).
 *
 *  1. __wrap_mk8_c12_geometry (C12's hooks A/B, before the rect writer 0x3CCF24): for layout 3 and R = 5..8 it writes those
 *     cells into the four rect entries the layout uses. The entries are saved first and restored as soon as the count or
 *     layout is anything else.
 *  2. mk8_v3_stand_preset (the BL at 0x147544 in place of the native instruction): for kind 2, R = 5..8 and rows 0..7 it
 *     answers a preset built once in module memory from the native top-row presets E3 (left) and E4 (right):
 *     - six-player single cells: Switch 2's E7/E8 values (lens x +-0.25, lens y 0.08, field 21 +-50, field 25 +-60);
 *     - eight-player cells: E9/E10 (lens x +-0.25, lens y 0.04, fields 21 and 25 +-60).
 *     Field 21 is the x of the stand's slide-in offset (21..23, the native states 0x1485B8 / 0x1486DC), field 24 its yaw in
 *     degrees (140 in every native preset), field 25 is unused by the stand states read so far (m5-v54).
 *     A two-cell view takes fovy' = 2 atan(2 tan(fovy / 2)) (0.5 -> 0.94475) and lens y' = (2 lens y - 1) / 4, which keeps
 *     the upper cell's picture where it was. Measured live (m5-v54): 0.5 of lens y moves the picture by one cell. Its camera
 *     is then a 4x telephoto (two_cell_camera), so that its lower stand matches the upper one.
 *     Every other case keeps the native table. */
#include <stdint.h>

#define EXPORT __attribute__((visibility("default"), used))
#define MAIN_TO_GUEST_STRIDE UINT64_C(0x1a4f000)
#define V3S_MAGIC UINT64_C(0x4d4b385633535444) /* "MK8V3STD" */
#define V3S_TELE_FOVY 0x3e820818u              /* the two-cell telephoto fovy; v3_layout.c picks K by it */

typedef struct {
    uint64_t magic;            /* 0x00 */
    uint32_t version;          /* 0x08 */
    uint32_t last_layout;      /* 0x0C */
    uint64_t geo_calls;        /* 0x10 */
    uint64_t cells_written;    /* 0x18 */
    uint64_t cells_restored;   /* 0x20 */
    uint64_t preset_calls;     /* 0x28 */
    uint64_t preset_hits;      /* 0x30 */
    uint32_t last_idx[4];      /* 0x38 the rect entries of layout 3's cells */
    uint32_t last_row;         /* 0x48 */
    uint32_t pad;              /* 0x4C */
} mk8_v3s_block;
_Static_assert(sizeof(mk8_v3s_block) == 0x50, "mk8_v3s size");

EXPORT mk8_v3s_block mk8_v3s;
static uint32_t stand_preset[6][29];   /* [2 k + column]: k 0 six-player single cell, 1 six-player two cells, 2 eight-player */
static uint32_t presets_built;
static uint32_t saved_cells[4][4];
static uint32_t saved_idx[4];
static uint32_t saved_valid;

extern volatile uintptr_t mk8_global_owner;
extern void __real_mk8_c12_geometry(void *rlm, uint32_t hook) __attribute__((visibility("hidden")));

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

static mk8_v3s_block *block(void) {
    mk8_v3s_block *b = &mk8_v3s;
    if (b->magic != V3S_MAGIC) {
        b->magic = V3S_MAGIC;
        b->version = 1;
    }
    return b;
}

static uint32_t local_count(void) {
    uintptr_t owner = mk8_global_owner;
    return ok(owner) ? u32_at(owner, 0x1fa4) : 0;
}

/* 6: the six-player page (R = 5..6); 8: the eight-player page (R = 7..8); 0: anything else. */
static uint32_t page_of(uint32_t r) {
    return r - 5u <= 1u ? 6u : r - 7u <= 1u ? 8u : 0u;
}

/* Float bits of 0, 640, 1280 (x); conditionals, not tables, so that no constant joins the module's earlier rodata. */
static inline uint32_t x_bits(uint32_t n) {
    return n == 0 ? 0x00000000u : n == 1 ? 0x44200000u : 0x44a00000u;
}

/* The float bits of cell i of a page: x0, y0, x1, y1 (1280x720, y up). The rows are the page's player slots, read off its 2D
 * name strips (m5-v54, y down): strips at 195.7 / 404.5 / 610.7 (six) and 145.5 / 304.3 / 461.7 / 618.5 (eight), i.e. even
 * slots from the top down to the button bar at 649 with each strip about 0.81 of the way down its slot, where the native
 * framing puts it across the stand's base. Quarter rows (240 / 180) drifted below the strips row by row and put the bottom
 * row behind the button bar.
 *  - six-player: slots of 207.5 from 26.5; cells 0/1 = row 0 (y up 486..693.5), cells 2/3 = rows 1-2 (71..486);
 *  - eight-player: slots of 157.75 from 18; cells 0/1 = rows 0-1 (386.5..702), cells 2/3 = rows 2-3 (71..386.5). */
static void cell_bits(uint32_t page, uint32_t i, uint32_t out[4]) {
    uint32_t col = i & 1u, low = i >> 1;
    out[0] = x_bits(col);
    out[2] = x_bits(col + 1);
    if (page == 6) {
        out[1] = low ? 0x428e0000u : 0x43f30000u;     /* 71 : 486 */
        out[3] = low ? 0x43f30000u : 0x442d6000u;     /* 486 : 693.5 */
    } else {
        out[1] = low ? 0x428e0000u : 0x43c14000u;     /* 71 : 386.5 */
        out[3] = low ? 0x43c14000u : 0x442f8000u;     /* 386.5 : 702 */
    }
}

EXPORT void __wrap_mk8_c12_geometry(void *rlm_pointer, uint32_t hook) {
    mk8_v3s_block *b;
    uintptr_t rlm = (uintptr_t)rlm_pointer, table = main_base() + 0x133FACC, entry;
    uint32_t layout, i, k, idx[4], cell[4], want, page;
    __real_mk8_c12_geometry(rlm_pointer, hook);
    if (!ok(rlm) || ptr_at(rlm, 0x18) != rlm) {
        return;
    }
    b = block();
    b->geo_calls++;
    layout = u32_at(rlm, 0xBD8);
    b->last_layout = layout;
    page = page_of(local_count());
    want = layout == 3 && page != 0;
    if (!want && !saved_valid) {
        return;                                        /* the cell table is only read when it will be used */
    }
    for (i = 0; want && i < 4; ++i) {
        idx[i] = u32_at(table, 4u * (12u + i));        /* layout 3's four cells */
        b->last_idx[i] = idx[i];
        if (idx[i] > 25u) {
            want = 0;
        }
    }
    if (want) {
        for (i = 0; i < 4; ++i) {
            entry = rlm + 0xA38 + 16u * idx[i];
            if (!saved_valid) {
                saved_idx[i] = idx[i];
                for (k = 0; k < 4; ++k) {
                    saved_cells[i][k] = u32_at(entry, 4u * k);
                }
            }
            cell_bits(page, i, cell);
            for (k = 0; k < 4; ++k) {
                *(volatile uint32_t *)(entry + 4u * k) = cell[k];
            }
        }
        saved_valid = 1;
        b->cells_written++;
    } else if (saved_valid) {
        for (i = 0; i < 4; ++i) {
            entry = rlm + 0xA38 + 16u * saved_idx[i];
            for (k = 0; k < 4; ++k) {
                *(volatile uint32_t *)(entry + 4u * k) = saved_cells[i][k];
            }
        }
        saved_valid = 0;
        b->cells_restored++;
    }
}

/* A two-cell camera group (x, y, z, pitch, fovy at g[0..4]) looks through a 4x telephoto: four times further out along its
 * line of sight to the stand and four times narrower (tan), with the pitch re-aimed so that tan(pitch - sight) is a quarter
 * too. The upper stand keeps its size and place, and the lower one is seen from about 7 degrees above it instead of 27, at
 * its size instead of stretched by the 54-degree lens (m5-v54, poked live). Only the two native cameras qualify (character
 * select: y 20, z -79, pitch -8.46; kart select: y 68, z -92, pitch -32.5); any other group keeps the plain two-cell fovy,
 * and v3_layout.c then uses four times K. */
static void two_cell_camera(uint32_t *g) {
    uint32_t pitch = g[1] == 0x41a00000u && g[2] == 0xc29e0000u && g[3] == 0xc1075c29u   ? 0xc14c3fa8u   /* -12.7655 */
                     : g[1] == 0x42880000u && g[2] == 0xc2b80000u && g[3] == 0xc2020000u ? 0xc20de6d8u   /* -35.4754 */
                                                                                          : 0;
    uint32_t k;
    if (!pitch) {
        g[4] = 0x3f71db23u;                                                         /* 2 atan(2 tan 0.25) = 0.94475 */
        return;
    }
    for (k = 0; k < 3; ++k) {
        if (g[k] & 0x7fffffffu) {
            g[k] += 2u << 23;                                                       /* x 4: exponent + 2 */
        }
    }
    g[3] = pitch;
    g[4] = V3S_TELE_FOVY;                                                           /* 2 atan(tan(0.94475 / 2) / 4) = 0.25397 */
}

/* Six presets [2 k + column] from E3 (left) and E4 (right): k 0 six-player single cell, 1 six-player two cells, 2 eight-player
 * two cells. Three camera groups at 0, 7 and 14 (x, y, z, pitch, fovy, lens x, lens y; fovy 0.5 in every native group). */
static void build_presets(void) {
    uintptr_t base = main_base() + 0x1320488;
    uint32_t n, side, k;
    for (n = 0; n < 6; ++n) {
        side = n & 1u;
        for (k = 0; k < 29; ++k) {
            stand_preset[n][k] = u32_at(base + 0x74u * (3u + side), 4u * k);
        }
        for (k = 0; k <= 14; k += 7) {
            stand_preset[n][k + 5] = side ? 0xbe800000u : 0x3e800000u;             /* lens x -+0.25 */
            if (n < 2) {
                stand_preset[n][k + 6] = 0x3da3d70au;                               /* lens y 0.08 */
            } else {
                two_cell_camera(&stand_preset[n][k]);
                stand_preset[n][k + 6] = n < 4 ? 0xbe570a3du : 0xbe6b851fu;         /* lens y (2 * 0.08 - 1) / 4, (2 * 0.04 - 1) / 4 */
            }
        }
        if (n < 4) {
            stand_preset[n][21] = side ? 0xc2480000u : 0x42480000u;                /* slide-in x -+50 */
        } else {
            stand_preset[n][21] = side ? 0xc2700000u : 0x42700000u;                /* slide-in x -+60 */
        }
        stand_preset[n][25] = side ? 0xc2700000u : 0x42700000u;                    /* field 25 -+60 */
    }
    presets_built = 1;
}

EXPORT uintptr_t mk8_v3_stand_preset(uintptr_t x) {
    mk8_v3s_block *b = block();
    uint32_t row, page, k;
    b->preset_calls++;
    page = page_of(local_count());
    if (!ok(x) || u32_at(x, 0xc4) != 2 || page == 0) {
        return 0;
    }
    row = u32_at(x, 0xc0);
    if (row > 7) {
        return 0;
    }
    if (!presets_built) {
        build_presets();
    }
    k = page == 8 ? 2u : row - 2u <= 1u ? 1u : 0u;   /* six-player page: rows 2/3 (P3/P4) frame two cells */
    b->preset_hits++;
    b->last_row = row;
    return (uintptr_t)stand_preset[2u * k + (row & 1u)] - 0x38;
}
