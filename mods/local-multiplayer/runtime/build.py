# SPDX-License-Identifier: MIT
"""Build and validate the dependency-free guest NSO (requires LLVM, Python 3)."""
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
from generate_selection_hooks import generate as generate_selection_hooks
from generate_status_hooks import generate as generate_status_hooks

ROOT = Path(__file__).resolve().parent
OUT = ROOT / 'build'
sys.path.insert(0, str(ROOT.parent))
import orig_words  # noqa: E402

# The user's own original main: the ExeFS directory (or the main NSO) as the first argument, else MK8_EXEFS or
# MK8_ORIGINAL_MAIN. Every original game word below is read from it by address (W); none is stored in this repo. The .S
# stubs take theirs from build/orig_words.h (MK8_ORIG_<address>), which main() writes from the same dump.
ORIG = orig_words.load(sys.argv[1] if len(sys.argv) > 1 else None)
W = ORIG.word
B = lambda address: ORIG.bytes(address, 4).hex()   # little-endian hex, as the manifest records it
I = ORIG.instruction   # the original instruction's text, disassembled from the dump
IM = lambda address: re.sub(r'^orr (w[0-9]+|x[0-9]+), [wx]zr, ', r'mov \1, ', I(address))   # its mov alias
LLVM = orig_words.LLVM   # LLVM_BIN, else %ProgramFiles%/LLVM/bin, else the clang on PATH
CLANG = orig_words.tool('clang')
LD = orig_words.tool('ld.lld')
OBJCOPY = orig_words.tool('llvm-objcopy')
NM = orig_words.tool('llvm-nm')
READOBJ = orig_words.tool('llvm-readobj')

# M5a D1: the six row-owner thunks whose owner load is hooked, with
# the accessor each one branches to. The stub resumes at site + 4 and counts
# skips in slot order.
M5A_ROW_THUNKS = (
    (0x4274DC, 0x430B58), (0x4274E8, 0x430BF0), (0x4274F0, 0x430C10),
    (0x4274F8, 0x430C20), (0x42750C, 0x430CB8), (0x42752C, 0x430CEC),
)
# Branch-back placeholders (`.word 0x14000000`) resolved to main-relative
# targets: symbol -> target.
M5A_RESUMES = {'mk8_hook_null_local_resume': 0x7DF028}
M5A_RESUMES.update({f'mk8_hook_row_skip_{site:x}_resume': site + 4
                    for site, _ in M5A_ROW_THUNKS})
# M5b: the context-record stub replaces the record-count compare and has two branch-back
# placeholders: the original csel (site + 4) and the record loop's tail.
M5B_CTX_RECORD = 0x7F7ED0
M5B_CTX_SKIP = 0x7F7EF8
M5A_RESUMES['mk8_hook_ctx_record_resume'] = M5B_CTX_RECORD + 4
M5A_RESUMES['mk8_hook_ctx_record_skip'] = M5B_CTX_SKIP
M5A_RESUMES['mk8_spare_publish_resume'] = 0xCE0B0
M5A_RESUMES['mk8_spare_withdraw_native'] = 0xC8C78
M5A_RESUMES['mk8_spare_withdraw_cleanup'] = 0xCE1E8

# M5a-v2: the observe/F0 hook replaces the call at 0x4BA894, the applet-result
# mirror replaces the call at 0x872348, and the tick counter replaces the first
# word of vt[0x30] at 0xCB418. The two BL stubs call the original function through a
# `bl` placeholder (`.word 0x94000000`) that this build resolves to the main-relative
# target; the tick stub resumes with a `b` at 0xCB41C. Five ordinal-4 literals feeding
# GetPad(padmgr, 0x11, ordinal) at 0x6298F4 are the handheld lookups (see README).
M5A_V2_SCENE_VALID = 0x4BA894
M5A_V2_APPLET_RESULT = 0x872348
M5A_V2_CTRL_TICK = 0xCB418
M5A_V2_HANDHELD_SITES = (0xC9E74, 0x7DEA7C, 0x7DEBA0, 0x7DED64, 0x7DEE78)
M5A_BL_CALLS = {'mk8_hook_scene_valid_call': 0x8CE75C,
                'mk8_hook_applet_result_call': 0x7D68A4}
M5A_RESUMES['mk8_hook_ctrl_tick_resume'] = M5A_V2_CTRL_TICK + 4

# C7-S0 (character-select cursor plan, step S0): seven entry guards on the manager natives, whose
# player index is w1, and a census at the UI input getter 0x8CF66C, whose index is w0. Each stub
# replays the displaced first instruction and branches back to site + 4, so the native path is
# always taken (runtime/c7_hooks.S). (site, name, original word, displaced instruction), slot order.
C7_GUARDS = (
    (0x8BF908, 'select', W(0x8BF908), I(0x8BF908)),
    (0x8CAD28, 'state_reader', W(0x8CAD28), I(0x8CAD28)),
    (0x8C04B8, 'decide', W(0x8C04B8), I(0x8C04B8)),
    (0x8C0D9C, 'cursor_getter', W(0x8C0D9C), I(0x8C0D9C)),
    (0x8C0478, 'state_6_7', W(0x8C0478), I(0x8C0478)),
    (0x8C0548, 'state_7_3', W(0x8C0548), I(0x8C0548)),
    (0x8C0004, 'activate_row', W(0x8C0004), I(0x8C0004)),
)
C7_GETTER = (0x8CF66C, W(0x8CF66C), I(0x8CF66C))
M5A_RESUMES.update({f'mk8_hook_c7_{site:x}_resume': site + 4 for site, *_ in C7_GUARDS})
M5A_RESUMES['mk8_hook_c7_getter_resume'] = C7_GETTER[0] + 4

# C8 (M5b race-binding fixes F1..F5): four stubs (runtime/c8_hooks.S) and their telemetry block and
# helpers (runtime/c8_bind.c), both linked after everything else. (site, original word, displaced
# instruction). F1 replaces the five D-map stores that index the map by the unbounded count of
# type-0 seats; F2 the bound, the getter call and (with F3) the SetKind call of the kind-0 loop.
C8_DMAP_SITES = (0x879314, 0x8793C8, 0x879B68, 0x879ED0, 0x87BE24)
C8_DMAP_WORD = W(C8_DMAP_SITES[0])  # the D-map store, the same word at all five sites
C8_LOOP_BOUND = (0x4BAF8C, W(0x4BAF8C), I(0x4BAF8C))
C8_GETTER = (0x4BAFB8, W(0x4BAFB8), I(0x4BAFB8))
C8_SETKIND = (0x4BAFC8, W(0x4BAFC8), I(0x4BAFC8))
C8_SETKIND_NATIVE = 0x4200C0
M5A_RESUMES['mk8_hook_bind_setkind_native'] = C8_SETKIND_NATIVE
BIND_MAGIC = 0x4D4B3842494E4431  # "MK8BIND1"
BIND_SIZE = 0x138
# mk8_bind schema: (name, kind, count, offset) in the order of the compiled `mk8_bind_layout` words
# (c8_bind.c) after its two header words.
BIND_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('dmap_hi_writes', 'u64', 4, 0x010),
    ('dmap_dropped', 'u64', 1, 0x030), ('dmap_hi', 'u32', 4, 0x038),
    ('dmap_hi_mask', 'u32', 1, 0x048), ('dmap_last_idx', 'u32', 1, 0x04C),
    ('dmap_last_val', 'u32', 1, 0x050), ('dmap_last_lr', 'u64', 1, 0x058),
    ('loop_calls', 'u64', 1, 0x060), ('loop_widened', 'u64', 1, 0x068),
    ('loop_last_r', 'u32', 1, 0x070), ('loop_last_n', 'u32', 1, 0x074),
    ('loop_last_bound', 'u32', 1, 0x078), ('loop_skip_scene', 'u32', 1, 0x07C),
    ('getter_reroutes', 'u64', 4, 0x080), ('getter_last_p', 'u32', 1, 0x0A0),
    ('setkind_calls', 'u64', 4, 0x0A8), ('setkind_last_p', 'u32', 1, 0x0C8),
    ('setkind_last_rec', 's32', 1, 0x0CC), ('rec_seen', 's32', 4, 0x0D0),
    ('rec_agree', 'u32', 1, 0x0E0), ('rec_disagree', 'u32', 1, 0x0E4),
    ('setter_calls', 'u64', 4, 0x0E8), ('setter_skip_unset', 'u64', 1, 0x108),
    ('setter_skip_rec', 'u64', 1, 0x110), ('setter_skip_scene', 'u64', 1, 0x118),
    ('setter_last_ids', 'u32', 4, 0x120), ('setter_last_rec', 's32', 1, 0x130),
    ('setter_last_p', 'u32', 1, 0x134),
)
BIND_LAYOUT_WORDS = 2 + len(BIND_SPECS)

# V1 (draw-log telemetry for the 5..8 player render decision, R5 draw_log_hook): two B stubs
# (runtime/v1_hooks.S) and the mk8_draw block (runtime/v1_log.c), both linked after everything else.
# The trampoline at the entry of the kind-0 layer draw 0x694558 (single caller: the bl at 0x691620) logs,
# then replays the first four words of the function (all PC-independent) and resumes at 0x694568; the
# frame counter is a stub at the entry of the per-frame camera rebind 0x3CBFA8 (single caller 0x3C46EC).
V1_DRAW_SITE = 0x694558
V1_DRAW_WORDS = tuple(W(V1_DRAW_SITE + 4 * i) for i in range(4))
V1_DRAW_TEXT = tuple(I(V1_DRAW_SITE + 4 * i) for i in range(4))
V1_DRAW_RESUME = 0x694568  # the first word that is not displaced
V1_FRAME = (0x3CBFA8, W(0x3CBFA8), I(0x3CBFA8))
M5A_RESUMES['mk8_hook_v1_draw_resume'] = V1_DRAW_RESUME
M5A_RESUMES['mk8_hook_v1_frame_resume'] = V1_FRAME[0] + 4
DRAW_MAGIC = 0x4D4B384452415731  # "MK8DRAW1"
DRAW_SIZE = 0x3200
DRAW_RING_CAP, DRAW_REC_SIZE, DRAW_TYPES = 64, 0xC0, 32
DRAW_VALID_BITS = {'region': 1, 'target': 2, 'exec': 4}
# mk8_draw schema: (name, kind, count, offset) in the order of the compiled `mk8_draw_layout` words
# (v1_log.c) after its two header words; `rec` is the 0xC0-byte record of DRAW_REC_SPECS.
DRAW_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('ring_cap', 'u32', 1, 0x00C),
    ('rec_size', 'u32', 1, 0x010), ('frame', 'u32', 1, 0x014), ('next_seq', 'u64', 1, 0x018),
    ('dropped', 'u64', 1, 0x020), ('calls', 'u64', 1, 0x028), ('null_d', 'u64', 1, 0x030),
    ('bad_d', 'u64', 1, 0x038), ('bad_exec', 'u64', 1, 0x040), ('bad_region', 'u64', 1, 0x048),
    ('bad_target', 'u64', 1, 0x050), ('type_overflow', 'u64', 1, 0x058),
    ('type_overflow_max', 'u32', 1, 0x060), ('type_calls', 'u64', 32, 0x100),
    ('ring', 'rec', 64, 0x200),
)
DRAW_REC_SPECS = (
    ('seq', 'u64', 1, 0x00), ('tick', 'u64', 1, 0x08), ('lr', 'u64', 1, 0x10),
    ('exec', 'u64', 1, 0x18), ('ctx', 'u64', 1, 0x20), ('layer', 'u64', 1, 0x28),
    ('key', 'u32', 1, 0x30), ('type_id', 'u32', 1, 0x34), ('rect', 'u32', 4, 0x38),
    ('bounds', 'u32', 5, 0x48), ('valid', 'u32', 1, 0x5C), ('camera', 'u64', 1, 0x60),
    ('region', 'u64', 1, 0x68), ('aspect', 'u32', 1, 0x70), ('dirty', 'u8', 1, 0x74),
    ('d78', 'u16', 1, 0x76), ('exec_flags', 'u32', 1, 0x78), ('exec_byte8', 'u8', 1, 0x7C),
    ('target', 'u64', 1, 0x80), ('tgt', 'u32', 6, 0x88), ('frame', 'u32', 1, 0xA0),
)
DRAW_LAYOUT_WORDS = 2 + len(DRAW_SPECS) + len(DRAW_REC_SPECS) + 3

# C7-S1 (P5-P8 character-select cursors, steps S1a..S1c): seven records (runtime/c7s1_hooks.S) and their
# C helpers and mk8_cs1 telemetry block (runtime/c7s1.c), both linked after everything else so that the
# 197 earlier records stay byte-identical. (site, stub symbol, call, original word, displaced instruction).
# S1a: the tail of the poll wrapper (B) and the Chara manager reset (BL-wrap); S1b: the tail of the cursor
# builder; S1c: the tail of the tick and three redirects inside the cursor update 0x8C074C.
C7S1_SITES = (
    (0x8C05E4, 'mk8_hook_c7s1_poll_tail', 'b', W(0x8C05E4), I(0x8C05E4)),
    (0x4B5DE4, 'mk8_hook_c7s1_reset', 'bl', W(0x4B5DE4), I(0x4B5DE4)),
    (0x49AC90, 'mk8_hook_c7s1_build', 'bl', W(0x49AC90), I(0x49AC90)),
    (0x8C073C, 'mk8_hook_c7s1_tick', 'bl', W(0x8C073C), I(0x8C073C)),
    (0x8C0798, 'mk8_hook_c7s1_focus', 'bl', W(0x8C0798), I(0x8C0798)),
    (0x8C07E4, 'mk8_hook_c7s1_cursor', 'bl', W(0x8C07E4), I(0x8C07E4)),
    (0x8C0800, 'mk8_hook_c7s1_row', 'bl', W(0x8C0800), I(0x8C0800)),
)
# `bl` placeholders (`.word 0x94000000`) in those stubs that this build resolves to main-relative targets.
C7S1_BL_CALLS = {'mk8_hook_c7s1_poll_native_call': 0x8C05F4,
                 'mk8_hook_c7s1_reset_native_call': 0x8BF81C,
                 'mk8_c7s1_phase_native_call': 0x442D84}
CS1_MAGIC = 0x4D4B384353313031  # "MK8CS101"
CS1_SIZE = 0x4A8
# mk8_cs1 schema: (name, kind, count, offset) in the order of the compiled `mk8_cs1_layout` words (c7s1.c)
# after its two header words.
CS1_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('poll_tail_calls', 'u64', 1, 0x010),
    ('poll_gate_r', 'u64', 1, 0x018), ('poll_gate_scene', 'u64', 1, 0x020),
    ('poll_last_mgr', 'u64', 1, 0x028), ('poll_calls', 'u64', 4, 0x030),
    ('gate_focus', 'u64', 4, 0x050), ('gate_scene', 'u64', 4, 0x070), ('gate_state', 'u64', 4, 0x090),
    ('no_desc', 'u64', 4, 0x0B0), ('no_input', 'u64', 4, 0x0D0), ('bits_nz', 'u64', 4, 0x0F0),
    ('sel_calls', 'u64', 4, 0x110), ('sel_true', 'u64', 4, 0x130), ('activated', 'u64', 4, 0x150),
    ('focus_hi', 'u64', 4, 0x170), ('focus_changes', 'u64', 4, 0x190), ('bits_last', 'u32', 4, 0x1B0),
    ('bits_or', 'u32', 4, 0x1C0), ('row_state', 'u32', 4, 0x1D0), ('row_sel', 'u32', 4, 0x1E0),
    ('act_status', 'u32', 4, 0x1F0), ('reset_calls', 'u64', 1, 0x200), ('reset_rows', 'u64', 1, 0x208),
    ('reset_skip', 'u64', 1, 0x210), ('build_calls', 'u64', 1, 0x218), ('build_skip_r', 'u64', 1, 0x220),
    ('build_dup', 'u64', 1, 0x228), ('build_owner', 'u64', 1, 0x230), ('cursor_ptr', 'u64', 4, 0x238),
    ('find_ok_mask', 'u32', 1, 0x258), ('created_mask', 'u32', 1, 0x25C),
    ('build_last_r', 'u32', 1, 0x260), ('alloc_fail_mask', 'u32', 1, 0x264),
    ('tick_calls', 'u64', 4, 0x268), ('tick_native', 'u64', 4, 0x288),
    ('tick_skip_focus', 'u64', 4, 0x2A8), ('tick_skip_cursor', 'u64', 4, 0x2C8),
    ('tick_skip_idle', 'u64', 4, 0x2E8), ('hk_focus', 'u64', 4, 0x308), ('hk_cursor', 'u64', 4, 0x328),
    ('hk_row', 'u64', 4, 0x348), ('snaps', 'u64', 4, 0x368), ('cur_vis_mask', 'u32', 1, 0x388),
    ('target_valid_mask', 'u32', 1, 0x38C), ('target_xy', 'u32', 8, 0x390),
    ('lazy_calls', 'u64', 1, 0x3B0), ('lazy_builds', 'u64', 1, 0x3B8), ('lazy_skip_owner', 'u64', 1, 0x3C0),
    ('lazy_skip_dup', 'u64', 1, 0x3C8), ('lazy_skip_cursor0', 'u64', 1, 0x3D0),
    ('lazy_owner', 'u64', 1, 0x3D8), ('lazy_from_poll', 'u32', 1, 0x3E0), ('lazy_from_tick', 'u32', 1, 0x3E4),
    ('lazy_last_r', 'u32', 1, 0x3E8), ('lazy_src_builder', 'u32', 1, 0x3EC),
    ('lazy_owner_diff', 'u32', 1, 0x3F0),
    # C11: appended, nothing above moves.
    ('find_owner', 'u64', 1, 0x3F8), ('native_owner', 'u64', 1, 0x400), ('owner_shape_ok', 'u32', 1, 0x408),
    ('make_attempts', 'u32', 1, 0x40C), ('make_retry_skips', 'u32', 1, 0x410),
    ('make_shape_fail', 'u32', 1, 0x414), ('make_done_r', 'u32', 1, 0x418),
    # CX5: appended, nothing above moves.
    ('heap_used', 'u64', 1, 0x420), ('heap_previous', 'u64', 1, 0x428),
    ('heap_found', 'u32', 1, 0x430), ('heap_skip_no_heap', 'u32', 1, 0x434),
    # CX9: appended, nothing above moves.
    ('page_heap', 'u64', 1, 0x438), ('page_heap_front', 'u64', 1, 0x440), ('page_heap_back', 'u64', 1, 0x448),
    ('page_heap_size', 'u64', 1, 0x450), ('parent_heap', 'u64', 1, 0x458),
    ('heap_free_before', 'u64', 1, 0x460), ('heap_free_after', 'u64', 1, 0x468),
    ('heap_max_before', 'u64', 1, 0x470), ('alloc_result', 'u64', 1, 0x478),
    ('page_heap_vptr', 'u64', 1, 0x480), ('parent_heap_vptr', 'u64', 1, 0x488),
    ('page_heap_class', 'u32', 1, 0x490), ('parent_heap_class', 'u32', 1, 0x494),
    ('heap_class', 'u32', 1, 0x498), ('heap_choice', 'u32', 1, 0x49C), ('heap_skip_no_room', 'u32', 1, 0x4A0),
)
CS1_LAYOUT_WORDS = 2 + len(CS1_SPECS)

# C9 (local-controller input attach, pool-reset rebind): three records (runtime/c9_hooks.S) and their C helpers
# and mk8_c9 telemetry block (runtime/c9_attach.c), both linked after everything else so that the 204 earlier
# records stay byte-identical. (site, stub symbol, call, original word, displaced instruction). The setpad
# stub wraps the SetPad call of the assign virtual 0xCBECC; the two reset stubs sit at the two exits of the
# pool reset 0x7D5E20 (frame built, x19 = pool).
C9_SITES = (
    (0xCBF1C, 'mk8_hook_c9_setpad', 'bl', W(0xCBF1C), I(0xCBF1C)),
    (0x7D5F44, 'mk8_hook_c9_reset_tail', 'b', W(0x7D5F44), I(0x7D5F44)),
    (0x7D5F50, 'mk8_hook_c9_reset_ret', 'b', W(0x7D5F50), I(0x7D5F50)),
)
C9_BL_CALLS = {'mk8_hook_c9_setpad_native_bl': 0x7DE8F4, 'mk8_hook_c9_reset_tail_native_bl': 0x7DE7F4}
C9_RESUMES = {'mk8_hook_c9_setpad_native_b': 0x7DE8F4, 'mk8_hook_c9_reset_tail_native_b': 0x7DE7F4,
              'mk8_hook_c9_reset_ret_resume': 0x7D5F54}
M5A_BL_CALLS.update(C9_BL_CALLS)
M5A_RESUMES.update(C9_RESUMES)
C9_MAGIC = 0x4D4B384339415454  # "MK8C9ATT"
C9_SIZE = 0x270
# mk8_c9 schema: (name, kind, count, offset) in the order of the compiled `mk8_c9_layout` words (c9_attach.c)
# after its two header words.
C9_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('set_calls', 'u64', 4, 0x010),
    ('attach_calls', 'u64', 4, 0x030), ('attach_dup', 'u64', 4, 0x050), ('skip_local', 'u64', 4, 0x070),
    ('skip_pad', 'u64', 4, 0x090), ('skip_vt', 'u64', 4, 0x0B0), ('last_ctrl', 'u64', 4, 0x0D0),
    ('last_pad', 'u64', 4, 0x0F0), ('pad_before', 'u64', 4, 0x110), ('pad_after', 'u64', 4, 0x130),
    ('key_ctrl', 'u64', 4, 0x150), ('key_pad', 'u64', 4, 0x170), ('lst_before', 'u32', 4, 0x190),
    ('lst_after', 'u32', 4, 0x1A0), ('key_epoch', 'u32', 4, 0x1B0), ('reset_tail_calls', 'u64', 1, 0x1C0),
    ('reset_ret_calls', 'u64', 1, 0x1C8), ('reset_skip_r', 'u64', 1, 0x1D0),
    ('reset_skip_locals', 'u64', 1, 0x1D8), ('reset_extra_calls', 'u64', 4, 0x1E0),
    ('reset_skip_null', 'u64', 4, 0x200), ('reset_skip_assigned', 'u64', 4, 0x220),
    ('reset_last_local', 'u64', 4, 0x240), ('reset_last_r', 'u32', 1, 0x260),
    ('reset_last_count', 'u32', 1, 0x264), ('reset_extra_mask', 'u32', 1, 0x268),
)
C9_LAYOUT_WORDS = 2 + len(C9_SPECS)

# C10 (un-suspend of the local controllers 4..7): one record (runtime/c10_hooks.S) whose C helper and mk8_c10
# telemetry block (runtime/c10_unsuspend.c) are linked after everything else so that the 207 earlier records stay
# byte-identical. The stub wraps the only call of the native inverse 0x7D6948 of the applet-result setter 0x7D68A4
# (inside 0x87B5D0, x0 = the pool): the native clears bit 3 at +0x270 and +0x610 of the locals 0..3, the helper does
# the same for the locals 4..7 that the F2 mirror suspended.
# (site, stub symbol, call, original word, displaced instruction)
C10_SITES = (
    (0x87B650, 'mk8_hook_c10_unsuspend', 'bl', W(0x87B650), I(0x87B650)),
)
C10_BL_CALLS = {'mk8_hook_c10_unsuspend_native_bl': 0x7D6948}
M5A_BL_CALLS.update(C10_BL_CALLS)
C10_MAGIC = 0x4D4B38433130554E  # "MK8C10UN"
C10_SIZE = 0x40
# mk8_c10 schema: (name, kind, count, offset) in the order of the compiled `mk8_c10_layout` words (c10_unsuspend.c)
# after its two header words.
C10_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('calls', 'u64', 1, 0x10),
    ('cleared_mask', 'u32', 1, 0x18), ('cleared_count', 'u64', 4, 0x20),
)
C10_LAYOUT_WORDS = 2 + len(C10_SPECS)

# C12 (fifth 3D view: V1 3x2 layout, V2.0 layer 11 shows P4's camera, V2.0b owner attach, V2c owner view count): five records
# The original three stubs/helpers remain in runtime/c12_hooks.S and runtime/c12_view5.c. V2.0b's stub/helper are
# runtime/c12_v2b_hooks.S and runtime/c12_v2b.c, linked after S2 so every earlier text entry stays put; V2c's are
# runtime/c12_v2c_hooks.S and runtime/c12_v2c.c, linked after V2.0b for the same reason. Hooks A and B wrap the two calls of the render-layer
# manager's rect writer 0x3CCF24(RLM, flag): the helper stores geometry entries 4..7 first, the native runs after it with
# the caller's argument registers. Hook C wraps the only call of the per-frame camera bind 0x3CBFA8(RLM): the native runs
# first, then the helper copies camera[3] and region r3 into layer 11's own camera and region. The owner hook wraps
# selected-layer attach 0x3CCBE8, then conditionally calls the Extra-vector binder 0x3CCD18. The count hook replaces the
# literal 4 (the per-view record count of the race render owner) at 0x3C49C4 in the owner creation 0x3C48E4 with
# a call that returns the human count (5 or 6) or the native 4; it has no native call. The link also wraps mk8_c12_frame
# (`--wrap`): the unchanged hook C stub then calls the V2c wrapper, which interlocks the V2.0 enable path.
# (site, stub symbol, call, original word, displaced instruction)
C12_SITES = (
    (0x3CBD38, 'mk8_hook_c12_a', 'bl', W(0x3CBD38), I(0x3CBD38)),
    (0x3CC5FC, 'mk8_hook_c12_b', 'bl', W(0x3CC5FC), I(0x3CC5FC)),
    (0x3C46EC, 'mk8_hook_c12_frame', 'bl', W(0x3C46EC), I(0x3C46EC)),
    (0x3C6BBC, 'mk8_hook_c12_owner', 'bl', W(0x3C6BBC), I(0x3C6BBC)),
    (0x3C49C4, 'mk8_hook_c12_count', 'bl', W(0x3C49C4), IM(0x3C49C4)),
)
C12_BL_CALLS = {'mk8_hook_c12_a_native_bl': 0x3CCF24, 'mk8_hook_c12_b_native_bl': 0x3CCF24,
                'mk8_hook_c12_frame_native_bl': 0x3CBFA8, 'mk8_hook_c12_owner_native_bl': 0x3CCBE8}
M5A_BL_CALLS.update(C12_BL_CALLS)
C12_MAGIC = 0x4D4B384331325635  # "MK8C12V5"
C12_SIZE = 0x250
# mk8_c12 schema: (name, kind, count, offset) in the order of the compiled `mk8_c12_layout` words (c12_view5.c) after
# its two header words.
C12_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('calls', 'u64', 3, 0x010),
    ('guard_pass', 'u64', 3, 0x028), ('guard_fail', 'u64', 4, 0x040), ('last_reason', 'u32', 1, 0x060),
    ('last_humans', 'u32', 1, 0x064), ('last_layout', 'u32', 1, 0x068), ('bdc_bits', 'u32', 1, 0x06C),
    ('v1_applied', 'u64', 1, 0x070), ('v1_skip_off', 'u64', 1, 0x078), ('v1_entries', 'u32', 16, 0x080),
    ('v2_calls', 'u64', 1, 0x0C0), ('v2_copies', 'u64', 1, 0x0C8), ('v2_skip_map_null', 'u64', 1, 0x0D0),
    ('v2_skip_bdc', 'u64', 1, 0x0D8), ('map_null_mask', 'u32', 1, 0x0E0), ('l11_fail_mask', 'u32', 1, 0x0E4),
    ('l11_ok', 'u64', 1, 0x0E8), ('l11_fail', 'u64', 1, 0x0F0), ('d11', 'u64', 1, 0x0F8),
    ('shown_d11', 'u64', 1, 0x100), ('vis_set', 'u64', 1, 0x108), ('vis_hide', 'u64', 1, 0x110),
    ('act_set', 'u64', 1, 0x118), ('act_clear', 'u64', 1, 0x120), ('last_rect', 'u32', 4, 0x128),
    ('last_a', 'u32', 5, 0x138), ('aspect_bits', 'u32', 1, 0x14C), ('a_skip_mode', 'u64', 1, 0x150),
    ('de4_copies', 'u64', 1, 0x158), ('de4_skip', 'u64', 1, 0x160), ('cam_vptr_native', 'u64', 1, 0x168),
    ('cam_vptr_extra', 'u64', 1, 0x170), ('cam_vptr_diff', 'u64', 1, 0x178), ('d11_flags78', 'u32', 1, 0x180),
    ('d11_b79', 'u32', 1, 0x184), ('d11_b7e', 'u32', 1, 0x188),
    ('owner_bind_calls', 'u64', 1, 0x190), ('owner_bind_skips', 'u64', 8, 0x198),
    ('d11_owner', 'u64', 1, 0x1D8), ('d11_slot', 'u32', 1, 0x1E0), ('owner_expected', 'u64', 1, 0x1E8),
    ('count_calls', 'u64', 1, 0x1F0), ('count_applied', 'u64', 1, 0x1F8), ('count_skips', 'u64', 4, 0x200),
    ('count_last', 'u32', 1, 0x220), ('count_humans', 'u32', 1, 0x224), ('count_mode', 'u32', 1, 0x228),
    ('owner_count_f0', 'u32', 1, 0x22C), ('owner_records_f8', 'u64', 1, 0x230), ('rec_link_390', 'u64', 1, 0x238),
    ('v2_skip_slot', 'u64', 1, 0x240), ('v2_last_slot', 'u32', 1, 0x248),
)
C12_LAYOUT_WORDS = 2 + len(C12_SPECS)
# C12 V2.1 (the view directors Z of the race camera director M): two records (runtime/c12_v21_hooks.S) and the frame helper,
# the M-init count helper, the switches and the mk8_v21 block (runtime/c12_v21.c), linked after V2c so that every earlier
# record and text entry stays put. 0xCEE50 is the capacity literal 4 of M's view-director array in the M init
# 0xCEDC4 (BL to a stub that returns w1 = 6 or 4 and keeps every other register and NZCV); 0x7F843C is the entry of the
# ctx record flipper 0x7F843C(ctx, k), whose clamp sends k >= 5 to record 0 (B to a stub: k >= 5 returns without writing,
# below 5 the displaced word is replayed and 0x7F8440 resumes). The frame helper is the last link of the frame-hook chain:
# the one reference of c12_v2c.o to the V2.0 helper (`__real_mk8_c12_frame`) is renamed to mk8_v21_frame at build time, and
# mk8_v21_frame calls `__real_mk8_c12_frame` itself. (site, stub symbol, call, original word, displaced instruction)
V21_SITES = (
    (0xCEE50, 'mk8_hook_v21_count', 'bl', W(0xCEE50), IM(0xCEE50)),
    (0x7F843C, 'mk8_hook_v21_ctxflip', 'b', W(0x7F843C), I(0x7F843C)),
)
V21_RESUMES = {'mk8_hook_v21_ctxflip_resume': 0x7F8440}
M5A_RESUMES.update(V21_RESUMES)
V21_MAGIC = 0x4D4B385632315A43  # "MK8V21ZC"
V21_SIZE = 0x300
# mk8_v21 schema: (name, kind, count, offset) in the order of the compiled `mk8_v21_layout` words (c12_v21.c) after its two
# header words.
V21_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008),
    ('zcount_calls', 'u64', 1, 0x010), ('zcount_applied', 'u64', 1, 0x018), ('zcount_skips', 'u64', 4, 0x020),
    ('zcount_m', 'u64', 1, 0x040), ('zcount_last', 'u32', 1, 0x048), ('zcount_humans', 'u32', 1, 0x04C),
    ('zcount_m_vptr', 'u64', 1, 0x050),
    ('ctxflip_calls', 'u64', 8, 0x058), ('ctxflip_other', 'u64', 1, 0x098), ('ctxflip_skipped', 'u64', 1, 0x0A0),
    ('ctxflip_last_lr', 'u64', 1, 0x0A8), ('ctxflip_last_k', 'u32', 1, 0x0B0),
    ('frame_calls', 'u64', 1, 0x0B8), ('frame_work', 'u64', 1, 0x0C0), ('v20_pass_frames', 'u64', 1, 0x0C8),
    ('frame_skips', 'u64', 10, 0x0D0), ('chain_fail', 'u64', 8, 0x120), ('last_skip', 'u32', 1, 0x160),
    ('last_chain_fail', 'u32', 1, 0x164), ('last_humans', 'u32', 1, 0x168), ('x_flags', 'u32', 1, 0x16C),
    ('x_ptr', 'u64', 1, 0x170), ('y_ptr', 'u64', 1, 0x178), ('m_ptr', 'u64', 1, 0x180), ('m_vptr', 'u64', 1, 0x188),
    ('m_count', 'u32', 1, 0x190), ('m_cap', 'u32', 1, 0x194), ('m_data', 'u64', 1, 0x198),
    ('z4', 'u64', 1, 0x1A0), ('z5', 'u64', 1, 0x1A8), ('z_fail_mask', 'u32', 1, 0x1B0),
    ('z_samples', 'u64', 1, 0x1B8), ('z_k', 'u32', 2, 0x1C0), ('z_mode', 'u32', 2, 0x1C8), ('z_target', 'u32', 2, 0x1D0),
    ('z_spectator', 'u32', 2, 0x1D8), ('z_cut', 'u32', 2, 0x1E0), ('z_cam', 'u32', 18, 0x1E8),
    ('z_cam_changes', 'u64', 2, 0x230),
    ('spec_calls', 'u64', 1, 0x240), ('spec_m', 'u64', 1, 0x248), ('spec_frame', 'u64', 1, 0x250),
    ('spec_z5_f4', 'u32', 1, 0x258), ('spec_z5_target', 'u32', 1, 0x25C), ('spec_z4_target', 'u32', 1, 0x260),
    ('cam_src_last', 'u32', 1, 0x264), ('cam_copies', 'u64', 1, 0x268), ('cam_mismatch', 'u64', 1, 0x270),
    ('cam_skip_nopass', 'u64', 1, 0x278), ('cam_skip_bad', 'u64', 1, 0x280), ('cam_src_ptr', 'u64', 1, 0x288),
    ('cam_vptr_src', 'u64', 1, 0x290), ('cam_vptr_extra', 'u64', 1, 0x298),
    ('lod_copies', 'u64', 1, 0x2A0), ('lod_skips', 'u64', 4, 0x2A8), ('lod_last', 'u32', 1, 0x2C8),
    ('lod_owner_count', 'u32', 1, 0x2CC),
    ('nv_hides', 'u64', 1, 0x2D0), ('nv_already_hidden', 'u64', 1, 0x2D8), ('nv_skip_nopass', 'u64', 1, 0x2E0),
    ('nv_skip_bad', 'u64', 1, 0x2E8), ('nv_d11', 'u64', 1, 0x2F0), ('nv_flags_before', 'u32', 1, 0x2F8),
    ('nv_flags_after', 'u32', 1, 0x2FC),
)
V21_LAYOUT_WORDS = 2 + len(V21_SPECS)
# The mk8_c12 fields c12_v21.c reads (runtime/c12_v21_layout.h MK8_V21_C12_*); asserted against C12_SPECS below.
V21_C12_OFFSETS = {'v2_copies': 0x0C8, 'shown_d11': 0x100}
# CS2 (the 5..8 player character select laid out as the Switch 2 build does it): five records (runtime/cs2_hooks.S) in the
# layout-name picker 0x4BE6E8 and the layout loader 0x4BE764, their C helpers and the mk8_cs2 block (runtime/cs2_chara.c),
# linked after V2.1 so that every earlier record and text entry stays put. They replace the three static records of the
# earlier packages (0xEEB550 `Multi` -> `8pl`, 0x4BE8EC `mov w20, #8`, 0x4BED74 `orr w8, w8, #0xff`), which applied the 8pl
# layout to every Multi session: every stub returns the native value for R = [owner + 0x1FA4] <= 4 (or no owner, or R > 8),
# and for R 5..6 / 7..8 the 6pl / 8pl layout with N = 6 / 8 children, mask (1 << N) - 1, the L_Name toggle over all N and no
# L_CameraPlay loop. (site, stub symbol, call, original word, displaced instruction)
CS2_SITES = (
    (0x4BE6E8, 'mk8_hook_cs2_pick', 'b', W(0x4BE6E8), I(0x4BE6E8)),
    (0x4BE8EC, 'mk8_hook_cs2_count', 'bl', W(0x4BE8EC), IM(0x4BE8EC)),
    (0x4BEBC0, 'mk8_hook_cs2_name', 'bl', W(0x4BEBC0), I(0x4BEBC0)),
    (0x4BECE4, 'mk8_hook_cs2_camera', 'bl', W(0x4BECE4), I(0x4BECE4)),
    (0x4BED74, 'mk8_hook_cs2_mask', 'bl', W(0x4BED74), I(0x4BED74)),
)
CS2_HELPERS = {'mk8_hook_cs2_pick': 'mk8_cs2_pick', 'mk8_hook_cs2_count': 'mk8_cs2_count',
               'mk8_hook_cs2_name': 'mk8_cs2_name', 'mk8_hook_cs2_camera': 'mk8_cs2_camera',
               'mk8_hook_cs2_mask': 'mk8_cs2_mask'}
CS2_RESUMES = {'mk8_hook_cs2_pick_resume': 0x4BE6EC}
M5A_RESUMES.update(CS2_RESUMES)
CS2_MAGIC = 0x4D4B384353325357  # "MK8CS2SW"
CS2_SIZE = 0xE0
# mk8_cs2 schema: (name, kind, count, offset) in the order of the compiled `mk8_cs2_layout` words (cs2_chara.c) after its two
# header words.
CS2_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008),
    ('pick_calls', 'u64', 1, 0x010), ('pick_layout', 'u64', 3, 0x018), ('pick_last_id', 'u32', 1, 0x030),
    ('pick_last_r', 'u32', 1, 0x034), ('pick_last_layout', 'u32', 1, 0x038),
    ('count_calls', 'u64', 1, 0x040), ('count_widened', 'u64', 1, 0x048), ('count_last_r', 'u32', 1, 0x050),
    ('count_last_n', 'u32', 1, 0x054),
    ('mask_calls', 'u64', 1, 0x058), ('mask_widened', 'u64', 1, 0x060), ('mask_last_n', 'u32', 1, 0x068),
    ('mask_last_out', 'u32', 1, 0x06C),
    ('name_calls', 'u64', 1, 0x070), ('name_toggles', 'u64', 1, 0x078), ('name_sets', 'u64', 1, 0x080),
    ('name_misses', 'u64', 1, 0x088), ('name_last_n', 'u32', 1, 0x090), ('name_last_count', 'u32', 1, 0x094),
    ('camera_calls', 'u64', 1, 0x098), ('camera_skips', 'u64', 1, 0x0A0), ('camera_last_id', 'u32', 1, 0x0A8),
    ('camera_last_n', 'u32', 1, 0x0AC),
    ('cursor_frame', 'u32', 8, 0x0B0), ('last_scene', 'u64', 1, 0x0D0), ('last_r', 'u32', 1, 0x0D8),
    ('layout_mismatch', 'u32', 1, 0x0DC),
)
CS2_LAYOUT_WORDS = 2 + len(CS2_SPECS)
# C12 V2.2 (race cameras for five and six humans): one record (runtime/c12_v22_hooks.S) and the race-state helper, the frame
# helper, the switch and the mk8_v22 block (runtime/c12_v22.c), linked after CS2 so that every earlier record and text entry
# stays put. 0x87CF9C is the human-count compare in case 1 of the race-state handler 0x87CB78 (w8 = the human count): a BL to a stub that
# keeps x0..x18, x29, x30 and NZCV around mk8_v22_race(w8) and then executes the displaced compare for the native b.ne. The
# frame helper becomes the last link of the frame-hook chain: c12_v2c.o's reference to the V2.0 helper is renamed to
# mk8_v22_frame (it was mk8_v21_frame), which calls mk8_v21_frame and then does its own work. (site, stub symbol, call,
# original word, displaced instruction)
V22_SITES = (
    (0x87CF9C, 'mk8_hook_v22_race', 'bl', W(0x87CF9C), I(0x87CF9C)),
)
V22_MAGIC = 0x4D4B385632325243  # "MK8V22RC"
V22_SIZE = 0x1C8
# mk8_v22 schema: (name, kind, count, offset) in the order of the compiled `mk8_v22_layout` words (c12_v22.c) after its two
# header words.
V22_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008),
    ('race_calls', 'u64', 1, 0x010), ('race_n', 'u64', 8, 0x018), ('race_applied', 'u64', 1, 0x058),
    ('race_skips', 'u64', 8, 0x060), ('z4_writes', 'u64', 1, 0x0A0), ('z5_writes', 'u64', 1, 0x0A8),
    ('spec_calls', 'u64', 1, 0x0B0), ('race_last_n', 'u32', 1, 0x0B8), ('race_last_skip', 'u32', 1, 0x0BC),
    ('race_m', 'u64', 1, 0x0C0), ('race_m_count', 'u32', 1, 0x0C8), ('race_z_fail', 'u32', 1, 0x0CC),
    ('frame_calls', 'u64', 1, 0x0D0), ('frame_work', 'u64', 1, 0x0D8), ('frame_skips', 'u64', 8, 0x0E0),
    ('retargets', 'u64', 1, 0x120), ('v21_spec_suppressed', 'u64', 1, 0x128), ('frame_last_humans', 'u32', 1, 0x130),
    ('frame_last_skip', 'u32', 1, 0x134), ('lod_copies', 'u64', 1, 0x138), ('lod_records', 'u32', 1, 0x140),
    ('lod_last', 'u32', 1, 0x144), ('lod_skips', 'u64', 4, 0x148),
    ('z_target', 'u32', 2, 0x168), ('z_spectator', 'u32', 2, 0x170), ('z_cut', 'u32', 2, 0x178),
    ('diag_frames', 'u64', 1, 0x180), ('diag_fail', 'u64', 4, 0x188), ('diag_owner', 'u64', 1, 0x1A8),
    ('diag_factory', 'u64', 1, 0x1B0), ('diag_owner_count', 'u32', 1, 0x1B8), ('diag_view_byte', 'u32', 1, 0x1BC),
    ('diag_owner_count_max', 'u32', 1, 0x1C0), ('diag_view_changes', 'u32', 1, 0x1C4),
)
V22_LAYOUT_WORDS = 2 + len(V22_SPECS)
# P8 (the player table extended for players 6..8): the existing record 0x13D234 (the entry of the
# per-index entry writer 0x13D234(table, index, flag)) is re-pointed to mk8_hook_p8_table (runtime/p8_hooks.S), linked after
# V2.2 so that every earlier text entry stays put (mk8_hook_player_table in hooks.S stays in the module, unreached). The stub
# counts w1, calls mk8_extend_player_table for index 4 exactly as before and mk8_p8_extend (runtime/p8_table.c) for 5..7,
# replays the displaced word and resumes at 0x13D238. (site, stub symbol, call, original word, displaced instruction)
P8_SITES = (
    (0x13D234, 'mk8_hook_p8_table', 'b', W(0x13D234), I(0x13D234)),
)
P8_RESUMES = {'mk8_hook_p8_table_resume': 0x13D238}
M5A_RESUMES['mk8_hook_v3_voice_skip_resume'] = 0x3A8488   # v3_voice_guard.S: RecorderVoice after the replayed `sub`
M5A_RESUMES.update(P8_RESUMES)
P8_MAGIC = 0x4D4B38503854424C  # "MK8P8TBL"
P8_SIZE = 0x1C0
# mk8_p8 schema: (name, kind, count, offset) in the order of the compiled `mk8_p8_layout` words (p8_table.c) after its two
# header words. Per-index arrays of four are [index - 4].
P8_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('last_r', 'u32', 1, 0x00C),
    ('hist', 'u64', 9, 0x010), ('ext_calls', 'u64', 4, 0x058), ('ext_ok', 'u64', 4, 0x078), ('ext_fail', 'u64', 4, 0x098),
    ('built', 'u64', 4, 0x0B8), ('already', 'u64', 4, 0x0D8), ('fail_reason', 'u32', 4, 0x0F8),
    ('gate_skips', 'u64', 4, 0x108), ('last_index', 'u32', 1, 0x128), ('last_count', 'u32', 1, 0x12C),
    ('entry', 'u64', 4, 0x130), ('slot_before', 'u32', 4, 0x150), ('slot_after', 'u32', 4, 0x160),
    ('update_object', 'u64', 4, 0x170), ('view_object', 'u64', 4, 0x190), ('stage', 'u32', 4, 0x1B0),
)
P8_LAYOUT_WORDS = 2 + len(P8_SPECS)
# CS2-G (no null L_Name pane handed to native code for players 5..8): one record at the entry of the character-select scene's
# per-player name setter 0x4B4248(scene, p, sel, arg) (runtime/cs2g_hooks.S), its helper and the mk8_cs2g block
# (runtime/cs2g_guard.c), linked after P8 so that every earlier text entry stays put. The setter ends in 0x4BE204(entry) with
# entry = [[[scene + 0x728] + 0x1F0] + 8p], or 0 for p >= [page + 0x1E8]; the page is built before the player count is chosen,
# so a five-player session has the four-child Multi layout and P5's first hover handed 0x4BE204 a null entry (MEASURED). p < 4
# replays the displaced word and resumes at 0x4B424C; p >= 4 skips the native whenever child p is missing or null.
# (site, stub symbol, call, original word, displaced instruction)
CS2G_SITES = (
    (0x4B4248, 'mk8_hook_cs2g_lname', 'b', W(0x4B4248), I(0x4B4248)),
)
CS2G_RESUMES = {'mk8_hook_cs2g_lname_resume': 0x4B424C}
M5A_RESUMES.update(CS2G_RESUMES)
CS2G_MAGIC = 0x4D4B384353324744  # "MK8CS2GD"
CS2G_SIZE = 0x60
# mk8_cs2g schema: (name, kind, count, offset) in the order of the compiled `mk8_cs2g_layout` words (cs2g_guard.c) after its
# two header words.
CS2G_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('last_r', 'u32', 1, 0x00C),
    ('calls', 'u64', 1, 0x010), ('native', 'u64', 1, 0x018), ('skips', 'u64', 4, 0x020), ('skip_wild', 'u64', 1, 0x040),
    ('last_p', 'u32', 1, 0x048), ('last_reason', 'u32', 1, 0x04C), ('last_count', 'u32', 1, 0x050),
    ('last_sel', 'u32', 1, 0x054), ('last_page', 'u64', 1, 0x058),
)
CS2G_LAYOUT_WORDS = 2 + len(CS2G_SPECS)
# SCM (the 5..8 player character-select scenes built the way the Switch 2 build builds them): the stubs (runtime/scm_hooks.S),
# helpers, factories, the PartsM6/M8 init and the mk8_scm block (runtime/scm_scenes.c), linked after CS2-G so that every earlier
# text entry stays put. 0x404C04 (the CharaList4..7 registration) is re-pointed to mk8_hook_scm_reg_a, which runs the unchanged
# mk8_register_extra_chara first (mk8_hook_register_extra_chara stays in the module, unreached); 0x404DE4 registers Parts
# M6/M8 after Parts M4; 0x4BCB2C gives the CharaM6/M8 objects their Lyt in the CharaM4 init; seven selector answers and fifteen
# id-range reads follow. The CS2 picker and count helpers are wrapped (--wrap) so the layout follows the Lyt scene id, not R.
# The M5a scene-count record 0x4BCB04 (N = R in the CharaM4 constructor) is retired: the native M4 constructor is unpatched.
# (site, stub symbol, call, original word, displaced instruction)
SCM_SITES = (
    (0x404C04, 'mk8_hook_scm_reg_a', 'bl', W(0x404C04), I(0x404C04)),
    (0x404DE4, 'mk8_hook_scm_reg_b', 'bl', W(0x404DE4), I(0x404DE4)),
    (0x4BCB2C, 'mk8_hook_scm_chara_lyt', 'bl', W(0x4BCB2C), I(0x4BCB2C)),
    (0x4B0F38, 'mk8_hook_scm_sel_0', 'bl', W(0x4B0F38), I(0x4B0F38)),
    (0x4CBA08, 'mk8_hook_scm_sel_1', 'bl', W(0x4CBA08), I(0x4CBA08)),
    (0x4CBB6C, 'mk8_hook_scm_sel_2', 'bl', W(0x4CBB6C), I(0x4CBB6C)),
    (0x4CCC5C, 'mk8_hook_scm_sel_3', 'bl', W(0x4CCC5C), I(0x4CCC5C)),
    (0x495BD0, 'mk8_hook_scm_sel_4', 'bl', W(0x495BD0), I(0x495BD0)),
    (0x4B89C0, 'mk8_hook_scm_sel_5', 'bl', W(0x4B89C0), I(0x4B89C0)),
    (0x4CDEC4, 'mk8_hook_scm_sel_6', 'bl', W(0x4CDEC4), I(0x4CDEC4)),
    (0x4B70DC, 'mk8_hook_scm_range_0', 'bl', W(0x4B70DC), I(0x4B70DC)),
    (0x4B73E8, 'mk8_hook_scm_range_1', 'bl', W(0x4B73E8), I(0x4B73E8)),
    (0x4B8D00, 'mk8_hook_scm_range_2', 'bl', W(0x4B8D00), I(0x4B8D00)),
    (0x4BA9DC, 'mk8_hook_scm_range_3', 'bl', W(0x4BA9DC), I(0x4BA9DC)),
    (0x4BADF0, 'mk8_hook_scm_range_4', 'bl', W(0x4BADF0), I(0x4BADF0)),
    (0x4BB3C0, 'mk8_hook_scm_range_5', 'bl', W(0x4BB3C0), I(0x4BB3C0)),
    (0x4BB564, 'mk8_hook_scm_range_6', 'bl', W(0x4BB564), I(0x4BB564)),
    (0x4C07DC, 'mk8_hook_scm_range_7', 'bl', W(0x4C07DC), I(0x4C07DC)),
    (0x4C2324, 'mk8_hook_scm_range_8', 'bl', W(0x4C2324), I(0x4C2324)),
    (0x4C2F10, 'mk8_hook_scm_range_9', 'bl', W(0x4C2F10), I(0x4C2F10)),
    (0x4C3194, 'mk8_hook_scm_range_10', 'bl', W(0x4C3194), I(0x4C3194)),
    (0x4C3218, 'mk8_hook_scm_range_11', 'bl', W(0x4C3218), I(0x4C3218)),
    (0x4C3378, 'mk8_hook_scm_range_12', 'bl', W(0x4C3378), I(0x4C3378)),
    (0x4C3428, 'mk8_hook_scm_range_13', 'bl', W(0x4C3428), I(0x4C3428)),
    (0x4BE78C, 'mk8_hook_scm_lyt_self', 'bl', W(0x4BE78C), I(0x4BE78C)),
)
SCM_RETIRED = {0x4BCB04: ('mk8_hook_scene_count', W(0x4BCB04), IM(0x4BCB04))}
# (rd, rs, base, site index) of each `sub wD, wS, #base` range stub, in SCM_SITES order after the selectors.
SCM_RANGE = ((8, 8, 0x2F), (8, 8, 0x2F), (9, 8, 0x2F), (9, 9, 0x2F), (21, 23, 0x2F), (21, 8, 0x2F), (8, 8, 0x2F),
             (8, 21, 0x2C), (8, 8, 0x2C), (21, 8, 0x2C), (8, 8, 0x2C), (20, 8, 0x2C), (8, 8, 0x2C), (22, 8, 0x2C))
SCM_HELPERS = ('mk8_scm_register_a', 'mk8_scm_register_b', 'mk8_scm_chara_lyt', 'mk8_scm_select', 'mk8_scm_range',
               'mk8_scm_parts_init', 'mk8_scm_new_chara6', 'mk8_scm_new_chara8', 'mk8_scm_new_parts6', 'mk8_scm_new_parts8',
               '__wrap_mk8_cs2_pick', '__wrap_mk8_cs2_count')
SCM_MAGIC = 0x4D4B3853434D3638  # "MK8SCM68"
SCM_SIZE = 0x2C0
SCM_PARTS_VT_WORDS = 95
# mk8_scm schema: (name, kind, count, offset) in the order of the compiled `mk8_scm_layout` words (scm_scenes.c) after its two
# header words.
SCM_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('n_native', 'u32', 1, 0x00C),
    ('reg_calls', 'u64', 2, 0x010), ('reg_last_owner', 'u64', 1, 0x020), ('reg_ok_mask', 'u32', 1, 0x028),
    ('alloc_fail_mask', 'u32', 1, 0x02C), ('obj', 'u64', 6, 0x030), ('factory_calls', 'u32', 6, 0x060),
    ('n_set', 'u32', 4, 0x078), ('sel_last_r', 'u32', 1, 0x088), ('vt_clone_words', 'u32', 1, 0x08C),
    ('vt_parts_native', 'u64', 1, 0x090), ('vt_parts_clone', 'u64', 1, 0x098), ('init_calls', 'u64', 2, 0x0A0),
    ('init_lyt', 'u64', 2, 0x0B0), ('init_bg', 'u64', 2, 0x0C0), ('init_chara', 'u64', 2, 0x0D0),
    ('init_foreign', 'u64', 1, 0x0E0), ('lyt_id_calls', 'u64', 3, 0x0E8), ('sel_calls', 'u64', 7, 0x100),
    ('sel_fake', 'u64', 7, 0x138), ('sel_last', 'u32', 7, 0x170), ('n_writes', 'u32', 1, 0x18C),
    ('range_calls', 'u64', 15, 0x190), ('range_rewrites', 'u64', 15, 0x208), ('range_last_id', 'u32', 1, 0x280),
    ('range_last_site', 'u32', 1, 0x284), ('cs2_pick', 'u64', 3, 0x288), ('cs2_count', 'u64', 3, 0x2A0),
    ('cs2_last_id', 'u32', 1, 0x2B8), ('cs2_last_n', 'u32', 1, 0x2BC),
)
SCM_LAYOUT_WORDS = 2 + len(SCM_SPECS)
# CHN (character select with N = 6 / 8 for five to eight players): the stubs (runtime/chn_hooks.S), helpers and the mk8_chn
# block (runtime/chn_chara.c), linked after SCM so that every earlier text entry stays put. 0x13D238 (reached by the P8 stub's
# resume) and the entry of 0x13D2BC return instead of handing 0x147F18 / 0x147E48 a null view for a player 5..8 whose table
# entry does not exist (the m5-v25 boot-1 fault at 0x147F4C); the five queue clamps of the Chara M6/M8 objects give players
# 5..8 their own preview queues in the object's sidecar (scene + 0xA68 + 0x28 (p - 4)). The S2 guard helper is wrapped
# (--wrap=mk8_s2_guard) so the preview writes of 0x4BBBAC run for players 5..8 of an M6/M8 object.
# (site, stub symbol, call, original word, displaced instruction)
CHN_SITES = (
    (0x13D238, 'mk8_hook_chn_tbl', 'b', W(0x13D238), I(0x13D238)),
    (0x13D2BC, 'mk8_hook_chn_bc', 'b', W(0x13D2BC), I(0x13D2BC).replace(', 0x', ', #0x')),
    (0x4B4DA4, 'mk8_hook_chn_q_push', 'b', W(0x4B4DA4), I(0x4B4DA4)),
    (0x4BC388, 'mk8_hook_chn_q_reset', 'b', W(0x4BC388), I(0x4BC388)),
    (0x4B907C, 'mk8_hook_chn_q_consume', 'b', W(0x4B907C), I(0x4B907C)),
    (0x4B5260, 'mk8_hook_chn_q_cell', 'b', W(0x4B5260), I(0x4B5260)),
    (0x4BB124, 'mk8_hook_chn_q_any', 'b', W(0x4BB124), I(0x4BB124)),
)
# (rd, rp, rscene, site index) of each queue stub, in CHN_SITES order after the two table stubs.
CHN_QUEUE = ((8, 1, 0, 0), (8, 8, 20, 1), (27, 20, 19, 2), (9, 9, 8, 3), (11, 9, 19, 4))
CHN_RESUMES = {'mk8_hook_chn_tbl_resume': 0x13D23C, 'mk8_hook_chn_bc_resume': 0x13D2C0,
               'mk8_hook_chn_bc_negative': 0x13D2DC,
               **{f'{symbol}_resume': site + 4 for site, symbol, *_ in CHN_SITES[2:]}}
M5A_RESUMES.update(CHN_RESUMES)
CHN_HELPERS = ('mk8_chn_bc', 'mk8_chn_qindex', '__wrap_mk8_s2_guard')
CHN_MAGIC = 0x4D4B3843484E3638  # "MK8CHN68"
CHN_SIZE = 0x1E0
# mk8_chn schema: (name, kind, count, offset) in the order of the compiled `mk8_chn_layout` words (chn_chara.c) after its two
# header words. Per-player arrays of four are [p - 4]; per-site arrays follow MK8_CHN_Q_* (push, reset, consume, cell, any).
CHN_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('last_r', 'u32', 1, 0x00C),
    ('tbl_skip', 'u64', 4, 0x010), ('tbl_pass', 'u64', 4, 0x030), ('tbl_entry', 'u64', 4, 0x050),
    ('bc_calls', 'u64', 4, 0x070), ('bc_skip', 'u64', 4, 0x090), ('bc_last_count', 'u32', 1, 0x0B0),
    ('bc_last_index', 'u32', 1, 0x0B4), ('preview_pass', 'u64', 4, 0x0B8), ('preview_guard', 'u64', 4, 0x0D8),
    ('q_calls', 'u64', 5, 0x0F8), ('q_redirect', 'u64', 5, 0x120), ('q_native', 'u64', 5, 0x148),
    ('q_init_mask', 'u32', 1, 0x170), ('q_used_mask', 'u32', 1, 0x174), ('drain_events', 'u64', 4, 0x178),
    ('drain_preview', 'u64', 4, 0x198), ('drain_last_chara', 'u32', 4, 0x1B8), ('drain_no_table', 'u32', 1, 0x1C8),
    ('q_last_site', 'u32', 1, 0x1CC), ('q_last_p', 'u32', 1, 0x1D0), ('q_last_index', 'u32', 1, 0x1D4),
    ('q_last_scene', 'u64', 1, 0x1D8),
)
CHN_LAYOUT_WORDS = 2 + len(CHN_SPECS)
# CNE (the menu's player table built with eight entries at boot, as Switch 2's builder 0x15BCA0 does): three BL records in the
# native builder 0x13D588 (runtime/cne_hooks.S), helpers and the mk8_cne block (runtime/cne_boot.c), linked after CHN so that
# every earlier text entry stays put; the KartWork arena records 0x13D820..0x13D828 are static (generate_patch.REPLACEMENTS).
# (site, stub symbol, call, original word, displaced instruction)
CNE_SITES = (
    (0x13D5C8, 'mk8_hook_cne_count', 'bl', W(0x13D5C8), I(0x13D5C8)),
    (0x13D8CC, 'mk8_hook_cne_prepare', 'bl', W(0x13D8CC), I(0x13D8CC)),
    (0x13D960, 'mk8_hook_cne_entry', 'bl', W(0x13D960), I(0x13D960)),
    (0x8B0194, 'mk8_hook_cne_seat', 'bl', W(0x8B0194), I(0x8B0194)),
    (0x58848, 'mk8_hook_cne_elements', 'bl', W(0x58848), I(0x58848)),
    (0x4DD70, 'mk8_hook_cne_tree', 'b', W(0x4DD70), I(0x4DD70)),
)
CNE_RESUMES = {'mk8_hook_cne_prepare_exit': 0x13D970, 'mk8_hook_cne_seat_native': 0x875EE0,
               'mk8_hook_cne_tree_resume': 0x4DD74}
M5A_RESUMES.update(CNE_RESUMES)
CNE_STATIC = ((0x13D820, W(0x13D820), 0x52A0618A), (0x13D824, W(0x13D824), 0x7290000A), (0x13D828, W(0x13D828), 0xD151914B))
# V3-preview (runtime/v3_preview.c, v3_preview_hooks.S): the scene handler's record-setter BL at 0x4BC124, re-pointed from S2's
# guard stub. The stub replays 0x420274's prologue with the player's own descriptor and resumes the native body at 0x420294.
V3V_SITE = (0x4BC124, 'mk8_hook_v3_preview_rec', W(0x4BC124), I(0x4BC124) + '; the record setter of a hover (0x4BBBAC)')
V3V_RESUMES = {'mk8_hook_v3_preview_rec_resume': 0x420294}
M5A_RESUMES.update(V3V_RESUMES)
# V3-layout (runtime/v3_layout.c, v3_layout_hooks.S): the BL of 0x147FD8 into the per-frame placement 0x14805C.
V3L_SITE = (0x148040, 'mk8_hook_v3_stand_place', W(0x148040), I(0x148040) + '; the preview placement (0x147FD8)')
V3L_RESUMES = {'mk8_hook_v3_stand_place_resume': 0x14805C}
M5A_RESUMES.update(V3L_RESUMES)
V3L_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('page', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('placed', 'u64', 1, 0x18), ('lowered', 'u64', 1, 0x20), ('mask_writes', 'u64', 1, 0x28), ('yaw_inits', 'u64', 1, 0x30),
    ('last_p', 'u32', 1, 0x38), ('last_view', 'u32', 1, 0x3C), ('last_pos', 'u32', 3, 0x40), ('last_dist', 'u32', 1, 0x4C),
    ('k6_bits', 'u32', 1, 0x50), ('k8_bits', 'u32', 1, 0x54), ('skips', 'u64', 1, 0x58), ('settles', 'u64', 1, 0x60),
    ('last_k', 'u32', 1, 0x68), ('wide', 'u32', 1, 0x6C), ('mask_applies', 'u64', 1, 0x70), ('applied', 'u32', 8, 0x78),
    ('applied_entry', 'u64', 8, 0x98), ('field_copies', 'u64', 1, 0xD8))
# V3-names (runtime/v3_names.c, v3_names_hooks.S): players 5..8's own name strips (the two name-pass BLs into 0x4B4248)
# and their guest parts (the profile load's BL into 0x3FD334).
V3N_SITES = (
    (0x4B8738, 'mk8_hook_v3_name_init', W(0x4B8738), I(0x4B8738) + '; the name pass when the character page opens (0x4B7338)'),
    (0x4B1C1C, 'mk8_hook_v3_name_init', W(0x4B1C1C), I(0x4B1C1C) + '; the name pass when the page comes back (0x4B1760)'),
    (0x4B72EC, 'mk8_hook_v3_guest_parts', W(0x4B72EC), I(0x4B72EC) + '; the profile load when the page opens (0x4B70AC)'))
V3N_RESUMES = {'mk8_hook_v3_name_init_resume': 0x4B4248}
M5A_RESUMES.update(V3N_RESUMES)
M5A_BL_CALLS['mk8_hook_v3_guest_parts_call'] = 0x3FD334
V3N_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('name_calls', 'u64', 1, 0x10),
    ('name_fixed', 'u64', 1, 0x18), ('name_skips', 'u64', 1, 0x20), ('last_from', 'u32', 1, 0x28), ('last_to', 'u32', 1, 0x2C),
    ('parts_calls', 'u64', 1, 0x30), ('parts_set', 'u64', 1, 0x38), ('last_parts_p', 'u32', 1, 0x40),
    ('last_reason', 'u32', 1, 0x44))
# V3-buffers (runtime/v3_buffers.c, v3_buffers_hooks.S): the setup-kind gate of the menu player manager's double-buffered
# model holders in 0x8950EC, so players 5..8 of the eight-entry menu table get theirs.
V3B_SITE = (0x8951B0, 'mk8_hook_v3_buffers', W(0x8951B0), I(0x8951B0) + '; the setup kind of player i in 0x8950EC')
V3B_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_i', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('granted', 'u64', 1, 0x18), ('granted_mask', 'u32', 1, 0x20), ('last_kind', 'u32', 1, 0x24),
    ('last_table', 'u64', 1, 0x28), ('manager', 'u64', 1, 0x30), ('skips', 'u32', 3, 0x38), ('boot_mask', 'u32', 1, 0x44),
    ('boot_holder', 'u64', 4, 0x48), ('boot_skips', 'u32', 4, 0x68), ('seat_redirects', 'u32', 1, 0x78),
    ('last_chara', 'u32', 1, 0x7C))
# V3-buffers part 2 wraps three CNE helpers (--wrap): CNE's unchanged stubs at 0x13D8CC, 0x8B0194 and 0x13D960 call the
# V3-buffers versions, which give eager entries 5..8 their own copy of player 1's racer at boot.
V3B_WRAPPED = ('mk8_cne_prepare', 'mk8_cne_seat', 'mk8_cne_entry')
# V3-cursor (runtime/v3_cursor.c, v3_cursor_hooks.S): the cursor the cell virtual 0x8BEB3C gives its cell's transform to.
V3C_SITE = (0x8BEB6C, 'mk8_hook_v3_cell_cursor', W(0x8BEB6C),
            I(0x8BEB6C) + '; the cursor of player p (p >= 4 clamped to 0) in 0x8BEB3C')
V3C_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('native_calls', 'u64', 1, 0x10),
    ('calls', 'u64', 1, 0x18), ('own', 'u64', 4, 0x20), ('none', 'u64', 4, 0x40), ('off', 'u64', 1, 0x60))
# V3-kart cursors (runtime/v3_kpcursor.c, v3_kpcursor_hooks.S): players 5..8's own KPSlotCursor in the five- to eight-player
# kart select: the page bind/unbind and show BLs, the Calc row, the decide/cancel animation cursors and the glow phase store.
V3K_SITES = (
    (0x4C1700, 'mk8_v3k_bind', W(0x4C1700), I(0x4C1700) + '; the KPSlotCursor page bound to the parts scene (0x4C072C)'),
    (0x4C3AD0, 'mk8_v3k_bind', W(0x4C3AD0), I(0x4C3AD0) + '; the KPSlotCursor page unbound as the parts page exits'),
    (0x4C2688, 'mk8_v3k_show', W(0x4C2688), I(0x4C2688) + "; player i's KPSlotCursor shown or hidden (0x4C2388)"),
    (0x44342C, 'mk8_hook_v3k_row', W(0x44342C),
     I(0x44342C) + "; the row of the cursor's slot in the KPSlotCursor Calc 0x4433F0"),
    (0x4C2E34, 'mk8_hook_v3k_confirm', W(0x4C2E34),
     I(0x4C2E34) + '; the cursor of the parts decide animation (0x4C2D00)'),
    (0x4C2A38, 'mk8_hook_v3k_cancel', W(0x4C2A38),
     I(0x4C2A38) + '; the cursor of the parts cancel animation (0x4C29D4)'),
    (0x49ADD8, 'mk8_hook_v3k_phase', W(0x49ADD8),
     I(0x49ADD8) + '; the glow phase store of the KPSlotCursor page update 0x49AD24'))
M5A_BL_CALLS['mk8_v3k_phase_native_call'] = 0x4435F0
V3K_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('binds', 'u64', 1, 0x10),
    ('unbinds', 'u64', 1, 0x18), ('made', 'u64', 1, 0x20), ('make_fails', 'u64', 1, 0x28), ('last_fail', 'u32', 1, 0x30),
    ('r_done', 'u32', 1, 0x34), ('page', 'u64', 1, 0x38), ('cursor', 'u64', 4, 0x40), ('heap', 'u64', 1, 0x60),
    ('shows', 'u64', 4, 0x68), ('hides', 'u64', 4, 0x88), ('rows', 'u64', 4, 0xA8), ('anims', 'u64', 4, 0xC8),
    ('anim_native', 'u64', 1, 0xE8), ('phase_syncs', 'u64', 1, 0xF0), ('cur0', 'u64', 1, 0xF8), ('scene', 'u64', 1, 0x100),
    ('show_none', 'u64', 1, 0x108))
# V3-hotkey (runtime/v3_hotkey.c, v3_hotkey_hooks.S): players 6..8's Hotkey Updates in the kart-parts scene (research H4).
V3H_SITE = (0x8C4648, 'mk8_hook_v3h_gate', W(0x8C4648), I(0x8C4648) + "; player 5's gate in Hotkey::UpdateAll 0x8C454C")
V3H_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('updates', 'u64', 4, 0x18), ('refused', 'u64', 4, 0x38))
# V3-pause-owner (runtime/v3_pause_owner.c, v3_pause_owner.S): players 5..8 pause the race and drive the Resume/Quit menu.
# Two new BL records (the owner decrement of the pause open, the cursor poll's descriptor read); four S2 BL records are
# re-pointed at stubs that hand every call they do not serve to S2's stubs; the link wraps V3-hotkey's mk8_v3h_gate.
V3PO_SITES = (
    (0x53E06C, 'mk8_hook_v3po_owner', W(0x53E06C), I(0x53E06C) + '; the owner decrement of the pause page open 0x53DF34'),
    (0x8C0660, 'mk8_hook_v3po_poll', W(0x8C0660), I(0x8C0660) + '; the descriptor read of the cursor poll 0x8C05F4'),
    (0x49DE38, 'mk8_hook_v3po_dlgb', W(0x49DE38), I(0x49DE38) + "; the B cancel descriptor read of the dialog page's input 0x49DDD4"))
V3PO_REPOINTED = {0x8C46A8: 'mk8_hook_v3po_desc_hk', 0x8C527C: 'mk8_hook_v3po_desc_btn',
                  0x8C4AA0: 'mk8_hook_v3po_desc_btn', 0x8C4DF0: 'mk8_hook_v3po_desc_btn'}
M5A_RESUMES['mk8_hook_v3po_poll_native_b'] = 0x8CF66C
M5A_RESUMES['mk8_hook_v3po_dlgb_native_b'] = 0x8CF66C
V3PO_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('active', 'u32', 1, 0x0C), ('page', 'u64', 1, 0x10),
    ('page_vt', 'u64', 1, 0x18), ('race', 'u64', 1, 0x20), ('real', 'u32', 1, 0x28), ('slot', 'u32', 1, 0x2C),
    ('opens_proxy', 'u32', 1, 0x30), ('opens_native', 'u32', 1, 0x34), ('clears', 'u32', 1, 0x38), ('stale', 'u32', 1, 0x3C),
    ('last_owner', 'u32', 1, 0x40), ('race_calls', 'u32', 1, 0x44), ('race_updates', 'u64', 4, 0x48),
    ('race_refused', 'u64', 4, 0x68), ('race_desc', 'u64', 4, 0x88), ('poll_reroutes', 'u64', 1, 0xA8),
    ('hk_reroutes', 'u64', 1, 0xB0), ('btn_reroutes', 'u64', 1, 0xB8), ('refused', 'u64', 1, 0xC0),
    ('dlg_poll', 'u64', 1, 0xC8), ('dlg_btn', 'u64', 1, 0xD0), ('dlg_b', 'u64', 1, 0xD8), ('gone', 'u32', 1, 0xE0))
V3PO_SIZE = 0xE8
V3PO_ENTRIES = ('mk8_hook_v3po_owner', 'mk8_hook_v3po_poll', 'mk8_hook_v3po_desc_hk', 'mk8_hook_v3po_desc_btn',
                '__wrap_mk8_v3h_gate', 'mk8_v3po_desc', 'mk8_v3po_poll', 'mk8_v3po_dlgb', 'mk8_hook_v3po_dlgb')
# V3-dialog-layer (runtime/v3_dialog_layer.c, v3_dialog_layer.S): the dialog page goes on a new full-screen 2D layer 18 when the
# page that opened it is on a mod layer (13..0xFE: the race pause page on 16), else on its native 12. One new BL record (the
# dialog open's unused getter call); the link wraps V3-view78's mk8_v3e_layers, which builds layer 18 after layer 16.
V3DL_SITE = (0x49D418, 'mk8_hook_v3dl_open', W(0x49D418), I(0x49D418) + '; the unused getter call of the dialog page open 0x49D404')
M5A_RESUMES['mk8_hook_v3dl_open_native_b'] = 0x8CF5B0
V3DL_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_want', 'u32', 1, 0x0C), ('layer', 'u64', 1, 0x10),
    ('creates', 'u32', 1, 0x18), ('create_fail', 'u32', 1, 0x1C), ('opens', 'u64', 1, 0x20), ('raised', 'u64', 1, 0x28),
    ('lowered', 'u64', 1, 0x30), ('kept', 'u64', 1, 0x38), ('last_req', 's32', 1, 0x40), ('last_req_layer', 'u32', 1, 0x44))
V3DL_SIZE = 0x50
V3DL_ENTRIES = ('mk8_hook_v3dl_open', 'mk8_hook_v3dl_open_native_b', '__wrap_mk8_v3e_layers', 'mk8_v3dl_open')
# V3-turntables (runtime/v3_turntables.c, v3_turntables.S): four more turntable rows for players 5..8, driven by the game's own
# row methods. Three new records on the row owner's init, setup and update; the six D1 records are re-pointed to stubs that
# redirect rows 4..7 and otherwise tail-branch to the D1 stubs.
V3TT_SITES = ((0x425B90, 'mk8_v3tt_init', 'bl', 0x42FFE8), (0x426010, 'mk8_v3tt_setup', 'b', 0x4300C4),
              (0x42624C, 'mk8_v3tt_update', 'bl', 0x4301F4))
V3TT_ROWS = tuple((site, f'mk8_hook_v3tt_row_{site:x}') for site, _ in M5A_ROW_THUNKS)
# The last stub replays the first word of 0x430CEC, the thunk's target, and resumes behind the race backing's record there.
V3TT_RESUMES = {site: site + 4 if site != 0x42752C else 0x430CF0 for site, _ in V3TT_ROWS}
M5A_RESUMES.update({f'{symbol}_resume': V3TT_RESUMES[site] for site, symbol in V3TT_ROWS})
V3TT_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('gate', 'u32', 1, 0x0C), ('owner', 'u64', 1, 0x10),
    ('view_base', 'u64', 1, 0x18), ('redirects', 'u64', 6, 0x20), ('rows', 'u64', 1, 0x50), ('refuse', 'u32', 1, 0x58),
    ('state', 'u32', 1, 0x5C), ('builds', 'u32', 1, 0x60), ('refusals', 'u32', 1, 0x64), ('scene_count', 's32', 1, 0x68),
    ('scene_capacity', 's32', 1, 0x6C), ('resident_before', 'u64', 1, 0x70), ('resident_after', 'u64', 1, 0x78),
    ('current_before', 'u64', 1, 0x80), ('current_after', 'u64', 1, 0x88), ('updates', 'u64', 1, 0x90), ('shows', 'u64', 1, 0x98),
    ('hides', 'u64', 1, 0xA0), ('wanted', 'u32', 1, 0xA8), ('actual', 'u32', 1, 0xAC), ('last_r', 'u32', 1, 0xB0),
    ('last_layout', 'u32', 1, 0xB4), ('scene_count_after', 's32', 1, 0xB8), ('native_shown', 'u32', 1, 0xBC),
    ('resident_native', 'u64', 1, 0xC0), ('rows_loaded', 'u32', 1, 0xC8), ('row_taken', 'u32', 4, 0xD0))
V3TT_SIZE = 0xE0
V3TT_ENTRIES = (*(symbol for _, symbol in V3TT_ROWS), *(f'{symbol}_resume' for _, symbol in V3TT_ROWS),
                *(symbol for _, symbol, *_ in V3TT_SITES))
# V3-parts-icons (runtime/v3_parts_icons.c): the per-character body and glider icons of players 5..8, loaded when character select
# is left. Four call records in one function and the cache's constructor call, each with its native target.
V3PI_SITES = ((0x4BB2F0, 'mk8_v3pi_begin', 0x40C0F0), (0x4BB320, 'mk8_v3pi_desc', 0x8CF66C),
              (0x4BB34C, 'mk8_v3pi_request', 0x410238), (0x4BB360, 'mk8_v3pi_commit', 0x40C02C),
              (0x40C3D8, 'mk8_v3pi_cache_init', 0x40BAC8))
V3PI_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('active', 'u32', 1, 0x0C), ('cache', 'u64', 1, 0x10),
    ('begins', 'u32', 1, 0x18), ('commits', 'u32', 1, 0x1C), ('last_r', 'u32', 1, 0x20), ('players', 'u32', 1, 0x24),
    ('player_mask', 'u32', 1, 0x28), ('current', 'u32', 1, 0x2C), ('chara', 'u32', 8, 0x30), ('variant', 'u32', 8, 0x50),
    ('body', 'u32', 8, 0x70), ('glider', 'u32', 8, 0x90), ('wanted', 'u32', 1, 0xB0), ('queued', 'u32', 1, 0xB4),
    ('dropped', 'u32', 1, 0xB8), ('refuse', 'u32', 1, 0xBC), ('units', 'u32', 1, 0xC0), ('swapped', 'u32', 1, 0xC4),
    ('parent_room', 'u64', 1, 0xC8), ('big', 'u64', 3, 0xD0), ('native', 'u64', 3, 0xE8), ('native_cap', 'u32', 1, 0x100),
    ('home', 'u64', 1, 0x108),
    ('made', 'u32', 1, 0x104), ('parent_low', 'u64', 1, 0x110), ('parent_now', 'u64', 1, 0x118),
    ('cache_inits', 'u32', 1, 0x120), ('absent', 'u32', 1, 0x124))
V3PI_SIZE = 0x128
V3PI_ENTRIES = tuple(symbol for _, symbol, _ in V3PI_SITES)
# V3-parts-focus (runtime/v3_parts_focus.c): the cell events of a kart-part move of players 5..8, called by parts_poll; no record.
V3PF_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('moves', 'u64', 1, 0x10),
    ('leaves', 'u64', 1, 0x18), ('enters', 'u64', 1, 0x20), ('skips_off', 'u64', 1, 0x28), ('skips_model', 'u64', 1, 0x30),
    ('skips_pane', 'u64', 1, 0x38), ('kind', 'u32', 4, 0x40), ('glider', 'u32', 4, 0x50))
V3PF_SIZE = 0x60
V3PF_ENTRIES = ('mk8_v3pf_moved',)
# V3-cell-mark (runtime/v3_cell_mark.c): the chosen plate and the raised look of a character cell count players 5..8 too. Three call
# records in the cell's own look functions, each with its native target.
V3CM_SITES = ((0x43B77C, 'mk8_v3cm_decided', 0x8BE83C), (0x43B654, 'mk8_v3cm_hovered', 0x8BE7B8),
              (0x43B6D0, 'mk8_v3cm_hovered', 0x8BE7B8))
V3CM_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('decide_calls', 'u32', 1, 0x10),
    ('decide_kept', 'u32', 1, 0x14), ('hover_calls', 'u32', 1, 0x18), ('hover_kept', 'u32', 1, 0x1C))
V3CM_SIZE = 0x20
V3CM_ENTRIES = ('mk8_v3cm_decided', 'mk8_v3cm_hovered')
# DLC pick (mk8_s2_refused in runtime/s2_pick.c): the pick refused by the Booster Course Pass notice frees the row of players 5..8.
S2_REFUSED_SITE = (0x4B93C4, 'mk8_s2_refused', 0x8CAD28)
# The notice's controller checks (one per player, 0..R-1): site -> the validity call that takes the descriptor.
NOTICE_PAD_SITES = {0x492194: 0x4921FC, 0x492550: 0x4925B8}
# V3-opening (runtime/v3_opening.c): the race opening's camera for players 5..8 and the fade over views 7 and 8. No site; the
# link wraps the last step of the per-frame view work and the spare-director test.
V3OP_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('started', 'u32', 1, 0x0C), ('openings', 'u32', 1, 0x10),
    ('fader_moves', 'u32', 1, 0x14), ('frames', 'u32', 4, 0x18), ('kept_out', 'u32', 1, 0x28), ('fader_id', 'u32', 1, 0x2C))
V3OP_SIZE = 0x30
V3OP_ENTRIES = ('__wrap_mk8_v3e_frame', '__wrap_mk8_v3_is_spare_director')
# V3-mii-seat (runtime/v3_mii_seat.c): a menu entry built from player 1's racer also takes player 1's Mii. The three calls of the
# seat lookup in the driver's constructor 0xD4E0C.
V3MS_SITES = ((0xD4F14, 'mk8_v3_mii_seat', 0x87EDF8), (0xD51E8, 'mk8_v3_mii_seat', 0x87EDF8), (0xD5310, 'mk8_v3_mii_seat', 0x87EDF8))
# V3-mii-pick (runtime/v3_mii_pick.c): L and R on the Mii cell step a player 5..8 through the Miis. No site; the link wraps the queue
# index of CHN.
V3MP_ENTRIES = ('__wrap_mk8_chn_qindex',)
# V3-preview-pad (runtime/v3_preview_pad.c): the pad lookup of a kart's race controls answers "none" for a menu preview of players 5..8.
V3PP_SITES = ((0x179770, 'mk8_v3_preview_pad', 0x8BD4A0),)
# V3-GP-end (runtime/v3_gp_end.c, v3_gp_end.S): the end-of-cup limits of package 431 lifted for 5..8 humans. The award count
# record 0x5519E4, the voice entry 0x3A8484 and the view-target record 0xD0CD8 are re-pointed from v3_voice_guard.S; seven D[i]
# reads, eight status-slot addresses and the two calls of the voice playback are new BL records; the tier-loop REPLACEMENTS and
# their moved word are dropped (the native loop runs to the count, at most 8).
V3GE_SEATS = (0x551A08, 0x551BA0, 0x552088, 0x552E9C, 0x553158, 0x5534D8, 0x553AA4)
V3GE_SLOT_WRITERS = (0x551A44, 0x551A70, 0x551A8C, 0x551AA4)
V3GE_SLOT_READERS = (0x551BE0, 0x552110, 0x552F24, 0x553034)
V3GE_SITES = (
    (0x87A628, 'mk8_hook_v3ge_replay_seat'),
    *((site, f'mk8_hook_v3ge_seat_{site:X}') for site in V3GE_SEATS),
    *((site, f'mk8_hook_v3ge_slot_{site:X}') for site in V3GE_SLOT_WRITERS + V3GE_SLOT_READERS),
    (0x3A8528, 'mk8_hook_v3ge_voice_d'), (0x3A8538, 'mk8_hook_v3ge_voice_play'))
V3GE_REPOINTED = {0x5519E4: 'mk8_hook_v3ge_count', 0x3A8484: 'mk8_hook_v3ge_voice', 0xD0CD8: 'mk8_hook_v3ge_view'}
V3GE_DROPPED = (0x553B0C, 0x553B24, 0x553B28)
M5A_RESUMES['mk8_hook_v3ge_voice_resume'] = 0x3A8488
M5A_RESUMES['mk8_hook_v3ge_voice_d_native'] = 0x142574
M5A_RESUMES['mk8_hook_v3ge_voice_play_native'] = 0xB135C
V3GE_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_count', 'u32', 1, 0x0C), ('setups', 'u32', 1, 0x10),
    ('capped', 'u32', 1, 0x14), ('ext_loads', 'u32', 1, 0x18), ('ext_fallbacks', 'u32', 1, 0x1C),
    ('shadow_writes', 'u32', 1, 0x20), ('shadow_reads', 'u32', 1, 0x24), ('last_seat', 'u32', 1, 0x28),
    ('status', 'u32', 8, 0x30), ('voice_entries', 'u32', 1, 0x50), ('voice_skip_count', 'u32', 1, 0x54),
    ('voice_played', 'u32', 1, 0x58), ('voice_skip_unbuilt', 'u32', 1, 0x5C), ('voice_skip_chain', 'u32', 1, 0x60),
    ('voice_skip_mismatch', 'u32', 1, 0x64), ('voice_skip_vtable', 'u32', 1, 0x68), ('voice_last_type', 'u32', 1, 0x6C),
    ('voice_last_idx', 'u32', 1, 0x70), ('voice_last_count', 'u32', 1, 0x74), ('view_fb_bad', 'u32', 1, 0x78),
    ('view_fb_count', 'u32', 1, 0x7C), ('view_last_k', 'u32', 1, 0x80), ('view_last_type', 'u32', 1, 0x84),
    ('view_kd_count', 'u32', 1, 0x88), ('replay_seats', 'u32', 1, 0x8C))
V3GE_SIZE = 0x90
V3GE_ENTRIES = (*(symbol for _site, symbol, *_ in V3GE_SITES), *V3GE_REPOINTED.values(), 'mk8_hook_v3ge_voice_resume',
                'mk8_hook_v3ge_voice_d_native', 'mk8_hook_v3ge_voice_play_native', 'mk8_v3ge_voice_d')
# V3-models (runtime/v3_models.c, v3_models_hooks.S): the model holder constructor's view-count store.
V3M_SITE = (0x69EE64, 'mk8_hook_v3m_holder', W(0x69EE64), I(0x69EE64) + '; the model holder view count (0x69ED94)')
V3M_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_humans', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('widened', 'u64', 1, 0x18), ('kept', 'u64', 1, 0x20), ('native', 'u64', 1, 0x28), ('last_in', 'u32', 1, 0x30),
    ('last_out', 'u32', 1, 0x34), ('counts', 'u64', 9, 0x38))
# V3-view5 (runtime/v3_view5.c, v3_view5_hooks.S): player 5's camera on layer 11 and layer 11's place in the draw order.
V3F_SITES = (
    (0x3C46F0, 'mk8_hook_v3f_camera', W(0x3C46F0), I(0x3C46F0) + '; right after the frame hook in 0x3C46A8'),)
V3F_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_skip', 'u32', 1, 0x0C), ('cam_calls', 'u64', 1, 0x10),
    ('cam_writes', 'u64', 1, 0x18), ('cam_skips', 'u64', 6, 0x20), ('last_pos', 'u32', 3, 0x50), ('last_fovy', 'u32', 1, 0x5C),
    ('block', 'u64', 1, 0x60), ('edges', 'u64', 1, 0x68))
# V3-view6 (runtime/v3_view6.c): no site; the link wraps mk8_v3f_camera, V3-view5's one helper call.
V3G_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_skip', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('writes', 'u64', 1, 0x18), ('skips', 'u64', 7, 0x20), ('binds', 'u64', 1, 0x58), ('slot', 's32', 1, 0x60),
    ('flags', 'u32', 1, 0x64), ('block', 'u64', 1, 0x68), ('humans', 'u32', 1, 0x70), ('counts_widened', 'u32', 1, 0x74),
    ('race_cam', 'u64', 1, 0x78), ('grid', 'u64', 1, 0x80), ('geo_writes', 'u64', 1, 0x88))
# V3-view78 (runtime/v3_view78.c, v3_view78_hooks.S): race views 7 and 8 on two extra race view layers, ids 14 and 15.
V3E_SITE = (0x3CBA4C, 'mk8_hook_v3e_layers', W(0x3CBA4C),
            I(0x3CBA4C) + '; the ThumbnailHeap store in the RLM init 0x3CA1DC, before LayerHeap is adjusted')
V3E_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_skip', 'u32', 1, 0x0C), ('creates', 'u64', 1, 0x10),
    ('layer', 'u64', 2, 0x18), ('create_fail', 'u32', 1, 0x28), ('humans', 'u32', 1, 0x2C), ('calls', 'u64', 1, 0x30),
    ('frames', 'u64', 2, 0x38), ('skips', 'u64', 6, 0x48), ('binds', 'u64', 1, 0x78), ('hides', 'u64', 1, 0x80),
    ('slot', 's32', 2, 0x88), ('shown', 'u32', 1, 0x90), ('layer2d', 'u64', 1, 0xA8))
# V3-hud (runtime/v3_hud.c): the race HUD's divider panes and map placement for five to eight players.
V3U_SITES = (
    (0x532244, 'mk8_v3u_setup', W(0x532244), I(0x532244) + '; the map builder call at the end of the HUD setup 0x531804'),
    (0x532AB4, 'mk8_v3u_map', W(0x532AB4), I(0x532AB4) + '; the map placement in the map builder 0x532A04'),
    (0x536338, 'mk8_v3u_map', W(0x536338), I(0x536338) + '; the map placement in the map refresh 0x5362E4'))
V3U_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('humans', 'u32', 1, 0x0C), ('setups', 'u64', 1, 0x10),
    ('lines', 'u64', 1, 0x18), ('missing', 'u32', 1, 0x20), ('last_col', 'u32', 1, 0x24), ('maps', 'u64', 1, 0x28),
    ('placed', 'u64', 1, 0x30), ('place', 'u32', 5, 0x38), ('map_skip', 'u32', 1, 0x4C))
# V3-hudp (runtime/v3_hudp.c, v3_hudp_hooks.S): P5..P8's own race HUD pages (0x92..0x95) in their cells.
V3W_SITES = (
    (0x406B6C, 'mk8_hook_v3w_register', W(0x406B6C), I(0x406B6C) + '; right after the HUD page creation loop of 0x406600'),
    (0x547BD4, 'mk8_hook_v3w_cell', W(0x547BD4), I(0x547BD4) + '; the cell of a RaceView page in its init 0x547B98'),
    (0x547C6C, 'mk8_hook_v3w_player', W(0x547C6C), I(0x547C6C) + '; the HUD-data index of the cell'),
    (0x547D30, 'mk8_hook_v3w_scale', W(0x547D30), I(0x547D30) + '; the (2, 2) root scale of a four-player HUD'),
    (0x533750, 'mk8_v3w_close', W(0x533750), I(0x533750) + '; the lookup of page 0x65 in the race-end close walk 0x533688'),
    (0x5357BC, 'mk8_hook_v3w_pause', W(0x5357BC), I(0x5357BC) + '; the lookup of page 0x65 in the pause walk 0x535748'),
    (0x5327EC, 'mk8_hook_v3w_records', W(0x5327EC), I(0x5327EC) + '; right after the Race page built its five HUD-data records'),
    (0x8CD100, 'mk8_hook_v3w_select', W(0x8CD100),
     I(0x8CD100) + '; the factory select of 0x8CD0B8 (until V3-hudp the site of mk8_hook_ui_factory_select)'),
    (0x87AC1C, 'mk8_hook_v3w_padcolour', W(0x87AC1C), I(0x87AC1C) + '; entry of the pad -> colour index function 0x87AC1C (replaced by a b)'),
    (0x420C24, 'mk8_hook_v3w_hudcolour', W(0x420C24), I(0x420C24) + '; the HUD colour pattern of 0x420BAC'),
    (0x534838, 'mk8_hook_v3w_start', W(0x534838), I(0x534838) + '; the start of HUD-data record 4 in the Race page update'),
    (0x534F34, 'mk8_hook_v3w_update', W(0x534F34), I(0x534F34) + '; the update of HUD-data record 4 in the Race page update'),
)
V3W_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('humans', 'u32', 1, 0x0C), ('registers', 'u64', 1, 0x10),
    ('inits', 'u64', 1, 0x18), ('records', 'u64', 1, 0x20), ('placed', 'u64', 1, 0x28), ('closes', 'u64', 1, 0x30),
    ('pauses', 'u64', 1, 0x38), ('page', 'u64', 1, 0x40), ('last_skip', 'u32', 1, 0x48), ('built', 'u32', 1, 0x4C),
    ('ctx', 'u32', 18, 0x50))
# V3-pads (runtime/v3_pads.c): the pad pool's per-position tables hold 16 entries (F3).
V3Q_SITES = (
    (0x7D6450, 'mk8_v3q_tab98', W(0x7D6450), I(0x7D6450) + '; pool + 0x98, 0x1C bytes, in the pad pool init 0x7D6414'),
    (0x7D6460, 'mk8_v3q_taba0', W(0x7D6460), I(0x7D6460) + '; pool + 0xA0, 7 bytes'),
    (0x7D646C, 'mk8_v3q_taba8', W(0x7D646C), I(0x7D646C) + '; pool + 0xA8, 0x1C bytes'),
)
V3Q_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_size', 'u32', 1, 0x0C), ('allocs', 'u64', 3, 0x10),
    ('tables', 'u64', 3, 0x28), ('fails', 'u64', 1, 0x40))
# V3-pool16 (runtime/v3_pool16.c): the menu's character pool gets 16 slots, as Switch 2 has.
V3Z_SITES = (
    (0x891764, 'mk8_v3z_ctor', W(0x891764), I(0x891764) + '; the loader constructor, after it built pool slots 0..11'),
    (0x3DA568, 'mk8_v3z_create', W(0x3DA568), I(0x3DA568) + '; the character pool create (0x500000 per slot)'),
    (0x89EB18, 'mk8_v3z_lookup', W(0x89EB18), I(0x89EB18) + '; the provider lookup'),
    (0x3DC128, 'mk8_v3z_preload', W(0x3DC128), I(0x3DC128) + '; the preload lookup'),
    (0x89EB30, 'mk8_hook_v3z_entry', W(0x89EB30), I(0x89EB30) + '; the provider slot entry (0x89EB30..0x89EB4C)'),
    (0x89EF3C, 'mk8_hook_v3z_refcount', W(0x89EF3C), I(0x89EF3C) + '; the release reference count (0x89EF3C..0x89EF50)'),
    (0x3DEFD4, 'mk8_v3z_tick', W(0x3DEFD4), I(0x3DEFD4) + '; the 30-frame seen-flag clear'),
    (0x3DBDF8, 'mk8_hook_v3z_mark', W(0x3DBDF8), I(0x3DBDF8) + '; after the key search of 0x3DBD80'),
    (0x891B74, 'mk8_v3z_ctor_p4', W(0x891B74), I(0x891B74) + '; the loader constructor after pool 0x77F8 slots 0..11'),
    (0x3DA5D0, 'mk8_v3z_create_p4', W(0x3DA5D0), I(0x3DA5D0) + '; pool 0x77F8 create (0x533333 per slot)'),
    (0x89F9D0, 'mk8_v3z_lookup_p4', W(0x89F9D0), I(0x89F9D0) + '; pool 0x77F8 provider lookup'),
    (0x3DC190, 'mk8_v3z_preload_p4', W(0x3DC190), I(0x3DC190) + '; pool 0x77F8 preload'),
    (0x89F9E8, 'mk8_hook_v3z_entry_p4', W(0x89F9E8), I(0x89F9E8) + '; pool 0x77F8 provider entry (0x89F9E8..0x89FA04)'),
    (0x89FE28, 'mk8_hook_v3z_refcount_p4', W(0x89FE28), I(0x89FE28) + '; pool 0x77F8 release count (0x89FE28..0x89FE3C)'),
    (0x3DBEB8, 'mk8_hook_v3z_mark_p4', W(0x3DBEB8), I(0x3DBEB8) + '; after pool 0x77F8 key search'),
    (0x891C30, 'mk8_v3z_ctor_p5', W(0x891C30), I(0x891C30) + '; the loader constructor after pool 0x8458 slots 0..11'),
    (0x3DA5F4, 'mk8_v3z_create_p5', W(0x3DA5F4), I(0x3DA5F4) + '; pool 0x8458 create (0x1B3333 per slot)'),
    (0x8A078C, 'mk8_v3z_lookup_p5', W(0x8A078C), I(0x8A078C) + '; pool 0x8458 provider lookup'),
    (0x3DC204, 'mk8_v3z_preload_p5', W(0x3DC204), I(0x3DC204) + '; pool 0x8458 preload'),
    (0x8A07A4, 'mk8_hook_v3z_entry_p5', W(0x8A07A4), I(0x8A07A4) + '; pool 0x8458 provider entry (0x8A07A4..0x8A07C4)'),
    (0x8A0BE8, 'mk8_hook_v3z_refcount_p5', W(0x8A0BE8), I(0x8A0BE8) + '; pool 0x8458 release count (0x8A0BE8..0x8A0BFC)'),
    (0x3DBF78, 'mk8_hook_v3z_mark_p5', W(0x3DBF78), I(0x3DBF78) + '; after pool 0x8458 key search'),
    (0x89187C, 'mk8_v3z_ctor_p2', W(0x89187C), I(0x89187C) + '; the loader constructor after pool 0x59F8 slots 0..11'),
    (0x3DA58C, 'mk8_v3z_create_p2', W(0x3DA58C), I(0x3DA58C) + '; pool 0x59F8 create (0x2147A per slot)'),
    (0x89F594, 'mk8_v3z_lookup_p2', W(0x89F594), I(0x89F594) + '; pool 0x59F8 provider lookup (answers a pointer)'),
    (0x3DC154, 'mk8_v3z_preload_p2', W(0x3DC154), I(0x3DC154) + '; pool 0x59F8 preload'),
    (0x89F904, 'mk8_hook_v3z_release_p2', W(0x89F904), I(0x89F904) + '; pool 0x59F8 release exit'),
    (0x3DBE4C, 'mk8_hook_v3z_mark_p2', W(0x3DBE4C), I(0x3DBE4C) + '; after pool 0x59F8 key search'),
    (0x891994, 'mk8_v3z_ctor_p3', W(0x891994), I(0x891994) + '; the loader constructor after pool 0x62C0 slots 0..11'),
    (0x3DA5AC, 'mk8_v3z_create_p3', W(0x3DA5AC), I(0x3DA5AC) + '; pool 0x62C0 create (0x100000 per slot)'),
    (0x8A0390, 'mk8_v3z_lookup_p3', W(0x8A0390), I(0x8A0390) + '; pool 0x62C0 provider lookup (answers a pointer)'),
    (0x3DC1BC, 'mk8_v3z_preload_p3', W(0x3DC1BC), I(0x3DC1BC) + '; pool 0x62C0 preload'),
    (0x8A06C8, 'mk8_hook_v3z_release_p3', W(0x8A06C8), I(0x8A06C8) + '; pool 0x62C0 release exit'),
    (0x3DBF10, 'mk8_hook_v3z_mark_p3', W(0x3DBF10), I(0x3DBF10) + '; after pool 0x62C0 key search'),
    (0x891C3C, 'mk8_v3z_ctor_p6', W(0x891C3C), I(0x891C3C) + '; the loader constructor builds pool 0x90B8'),
    (0x3DA618, 'mk8_v3z_create_p6', W(0x3DA618), I(0x3DA618) + '; pool 0x90B8 create (0x119999 per slot)'),
    (0x8A0D54, 'mk8_v3z_lookup_p6', W(0x8A0D54), I(0x8A0D54) + '; pool 0x90B8 provider lookup'),
    (0x3DC258, 'mk8_v3z_preload_p6', W(0x3DC258), I(0x3DC258) + '; pool 0x90B8 preload'),
    (0x8A0D6C, 'mk8_hook_v3z_entry_p6', W(0x8A0D6C), I(0x8A0D6C) + '; pool 0x90B8 provider entry (0x8A0D6C..0x8A0D8C)'),
    (0x8A1210, 'mk8_hook_v3z_refcount_p6', W(0x8A1210), I(0x8A1210) + '; pool 0x90B8 release count (0x8A1210..0x8A1224)'),
    (0x3DC098, 'mk8_hook_v3z_mark_p6', W(0x3DC098), I(0x3DC098) + '; pool 0x90B8 key search exit'),
)
V3Z_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('ctors', 'u32', 1, 0x0C), ('pool', 'u64', 6, 0x10),
    ('ext', 'u64', 6, 0x40), ('lookups', 'u32', 6, 0x70), ('ext_used', 'u16', 6, 0x88), ('full', 'u16', 6, 0x94),
    ('heaps', 'u8', 6, 0xA0), ('max_slot', 'u8', 6, 0xA6), ('heap_fails', 'u16', 1, 0xAC), ('alloc_fails', 'u16', 1, 0xAE),
    ('entries', 'u32', 1, 0xB0), ('refs', 'u32', 1, 0xB4), ('marks', 'u32', 1, 0xB8), ('ticks', 'u32', 1, 0xBC),
    ('preloads', 'u32', 1, 0xC0))
# V3-camslot (runtime/v3_camslot.c): the render engine's per-view camera slots take eight views.
V3C_SITES = (
    (0x3C72D8, 'mk8_hook_v3c_slot', W(0x3C72D8), I(0x3C72D8) + '; the camera slot of the writer 0x3C7230 (matrix)'),
    (0x3C7374, 'mk8_hook_v3c_slot', W(0x3C7374), I(0x3C7374) + '; the camera slot of the writer 0x3C7230 (floats)'),
    (0x3C5E68, 'mk8_hook_v3c_read', W(0x3C5E68), I(0x3C5E68) + '; the camera slot of the reader 0x3C5D38'),
)
# V3-group (runtime/v3_group.c): the race's player group takes eight members (crash 2).
V3X_SITES = (
    (0xAC1B4, 'mk8_hook_v3x_register', W(0xAC1B4), I(0xAC1B4) + '; the group registration in 0xAC0FC'),
    (0xAB314, 'mk8_v3x_flags', W(0xAB314), I(0xAB314) + '; entry of the group flag method 0xAB314 (replaced by a b)'),
)
# V3-start (runtime/v3_start.c): the chara page's saved-pick placement of each player.
V3T_SITE = (0x4B7A60, 'mk8_v3_start_place', W(0x4B7A60), I(0x4B7A60) + '; player p on its saved character (0x4B7338)')
V3T_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('moved', 'u64', 1, 0x18), ('kept', 'u64', 1, 0x20), ('passes', 'u64', 1, 0x28), ('in_cell', 'u32', 8, 0x30),
    ('out_cell', 'u32', 8, 0x50), ('mgr', 'u64', 1, 0x70), ('seen', 'u32', 1, 0x78), ('full', 'u32', 1, 0x7C),
    ('taken', 'u64', 1, 0x80), ('side_rows', 'u32', 1, 0x88), ('side_none', 'u32', 1, 0x8C),
    ('side_active', 'u32', 1, 0x90), ('side_state', 'u32', 1, 0x94),
    ('side_made', 'u32', 1, 0x98), ('views_r', 'u32', 1, 0x9C), ('views_on', 'u32', 1, 0xA0),
    ('views_off', 'u32', 1, 0xA4))
# V3-base (runtime/v3_base.c, block v3a): no site; the link wraps mk8_v3_stand_place, the V3-layout stub's one call.
V3A_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('offsets', 'u64', 1, 0x18), ('parked', 'u64', 1, 0x20), ('returned', 'u64', 1, 0x28), ('game_writes', 'u64', 1, 0x30),
    ('game', 'u32', 24, 0x38), ('left', 'u32', 24, 0x98), ('stand', 'u64', 8, 0xF8))
V3V_SPECS = (
    ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C), ('calls', 'u64', 1, 0x10),
    ('runs', 'u64', 1, 0x18), ('skips', 'u64', 4, 0x20), ('last_rec', 's32', 1, 0x40), ('last_seat', 's32', 1, 0x44),
    ('last_chara', 'u32', 1, 0x48), ('last_reason', 'u32', 1, 0x4C))
# V3 (runtime/v3_views.c, v3_hooks.S): (site, stub, original word, displaced instruction), all BL records.
V3_SITES = (
    (0x890C18, 'mk8_hook_v3_views', W(0x890C18), IM(0x890C18) + '; the model holder view count (0x890BD8)'),
    (0x890CE8, 'mk8_hook_v3_views', W(0x890CE8), IM(0x890CE8) + '; the model holder view count (0x890CBC)'),
    (0x821428, 'mk8_hook_v3_views', W(0x821428), IM(0x821428) + '; the Mii face model view count (0x82131C)'),
    (0x442BDC, 'mk8_hook_v3_out', W(0x442BDC), I(0x442BDC) + '; tail of BtnCursor::Out 0x442B60'),
    (0x442C68, 'mk8_hook_v3_out_handler', W(0x442C68), I(0x442C68) + '; tail of the handler Out 0x442BF0'),
)
V3_ENTRIES = ('mk8_hook_v3_views', 'mk8_hook_v3_out', 'mk8_hook_v3_out_handler', 'mk8_v3_model_views',
              '__wrap_mk8_c7s1_tick', 'mk8_v3_cursor_out')
V3_MAGIC = 0x4D4B385633564957  # 'MK8V3VIW'
V3_SIZE = 0xF8
V3_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('off', 'u32', 1, 0x00C), ('model_calls', 'u64', 1, 0x010),
    ('model_widened', 'u64', 1, 0x018), ('model_last_humans', 'u32', 1, 0x020), ('model_last_views', 'u32', 1, 0x024),
    ('tick_calls', 'u64', 1, 0x028), ('size_syncs', 'u64', 4, 0x030), ('colour_syncs', 'u64', 4, 0x050),
    ('last_size', 'u32', 1, 0x070), ('last_colour', 'u32', 4, 0x074), ('out_calls', 'u64', 1, 0x088),
    ('out_native', 'u64', 1, 0x090), ('out_all', 'u64', 1, 0x098), ('out_sidecars', 'u64', 1, 0x0A0),
    ('out_last_slot', 'u32', 1, 0x0A8), ('window_syncs', 'u64', 4, 0x0B0), ('aux_syncs', 'u64', 4, 0x0D0),
    ('tick_outs', 'u64', 1, 0x0F0),
)
CNE_HELPERS = ('mk8_cne_count', 'mk8_cne_prepare', 'mk8_cne_entry', 'mk8_cne_seat', 'mk8_cne_elements',
               'mk8_cne_tree_enter', 'mk8_cne_tree_leave')
CNE_MAGIC = 0x4D4B38434E453638  # "MK8CNE68"
CNE_SIZE = 0x1E0
# CNE-heap: v4.0.0's scene task heap table (MB, 0xF252DC, read by 0x398670) set to Switch 2's (0xD8EC9C): classes 1..5 get
# 40 MB more (class 3: 20), and the root heap request (0x7F3AB8) grows with the memory heap. (address, native, patched)
CNE_HEAP_STATIC = ((0xF252E0, W(0xF252E0), 0xE6), (0xF252E4, W(0xF252E4), 0xE6), (0xF252E8, W(0xF252E8), 0xE6),
                   (0xF252EC, W(0xF252EC), 0xE6), (0xF252F0, W(0xF252F0), 0xDC),
                   (0x7F3AB8, W(0x7F3AB8), 0x52BA0A08))
CNE_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('off', 'u32', 1, 0x00C), ('builds', 'u64', 1, 0x010),
    ('eager_builds', 'u64', 1, 0x018), ('last_table', 'u64', 1, 0x020), ('eager_table', 'u64', 1, 0x028),
    ('last_mode', 'u32', 1, 0x030), ('last_native', 'u32', 1, 0x034), ('last_count', 'u32', 1, 0x038),
    ('last_e9', 'u32', 1, 0x03C), ('arena', 'u64', 1, 0x040), ('arena_span', 'u64', 1, 0x048),
    ('prepare_calls', 'u32', 8, 0x050), ('slot_before', 'u32', 4, 0x070), ('slot_restored', 'u32', 4, 0x080),
    ('racer', 'u64', 4, 0x090), ('update_calls', 'u32', 4, 0x0B0), ('entry', 'u64', 4, 0x0C0), ('view', 'u64', 4, 0x0E0),
    ('entry_heap', 'u64', 4, 0x100), ('row_set', 'u32', 4, 0x120), ('entry_calls', 'u32', 8, 0x130),
    ('built_mask', 'u32', 1, 0x150), ('final_count', 'u32', 1, 0x154),
    ('seat_fallbacks', 'u64', 1, 0x158), ('seat_nulls', 'u64', 1, 0x160), ('seat_last_index', 'u32', 1, 0x168),
    ('seat_a0', 'u32', 1, 0x16C), ('seat_record', 'u64', 1, 0x170), ('seat_ok_mask', 'u32', 1, 0x178),
    ('seat_borrow_mask', 'u32', 1, 0x17C), ('aborts', 'u32', 1, 0x180), ('abort_index', 'u32', 1, 0x184),
    ('heap_cur', 'u64', 1, 0x188), ('heap_size', 'u64', 1, 0x190), ('heap_free_before', 'u64', 1, 0x198),
    ('heap_free_after', 'u64', 1, 0x1A0), ('scene_heap_class', 'u32', 1, 0x1A8), ('scene_heap_mb', 'u32', 1, 0x1AC),
    ('arena_parent', 'u64', 1, 0x1B0), ('elem_calls', 'u32', 1, 0x1B8), ('elem_native', 'u32', 1, 0x1BC),
    ('elem_count', 'u32', 1, 0x1C0), ('elem_raised', 'u32', 1, 0x1C4), ('tree_top', 'u64', 1, 0x1C8),
    ('tree_raised', 'u32', 1, 0x1D0), ('tree_restored', 'u32', 1, 0x1D4), ('tree_depth_max', 'u32', 1, 0x1D8),
    ('tree_changed', 'u32', 1, 0x1DC),
)
CNE_LAYOUT_WORDS = 2 + len(CNE_SPECS)

# S2 (P5 picks and confirms its own character natively, instead of the C6 scaffold picking for it): twelve records
# (runtime/s2_hooks.S) whose C helpers, host switches and mk8_s2 telemetry block (runtime/s2_pick.c) are linked after everything
# else so that the 211 earlier records stay byte-identical. The C6 ready-bound record 0x4BA6B0 is not touched: the link wraps
# mk8_autoready_bound (`--wrap`), so its unchanged stub calls mk8_s2_ready_bound, which runs the S2b ready machine and the timed
# scaffold fallback around the C6 function. S2-D (the decide) adds two records at the end of the table, stubs at the end of
# s2_hooks.S and helpers at the end of s2_pick.c, plus mk8_c7s1_lock at the end of c7s1.c: 0x8C4660 is the p = 4 pane gate
# the pane-gate call of Hotkey::UpdateAll (mk8_hook_s2d_gate serves the cell panes: Hotkey::Update for p = 5..R-1 and the p = 4 gate),
# 0x435A84 is the row-lock call of Cell::Decide (mk8_hook_s2d_lock locks the sidecar row for p = 4..7).
# (site, stub symbol, call, original word, displaced instruction)
S2_SITES = (
    (0x8C46A8, 'mk8_hook_s2_desc_hk', 'bl', W(0x8C46A8), I(0x8C46A8)),
    (0x8C472C, 'mk8_hook_s2_isel', 'bl', W(0x8C472C), I(0x8C472C)),
    (0x4BBC7C, 'mk8_hook_s2_desc_ev', 'bl', W(0x4BBC7C), I(0x4BBC7C)),
    (0x4BC4DC, 'mk8_hook_s2_push', 'bl', W(0x4BC4DC), I(0x4BC4DC)),
    (0x4BC124, 'mk8_hook_s2_guard_420274', 'bl', W(0x4BC124), I(0x4BC124)),
    (0x4BC554, 'mk8_hook_s2_guard_13d234', 'bl', W(0x4BC554), I(0x4BC554)),
    (0x4BC574, 'mk8_hook_s2_guard_13d2bc', 'bl', W(0x4BC574), I(0x4BC574)),
    (0x8C4AA0, 'mk8_hook_s2_desc_btn', 'bl', W(0x8C4AA0), I(0x8C4AA0)),
    (0x8C4DF0, 'mk8_hook_s2_desc_btn', 'bl', W(0x8C4DF0), I(0x8C4DF0)),
    (0x8C527C, 'mk8_hook_s2_desc_btn', 'bl', W(0x8C527C), I(0x8C527C)),
    (0x8CC970, 'mk8_hook_s2_poll', 'bl', W(0x8CC970), I(0x8CC970)),
    (0x8C074C, 'mk8_hook_s2_curtick', 'b', W(0x8C074C), I(0x8C074C)),
    (0x8C4660, 'mk8_hook_s2d_gate', 'bl', W(0x8C4660), I(0x8C4660)),
    (0x435A84, 'mk8_hook_s2d_lock', 'bl', W(0x435A84), I(0x435A84)),
)
S2_BL_CALLS = {'mk8_hook_s2_poll_native_bl': 0x8C0598}
S2_RESUMES = {
    'mk8_hook_s2_desc_hk_native_b': 0x8CF66C, 'mk8_hook_s2_desc_btn_native_b': 0x8CF66C,
    'mk8_hook_s2_desc_ev_native_b': 0x8CF66C, 'mk8_hook_s2_isel_native_b': 0x8BE730,
    'mk8_hook_s2_push_native_b': 0x8CAB10, 'mk8_hook_s2_guard_420274_native_b': 0x420274,
    'mk8_hook_s2_guard_13d234_native_b': 0x13D234, 'mk8_hook_s2_guard_13d2bc_native_b': 0x13D2BC,
    'mk8_hook_s2_poll_native_b': 0x8C0598, 'mk8_hook_s2_curtick_resume': 0x8C0750,
    'mk8_hook_s2d_gate_native_b': 0x8BE5E4, 'mk8_hook_s2d_lock_native_b': 0x8C04B8,
}
M5A_BL_CALLS.update(S2_BL_CALLS)
M5A_RESUMES.update(S2_RESUMES)
S2_MAGIC = 0x4D4B385332303031  # "MK8S2001"
S2_SIZE = 0x4F0      # version 2: S2-D appended 0x470..0x4F0 (gate_calls .. top_is_m4_false)
# mk8_s2 schema: (name, kind, count, offset) in the order of the compiled `mk8_s2_layout` words (s2_pick.c) after its two
# header words.
S2_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('ev_hist', 'u32', 24, 0x010),
    ('ev_other', 'u32', 1, 0x070), ('tap_gate_fail', 'u32', 1, 0x074), ('hk_desc_calls', 'u64', 4, 0x078),
    ('btn_desc_calls', 'u64', 4, 0x098), ('ev_desc_calls', 'u64', 4, 0x0B8), ('hk_bits_or', 'u32', 4, 0x0D8),
    ('hk_bits_last', 'u32', 4, 0x0E8), ('hk_isel_calls', 'u64', 4, 0x0F8), ('hk_isel_true', 'u64', 4, 0x118),
    ('emit_enter', 'u64', 4, 0x138), ('emit_leave', 'u64', 4, 0x158), ('emit_first', 'u64', 4, 0x178),
    ('emit_skip', 'u64', 4, 0x198), ('decide_seen', 'u64', 4, 0x1B8), ('push_calls', 'u64', 4, 0x1D8),
    ('push_skipped', 'u64', 4, 0x1F8), ('guard_skip_420274', 'u64', 4, 0x218), ('guard_skip_13d', 'u64', 4, 0x238),
    ('pick_char', 'u32', 4, 0x258), ('status_after', 'u32', 4, 0x268), ('bit1a8_after', 'u32', 4, 0x278),
    ('st_calls', 'u64', 1, 0x288), ('st_hist', 'u32', 32, 0x290), ('st_aux', 'u32', 4, 0x310),
    ('st_case5_state', 'u32', 4, 0x320), ('st_page_missing', 'u64', 4, 0x330), ('st_14a704', 'u64', 4, 0x350),
    ('ready_mask', 'u32', 1, 0x370), ('humans_ready_frames', 'u32', 1, 0x374), ('native_ready', 'u64', 4, 0x378),
    ('scaffold_fallbacks', 'u64', 4, 0x398), ('fb_skip_master', 'u64', 4, 0x3B8),
    ('tick_native_calls', 'u64', 4, 0x3D8), ('tick_native_skipped', 'u64', 4, 0x3F8), ('rb_calls', 'u64', 1, 0x418),
    ('rb_off', 'u64', 1, 0x420), ('rb_gate', 'u64', 1, 0x428), ('last_r', 'u32', 1, 0x430),
    ('emit_last_sel', 'u32', 4, 0x434), ('unhide_calls', 'u64', 4, 0x448), ('unhide_mask', 'u32', 1, 0x468),
    ('gate_calls', 'u64', 1, 0x470), ('gate_serve', 'u64', 1, 0x478), ('gate_true', 'u64', 4, 0x480),
    ('hi_updates', 'u64', 4, 0x4A0), ('lock_calls', 'u64', 4, 0x4C0), ('lock_native', 'u64', 1, 0x4E0),
    ('top_is_m4_false', 'u64', 1, 0x4E8),
)
S2_LAYOUT_WORDS = 2 + len(S2_SPECS)
# Offsets of the C7-S1 block mk8_cs1 that S2 reads (runtime/s2_layout.h MK8_S2_CS1_*); asserted against CS1_SPECS below.
S2_CS1_OFFSETS = {'poll_last_mgr': 0x028, 'activated': 0x150, 'bits_last': 0x1B0, 'row_state': 0x1D0, 'row_sel': 0x1E0, 'cursor_ptr': 0x238}
# mk8_cur schema: (name, kind, count, offset) in the order of the compiled `mk8_cur_layout` words
# (guest.c) after its two header words; `ring` and `hist` are 16-byte structs.
CUR_MAGIC = 0x4D4B384355523031  # "MK8CUR01"
CUR_SIZE = 0x490
CUR_LAYOUT_WORDS = 20
CUR_SPECS = (
    ('magic', 'u64', 1, 0x000), ('version', 'u32', 1, 0x008), ('g_calls', 'u64', 28, 0x010),
    ('g_last_lr', 'u64', 7, 0x0F0), ('g_last_p', 'u32', 7, 0x128), ('ring_total', 'u64', 1, 0x148),
    ('ring_pos', 'u32', 1, 0x150), ('ring', 'ring', 16, 0x158), ('getter_hi', 'u64', 4, 0x258),
    ('getter_other', 'u64', 1, 0x278), ('getter_overflow', 'u64', 1, 0x280),
    ('getter_n', 'u32', 1, 0x288), ('getter_hist', 'hist', 32, 0x290),
)

# mk8_vld schema: names, C types and array counts in the order of the compiled
# `mk8_vld_layout` words (guest.c) after its 12 header words. The offsets come from the
# compiled words, so a drift in guest.c fails the ordering and size checks below.
VLD_HEADER = (
    ('magic', 'u64'), ('version', 'u32'), ('capacity', 'u32'), ('ticks', 'u32', 8),
    ('calls', 'u64'), ('rounds', 'u32'), ('hook_r', 'u32'), ('last_j', 'u32'),
    ('last_id', 'u32'), ('ok_mask', 'u32'), ('seen_mask', 'u32'), ('fail_mask', 'u32'),
    ('j_bad', 'u32'), ('desc0_1018', 'u32'), ('scene_9d0', 'u32'), ('scene', 'u64'),
    ('pool', 'u64'), ('mgr', 'u64'), ('padmgr', 'u64'), ('pool_locals_ptr', 'u64'),
    ('padmgr_array', 'u64'), ('pool_tab98', 'u64'), ('pool_taba0', 'u64'),
    ('pool_taba8', 'u64'), ('pool_owning_cap', 'u32'), ('pool_owning_count', 'u32'),
    ('pool_locals_count', 'u32'), ('pool_locals_cap', 'u32'),
    ('pool_default_pad', 's32'), ('mgr_count', 'u32'), ('mgr_desc_map', 's32', 4),
    ('padmgr_count', 'u32'), ('padmgr_cap', 'u32'), ('p1_last_r', 'u32'),
    ('scene_changes', 'u32'), ('f0_done_mask', 'u32'), ('pads_first_valid', 'u32'),
    ('f0_attempts', 'u32', 4), ('f0_state', 'u32', 4), ('f0_type', 'u32', 4),
    ('f0_pos', 's32', 4), ('f0_pool98', 's32', 4), ('f0_skips', 'u32', 10),
    ('f2_calls', 'u32'), ('f2_mirrored', 'u32'), ('f2_skipped', 'u32'),
    ('f2_last_count', 'u32'), ('f2_mask', 'u32'), ('f0_disable', 'u32'),
    ('latest', 'rec', 8), ('first_fail', 'rec', 8), ('ring', 'round', 16),
    ('pads', 'pad', 12), ('pads_first', 'pad', 12),
)
VLD_REC = (
    ('desc', 'u64'), ('rec', 'u64'), ('ctrl', 'u64'), ('local', 'u64'), ('pad', 'u64'),
    ('sel790', 'u64'), ('seq', 'u32'), ('round', 'u32'), ('id', 'u32'), ('ok', 'u32'),
    ('map', 's32'), ('flag', 'u32'), ('mgr_count', 'u32'), ('rec_40', 'u32'),
    ('rec_44', 'u32'), ('rec_48', 'u32'), ('rec_4c', 'u32'), ('st78c', 'u32'),
    ('st78c_post', 'u32'), ('req774', 'u32'), ('type73c', 'u32'), ('idx768', 'u32'),
    ('pref744', 'u32'), ('tkt778', 'u32'), ('mask740', 'u32'), ('pos770', 'u32'),
    ('vt80', 'u32'), ('vta0', 'u32'), ('pad_pos', 's32'), ('pool98', 's32'),
    ('poola8', 's32'), ('poola0', 'u32'), ('pad_id', 'u32'), ('flags', 'u32'),
)
VLD_ROUND = (
    ('round', 'u32'), ('r', 'u8'), ('ok_mask', 'u8'), ('seen_mask', 'u8'),
    ('desc0_1018', 'u8'), ('scene_9d0', 'u8'),
)
VLD_PAD = (
    ('id', 's32'), ('kind', 'u16'), ('poola0', 'u16'), ('type', 'u32'),
    ('pool98', 's32'), ('poola8', 's32'),
)
# Mirrors runtime/vld_layout.h (tools/test_m5a_v2_package.py compares the two).
VLD_FLAG_BITS = {
    'has_rec': 0x001, 'ctrl_local': 0x002, 'ctrl_expected': 0x004, 'pad_oob': 0x008,
    'pool_tables': 0x010, 'vt_called': 0x020, 'vt_mismatch': 0x040,
    'vt80_expect': 0x080, 'vta0_expect': 0x100, 'f0': 0x200, 'pad_found': 0x400,
}
VLD_SKIP_REASONS = ('pool', 'local', 'link', 'index', 'busy', 'padmgr', 'pad', 'type',
                    'pos', 'done')


def vld_table(specs, offsets, sizes, total):
    """{name: {offset, type, count, size}} from compiled offsets; checks order and bounds."""
    widths = {'u8': 1, 'u16': 2, 'u32': 4, 's32': 4, 'u64': 8, **sizes}
    assert len(specs) == len(offsets), (len(specs), len(offsets))
    table, end = {}, 0
    for spec, offset in zip(specs, offsets):
        count = spec[2] if len(spec) > 2 else 1
        size = widths[spec[1]] * count
        assert offset >= end and offset + size <= total, (spec[0], offset, size)
        table[spec[0]] = {'offset': offset, 'type': spec[1], 'count': count, 'size': size}
        end = offset + size
    return table


def run(*args):
    subprocess.run([str(x) for x in args], check=True, cwd=ROOT)


def align(value, multiple):
    return (value + multiple - 1) & ~(multiple - 1)


def symbols(elf):
    listing = subprocess.check_output([str(NM), '-n', str(elf)], text=True)
    return {name: int(address, 16) for address, _, name in re.findall(
        r'^([0-9a-fA-F]+) ([A-Za-z]) (\S+)$', listing, re.M)}


def write_orig_words_header():
    # Every original game word a stub replays (`.inst MK8_ORIG_<address>`) is read from the user's dump here,
    # so no instruction word of the game is stored in the source.
    names = sorted({m for path in ROOT.glob('*.S') for m in re.findall(r'MK8_ORIG_([0-9A-F]+)', path.read_text())},
                   key=lambda a: int(a, 16))
    lines = ['/* Generated by build.py from the original main; do not commit. */']
    lines += [f'#define MK8_ORIG_{a} 0x{W(int(a, 16)):08X}' for a in names]
    (OUT / 'orig_words.h').write_text('\n'.join(lines) + '\n')


def main():
    OUT.mkdir(exist_ok=True)
    write_orig_words_header()
    common = ['--target=aarch64-none-elf', '-ffreestanding', '-fno-stack-protector',
              '-fno-asynchronous-unwind-tables', '-fno-unwind-tables', '-fno-builtin',
              '-fno-plt', '-fvisibility=hidden', '-Oz', '-I', str(OUT)]
    run(CLANG, *common, '-c', ROOT / 'guest.c', '-o', OUT / 'guest.o')
    run(CLANG, *common, '-c', ROOT / 'start.S', '-o', OUT / 'start.o')
    run(CLANG, *common, '-c', ROOT / 'hooks.S', '-o', OUT / 'hooks.o')
    selection_contract = generate_selection_hooks(OUT / 'selection_hooks.S', ORIG)
    run(CLANG, *common, '-c', OUT / 'selection_hooks.S', '-o', OUT / 'selection_hooks.o')
    status_contract = generate_status_hooks(OUT / 'status_hooks.S', ORIG)
    run(CLANG, *common, '-c', OUT / 'status_hooks.S', '-o', OUT / 'status_hooks.o')
    # Linked last so that no existing hook stub moves (the 179 earlier records stay identical).
    run(CLANG, *common, '-c', ROOT / 'c7_hooks.S', '-o', OUT / 'c7_hooks.o')
    # C8 is linked after C7 for the same reason: the 187 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c8_hooks.S', '-o', OUT / 'c8_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c8_bind.c', '-o', OUT / 'c8_bind.o')
    # V1 is linked after C8 for the same reason: the 195 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'v1_hooks.S', '-o', OUT / 'v1_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'v1_log.c', '-o', OUT / 'v1_log.o')
    # C7-S1 is linked after V1 for the same reason: the 197 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c7s1_hooks.S', '-o', OUT / 'c7s1_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c7s1.c', '-o', OUT / 'c7s1.o')
    # C9 is linked after C7-S1 for the same reason: the 204 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c9_hooks.S', '-o', OUT / 'c9_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c9_attach.c', '-o', OUT / 'c9_attach.o')
    # C10 is linked after C9 for the same reason: the 207 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c10_hooks.S', '-o', OUT / 'c10_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c10_unsuspend.c', '-o', OUT / 'c10_unsuspend.o')
    # C12 is linked after C10 for the same reason: the 208 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c12_hooks.S', '-o', OUT / 'c12_hooks.o')
    # No auto-vectorization here: the scaled cell would become one 4-lane fmul and the host interpreter (tools/test_c12_view5.py)
    # models scalar FP only; the code is the same either way.
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'c12_view5.c', '-o', OUT / 'c12_view5.o')
    # S2 is linked after C12 for the same reason: the 211 earlier records must stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 's2_hooks.S', '-o', OUT / 's2_hooks.o')
    run(CLANG, *common, '-c', ROOT / 's2_pick.c', '-o', OUT / 's2_pick.o')
    # V2.0b is linked last so all earlier hook/helper text offsets stay byte-identical.
    run(CLANG, *common, '-c', ROOT / 'c12_v2b_hooks.S', '-o', OUT / 'c12_v2b_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c12_v2b.c', '-o', OUT / 'c12_v2b.o')
    # V2c is linked after V2.0b for the same reason: the 224 earlier records and every earlier text entry stay put.
    run(CLANG, *common, '-c', ROOT / 'c12_v2c_hooks.S', '-o', OUT / 'c12_v2c_hooks.o')
    run(CLANG, *common, '-c', ROOT / 'c12_v2c.c', '-o', OUT / 'c12_v2c.o')
    # V2.1 is linked after V2c for the same reason: the 227 earlier records and every earlier text entry stay put. Its C helpers
    # use only the general registers (the 0xCEE50 stub saves x0..x18 and NZCV, not the SIMD registers). V2.1's frame helper
    # becomes the last link of the frame-hook chain: c12_v2c.o's only reference to the V2.0 helper (`__real_mk8_c12_frame`, the
    # tail call of the interlock wrapper) is renamed to mk8_v21_frame, which calls `__real_mk8_c12_frame` (= mk8_c12_frame
    # under --wrap) itself and then does its own work. No source, stub or symbol of the earlier objects changes; that tail call
    # is the one earlier text word whose target changes (tools/test_c12_v21.py pins it).
    run(CLANG, *common, '-c', ROOT / 'c12_v21_hooks.S', '-o', OUT / 'c12_v21_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'c12_v21.c', '-o', OUT / 'c12_v21.o')
    # V2.2 (below) inserts itself after V2.1 in that chain: the tail call reaches mk8_v22_frame, which calls mk8_v21_frame.
    run(OBJCOPY, '--redefine-sym', '__real_mk8_c12_frame=mk8_v22_frame', OUT / 'c12_v2c.o')
    # CS2 is linked after V2.1 for the same reason: every earlier record and text entry stays put (the three static records it
    # replaces are dropped, the two of them that become hooks keep their sites). Its helpers use only the general registers.
    run(CLANG, *common, '-c', ROOT / 'cs2_hooks.S', '-o', OUT / 'cs2_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'cs2_chara.c', '-o', OUT / 'cs2_chara.o')
    # V2.2 is linked after CS2 for the same reason: every earlier record and text entry stays put; the V2c tail call (renamed
    # above) is the one earlier text word whose target changes. Its helpers use only the general registers (the 0x87CF9C stub
    # saves x0..x18 and NZCV, not the SIMD registers).
    run(CLANG, *common, '-c', ROOT / 'c12_v22_hooks.S', '-o', OUT / 'c12_v22_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'c12_v22.c', '-o', OUT / 'c12_v22.o')
    # P8 is linked after V2.2 for the same reason: every earlier text entry stays put; the 0x13D234 record is re-pointed to
    # its stub (the old stub mk8_hook_player_table stays, unreached). Its helper uses only the general registers.
    run(CLANG, *common, '-c', ROOT / 'p8_hooks.S', '-o', OUT / 'p8_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'p8_table.c', '-o', OUT / 'p8_table.o')
    # CS2-G is linked after P8 for the same reason: every earlier text entry stays put. Its helper uses only the general
    # registers.
    run(CLANG, *common, '-c', ROOT / 'cs2g_hooks.S', '-o', OUT / 'cs2g_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'cs2g_guard.c', '-o', OUT / 'cs2g_guard.o')
    # SCM is linked after CS2-G for the same reason: every earlier text entry stays put. Its helpers use only the general
    # registers. The CS2 picker and count helpers are wrapped (--wrap below): the unchanged CS2 stubs call the SCM versions.
    run(CLANG, *common, '-c', ROOT / 'scm_hooks.S', '-o', OUT / 'scm_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'scm_scenes.c', '-o', OUT / 'scm_scenes.o')
    # CHN is linked after SCM for the same reason: every earlier text entry stays put. Its helpers use only the general
    # registers. The S2 guard helper is wrapped (--wrap below): the unchanged S2 guard stubs call the CHN version, which hands
    # every case it does not serve to the original (__real_mk8_s2_guard).
    run(CLANG, *common, '-c', ROOT / 'chn_hooks.S', '-o', OUT / 'chn_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'chn_chara.c', '-o', OUT / 'chn_chara.o')
    # CNE is linked after CHN for the same reason: every earlier text entry stays put.
    run(CLANG, *common, '-c', ROOT / 'cne_hooks.S', '-o', OUT / 'cne_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'cne_boot.c', '-o', OUT / 'cne_boot.o')
    # CNE-units: the KartUnit update's null view manager, list and seat record under the GDB stub (0x150D08, 0x150D2C, and
    # 0x150CD0 re-targeted), pure assembly.
    run(CLANG, *common, '-c', ROOT / 'cne_unit.S', '-o', OUT / 'cne_unit.o')
    # V3 (the race models' view records, and player 5..8's character-select cursor) is linked after everything else.
    run(CLANG, *common, '-c', ROOT / 'v3_hooks.S', '-o', OUT / 'v3_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_views.c', '-o', OUT / 'v3_views.o')
    # V3-parts (the six/eight-player parts scene for players 5..8) is linked after V3.
    run(CLANG, *common, '-c', ROOT / 'v3_parts_hooks.S', '-o', OUT / 'v3_parts_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_parts.c', '-o', OUT / 'v3_parts.o')
    # V3-parts state: players 5..8's own parts state, cursor row and page-0x27 slot, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_parts_state.S', '-o', OUT / 'v3_parts_state.o')
    # V3-parts row: players 5..8's parts-manager rows, their poll and their Hotkey descriptor, linked last.
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_parts_row.c', '-o', OUT / 'v3_parts_row.o')
    # V3-stands: the menus' 3D stands in the five/six-player 2x3 arrangement, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_stands_hooks.S', '-o', OUT / 'v3_stands_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_stands.c', '-o', OUT / 'v3_stands.o')
    # V3-view6 (m5-v73) chains behind V3-stands' wrap of mk8_c12_geometry: its __real call reaches mk8_v3g_geometry,
    # which calls the original C12 V1 and then lays seven and eight players out 4x2.
    run(OBJCOPY, '--redefine-sym', '__real_mk8_c12_geometry=mk8_v3g_geometry', OUT / 'v3_stands.o')
    # V3-preview: players 5..8's preview model follows their hovered character (the record setter), linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_preview_hooks.S', '-o', OUT / 'v3_preview_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_preview.c', '-o', OUT / 'v3_preview.o')
    # V3-layout: every player's character in its own slot of the five- to eight-player pages, linked last. The float
    # arithmetic is the only FP code after the CS2 helpers, in its own object without -mgeneral-regs-only: its stub sits
    # on a call boundary, so it clobbers only dead registers, and it has no literal constants (no rodata).
    run(CLANG, *common, '-c', ROOT / 'v3_layout_hooks.S', '-o', OUT / 'v3_layout_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_layout.c', '-o', OUT / 'v3_layout.o')
    run(CLANG, *common, '-c', ROOT / 'v3_layout_math.c', '-o', OUT / 'v3_layout_math.o')
    # V3-names: players 5..8's own name strips and guest parts, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_names_hooks.S', '-o', OUT / 'v3_names_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_names.c', '-o', OUT / 'v3_names.o')
    # V3-buffers: players 5..8's double-buffered menu model holders, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_buffers_hooks.S', '-o', OUT / 'v3_buffers_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_buffers.c', '-o', OUT / 'v3_buffers.o')
    # V3-cursor: players 5..8's character-select cursors take their own cell's transform, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_cursor_hooks.S', '-o', OUT / 'v3_cursor_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_cursor.c', '-o', OUT / 'v3_cursor.o')
    # V3-kart cursors: players 5..8's own kart-select cursors, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_kpcursor_hooks.S', '-o', OUT / 'v3_kpcursor_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_kpcursor.c', '-o', OUT / 'v3_kpcursor.o')
    # V3-hotkey: players 6..8's buttons reach the kart-parts scene, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_hotkey_hooks.S', '-o', OUT / 'v3_hotkey_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_hotkey.c', '-o', OUT / 'v3_hotkey.o')
    # V3-base: V3-layout's slot added to each stand's own base (--wrap=mk8_v3_stand_place), linked last. FP code like
    # v3_layout_math.c: it runs inside the V3-layout stub's call, on a call boundary, and has no literal constants. No
    # vectorizing: the SLP vectorizer turned two counter increments into a vector add with a constant in rodata.
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'v3_base.c', '-o', OUT / 'v3_base.o')
    # V3-models: a race model holder built for four views gets the race's view count, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_models_hooks.S', '-o', OUT / 'v3_models_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_models.c', '-o', OUT / 'v3_models.o')
    # V3-view5: player 5's camera on layer 11 and whole-pixel 3x2 columns, linked last. FP code (a float argument), reached only from a stub on a call
    # boundary; no literal constants, no vectorizing (see V3-base).
    run(CLANG, *common, '-c', ROOT / 'v3_view5_hooks.S', '-o', OUT / 'v3_view5_hooks.o')
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'v3_view5.c', '-o', OUT / 'v3_view5.o')
    # V3-start: each player's character-select cursor starts on a character of its own, linked last.
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_start.c', '-o', OUT / 'v3_start.o')
    # V3-view6: player 6's camera on layer 0 in cell 6, linked last. FP code (a float argument) reached only through V3-view5's
    # stub on a call boundary; no literal constants, no vectorizing (see V3-base).
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'v3_view6.c', '-o', OUT / 'v3_view6.o')
    # V3-view78: race views 7 and 8 on layers 14 and 15, linked last. FP code (a float argument) reached only from stubs on a
    # call boundary (its site stub and V3-view6's wrapper); no literal constants, no vectorizing.
    run(CLANG, *common, '-c', ROOT / 'v3_view78_hooks.S', '-o', OUT / 'v3_view78_hooks.o')
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'v3_view78.c', '-o', OUT / 'v3_view78.o')
    # V3-hud: the HUD's divider panes and map placement, linked last. FP code reached only through BLs on call boundaries.
    # No jump tables either: the pane-name choice would become a .rodata table and move every later rodata symbol.
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-fno-jump-tables', '-c', ROOT / 'v3_hud.c', '-o', OUT / 'v3_hud.o')
    # V3-hudp: P5's HUD page, linked last. FP code reached only through stubs and BLs on call boundaries.
    run(CLANG, *common, '-c', ROOT / 'v3_hudp_hooks.S', '-o', OUT / 'v3_hudp_hooks.o')
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-fno-jump-tables', '-c', ROOT / 'v3_hudp.c', '-o', OUT / 'v3_hudp.o')
    # V3-pads: 16-entry pad tables (F3), linked last.
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_pads.c', '-o', OUT / 'v3_pads.o')
    # V3-pool16: the character pool's 16 slots, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_pool16_hooks.S', '-o', OUT / 'v3_pool16_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_pool16.c', '-o', OUT / 'v3_pool16.o')
    # V3-group: the race's player group takes eight members, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_group_hooks.S', '-o', OUT / 'v3_group_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_group.c', '-o', OUT / 'v3_group.o')
    # V3-camslot: eight per-view camera slots, linked last.
    run(CLANG, *common, '-c', ROOT / 'v3_camslot_hooks.S', '-o', OUT / 'v3_camslot_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_camslot.c', '-o', OUT / 'v3_camslot.o')
    run(CLANG, *common, '-c', ROOT / 'v3_ui_order.S', '-o', OUT / 'v3_ui_order_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-ffixed-x18', '-c', ROOT / 'v3_ui_order.c', '-o', OUT / 'v3_ui_order.o')
    # Stage A pause parent resource experiment; append to keep existing text entries stable.
    run(CLANG, *common, '-c', ROOT / 'v3_pause_page.S', '-o', OUT / 'v3_pause_page_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-ffixed-x18', '-c', ROOT / 'v3_pause_page.c', '-o', OUT / 'v3_pause_page.o')
    # Stage B pause guide hooks (assembly only); appended for stable text entries.
    run(CLANG, *common, '-c', ROOT / 'v3_pause_guide.S', '-o', OUT / 'v3_pause_guide_hooks.o')
    # End-of-GP voice guard (5..8 humans); appended for stable text entries.
    run(CLANG, *common, '-c', ROOT / 'v3_voice_guard.S', '-o', OUT / 'v3_voice_guard_hooks.o')
    # V3-pause-owner (P5..P8 pause and drive the menu); appended for stable text, data and BSS entries.
    run(CLANG, *common, '-c', ROOT / 'v3_pause_owner.S', '-o', OUT / 'v3_pause_owner_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_pause_owner.c', '-o', OUT / 'v3_pause_owner.o')
    # V3-GP-end (award grade, replay voice and Award camera at 5..8 humans); appended for stable text, data and BSS entries.
    run(CLANG, *common, '-c', ROOT / 'v3_gp_end.S', '-o', OUT / 'v3_gp_end_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_gp_end.c', '-o', OUT / 'v3_gp_end.o')
    run(CLANG, *common, '-c', ROOT / 'v3_dialog_layer.S', '-o', OUT / 'v3_dialog_layer_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-c', ROOT / 'v3_dialog_layer.c', '-o', OUT / 'v3_dialog_layer.o')
    # V3-turntables (discs for players 5..8); appended for stable text entries.
    run(CLANG, *common, '-c', ROOT / 'v3_turntables.S', '-o', OUT / 'v3_turntables_hooks.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_turntables.c', '-o', OUT / 'v3_turntables.o')
    # V3-parts-icons (body and glider icons for players 5..8); appended for stable text entries.
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_parts_icons.c', '-o', OUT / 'v3_parts_icons.o')
    # V3-parts-focus (strip and glider of players 5..8 follow their cell); appended for stable text entries.
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_parts_focus.c', '-o', OUT / 'v3_parts_focus.o')
    # V3-cell-mark (a character cell's plate and raised look for players 5..8); appended for stable text entries.
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_cell_mark.c', '-o', OUT / 'v3_cell_mark.o')
    # V3-opening (the opening camera of players 5..8, the fade over views 7 and 8); FP code; appended for stable text entries.
    run(CLANG, *common, '-fno-vectorize', '-fno-slp-vectorize', '-c', ROOT / 'v3_opening.c', '-o', OUT / 'v3_opening.o')
    # V3-mii-seat (the Mii of a menu entry that shows player 1's racer); appended for stable text entries.
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_mii_seat.c', '-o', OUT / 'v3_mii_seat.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_mii_pick.c', '-o', OUT / 'v3_mii_pick.o')
    run(CLANG, *common, '-mgeneral-regs-only', '-fno-jump-tables', '-c', ROOT / 'v3_preview_pad.c', '-o', OUT / 'v3_preview_pad.o')
    elf = OUT / 'guest.elf'
    # --wrap: the calls of mk8_autoready_bound (the C6 ready hook, hooks.S) resolve to __wrap_mk8_autoready_bound = S2's
    # mk8_s2_ready_bound, which calls the original as __real_mk8_autoready_bound. No earlier source, stub or record changes.
    # The same for mk8_c12_frame (the hook C helper in c12_view5.c, called by the unchanged stub mk8_hook_c12_frame): the
    # call resolves to __wrap_mk8_c12_frame = V2c's mk8_c12_v2c_frame (the V2.0 interlock), which calls the original as
    # __real_mk8_c12_frame. Editing the helper instead would move every stub and helper linked after it.
    # SCM: --wrap=mk8_cs2_pick and --wrap=mk8_cs2_count send the two CS2 stubs' calls to scm_scenes.c (the Lyt scene id decides).
    # CHN: --wrap=mk8_s2_guard sends the three S2 guard stubs' calls to chn_chara.c (the preview writes of an M6/M8 object).
    # V3-mii-pick: --wrap=mk8_chn_qindex sends the CHN queue stubs' calls to v3_mii_pick.c (players 5..8 step through the Miis).
    # V3: --wrap=mk8_c7s1_tick sends the C7-S1 tick stub's call to v3_views.c, which runs the tick and then gives every
    # sidecar cursor player 1's SizeChange frame and its Switch 2 colour.
    # V3-base: --wrap=mk8_v3_stand_place sends the V3-layout stub's call to v3_base.c, which runs the placement and then adds
    # its slot to the stand's own base.
    run(LD, '-m', 'aarch64elf', '-static', '--no-undefined', '--wrap=mk8_autoready_bound', '--wrap=mk8_c12_frame',
        '--wrap=mk8_cs2_pick', '--wrap=mk8_cs2_count', '--wrap=mk8_s2_guard', '--wrap=mk8_chn_qindex', '--wrap=mk8_c7s1_tick',
        '--wrap=mk8_c7s1_poll_high', '--wrap=mk8_s2_desc', '--wrap=mk8_c12_geometry', '--wrap=mk8_v3_stand_place', '--wrap=mk8_v3f_camera', '--wrap=mk8_c12_owner_count',
        '--wrap=mk8_v3h_gate', '--wrap=mk8_v3e_layers', '--wrap=mk8_valid_pre', '--wrap=mk8_v3e_frame', '--wrap=mk8_v3_is_spare_director',
        *(f'--wrap={helper}' for helper in V3B_WRAPPED),
        '-T', ROOT / 'module.ld',
        OUT / 'start.o', OUT / 'guest.o', OUT / 'hooks.o',
        OUT / 'selection_hooks.o', OUT / 'status_hooks.o', OUT / 'c7_hooks.o', OUT / 'c8_hooks.o', OUT / 'c8_bind.o',
        OUT / 'v1_hooks.o', OUT / 'v1_log.o', OUT / 'c7s1_hooks.o', OUT / 'c7s1.o',
        OUT / 'c9_hooks.o', OUT / 'c9_attach.o',
        OUT / 'c10_hooks.o', OUT / 'c10_unsuspend.o',
        OUT / 'c12_hooks.o', OUT / 'c12_view5.o',
        OUT / 's2_hooks.o', OUT / 's2_pick.o',
        OUT / 'c12_v2b_hooks.o', OUT / 'c12_v2b.o',
        OUT / 'c12_v2c_hooks.o', OUT / 'c12_v2c.o',
        OUT / 'c12_v21_hooks.o', OUT / 'c12_v21.o',
        OUT / 'cs2_hooks.o', OUT / 'cs2_chara.o',
        OUT / 'c12_v22_hooks.o', OUT / 'c12_v22.o',
        OUT / 'p8_hooks.o', OUT / 'p8_table.o',
        OUT / 'cs2g_hooks.o', OUT / 'cs2g_guard.o',
        OUT / 'scm_hooks.o', OUT / 'scm_scenes.o',
        OUT / 'chn_hooks.o', OUT / 'chn_chara.o',
        OUT / 'cne_hooks.o', OUT / 'cne_boot.o', OUT / 'cne_unit.o',
        OUT / 'v3_hooks.o', OUT / 'v3_views.o',
        OUT / 'v3_parts_hooks.o', OUT / 'v3_parts.o', OUT / 'v3_parts_state.o',
        OUT / 'v3_parts_row.o', OUT / 'v3_stands_hooks.o', OUT / 'v3_stands.o',
        OUT / 'v3_preview_hooks.o', OUT / 'v3_preview.o', OUT / 'v3_layout_hooks.o', OUT / 'v3_layout.o',
        OUT / 'v3_layout_math.o', OUT / 'v3_names_hooks.o', OUT / 'v3_names.o',
        OUT / 'v3_buffers_hooks.o', OUT / 'v3_buffers.o',
        OUT / 'v3_cursor_hooks.o', OUT / 'v3_cursor.o',
        OUT / 'v3_kpcursor_hooks.o', OUT / 'v3_kpcursor.o',
        OUT / 'v3_hotkey_hooks.o', OUT / 'v3_hotkey.o', OUT / 'v3_base.o', OUT / 'v3_models_hooks.o', OUT / 'v3_models.o',
        OUT / 'v3_view5_hooks.o', OUT / 'v3_view5.o', OUT / 'v3_start.o', OUT / 'v3_view6.o', OUT / 'v3_view78_hooks.o', OUT / 'v3_view78.o', OUT / 'v3_hud.o', OUT / 'v3_hudp_hooks.o', OUT / 'v3_hudp.o', OUT / 'v3_pads.o', OUT / 'v3_pool16_hooks.o', OUT / 'v3_pool16.o', OUT / 'v3_group_hooks.o', OUT / 'v3_group.o', OUT / 'v3_camslot_hooks.o', OUT / 'v3_camslot.o',
        OUT / 'v3_ui_order_hooks.o', OUT / 'v3_ui_order.o',
        OUT / 'v3_pause_page_hooks.o', OUT / 'v3_pause_page.o', OUT / 'v3_pause_guide_hooks.o',
        OUT / 'v3_voice_guard_hooks.o',
        OUT / 'v3_pause_owner_hooks.o', OUT / 'v3_pause_owner.o',
        OUT / 'v3_gp_end_hooks.o', OUT / 'v3_gp_end.o',
        OUT / 'v3_dialog_layer_hooks.o', OUT / 'v3_dialog_layer.o',
        OUT / 'v3_turntables_hooks.o', OUT / 'v3_turntables.o',
        OUT / 'v3_parts_icons.o', OUT / 'v3_parts_focus.o', OUT / 'v3_cell_mark.o', OUT / 'v3_opening.o', OUT / 'v3_mii_seat.o',
        OUT / 'v3_preview_pad.o', OUT / 'v3_mii_pick.o',
        '-o', elf)
    assert not subprocess.check_output([str(NM), '-u', str(elf)], text=True).strip()
    relocations = subprocess.check_output([str(READOBJ), '--relocations', str(elf)], text=True)
    assert 'Relocations [\n]' in relocations, relocations
    # A GOT slot would hold a link-time address that nothing relocates at load time (there
    # are no dynamic relocations), so every call and data reference must be direct.
    sections = subprocess.check_output([str(READOBJ), '--sections', str(elf)], text=True)
    assert '.got' not in sections and '.plt' not in sections, sections
    sym = symbols(elf)
    assert sym['_start'] == 0
    assert sym['__bss_end'] > sym['__bss_start']
    assert sym['sidecar_storage'] % 16 == 0
    # The data + BSS page budget is 0x3000 since M5a-v2 (mk8_vld is about 0xE18 bytes;
    # it was 0x2000). Safe because the main -> module stride is fixed by main and
    # subsdk0 alone (generate_patch.extent and MAIN_TO_MODULE): a larger subsdk1 only
    # moves the modules loaded after it (sdk), and no patch or hook addresses sdk.
    # C7-S0 adds the 0x490-byte mk8_cur block, so the budget is 0x4000. Safe for the same reason:
    # the main -> module stride is fixed by main and subsdk0, and nothing addresses a later module.
    # V1 adds the 0x3200-byte mk8_draw block (a 64-record ring), so the budget is 0x8000. Safe for the same
    # reason: the main -> module stride is fixed by main and subsdk0, and nothing addresses a later module.
    # CS2 adds the 0xE0-byte mk8_cs2 block, which takes data + BSS past 0x8000 (0x7F60 after V2.1), so the budget is 0x9000.
    # Safe for the same reason: the main -> module stride is fixed by main and subsdk0, and nothing addresses a later module.
    # SCM adds the 0x2C0-byte mk8_scm block and the 95-word PartsM4 vtable copy (0x9480 in all), so the budget is 0xA000. Safe
    # for the same reason: the main -> module stride is fixed by main and subsdk0, and nothing addresses a later module.
    # V3 (views, parts, parts rows, stands) takes data + BSS just past 0xA000, so the budget is 0xB000, safe for the
    # same reason. The pause guide (mk8_v3pg, 64 bytes) takes it past 0xB000, so the budget is 0xC000, safe for the same
    # reason.
    assert sym['__bss_end'] - sym['__data_start'] <= 0xC000
    raw = OUT / 'guest.bin'
    run(OBJCOPY, '-O', 'binary', elf, raw)
    image = bytearray(raw.read_bytes())
    # LLD emits a thunk for branches to a negative main-module address.
    # The loader places the guest at main+0x1A4F000, so the direct B is in
    # range. Resolve that final PC-relative encoding after layout is known.
    status_offsets = sorted(sym[c['symbol']] for c in status_contract.values())
    for site, contract in status_contract.items():
        offset = sym[contract['symbol']]
        position = status_offsets.index(offset)
        end = (status_offsets[position + 1] if position + 1 < len(status_offsets)
               else sym['__rodata_start'])
        words = struct.unpack_from(f'<{(end - offset) // 4}I', image, offset)
        epilogues = [i for i in range(3, len(words) - 1) if words[i] == 0xA8C247F0
                     and words[i - 2:i] == (0xF9400BF0, 0xD51B4210)]
        assert len(epilogues) == 1
        branch_offset = offset + (epilogues[0] + 1) * 4
        assert struct.unpack_from('<I', image, branch_offset)[0] & 0xFC000000 == 0x14000000
        displacement = site + 4 - 0x1A4F000 - branch_offset
        assert displacement % 4 == 0 and -(1 << 27) <= displacement < (1 << 27)
        struct.pack_into('<I', image, branch_offset,
                         0x14000000 | ((displacement // 4) & 0x3FFFFFF))
    # Row-hook telemetry wiring: verify the emitted code actually calls the
    # dedicated trace helpers, in hook-entry -> helper -> hook-return order, and
    # that the resumed index remap and displaced frame are present. Decode the
    # BL targets from the real encodings instead of trusting source offsets.
    row_hook = sym['mk8_hook_row_lookup']
    row_end = sym['mk8_hook_row_lookup_resume'] + 4
    row_words = struct.unpack_from(f'<{(row_end - row_hook) // 4}I', image, row_hook)

    def bl_target(index):
        word = row_words[index]
        if word & 0xFC000000 != 0x94000000:
            return None
        imm = word & 0x3FFFFFF
        if imm & 0x2000000:
            imm -= 0x4000000
        return row_hook + index * 4 + imm * 4

    targets = [bl_target(i) for i in range(len(row_words))]
    enter_index = targets.index(sym['mk8_row_trace_enter'])
    helper_index = targets.index(sym['mk8_high_race_backing'])
    return_index = targets.index(sym['mk8_row_trace_return'])
    invalid_index = targets.index(sym['mk8_row_trace_invalid'])
    assert enter_index < helper_index < return_index
    assert invalid_index > enter_index
    # The entry telemetry must save x0/x1 (and x19) before its BL.
    assert row_words[0] == 0xA9BD07E0  # stp x0, x1, [sp, #-48]!
    # The helper BL is followed by the raw x0 save and the null branch, and the
    # post-remap sub w1, w1, #4 exists exactly once in the high-index path.
    assert row_words[helper_index + 1] == 0xF9000FE0  # str x0, [sp, #24]
    assert row_words[helper_index + 2] == 0xB50000A0  # cbnz x0, skip-remap
    assert row_words.count(0x51001021) == 1
    assert row_words[return_index - 3:return_index] == (0xF9400FE0, 0xB9402BE1,
                                                        0xF94013E2)
    # R1c LR preservation: after the final telemetry BL on BOTH the high-index
    # return path and the invalid fall-through path, the saved original LR must
    # be reloaded from [sp, #16] before the frame is released.
    assert row_words[return_index + 1] == 0xF9400BFE  # ldr x30, [sp, #16]
    assert row_words[invalid_index + 1] == 0xF9400BFE  # ldr x30, [sp, #16]
    # The displaced high-index frame (stp x0, x1, [sp, #-48]!) is present.
    assert 0xA9BD07E0 in row_words
    for symbol, target in (('mk8_hook_row_lookup_resume', 0x430CF0),
                           ('mk8_hook_player_table_resume', 0x13D238),
                           *M5A_RESUMES.items()):
        resume = sym[symbol]
        assert struct.unpack_from('<I', image, resume)[0] == 0x14000000
        displacement = target - (0x1A4F000 + resume)
        assert displacement % 4 == 0 and -(1 << 27) <= displacement < (1 << 27)
        struct.pack_into('<I', image, resume,
                         0x14000000 | ((displacement // 4) & 0x3FFFFFF))
    for symbol, target in M5A_BL_CALLS.items():
        call = sym[symbol]
        assert struct.unpack_from('<I', image, call)[0] == 0x94000000
        displacement = target - (0x1A4F000 + call)
        assert displacement % 4 == 0 and -(1 << 27) <= displacement < (1 << 27)
        struct.pack_into('<I', image, call,
                         0x94000000 | ((displacement // 4) & 0x3FFFFFF))
    for symbol, target in C7S1_BL_CALLS.items():
        call = sym[symbol]
        assert struct.unpack_from('<I', image, call)[0] == 0x94000000
        displacement = target - (0x1A4F000 + call)
        assert displacement % 4 == 0 and -(1 << 27) <= displacement < (1 << 27)
        struct.pack_into('<I', image, call,
                         0x94000000 | ((displacement // 4) & 0x3FFFFFF))
    # Re-read the row hook after the resume branch is resolved so the manifest's
    # wire contract matches what is actually written to the module.
    row_words = struct.unpack_from(f'<{(row_end - row_hook) // 4}I', image, row_hook)
    raw.write_bytes(image)
    global_hook = sym['mk8_hook_global_init']
    chara_hook = sym['mk8_hook_chara_init']
    # Guard the call-site contract: exactly ten 16-byte FF stores and four
    # 16-byte zero stores, followed by the displaced instruction and RET.
    global_words = struct.unpack_from('<17I', image, global_hook)
    chara_words = struct.unpack_from('<9I', image, chara_hook)
    assert global_words[4:14] == tuple(0xA9002549 + (i << 16) for i in range(10))
    assert global_words[-2:] == (0xAA1603E0, 0xD65F03C0)
    assert chara_words[2:6] == tuple(0xA9007D3F + (i << 16) for i in range(4))
    assert chara_words[-2:] == (W(0x4BC7FC), 0xD65F03C0)
    pool_hook = sym['mk8_hook_pool_append']
    pool_words = struct.unpack_from('<8I', image, pool_hook)
    callsite = pool_hook + 8
    call_offset = (sym['mk8_append_local_pool'] - callsite) // 4
    assert pool_words == (
        0xA9BF7BE0, 0xAA1303E0, 0x94000000 | (call_offset & 0x3ffffff),
        0xA8C17BE0, W(0xCA504), W(0xCA508), W(0xCA50C), 0xD65F03C0)
    capture = struct.unpack_from('<17I', image, sym['mk8_hook_capture_global'])
    assert capture[0] == 0xA9BF2BE9 and capture[2] == 0xF9000134
    assert capture[4:7] == (0xA9007D5F, 0xA9017D5F, 0xA9027D5F)
    assert capture[9:14] == tuple(0xA9002549 + (i << 16) for i in range(5))
    assert capture[-3:] == (0xA8C12BE9, W(0x402C24), 0xD65F03C0)
    multimode = struct.unpack_from('<9I', image, sym['mk8_hook_multimode'])
    assert multimode[0] == 0xA9BF2BE9 and multimode[3] == 0xB4000069
    assert multimode[4:6] == (0x5280006A, 0xB91FA92A)
    assert multimode[-3:] == (0xA8C12BE9, 0x2A1503F6, 0xD65F03C0)
    pref_read = struct.unpack_from('<26I', image, sym['mk8_hook_pref_read'])
    assert pref_read[:4] == (0xA9BE2FEA, 0xD53B420A, 0xF9000BEA, W(0x3FDBE0))
    assert pref_read[15:18] == (W(0x3FDBE4), W(0x3FDBE8), W(0x3FDBEC))
    assert pref_read[-4:] == (0xF9400BEA, 0xD51B420A, 0xA8C22FEA, 0xD65F03C0)
    pref_write = struct.unpack_from('<22I', image, sym['mk8_hook_pref_write'])
    assert pref_write[:4] == (0xA9BE2BE9, 0xD53B4209, 0xF9000BE9, W(0x3FDEF8))
    assert pref_write[15:18] == (W(0x3FDEFC), W(0x3FDF00), W(0x3FDF04))
    assert pref_write[-4:] == (0xF9400BE9, 0xD51B4209, 0xA8C22BE9, 0xD65F03C0)
    registry = struct.unpack_from('<32I', image, sym['mk8_hook_ui_registry_capacity'])
    assert registry[:5] == (0xD10083FF, 0xA9002BE9, 0xF9000BEB,
                            0xD53B4209, 0xF9000FE9)
    # Decode the MOVN/MOVK pair rather than trusting a literal: this vptr
    # comparison must match the derived ctor's GOT-derived vptr at this hook.
    movn, movk = registry[11:13]
    assert movn & 0xFFE0001F == 0x9280000B
    assert movk & 0xFFE0001F == 0xF2A0000B
    relative_unsigned = (0xFFFFFFFF00000000 |
                         (((movk >> 5) & 0xFFFF) << 16) |
                         ((~(movn >> 5)) & 0xFFFF))
    relative_signed = relative_unsigned - (1 << 64)
    assert relative_signed == 0x12D55A0 - 0x1A4F000
    assert registry[-3:] == (0x910083FF, W(0x7365E4), 0xD65F03C0)
    factory = struct.unpack_from('<25I', image, sym['mk8_hook_ui_factory_select'])
    assert factory[:3] == (0xA9BE2BE9, 0xD53B4209, 0xF9000BE9)
    assert factory[-4:] == (0xF9400BE9, 0xD51B4209, 0xA8C22BE9, 0xD65F03C0)
    chara_hook = struct.unpack_from('<6I', image, sym['mk8_hook_register_extra_chara'])
    chara_call = (sym['mk8_register_extra_chara'] -
                  (sym['mk8_hook_register_extra_chara'] + 12)) // 4
    assert chara_hook == (0xF81F0FFE, 0xAA1303E0, 0x2A1403E1,
                          0x94000000 | (chara_call & 0x3ffffff),
                          0xF84107FE, 0xD65F03C0)
    decoder = struct.unpack_from('<12I', image, sym['mk8_hook_chara_id_decode'])
    assert decoder[:3] == (0xA9BF2BE9, 0xD53B4209, 0x7102211F)
    assert decoder[6] == 0x51021108 and decoder[8] == W(0x4B2768)
    assert decoder[-3:] == (0xD51B4209, 0xA8C12BE9, 0xD65F03C0)
    assert struct.unpack_from('<3I', image, sym['mk8_hook_cursor_builder_offset']) == (
        0xD37DF2DA, 0x9100A35A, 0xD65F03C0)
    update_start = sym['mk8_update_eight_cursors']
    target_start = sym['mk8_set_eight_cursor_target']
    update_words = struct.unpack_from(f'<{(target_start-update_start)//4}I', image,
                                      update_start)
    assert 0xF101031F in update_words  # 8 pointers * 8 bytes
    assert update_words.count(0xBD41F260) == 2  # float in S0 at both calls
    assert W(0x49ADD8) in update_words  # returned S0 to scene+0x1F0 (the same store as the native's)
    target_words = struct.unpack_from('<11I', image, target_start)
    assert 0xF101011F in target_words and 0xF9005D41 in target_words
    assert target_words[-1] == 0xD65F03C0
    # M5a guest package v1: decode the emitted stub words instead of trusting the
    # source. Every stub ends in exactly one RET; branch-backs into main were
    # resolved above, and every adr must reach the counters or the owner slot.
    def m5a_stub(symbol):
        start = sym[symbol]
        words = []
        while not words or words[-1] != 0xD65F03C0:
            words.append(struct.unpack_from('<I', image, start + 4 * len(words))[0])
        return start, tuple(words)

    def decode_branch(word, position):
        assert word & 0xFC000000 == 0x14000000
        imm = word & 0x3FFFFFF
        return position + (imm - (1 << 26) if imm & 0x2000000 else imm) * 4

    def decode_bcond(word, position):
        assert word & 0xFF000010 == 0x54000000
        imm = (word >> 5) & 0x7FFFF
        return word & 0xF, position + (imm - (1 << 19) if imm & 0x40000 else imm) * 4

    def decode_adr(word, position):
        assert word & 0x9F000000 == 0x10000000
        imm = ((word >> 5) & 0x7FFFF) << 2 | ((word >> 29) & 3)
        return position + (imm - (1 << 21) if imm & 0x100000 else imm)

    def ldr_x(rt, rn, imm):
        return 0xF9400000 | (imm // 8) << 10 | rn << 5 | rt

    def str_x(rt, rn, imm):
        return 0xF9000000 | (imm // 8) << 10 | rn << 5 | rt

    def str_w(rt, rn, imm):
        return 0xB9000000 | (imm // 4) << 10 | rn << 5 | rt

    m5a_block = sym['mk8_m5a']
    to_module = lambda main_offset: main_offset - 0x1A4F000
    COND_HI, COND_LE = 0x8, 0xD
    # P1: N = R for 5 <= R <= 8, else 4; w8/x30 and NZCV are the only changes.
    start, words = m5a_stub('mk8_hook_scene_count')
    assert words[:5] == (0xD10083FF, 0xA9002BE9, 0xF9000BEB, 0xD53B420B, 0xF9000FEB)
    assert words[-6:] == (0xF9400FEB, 0xD51B420B, 0xF9400BEB, 0xA9402BE9,
                          0x910083FF, 0xD65F03C0)
    assert words.count(0x52800088) == 1                      # movz w8, #4 (authored)
    assert words.count(0xB95FA54B) == 1                      # ldr w11, [x10, #0x1fa4]
    load = words.index(0xB95FA54B)
    assert words[load + 1:load + 3] == (0x5100156A, 0x71000D5F)  # R-5; cmp #3
    assert decode_bcond(words[load + 3], start + 4 * (load + 3)) == (
        COND_HI, start + 4 * words.index(str_w(11, 9, 0x08)))
    assert words.count(0x2A0B03E8) == 1                      # mov w8, w11
    assert sorted(decode_adr(w, start + 4 * i) for i, w in enumerate(words)
                  if w & 0x9F000000 == 0x10000000) == sorted(
                      [m5a_block, sym['mk8_global_owner']])
    # P3: NULL x0 skips the store; otherwise a tail branch into 0x7DF028.
    start, words = m5a_stub('mk8_hook_null_local')
    assert words[0] == 0xB4000040 and len(words) == 9
    assert decode_branch(words[1], start + 4) == to_module(0x7DF028)
    assert words[2] == 0xA9BF2BE9 and decode_adr(words[3], start + 12) == m5a_block
    assert words[4:] == (ldr_x(10, 9, 0x18), 0x9100054A, str_x(10, 9, 0x18),
                         0xA8C12BE9, 0xD65F03C0)
    # D1: rows 0..3 replay the owner load and resume after it; others return 0.
    for slot, (site, accessor) in enumerate(M5A_ROW_THUNKS):
        start, words = m5a_stub(f'mk8_hook_row_skip_{site:x}')
        assert words[0] == 0x71000C3F                        # cmp w1, #3
        assert decode_bcond(words[1], start + 4) == (COND_HI, start + 16)
        assert words[2] == W(site)                           # the displaced owner load
        assert decode_branch(words[3], start + 12) == to_module(site + 4)
        assert words[4] == 0xA9BF2BE9 and decode_adr(words[5], start + 20) == m5a_block
        skip = 0x20 + 8 * slot
        assert words[6:12] == (ldr_x(10, 9, skip), 0x9100054A, str_x(10, 9, skip),
                               str_w(1, 9, 0x50), 0xA8C12BE9, 0xAA1F03E0)
        assert words[12:] == ((W(0x427520), W(0x427524), 0xD65F03C0)
                              if site == 0x42750C else (0xD65F03C0,))
    # Layout kind: the original sub, then a signed clamp of the index to 3.
    start, words = m5a_stub('mk8_hook_layout_kind')
    assert words[:6] == (0xD10083FF, 0xA9002BE9, 0xF9000BEB, 0xD53B420B,
                         W(0x13E40C), 0x71000D1F)
    assert decode_bcond(words[6], start + 24) == (COND_LE, start + 4 * words.index(0xD51B420B))
    assert decode_adr(words[7], start + 28) == m5a_block
    assert words[8:13] == (ldr_x(10, 9, 0x58), 0x9100054A, str_x(10, 9, 0x58),
                           str_w(21, 9, 0x60), 0x52800068)   # movz w8, #3 (authored)
    assert words[13:] == (0xD51B420B, 0xF9400BEB, 0xA9402BE9, 0x910083FF, 0xD65F03C0)
    # M5b D2/D5: the context-record stub is 17 words and has no RET. Records 0..3
    # count, replay the displaced compare and resume at the csel; record 4 and
    # records 5.. count and resume at the loop tail, never writing a record.
    m5b_block = sym['mk8_m5b']
    start = sym['mk8_hook_ctx_record']
    words = struct.unpack_from('<17I', image, start)
    assert sym['mk8_hook_ctx_record_resume'] == start + 7 * 4
    assert sym['mk8_hook_ctx_record_skip'] == start + 12 * 4
    assert decode_adr(words[0], start) == m5b_block
    assert words[1] == 0xF100135F                            # cmp x26, #4
    assert decode_bcond(words[2], start + 2 * 4) == (0x2, start + 8 * 4)   # b.hs: record >= 4
    assert words[3:6] == (ldr_x(10, 9, 0x00), 0x9100054A, str_x(10, 9, 0x00))
    assert words[6] == W(0x7F7ED0)                           # the displaced record-count compare
    assert decode_branch(words[7], start + 7 * 4) == to_module(M5B_CTX_RECORD + 4)
    assert decode_bcond(words[8], start + 8 * 4) == (0x1, start + 13 * 4)  # b.ne: record >= 5
    assert words[9:12] == (ldr_x(10, 9, 0x08), 0x9100054A, str_x(10, 9, 0x08))
    assert decode_branch(words[12], start + 12 * 4) == to_module(M5B_CTX_SKIP)
    assert words[13:16] == (ldr_x(10, 9, 0x10), 0x9100054A, str_x(10, 9, 0x10))
    assert decode_branch(words[16], start + 16 * 4) == start + 12 * 4
    # M5a-v2 stubs, pinned word for word; the resolved branches are decoded, not trusted.
    def decode_call(word, position):
        assert word & 0xFC000000 == 0x94000000
        imm = word & 0x3FFFFFF
        return position + (imm - (1 << 26) if imm & 0x2000000 else imm) * 4

    vld_block = sym['mk8_vld']
    # Observe hook: frame, spill x0/x1, (x19, w22, w23) -> (x2, w3, w4), pre; reload;
    # the native call; keep x0 whole; (x0, x1, ok, x19, w22, w23) -> post; return x0.
    start = sym['mk8_hook_scene_valid']
    words = struct.unpack_from('<19I', image, start)
    assert sym['mk8_hook_scene_valid_call'] == start + 8 * 4
    assert words[:6] == (0xA9BD7BFD, 0x910003FD, 0xA90107E0, 0xAA1303E2,
                         0x2A1603E3, 0x2A1703E4)        # x19 -> x2, w22 -> w3, w23 -> w4
    # V3-pads: --wrap=mk8_valid_pre, the wrapper drops P8's left-over table entry and calls the original.
    assert decode_call(words[6], start + 6 * 4) == sym['__wrap_mk8_valid_pre']
    assert words[7] == 0xA94107E0                       # ldp x0, x1, [sp, #0x10]: unchanged args
    assert decode_call(words[8], start + 8 * 4) == to_module(0x8CE75C)
    assert words[9:15] == (0xF90013E0, 0x2A0003E2, 0xA94107E0, 0xAA1303E3,
                           0x2A1603E4, 0x2A1703E5)      # str x0 (whole), ok = w0, x1..x5
    assert decode_call(words[15], start + 15 * 4) == sym['mk8_valid_post']
    assert words[16:] == (0xF94013E0, 0xA8C37BFD, 0xD65F03C0)   # ldr x0 (whole), ret
    start = sym['mk8_hook_applet_result']
    words = struct.unpack_from('<9I', image, start)
    assert sym['mk8_hook_applet_result_call'] == start + 3 * 4
    assert words[:3] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE0)
    assert decode_call(words[3], start + 3 * 4) == to_module(0x7D68A4)
    assert words[4] == 0xF9400BE0
    assert decode_call(words[5], start + 5 * 4) == sym['mk8_applet_mirror']
    assert words[6:] == (0xF9400BE0, 0xA8C27BFD, 0xD65F03C0)
    start = sym['mk8_hook_ctrl_tick']
    words = struct.unpack_from('<10I', image, start)
    assert sym['mk8_hook_ctrl_tick_resume'] == start + 9 * 4
    assert words[:3] == (0xB9476809, 0x7100213F, 0x540000C2)   # ldr w9,[x0,#0x768]; cmp; b.hs
    assert decode_bcond(words[2], start + 2 * 4) == (0x2, start + 8 * 4)
    assert decode_adr(words[3], start + 3 * 4) == vld_block
    assert words[4:9] == (0x8B09094A, 0xB940114B, 0x1100056B, 0xB900114B, W(M5A_V2_CTRL_TICK))
    assert decode_branch(words[9], start + 9 * 4) == to_module(M5A_V2_CTRL_TICK + 4)
    start = sym['mk8_call_pad_type']
    assert struct.unpack_from('<10I', image, start) == (
        0xA9BE7BFD, 0x910003FD, 0xB90013FF, 0x910043E8, 0xAA0103E9, 0x2A1F03E1,
        0xD63F0120, 0xB94013E0, 0xA8C27BFD, 0xD65F03C0)
    # C6 dev scaffold: the ready-count bound stub replaces the ready-count load
    # at main+0x4BA6B0 in 0x4BA610 (x19 = scene, x8 = owner).
    start = sym['mk8_hook_ready_bound']
    words = struct.unpack_from('<11I', image, start)
    assert words[:6] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE8, 0xB948C262, 0xAA1303E0,
                         0xAA0803E1)   # frame; spill owner; N; (scene, owner) -> (x0, x1)
    # S2 wraps the C function at link time (--wrap): the unchanged C6 stub now calls mk8_s2_ready_bound, which calls the
    # original mk8_autoready_bound.
    assert decode_call(words[6], start + 6 * 4) == sym['mk8_s2_ready_bound'] == sym['__wrap_mk8_autoready_bound']
    assert words[7:] == (0x2A0003FB, 0xF9400BE8, 0xA8C27BFD, 0xD65F03C0)   # w27 = bound; owner back
    assert struct.unpack_from('<I', image, sym['mk8_dev_autoready'])[0] == 1
    autoready_picks = list(struct.unpack_from('<16I', image, sym['mk8_autoready_pick']))
    assert autoready_picks[0::4] == [5, 6, 8, 9]              # distinct base-roster characters
    assert all(autoready_picks[4 * s + 1:4 * s + 4] == [0, 0, 0] for s in range(4))
    # C7-S0: the guard stubs and the getter census, pinned word for word. Guard: `tbz w1, #2` over
    # the save / note / restore to the displaced instruction, then the branch to site + 4. Getter:
    # the displaced store, `lsr w19, w0, #2` / `cbnz` to the census, `ldr x19, [sp]`, the branch.
    note, note_getter = sym['mk8_c7_note'], sym['mk8_c7_note_getter']
    for slot, (site, _name, original, _text) in enumerate(C7_GUARDS):
        start = sym[f'mk8_hook_c7_{site:x}']
        words = struct.unpack_from('<7I', image, start)
        assert sym[f'mk8_hook_c7_{site:x}_resume'] == start + 6 * 4
        assert words[:3] == (0x361000A1, 0xA9BF27FE, 0x52800009 | (slot << 5))
        assert decode_call(words[3], start + 3 * 4) == note
        assert words[4:6] == (0xA8C127FE, original)
        assert decode_branch(words[6], start + 6 * 4) == to_module(site + 4)
    start = sym['mk8_hook_c7_getter']
    words = struct.unpack_from('<9I', image, start)
    assert sym['mk8_hook_c7_getter_resume'] == start + 4 * 4
    assert words[:4] == (C7_GETTER[1], 0x53027C13, 0x35000073, 0xF94003F3)
    assert decode_branch(words[4], start + 4 * 4) == to_module(C7_GETTER[0] + 4)
    assert words[5] == 0xA9BF27FE and decode_call(words[6], start + 6 * 4) == note_getter
    assert words[7:] == (0xA8C127FE, 0x17FFFFFB)
    # C8: the race-binding stubs, pinned by the words that matter; tools/test_c8_binding.py runs them.
    def cbz_target(word, position):
        assert word & 0xFF000000 == 0x34000000
        imm = (word >> 5) & 0x7FFFF
        return position + (imm - (1 << 19) if imm & 0x40000 else imm) * 4

    start, words = m5a_stub('mk8_hook_bind_dmap_store')
    assert words[-2:] == (C8_DMAP_WORD, 0xD65F03C0) and words.count(C8_DMAP_WORD) == 1
    assert 0xF100413F in words                       # cmp x9, #16: only index 0..3 replays the store
    start, words = m5a_stub('mk8_hook_bind_loop_bound')
    assert words[:4] == (0xA9BF7BFD, 0x910003FD, 0xB948C261, 0xAA1303E0)   # frame; ldr w1, [x19, #0x8c0]
    assert decode_call(words[4], start + 4 * 4) == sym['mk8_bind_loop_bound']
    assert words[5:] == (0x2A0003F9, 0xA8C17BFD, 0xD65F03C0)               # mov w25, w0; frame; ret
    start = sym['mk8_hook_bind_getter']
    words = struct.unpack_from('<24I', image, start)
    assert words[:2] == (0x51001009, 0x7100113F)     # sub w9, w0, #4; cmp w9, #4
    tail = [i for i, w in enumerate(words) if w & 0xFC000000 == 0x14000000
            and decode_branch(w, start + 4 * i) == sym['mk8_extended_get_handle']]
    assert len(tail) == 1 and 0xD65F03C0 not in words[:tail[0] + 1]   # a tail branch, never a ret
    start = sym['mk8_hook_bind_setkind']
    native = sym['mk8_hook_bind_setkind_native']
    words = struct.unpack_from(f'<{(native - start) // 4 + 1}I', image, start)
    assert words[0] == 0x53027EA9                    # lsr w9, w21, #2: below index 4 nothing runs
    assert cbz_target(words[1], start + 4) == native
    assert [i for i, w in enumerate(words[:-1]) if w & 0xFC000000 == 0x94000000
            and decode_call(w, start + 4 * i) == sym['mk8_bind_commit']]
    assert decode_branch(words[-1], native) == to_module(C8_SETKIND_NATIVE)
    # V1: the draw-log trampoline and the frame counter, pinned word for word. The trampoline is inline (no
    # call, no return): a 0x50-byte scratch frame, log, restore, pop, then the four displaced words with SP
    # exactly as at entry and the resolved branch to 0x694568. tools/test_v1_drawlog.py runs it.
    start, resume = sym['mk8_hook_v1_draw'], sym['mk8_hook_v1_draw_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4 + 1}I', image, start)
    assert words[0] == 0xD10143FF                                  # the stub's own 0x50-byte scratch frame
    assert words[-5:-1] == V1_DRAW_WORDS                           # the displaced words, in order, last
    assert decode_branch(words[-1], resume) == to_module(V1_DRAW_RESUME)
    assert words[-6] == 0x910143FF and words.count(0x910143FF) == 1   # add sp, sp, #0x50 right before them
    assert not [w for w in words[:-1] if w == 0xD65F03C0 or w & 0xFC000000 == 0x94000000
                or w & 0xFFFFFC1F in (0xD63F0000, 0xD61F0000)]     # no ret, bl, blr or br
    start, resume = sym['mk8_hook_v1_frame'], sym['mk8_hook_v1_frame_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4 + 1}I', image, start)
    assert words[0] == 0xA9BF47F0 and words[-3] == 0xA8C147F0      # stp / ldp x16, x17 around the counter
    assert words[-2] == V1_FRAME[1]                                # the displaced first word
    assert decode_branch(words[-1], resume) == to_module(V1_FRAME[0] + 4)
    # C7-S1: the stubs, pinned word for word where the word is fixed and by decoded targets elsewhere.
    # tools/test_c7_s1.py runs them. The three redirects: `tbnz w21, #2` over the replay of the original
    # word (index 0..3), else one saved frame around the call of the C helper; tick and build: the frame,
    # the call, the restore, then the displaced store; the poll tail and the reset wrap call the native
    # function (the resolved `bl`) and then their helper.
    def tbnz_w21_bit2(word, position):
        assert word & 0xFF000000 == 0x37000000 and word & 0x1F == 21 and (word >> 19) & 0x1F == 2
        return position + ((word >> 5) & 0x3FFF) * 4

    def cs1_calls(words, start, target):
        return [i for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000
                and decode_call(w, start + 4 * i) == target]

    # V3: --wrap=mk8_c7s1_tick sends the tick stub's one call to __wrap_mk8_c7s1_tick (v3_views.c), which calls the original.
    c7s1_helper = {'mk8_hook_c7s1_focus': 'mk8_c7s1_focus', 'mk8_hook_c7s1_cursor': 'mk8_c7s1_cursor',
                   'mk8_hook_c7s1_row': 'mk8_c7s1_row', 'mk8_hook_c7s1_tick': '__wrap_mk8_c7s1_tick',
                   'mk8_hook_c7s1_build': 'mk8_c7s1_build'}
    for site, symbol, call, original, _text in C7S1_SITES:
        start = sym[symbol]
        if symbol in ('mk8_hook_c7s1_focus', 'mk8_hook_c7s1_cursor', 'mk8_hook_c7s1_row'):
            words = struct.unpack_from('<34I', image, start)
            assert tbnz_w21_bit2(words[0], start) == start + 12
            assert words[1] == original and words[2] == 0xD65F03C0      # the native word, then ret
            assert words[3] == 0xA9B57BFD and words[-1] == 0xD65F03C0   # stp x29, x30, [sp, #-176]!
            assert cs1_calls(words, start, sym[c7s1_helper[symbol]]) == [19]
            assert words.count(0xD65F03C0) == 2
        elif symbol in ('mk8_hook_c7s1_tick', 'mk8_hook_c7s1_build'):
            words = struct.unpack_from('<29I', image, start)
            assert words[0] == 0xA9B57BFD and words[13] == 0xAA1303E0     # ... mov x0, x19
            assert cs1_calls(words, start, sym[c7s1_helper[symbol]]) == [14]
            assert words[-2] == original and words[-1] == 0xD65F03C0
            assert words.count(0xD65F03C0) == 1
        elif symbol == 'mk8_hook_c7s1_poll_tail':
            words = struct.unpack_from('<12I', image, start)
            assert sym['mk8_hook_c7s1_poll_native_call'] == start + 4 * 4
            assert words[:4] == (0xA9BE7BFD, 0x910003FD, 0xA90153F3, 0xAA0003F3)
            assert decode_call(words[4], start + 16) == to_module(0x8C05F4)
            assert words[5:7] == (0xAA0003F4, 0xAA1303E0)
            # V3-parts row: --wrap=mk8_c7s1_poll_high, the wrapper calls the original first.
            assert decode_call(words[7], start + 28) == sym['__wrap_mk8_c7s1_poll_high']
            assert words[8:] == (0xAA1403E0, 0xA94153F3, 0xA8C27BFD, 0xD65F03C0)
        else:
            words = struct.unpack_from('<11I', image, start)
            assert sym['mk8_hook_c7s1_reset_native_call'] == start + 4 * 4
            assert words[:4] == (0xA9BE7BFD, 0x910003FD, 0xF9000BF3, 0xAA0003F3)
            assert decode_call(words[4], start + 16) == to_module(0x8BF81C)
            assert words[5] == 0xAA1303E0
            assert decode_call(words[6], start + 24) == sym['mk8_c7s1_reset']
            assert words[7:] == (0xAA1303E0, 0xF9400BF3, 0xA8C27BFD, 0xD65F03C0)
    start = sym['mk8_c7s1_phase_sync']
    words = struct.unpack_from('<7I', image, start)
    assert sym['mk8_c7s1_phase_native_call'] == start + 4 * 4
    assert words[:4] == (0xA9BF7BFD, 0x910003FD, 0xBD41F000, 0xAA0103E0)   # ldr s0, [x0, #0x1f0]
    assert decode_call(words[4], start + 16) == to_module(0x442D84)
    assert words[5:] == (0xA8C17BFD, 0xD65F03C0)
    # C9: the three stubs, pinned word for word where the word is fixed and by decoded targets elsewhere.
    # tools/test_c9_attach.py runs them. setpad: index 0..3 or R outside 5..8 is a tail branch to the native
    # SetPad with x0, x1 and LR untouched; else a frame, the native as a call, the helper, the epilogue. The
    # reset stubs save x16, x17 and NZCV around the R test; below 5 or above 8 they replay the displaced word
    # and continue as the native does (the tail exit branches to 0x7DE7F4, the ret exit resumes at 0x7D5F54).
    def c9_cbz(word, position):      # cbz w/x: the 64-bit form is 0xB4, the 32-bit form 0x34
        assert word & 0x7F000000 == 0x34000000
        imm = (word >> 5) & 0x7FFFF
        return position + (imm - (1 << 19) if imm & 0x40000 else imm) * 4

    c9_adr = sym['mk8_global_owner']
    start = sym['mk8_hook_c9_setpad']
    words = struct.unpack_from('<21I', image, start)
    assert sym['mk8_hook_c9_setpad_native_bl'] == start + 14 * 4
    assert sym['mk8_hook_c9_setpad_native_b'] == start + 20 * 4
    assert words[:2] == (0xB9476810, 0x53027E10)                 # ldr w16, [x0, #0x768]; lsr w16, w16, #2
    assert c9_cbz(words[2], start + 8) == start + 20 * 4    # index 0..3: the native call, untouched
    assert decode_adr(words[3], start + 12) == c9_adr
    assert words[4] == 0xF9400231 and c9_cbz(words[5], start + 20) == start + 20 * 4
    assert words[6:9] == (0xB95FA631, 0x51001631, 0x71000E3F)    # ldr w17, [x17, #0x1fa4]; sub #5; cmp #3
    assert decode_bcond(words[9], start + 36) == (COND_HI, start + 20 * 4)
    assert words[10:14] == (0xA9BE7BFD, 0x910003FD, 0xF9000BF3, 0xAA0003F3)   # frame; str x19; mov x19, x0
    assert decode_call(words[14], start + 14 * 4) == to_module(0x7DE8F4)
    assert words[15] == 0xAA1303E0
    assert decode_call(words[16], start + 16 * 4) == sym['mk8_c9_assigned']
    assert words[17:20] == (0xF9400BF3, 0xA8C27BFD, 0xD65F03C0)
    assert decode_branch(words[20], start + 20 * 4) == to_module(0x7DE8F4)
    for symbol, tail in (('mk8_hook_c9_reset_tail', True), ('mk8_hook_c9_reset_ret', False)):
        start = sym[symbol]
        words = struct.unpack_from('<24I' if tail else '<20I', image, start)
        skip = 18 if tail else 15
        assert words[:3] == (0xA9BE47F0, 0xD53B4211, 0xF9000BF1)  # stp x16, x17, [sp, #-32]!; mrs x17, nzcv; str
        assert decode_adr(words[3], start + 12) == c9_adr
        assert words[4] == 0xF9400210 and c9_cbz(words[5], start + 20) == start + skip * 4
        assert words[6:9] == (0xB95FA610, 0x51001610, 0x71000E1F)
        assert decode_bcond(words[9], start + 36) == (COND_HI, start + skip * 4)
        assert tail == (words[10] == 0x910083FF)                  # tail: add sp, sp, #32 drops the scratch; ret: str x0 keeps it
        assert words[skip:skip + 3] == (0xF9400BF1, 0xD51B4211, 0xA8C247F0)   # ldr x17; msr nzcv, x17; ldp x16, x17
        if tail:
            assert sym['mk8_hook_c9_reset_tail_native_bl'] == start + 11 * 4
            assert decode_call(words[11], start + 44) == to_module(0x7DE7F4)
            assert words[12:14] == (0xAA1303E0, 0x52800021)       # mov x0, x19; mov w1, #1
            assert decode_call(words[14], start + 56) == sym['mk8_c9_reset_extra']
            assert words[15:18] == (W(0x7D5F44), W(0x7D5F48), 0xD65F03C0)
            assert words[21:23] == (W(0x7D5F44), W(0x7D5F48))       # the displaced word, then the original 0x7D5F48
            assert sym['mk8_hook_c9_reset_tail_native_b'] == start + 23 * 4
            assert decode_branch(words[23], start + 23 * 4) == to_module(0x7DE7F4)
        else:
            assert words[10] == 0xF9000FE0                        # str x0, [sp, #24]: the native x0 survives the helper
            assert words[11:13] == (0xAA1303E0, 0x2A1F03E1)       # mov x0, x19; mov w1, wzr
            assert decode_call(words[13], start + 52) == sym['mk8_c9_reset_extra']
            assert words[14] == 0xF9400FE0                        # ldr x0, [sp, #24]
            assert words[18] == W(0x7D5F50)                        # the displaced word, then the resume branch
            assert sym['mk8_hook_c9_reset_ret_resume'] == start + 19 * 4
            assert decode_branch(words[19], start + 19 * 4) == to_module(0x7D5F54)
        assert 0xD65F03C0 not in words[:10]
    c9_layout = struct.unpack_from(f'<{C9_LAYOUT_WORDS}I', image, sym['mk8_c9_layout'])
    assert c9_layout[0] == 1 and c9_layout[1] == C9_SIZE and sym['mk8_c9'] % 8 == 0
    assert list(c9_layout[2:]) == [spec[3] for spec in C9_SPECS]
    c9_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                 for name, kind, count, offset in C9_SPECS}
    # C10: the stub, word for word (tools/test_c10_unsuspend.py runs it): a frame that keeps the pool at [sp, #16], the
    # native as a call, the native's x0 kept at [sp, #24], the helper with x0 = pool, then the native's x0 back, the
    # epilogue and ret to 0x87B654. Nothing but sp, x29 and x30 changes before the native is called.
    start = sym['mk8_hook_c10_unsuspend']
    words = struct.unpack_from('<10I', image, start)
    assert sym['mk8_hook_c10_unsuspend_native_bl'] == start + 3 * 4
    assert words[:3] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE0)     # stp x29, x30, [sp, #-32]!; mov x29, sp; str x0, [sp, #16]
    assert decode_call(words[3], start + 3 * 4) == to_module(0x7D6948)
    assert words[4:6] == (0xF9000FE0, 0xF9400BE0)                 # str x0, [sp, #24]; ldr x0, [sp, #16]
    assert decode_call(words[6], start + 6 * 4) == sym['mk8_c10_unsuspend']
    assert words[7:] == (0xF9400FE0, 0xA8C27BFD, 0xD65F03C0)     # ldr x0, [sp, #24]; ldp x29, x30, [sp], #32; ret
    c10_layout = struct.unpack_from(f'<{C10_LAYOUT_WORDS}I', image, sym['mk8_c10_layout'])
    assert c10_layout[0] == 1 and c10_layout[1] == C10_SIZE and sym['mk8_c10'] % 8 == 0
    assert list(c10_layout[2:]) == [spec[3] for spec in C10_SPECS]
    c10_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in C10_SPECS}
    # C12 hooks A and B, word for word (tools/test_c12_view5.py runs them): a 0x50-byte frame that keeps x0..x7 at
    # [sp, #16..#72], w1 = the hook number, the geometry helper, x0..x7 back, the native (a BL resolved to 0x3CCF24), the
    # epilogue and ret. Hook C is the C10 shape: the native first, its x0 kept at [sp, #24], the helper with x0 = RLM.
    for symbol, hook_number in (('mk8_hook_c12_a', 0), ('mk8_hook_c12_b', 1)):
        start = sym[symbol]
        words = struct.unpack_from('<15I', image, start)
        assert sym[symbol + '_native_bl'] == start + 12 * 4
        assert words[:6] == (0xA9BB7BFD, 0x910003FD, 0xA90107E0, 0xA9020FE2, 0xA90317E4, 0xA9041FE6)
        assert words[6] == (0x2A1F03E1 if hook_number == 0 else 0x52800021)   # mov w1, wzr / mov w1, #1
        # V3-stands: --wrap=mk8_c12_geometry, the wrapper calls the original first.
        assert decode_call(words[7], start + 7 * 4) == sym['__wrap_mk8_c12_geometry']
        assert words[8:12] == (0xA94107E0, 0xA9420FE2, 0xA94317E4, 0xA9441FE6)  # ldp x0..x7 back
        assert decode_call(words[12], start + 12 * 4) == to_module(0x3CCF24)
        assert words[13:] == (0xA8C57BFD, 0xD65F03C0)           # ldp x29, x30, [sp], #0x50; ret
    start = sym['mk8_hook_c12_frame']
    words = struct.unpack_from('<10I', image, start)
    assert sym['mk8_hook_c12_frame_native_bl'] == start + 3 * 4
    assert words[:3] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE0)     # stp x29, x30, [sp, #-32]!; mov x29, sp; str x0, [sp, #16]
    assert decode_call(words[3], start + 3 * 4) == to_module(0x3CBFA8)
    assert words[4:6] == (0xF9000FE0, 0xF9400BE0)                 # str x0, [sp, #24]; ldr x0, [sp, #16]
    # The unchanged stub's call of mk8_c12_frame is wrapped at link time: it reaches V2c's interlock wrapper, which
    # reaches the original helper as __real_mk8_c12_frame (= mk8_c12_frame).
    assert decode_call(words[6], start + 6 * 4) == sym['mk8_c12_v2c_frame'] == sym['__wrap_mk8_c12_frame']
    assert words[7:] == (0xF9400FE0, 0xA8C27BFD, 0xD65F03C0)     # ldr x0, [sp, #24]; ldp x29, x30, [sp], #32; ret
    start = sym['mk8_hook_c12_owner']
    words = struct.unpack_from('<10I', image, start)
    assert sym['mk8_hook_c12_owner_native_bl'] == start + 3 * 4
    assert words[:3] == (0xA9BD7BFD, 0x910003FD, 0xA90107E0)
    assert decode_call(words[3], start + 3 * 4) == to_module(0x3CCBE8)
    assert words[4:6] == (0xF90013E0, 0xA94107E0)
    assert decode_call(words[6], start + 6 * 4) == sym['mk8_c12_owner_bind']
    assert words[7:] == (0xF94013E0, 0xA8C37BFD, 0xD65F03C0)
    # V2c count hook, word for word (tools/test_c12_view5.py runs it): it replaces the count literal, so it is a call with no
    # native in it. A 16-byte frame (x29, x30), x0 = G (x19), x1 = &mode (x21), the count helper, w8 = its result, the
    # epilogue and ret to site + 4. Only x0, x1, w8 and what the helper clobbers (x0..x18, dead at the site) change.
    start = sym['mk8_hook_c12_count']
    words = struct.unpack_from('<8I', image, start)
    assert words[:4] == (0xA9BF7BFD, 0x910003FD, 0xAA1303E0, 0xAA1503E1)   # stp x29, x30, [sp, #-16]!; mov x29, sp; mov x0, x19; mov x1, x21
    assert decode_call(words[4], start + 4 * 4) == sym['__wrap_mk8_c12_owner_count']   # V3-view6 wraps it
    assert words[5:] == (0x2A0003E8, 0xA8C17BFD, 0xD65F03C0)               # mov w8, w0; ldp x29, x30, [sp], #16; ret
    c12_layout = struct.unpack_from(f'<{C12_LAYOUT_WORDS}I', image, sym['mk8_c12_layout'])
    assert c12_layout[0] == 3 and c12_layout[1] == C12_SIZE and sym['mk8_c12'] % 8 == 0
    assert list(c12_layout[2:]) == [spec[3] for spec in C12_SPECS]
    c12_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in C12_SPECS}
    # V2.1: the count stub, word for word where the word is fixed (tools/test_c12_v21.py runs it): a 0xB0-byte frame that keeps
    # x0, x2..x18 and NZCV, x0 = M (x19), the helper, w1 = its result, everything back, ret to 0xCEE54.
    start = sym['mk8_hook_v21_count']
    words = struct.unpack_from('<29I', image, start)
    pairs = ((0, 2), (3, 4), (5, 6), (7, 8), (9, 10), (11, 12), (13, 14), (15, 16), (17, 18))
    pair_word = lambda base, rt, rt2, offset: base | (offset // 8) << 15 | rt2 << 10 | 31 << 5 | rt
    assert words[:2] == (0xA9B57BFD, 0x910003FD)                    # stp x29, x30, [sp, #-0xb0]!; mov x29, sp
    assert words[2:11] == tuple(pair_word(0xA9000000, a, b, 0x10 * (i + 1)) for i, (a, b) in enumerate(pairs))   # stp
    assert words[11:13] == (0xD53B4209, 0xF90053E9)                 # mrs x9, nzcv; str x9, [sp, #0xa0]
    assert words[13] == 0xAA1303E0 and decode_call(words[14], start + 14 * 4) == sym['mk8_v21_zcount']
    assert words[15:18] == (0x2A0003E1, 0xF94053E9, 0xD51B4209)     # mov w1, w0; ldr x9, [sp, #0xa0]; msr nzcv, x9
    assert words[18:27] == tuple(pair_word(0xA9400000, a, b, 0x10 * (i + 1)) for i, (a, b) in enumerate(pairs))  # ldp
    assert words[27:] == (0xA8CB7BFD, 0xD65F03C0)                   # ldp x29, x30, [sp], #0xb0; ret
    # The 0x7F843C entry stub: a 32-byte scratch frame for x16, x17 and NZCV; below 5 the displaced word and the branch to
    # 0x7F8440, with the frame already popped; 5 and above the skip count and a ret. No call.
    start, resume = sym['mk8_hook_v21_ctxflip'], sym['mk8_hook_v21_ctxflip_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4 + 9}I', image, start)
    at_resume = (resume - start) // 4
    assert words[:3] == (0xA9BE47F0, 0xD53B4211, 0xF9000BF1)        # stp x16, x17, [sp, #-0x20]!; mrs x17, nzcv; str x17
    assert decode_adr(words[3], start + 12) == sym['mk8_v21']
    assert words[at_resume - 4:at_resume] == (0xF9400BF1, 0xD51B4211, 0xA8C247F0, W(0x7F843C))   # nzcv, x16/x17 back; the replay
    assert decode_branch(words[at_resume], resume) == to_module(0x7F8440)
    assert decode_adr(words[at_resume + 1], resume + 4) == sym['mk8_v21']
    assert words[-4:] == (0xF9400BF1, 0xD51B4211, 0xA8C247F0, 0xD65F03C0)
    assert not [w for w in words if w & 0xFC000000 == 0x94000000]   # no call
    v21_layout = struct.unpack_from(f'<{V21_LAYOUT_WORDS}I', image, sym['mk8_v21_layout'])
    assert v21_layout[0] == 1 and v21_layout[1] == V21_SIZE and sym['mk8_v21'] % 8 == 0
    assert list(v21_layout[2:]) == [spec[3] for spec in V21_SPECS]
    v21_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in V21_SPECS}
    assert all(c12_fields[name]['offset'] == offset for name, offset in V21_C12_OFFSETS.items())
    assert all(sym[name] % 4 == 0 for name in ('mk8_v21_on', 'mk8_v21_src', 'mk8_v21_novisible'))
    # CS2: every stub saves x29, x30, x0..x18 and NZCV in a 0xB0-byte frame and calls its helper once (tools/test_chara_sw2.py
    # runs them); the picker's native path replays the displaced word and branches to 0x4BE6EC.
    for _site, symbol, call, _original, _text in CS2_SITES:
        start = sym[symbol]
        words = struct.unpack_from('<32I', image, start)
        assert words[:2] == (0xA9B57BFD, 0x910003FD), symbol         # stp x29, x30, [sp, #-0xb0]!; mov x29, sp
        calls = [i for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
        helper = CS2_HELPERS[symbol]
        helper = f'__wrap_{helper}' if helper in ('mk8_cs2_pick', 'mk8_cs2_count') else helper   # SCM wraps these two
        assert decode_call(words[calls[0]], start + 4 * calls[0]) == sym[helper], symbol
        assert 0xD65F03C0 in words, symbol                            # ret
    resume = sym['mk8_hook_cs2_pick_resume']
    assert struct.unpack_from('<I', image, resume - 4)[0] == W(0x4BE6E8)
    assert decode_branch(struct.unpack_from('<I', image, resume)[0], resume) == to_module(0x4BE6EC)
    cs2_layout = struct.unpack_from(f'<{CS2_LAYOUT_WORDS}I', image, sym['mk8_cs2_layout'])
    assert cs2_layout[0] == 1 and cs2_layout[1] == CS2_SIZE and sym['mk8_cs2'] % 8 == 0
    assert list(cs2_layout[2:]) == [spec[3] for spec in CS2_SPECS]
    cs2_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in CS2_SPECS}
    # V2.2: the race stub, word for word (tools/test_v22.py runs it): a 0xB0-byte frame with x29, x30, x0..x18 and NZCV, w0 =
    # w8, the helper, everything back, the displaced compare, ret.
    start = sym['mk8_hook_v22_race']
    words = struct.unpack_from('<29I', image, start)
    pairs = ((0, 1), (2, 3), (4, 5), (6, 7), (8, 9), (10, 11), (12, 13), (14, 15), (16, 17))
    assert words[:2] == (0xA9B57BFD, 0x910003FD)                    # stp x29, x30, [sp, #-0xb0]!; mov x29, sp
    assert words[2:11] == tuple(pair_word(0xA9000000, a, b, 0x10 * (i + 1)) for i, (a, b) in enumerate(pairs))   # stp
    assert words[11:13] == (0xD53B4209, pair_word(0xA9000000, 18, 9, 0xA0))   # mrs x9, nzcv; stp x18, x9, [sp, #0xa0]
    assert words[13] == 0x2A0803E0 and decode_call(words[14], start + 14 * 4) == sym['mk8_v22_race']   # mov w0, w8; bl
    assert words[15:17] == (pair_word(0xA9400000, 18, 9, 0xA0), 0xD51B4209)   # ldp x18, x9, [sp, #0xa0]; msr nzcv, x9
    assert words[17:26] == tuple(pair_word(0xA9400000, a, b, 0x10 * (i + 1)) for i, (a, b) in enumerate(pairs))  # ldp
    assert words[26:] == (0xA8CB7BFD, W(0x87CF9C), 0xD65F03C0)   # ldp x29, x30, [sp], #0xb0; the displaced compare; ret
    v22_layout = struct.unpack_from(f'<{V22_LAYOUT_WORDS}I', image, sym['mk8_v22_layout'])
    assert v22_layout[0] == 1 and v22_layout[1] == V22_SIZE and sym['mk8_v22'] % 8 == 0
    assert list(v22_layout[2:]) == [spec[3] for spec in V22_SPECS]
    v22_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in V22_SPECS}
    assert v21_fields['spec_m']['offset'] == 0x248 and sym['mk8_v22_on'] % 4 == 0
    # P8: the stub counts w1, calls mk8_extend_player_table (index 4) or mk8_p8_extend (5..7) once each, replays
    # the displaced load and branches to 0x13D238 (tools/test_player_table8.py runs it).
    start, resume = sym['mk8_hook_p8_table'], sym['mk8_hook_p8_table_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4 + 1}I', image, start)
    assert words[0] == 0xA9BF2BE9 and decode_adr(words[1], start + 4) == sym['mk8_p8']   # stp x9, x10, [sp, #-16]!; adr
    calls = [decode_call(w, start + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
    assert calls == [sym['mk8_p8_extend'], sym['mk8_extend_player_table']], calls
    assert words[-2] == W(0x13D234) and decode_branch(words[-1], resume) == to_module(0x13D238)
    p8_layout = struct.unpack_from(f'<{P8_LAYOUT_WORDS}I', image, sym['mk8_p8_layout'])
    assert p8_layout[0] == 1 and p8_layout[1] == P8_SIZE and sym['mk8_p8'] % 8 == 0
    assert list(p8_layout[2:]) == [spec[3] for spec in P8_SPECS]
    p8_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                 for name, kind, count, offset in P8_SPECS}
    # CS2-G: the stub, word for word (tools/test_chara_sw2.py and tools/test_s2_pick.py run it): p < 4 goes to the displaced
    # word and the branch to 0x4B424C; p >= 4 keeps x0..x3 in a 0x30-byte frame around mk8_cs2g_lname and
    # returns when it answers 1.
    start, resume = sym['mk8_hook_cs2g_lname'], sym['mk8_hook_cs2g_lname_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4 + 3}I', image, start)
    assert words[:6] == (0x7100103F, 0x54000143, 0xA9BD7BFD, 0x910003FD, pair_word(0xA9000000, 0, 1, 0x10),
                         pair_word(0xA9000000, 2, 3, 0x20)), [hex(w) for w in words[:6]]
    assert decode_call(words[6], start + 24) == sym['mk8_cs2g_lname']
    assert words[7] == 0x350000C0                                             # cbnz w0, 2f
    assert words[8:11] == (pair_word(0xA9400000, 2, 3, 0x20), pair_word(0xA9400000, 0, 1, 0x10), 0xA8C37BFD)
    assert words[11] == W(0x4B4248) and decode_branch(words[12], resume) == to_module(0x4B424C)
    assert words[13:15] == (0xA8C37BFD, 0xD65F03C0)                          # ldp x29, x30, [sp], #0x30; ret
    cs2g_layout = struct.unpack_from(f'<{CS2G_LAYOUT_WORDS}I', image, sym['mk8_cs2g_layout'])
    assert cs2g_layout[0] == 1 and cs2g_layout[1] == CS2G_SIZE and sym['mk8_cs2g'] % 8 == 0
    assert list(cs2g_layout[2:]) == [spec[3] for spec in CS2G_SPECS]
    cs2g_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                   for name, kind, count, offset in CS2G_SPECS}
    # SCM: every stub calls exactly one helper (tools/test_scenes_m6m8.py runs them); the block, the vtable copy and the switch.
    scm_targets = {'mk8_hook_scm_reg_a': 'mk8_scm_register_a', 'mk8_hook_scm_reg_b': 'mk8_scm_register_b',
                   'mk8_hook_scm_chara_lyt': 'mk8_scm_chara_lyt', 'mk8_hook_scm_lyt_self': 'mk8_scm_range',
                   **{f'mk8_hook_scm_sel_{i}': 'mk8_scm_select' for i in range(7)},
                   **{f'mk8_hook_scm_range_{i}': 'mk8_scm_range' for i in range(len(SCM_RANGE))}}
    assert sorted(symbol for _site, symbol, *_ in SCM_SITES) == sorted(scm_targets)
    for symbol, helper in scm_targets.items():
        start = sym[symbol]
        words = struct.unpack_from('<40I', image, start)
        calls = [i for i, word in enumerate(words) if word & 0xFC000000 == 0x94000000]
        assert calls and decode_call(words[calls[0]], start + 4 * calls[0]) == sym[helper], symbol
        assert words.index(0xD65F03C0) > calls[0], symbol
    assert '__wrap_mk8_cs2_pick' in sym and '__wrap_mk8_cs2_count' in sym
    scm_layout = struct.unpack_from(f'<{SCM_LAYOUT_WORDS}I', image, sym['mk8_scm_layout'])
    assert scm_layout[0] == 1 and scm_layout[1] == SCM_SIZE and sym['mk8_scm'] % 8 == 0
    assert list(scm_layout[2:]) == [spec[3] for spec in SCM_SPECS]
    assert sym['mk8_scm_parts_vt'] % 8 == 0 and sym['mk8_scm_n_native'] % 4 == 0
    scm_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in SCM_SPECS}
    # CHN: the table stub replays the displaced table load on both of its native paths and calls nothing; the model-setter
    # stub calls mk8_chn_bc once; every queue stub calls mk8_chn_qindex once inside the 0xB0-byte frame and ends in its resume
    # (tools/test_chara_n6.py runs them all). The three S2 guard stubs now call the CHN wrapper.
    start, resume = sym['mk8_hook_chn_tbl'], sym['mk8_hook_chn_tbl_resume']
    words = struct.unpack_from(f'<{(resume - start) // 4}I', image, start)
    assert words[:2] == (0x5100102A, 0x71000D5F) and words[2] & 0xFF00001F == 0x54000008   # sub w10, w1, #4; cmp w10, #3; b.hi
    assert words.count(W(0x13D238)) == 2 and 0xD65F03C0 in words
    assert not [w for w in words if w & 0xFC000000 == 0x94000000]
    assert decode_adr(words[3], start + 12) == sym['mk8_chn']
    assert decode_branch(struct.unpack_from('<I', image, resume)[0], resume) == to_module(0x13D23C)
    start = sym['mk8_hook_chn_bc']
    words = struct.unpack_from('<24I', image, start)
    calls = [decode_call(w, start + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
    assert calls == [sym['mk8_chn_bc']], calls
    for symbol, target in (('mk8_hook_chn_bc_resume', 0x13D2C0), ('mk8_hook_chn_bc_negative', 0x13D2DC)):
        assert decode_branch(struct.unpack_from('<I', image, sym[symbol])[0], sym[symbol]) == to_module(target), symbol
    assert struct.unpack_from('<I', image, sym['mk8_hook_chn_bc_negative'] + 4)[0] == 0xD65F03C0
    for (_site, symbol, *_), (_rd, _rp, _rs, _index) in zip(CHN_SITES[2:], CHN_QUEUE):
        start, resume = sym[symbol], sym[f'{symbol}_resume']
        words = struct.unpack_from(f'<{(resume - start) // 4}I', image, start)
        assert words[:2] == (0xA9B57BFD, 0x910003FD) and words[-1] == 0xA8CB7BFD, symbol
        calls = [decode_call(w, start + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
        assert calls == [sym['__wrap_mk8_chn_qindex']], symbol
    for symbol in ('mk8_hook_s2_guard_420274', 'mk8_hook_s2_guard_13d234', 'mk8_hook_s2_guard_13d2bc'):
        words = struct.unpack_from('<24I', image, sym[symbol])
        calls = [decode_call(w, sym[symbol] + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
        assert calls[:1] == [sym['__wrap_mk8_s2_guard']], symbol
    # V3-preview: the stub calls only its helper before the replay; the replay is 0x420274's seven prologue words, then
    # mk8_extended_get_handle in place of the descriptor call (0x420290), then the branch to the native body at 0x420294.
    resume = sym['mk8_hook_v3_preview_rec_resume']
    words = struct.unpack_from('<9I', image, resume - 8 * 4)
    assert words[:7] == tuple(W(0x420274 + 4 * i) for i in range(7))   # the native prologue, read from the dump
    assert decode_call(words[7], resume - 4) == sym['mk8_extended_get_handle']
    assert decode_branch(words[8], resume) == to_module(0x420294)
    # V3-layout: the stub keeps x0 and x30 around its one call and ends with the branch to 0x14805C. The call is wrapped at
    # link time (V3-base): it reaches __wrap_mk8_v3_stand_place, whose one call is the placement itself.
    place_resume = sym['mk8_hook_v3_stand_place_resume']
    place_words = struct.unpack_from('<7I', image, sym['mk8_hook_v3_stand_place'])
    assert place_words[:3] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE0) and place_words[4:6] == (0xF9400BE0, 0xA8C27BFD)
    assert decode_call(place_words[3], sym['mk8_hook_v3_stand_place'] + 12) == sym['__wrap_mk8_v3_stand_place']
    # V3-base: the wrapper's only calls out of itself go to the placement (as __real_mk8_v3_stand_place).
    base_start = sym['__wrap_mk8_v3_stand_place']
    base_size = int(re.search(r'^[0-9a-fA-F]+ ([0-9a-fA-F]+) T __wrap_mk8_v3_stand_place$',
                              subprocess.check_output([str(NM), '-S', str(elf)], text=True), re.M).group(1), 16)
    base_words = struct.unpack_from(f'<{base_size // 4}I', image, base_start)
    base_calls = {decode_call(w, base_start + 4 * i) if w >> 26 == 0x25 else decode_branch(w, base_start + 4 * i)
                  for i, w in enumerate(base_words) if w >> 26 in (0x05, 0x25)}
    assert {t for t in base_calls if not base_start <= t < base_start + base_size} == {sym['mk8_v3_stand_place']}, base_calls
    assert place_resume == sym['mk8_hook_v3_stand_place'] + 24
    assert decode_branch(place_words[6], place_resume) == to_module(0x14805C)
    # V3-names: the name stub keeps x0..x3 and x30 around its one call and ends with the branch to 0x4B4248; the parts
    # stub calls 0x3FD334, then the helper with p, and returns.
    name_resume = sym['mk8_hook_v3_name_init_resume']
    name_words = struct.unpack_from('<9I', image, sym['mk8_hook_v3_name_init'])
    assert name_words[:4] == (0xA9BD7BFD, 0x910003FD, 0xA90107E0, 0xA9020FE2)
    assert decode_call(name_words[4], sym['mk8_hook_v3_name_init'] + 16) == sym['mk8_v3_name_init']
    assert name_words[5:8] == (0xA9420FE2, 0xA94107E0, 0xA8C37BFD) and name_resume == sym['mk8_hook_v3_name_init'] + 32
    assert decode_branch(name_words[8], name_resume) == to_module(0x4B4248)
    # V3-buffers: the stub replays the kind load, returns a zero kind at once, and otherwise asks the helper with
    # (kind, i = w22, manager = x19) inside its own frame, the answer in w8.
    buffers_words = struct.unpack_from('<11I', image, sym['mk8_hook_v3_buffers'])
    assert buffers_words[:7] == (W(0x8951B0), 0x34000128, 0xA9BF7BFD, 0x910003FD, 0x2A0803E0, 0x2A1603E1, 0xAA1303E2)
    assert decode_call(buffers_words[7], sym['mk8_hook_v3_buffers'] + 28) == sym['mk8_v3_buffers_kind']
    assert buffers_words[8:] == (0x2A0003E8, 0xA8C17BFD, 0xD65F03C0)
    # v3_buffers.c reads mk8_cne's last_table, eager_table and last_count at fixed offsets; CNE_SPECS is checked against
    # cne_boot.c's compiled layout, so pinning them here catches a CNE field that moves.
    cne_offsets = {name: off for name, _kind, _count, off in CNE_SPECS}
    assert (cne_offsets['last_table'], cne_offsets['eager_table'], cne_offsets['last_count']) == (0x20, 0x28, 0x38)
    # V3-cursor: the stub keeps a frame around its one call, replays the load into x2, passes p (w20) and returns the answer
    # in x8.
    cell_words = struct.unpack_from('<8I', image, sym['mk8_hook_v3_cell_cursor'])
    assert cell_words[:4] == (0xA9BF7BFD, 0x910003FD, 0xF940E902, 0x2A1403E1)
    assert decode_call(cell_words[4], sym['mk8_hook_v3_cell_cursor'] + 16) == sym['mk8_v3_cell_cursor']
    assert cell_words[5:8] == (0xAA0003E8, 0xA8C17BFD, 0xD65F03C0)
    # V3-kart cursors: each stub makes exactly one call, to its helper; the phase stub replays the store first; the phase
    # helper loads the page's phase into s0 and reaches 0x4435F0 through its patched BL.
    kp_stubs = ('mk8_hook_v3k_row', 'mk8_hook_v3k_confirm', 'mk8_hook_v3k_cancel', 'mk8_hook_v3k_phase', 'mk8_v3k_phase_sync')
    kp_helpers = ('mk8_v3k_row', 'mk8_v3k_anim_base', 'mk8_v3k_anim_base', 'mk8_v3k_phase')
    assert all(sym[a] < sym[b] for a, b in zip(kp_stubs, kp_stubs[1:]))
    for stub, nxt, helper in zip(kp_stubs, kp_stubs[1:], kp_helpers):
        words = struct.unpack_from(f'<{(sym[nxt] - sym[stub]) // 4}I', image, sym[stub])
        targets = [decode_call(w, sym[stub] + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x25]
        assert targets == [sym[helper]], (stub, targets)
    assert struct.unpack_from('<I', image, sym['mk8_hook_v3k_phase'])[0] == W(0x49ADD8)
    start = sym['mk8_v3k_phase_sync']
    words = struct.unpack_from('<7I', image, start)
    assert sym['mk8_v3k_phase_native_call'] == start + 16
    assert words[:4] == (0xA9BF7BFD, 0x910003FD, 0xBD41F000, 0xAA0103E0)   # ldr s0, [x0, #0x1f0]; mov x0, x1
    assert decode_call(words[4], start + 16) == to_module(0x4435F0)
    assert words[5:] == (0xA8C17BFD, 0xD65F03C0)
    # V3-hotkey: the gate stub keeps a frame around its one call and passes the Hotkey (x19) as the third argument. The link
    # wraps its helper: the call reaches V3-pause-owner's __wrap_mk8_v3h_gate, which ends with the helper itself.
    gate_words = struct.unpack_from('<6I', image, sym['mk8_hook_v3h_gate'])
    assert gate_words[:3] == (0xA9BF7BFD, 0x910003FD, 0xAA1303E2)
    assert decode_call(gate_words[3], sym['mk8_hook_v3h_gate'] + 12) == sym['__wrap_mk8_v3h_gate']
    # V3-pause-owner: the owner stub replays its word first; the desc stubs fall through to S2's stubs; the poll stub's
    # placeholder is the native getter; the block layout matches V3PO_SPECS.
    assert struct.unpack_from('<I', image, sym['mk8_hook_v3po_owner'])[0] == W(0x53E06C)
    for stub, s2 in (('mk8_hook_v3po_desc_hk', 'mk8_hook_s2_desc_hk'), ('mk8_hook_v3po_desc_btn', 'mk8_hook_s2_desc_btn')):
        end = min(v for v in sym.values() if v > sym[stub])
        words = struct.unpack_from(f'<{(end - sym[stub]) // 4}I', image, sym[stub])
        branches = [decode_branch(w, sym[stub] + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x05]
        assert branches == [sym[s2]], (stub, branches)
        assert [decode_call(w, sym[stub] + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x25] == [sym['mk8_v3po_desc']]
    assert sym['mk8_v3po'] >= sym['__bss_start'] and sym['mk8_v3po_off'] >= sym['__bss_start']   # BSS: no data symbol moves
    assert all(sym[name] > sym['mk8_hook_v3_view_target'] for name in V3PO_ENTRIES)
    # The dialog B stub: one call (its helper) and one B (the placeholder, the native getter); the replaced word is that call.
    end = min(v for v in sym.values() if v > sym['mk8_hook_v3po_dlgb_native_b'])
    words = struct.unpack_from(f'<{(end - sym["mk8_hook_v3po_dlgb"]) // 4}I', image, sym['mk8_hook_v3po_dlgb'])
    assert [decode_call(w, sym['mk8_hook_v3po_dlgb'] + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x25] == [
        sym['mk8_v3po_dlgb']]
    assert [decode_branch(w, sym['mk8_hook_v3po_dlgb'] + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x05] == [
        to_module(0x8CF66C)]
    assert decode_call(W(0x49DE38), 0x49DE38) == 0x8CF66C
    assert gate_words[4:] == (0xA8C17BFD, 0xD65F03C0)
    # V3-GP-end: every seat and slot stub replays its own site's word exactly once (the native path); the count, view and
    # voice-entry stubs replay theirs; the voice placeholders resolve to the native callees; the new text follows V3-pause-
    # owner's and the block is in BSS after every other symbol.
    for site, stub in V3GE_SITES[:-2]:
        end = min(v for v in sym.values() if v > sym[stub])
        words = struct.unpack_from(f'<{(end - sym[stub]) // 4}I', image, sym[stub])
        assert words.count(W(site)) == 1, (stub, hex(site))
        assert not [w for w in words if w >> 26 in (0x05, 0x25)], stub   # no call and no B: only conditional branches and ret
    assert struct.unpack_from('<I', image, sym['mk8_hook_v3ge_count'])[0] == W(0x5519E4)
    assert struct.unpack_from('<I', image, sym['mk8_hook_v3ge_view'])[0] == W(0xD0CD8)
    assert struct.unpack_from('<I', image, sym['mk8_hook_v3ge_voice_resume'] - 4)[0] == W(0x3A8484)
    for name, target in (('mk8_hook_v3ge_voice_resume', 0x3A8488), ('mk8_hook_v3ge_voice_d_native', 0x142574),
                         ('mk8_hook_v3ge_voice_play_native', 0xB135C)):
        assert decode_branch(struct.unpack_from('<I', image, sym[name])[0], sym[name]) == to_module(target), name
    for site, callee in ((0x3A8528, 0x142574), (0x3A8538, 0xB135C)):
        assert decode_call(W(site), site) == callee, hex(site)   # the replaced words are these calls
    assert sym['mk8_v3ge'] >= sym['__bss_start'] and sym['mk8_v3ge_off'] >= sym['__bss_start']
    assert sym['mk8_v3ge'] > sym['mk8_v3po'] and sym['mk8_v3ge_off'] > sym['mk8_v3po']
    assert all(sym[name] > max(sym[n] for n in V3PO_ENTRIES) for name in V3GE_ENTRIES)
    # V3-dialog-layer: the open stub calls its helper with x19 and ends in the placeholder resolved to the native getter (the
    # replaced word is that getter's call); the RLM init stub's helper call reaches the wrap, which calls V3-view78's helper;
    # the new text follows V3-GP-end's and the block is in BSS after every other symbol.
    dl_words = struct.unpack_from('<6I', image, sym['mk8_hook_v3dl_open'])
    assert dl_words[0:3] == (0xA9BF7BFD, 0x910003FD, 0xAA1303E0) and dl_words[4] == 0xA8C17BFD
    assert decode_call(dl_words[3], sym['mk8_hook_v3dl_open'] + 12) == sym['mk8_v3dl_open']
    assert sym['mk8_hook_v3dl_open_native_b'] == sym['mk8_hook_v3dl_open'] + 20
    assert decode_branch(dl_words[5], sym['mk8_hook_v3dl_open_native_b']) == to_module(0x8CF5B0)
    assert decode_call(W(0x49D418), 0x49D418) == 0x8CF5B0
    start = sym['__wrap_mk8_v3e_layers']
    end = min(v for v in sym.values() if v > start)
    words = struct.unpack_from(f'<{(end - start) // 4}I', image, start)
    assert sym['mk8_v3e_layers'] in [decode_call(w, start + 4 * i) for i, w in enumerate(words) if w >> 26 == 0x25]
    assert all(sym[name] > max(sym[n] for n in V3GE_ENTRIES) for name in V3DL_ENTRIES)
    assert sym['mk8_v3dl'] >= sym['__bss_start'] and sym['mk8_v3dl_off'] >= sym['__bss_start']
    assert min(sym['mk8_v3dl'], sym['mk8_v3dl_off']) > max(sym['mk8_v3ge'], sym['mk8_v3ge_off'])
    # V3-turntables: the three replaced words reach the functions the helpers call first; each row stub resumes at site + 4 and
    # falls back to its D1 stub; text and BSS follow V3-dialog-layer's.
    for site, _symbol, kind, target in V3TT_SITES:
        assert (decode_call if kind == 'bl' else decode_branch)(W(site), site) == target, hex(site)
    for site, symbol in V3TT_ROWS:
        at = sym[f'{symbol}_resume']
        assert decode_branch(struct.unpack_from('<I', image, at)[0], at) == to_module(V3TT_RESUMES[site]), symbol
        fall_back = sym[symbol] + 12
        assert decode_branch(struct.unpack_from('<I', image, fall_back)[0], fall_back) == sym[f'mk8_hook_row_skip_{site:x}'], symbol
    assert min(sym[name] for name in V3TT_ENTRIES) > max(sym[n] for n in V3DL_ENTRIES)
    assert min(sym['mk8_v3tt'], sym['mk8_v3tt_off']) > max(sym['mk8_v3dl'], sym['mk8_v3dl_off'])
    # V3-parts-icons: the five replaced words are calls of the functions the helpers fall back to; text and BSS follow V3-turntables'.
    for site, _symbol, target in V3PI_SITES:
        assert decode_call(W(site), site) == target, hex(site)
    assert min(sym[name] for name in V3PI_ENTRIES) > max(sym[n] for n in V3TT_ENTRIES)
    assert min(sym['mk8_v3pi'], sym['mk8_v3pi_off']) > max(sym['mk8_v3tt'], sym['mk8_v3tt_off'])
    assert min(sym[name] for name in V3PF_ENTRIES) > max(sym[n] for n in V3PI_ENTRIES)
    assert min(sym['mk8_v3pf'], sym['mk8_v3pf_off']) > max(sym['mk8_v3pi'], sym['mk8_v3pi_off'])
    for site, _symbol, target in V3CM_SITES:
        assert decode_call(W(site), site) == target, hex(site)
    assert decode_call(W(S2_REFUSED_SITE[0]), S2_REFUSED_SITE[0]) == S2_REFUSED_SITE[2]
    for site, check in NOTICE_PAD_SITES.items():
        assert decode_call(W(site), site) == 0x8CF66C and decode_call(W(check), check) == 0x8CE75C, hex(site)
    assert min(sym[name] for name in V3CM_ENTRIES) > max(sym[n] for n in V3PF_ENTRIES)
    assert min(sym['mk8_v3cm'], sym['mk8_v3cm_off']) > max(sym['mk8_v3pf'], sym['mk8_v3pf_off'])
    assert min(sym[name] for name in V3OP_ENTRIES) > max(sym[n] for n in V3CM_ENTRIES)
    assert min(sym['mk8_v3op'], sym['mk8_v3op_off']) > max(sym['mk8_v3cm'], sym['mk8_v3cm_off'])
    for site, symbol, target in V3MS_SITES:
        assert decode_call(W(site), site) == target, hex(site)
        assert sym[symbol] > max(sym[n] for n in V3OP_ENTRIES)
    assert min(sym[name] for name in V3MP_ENTRIES) > sym[V3PP_SITES[0][1]]
    for site, symbol, target in V3PP_SITES:
        assert decode_call(W(site), site) == target, hex(site)
        assert sym[symbol] > sym[V3MS_SITES[0][1]]
    # V3-models: the holder stub saves the caller-saved registers, passes w20 and stores the result as the holder's view byte.
    holder_words = struct.unpack_from('<22I', image, sym['mk8_hook_v3m_holder'])
    assert holder_words[9] == 0x2A1403E0 and holder_words[11] == 0x39026A60 and holder_words[21] == 0xD65F03C0
    assert decode_call(holder_words[10], sym['mk8_hook_v3m_holder'] + 40) == sym['mk8_v3m_holder_views']
    assert [i for i, w in enumerate(holder_words) if w >> 26 == 0x25] == [10]
    # V3-view5: the camera stub passes the RLM (x20) and G (x19), calls its helper and replays the load.
    cam_words = struct.unpack_from('<8I', image, sym['mk8_hook_v3f_camera'])
    assert cam_words[:4] == (0xA9BF7BFD, 0x910003FD, 0xAA1403E0, 0xAA1303E1)
    assert decode_call(cam_words[4], sym['mk8_hook_v3f_camera'] + 16) == sym['__wrap_mk8_v3f_camera']   # V3-view6 wraps it
    assert cam_words[5:] == (0xA8C17BFD, W(0x3C46F0), 0xD65F03C0)
    # V3-view78: the layer stub makes the displaced store first, then calls its helper with x20, x19, x21 and x26.
    v3e_words = struct.unpack_from('<19I', image, sym['mk8_hook_v3e_layers'])
    assert v3e_words[0] == W(0x3CBA4C) and v3e_words[13:17] == (0xAA1403E0, 0xAA1303E1, 0xAA1503E2, 0xAA1A03E3)
    assert decode_call(v3e_words[17], sym['mk8_hook_v3e_layers'] + 68) == sym['__wrap_mk8_v3e_layers']   # V3-dialog-layer wraps it
    assert [i for i, w in enumerate(v3e_words) if w >> 26 == 0x25] == [17]
    parts_words = struct.unpack_from('<8I', image, sym['mk8_hook_v3_guest_parts'])
    assert parts_words[:3] == (0xA9BE7BFD, 0x910003FD, 0xF9000BE2) and sym['mk8_hook_v3_guest_parts_call'] == sym['mk8_hook_v3_guest_parts'] + 12
    assert decode_call(parts_words[3], sym['mk8_hook_v3_guest_parts_call']) == to_module(0x3FD334)
    assert parts_words[4] == 0xF9400BE0 and decode_call(parts_words[5], sym['mk8_hook_v3_guest_parts'] + 20) == sym['mk8_v3_guest_parts']
    assert parts_words[6:8] == (0xA8C27BFD, 0xD65F03C0)
    start = sym['mk8_hook_v3_preview_rec']
    words = struct.unpack_from(f'<{(resume - start) // 4 - 8}I', image, start)
    assert [decode_call(w, start + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000] == \
        [sym['mk8_v3_preview_rec']]
    assert [decode_branch(w, start + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x14000000] == \
        [sym['mk8_hook_s2_guard_420274']]
    chn_layout = struct.unpack_from(f'<{CHN_LAYOUT_WORDS}I', image, sym['mk8_chn_layout'])
    assert chn_layout[0] == 1 and chn_layout[1] == CHN_SIZE and sym['mk8_chn'] % 8 == 0
    assert list(chn_layout[2:]) == [spec[3] for spec in CHN_SPECS]
    assert sym['mk8_chn_queue_off'] % 4 == 0 and sym['mk8_chn_preview_off'] % 4 == 0
    chn_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in CHN_SPECS}
    # CNE: the count stub keeps x0..x18 and NZCV around one call; the prepare stub calls only its helper (which makes the native
    # call); the entry stub calls its helper and ends with the displaced count load (tools/test_chara_eager.py
    # runs them).
    for _site, symbol, _call, _original, _text in CNE_SITES:
        if symbol == 'mk8_hook_cne_tree':
            words = struct.unpack_from(f'<{(sym["mk8_hook_cne_tree_resume"] - sym[symbol]) // 4}I', image, sym[symbol])
            calls = [decode_call(w, sym[symbol] + 4 * i) for i, w in enumerate(words) if w & 0xFC000000 == 0x94000000]
            assert calls[0] == sym['mk8_cne_tree_enter'] and calls[2] == sym['mk8_cne_tree_leave'], symbol
            assert words[-1] == W(0x4DD70), symbol                     # the displaced word before the resume
            continue
        words = struct.unpack_from('<48I', image, sym[symbol])
        end = (sym['mk8_hook_cne_seat_native'] - sym[symbol]) // 4 if symbol == 'mk8_hook_cne_seat' \
            else words.index(0xD65F03C0)
        calls = [decode_call(w, sym[symbol] + 4 * i) for i, w in enumerate(words[:end]) if w & 0xFC000000 == 0x94000000]
        helper = symbol.replace('mk8_hook_', 'mk8_')
        assert calls == [sym['__wrap_' + helper] if helper in V3B_WRAPPED else sym[helper]], symbol
    assert struct.unpack_from('<I', image, sym['mk8_hook_cne_entry'] + 4 * (struct.unpack_from('<48I', image,
        sym['mk8_hook_cne_entry']).index(0xD65F03C0) - 1))[0] == W(0x13D960)
    cne_layout = struct.unpack_from(f'<{CNE_LAYOUT_WORDS}I', image, sym['mk8_cne_layout'])
    assert cne_layout[0] == 5 and cne_layout[1] == CNE_SIZE and sym['mk8_cne'] % 8 == 0
    for symbol, target in CNE_RESUMES.items():
        assert decode_branch(struct.unpack_from('<I', image, sym[symbol])[0], sym[symbol]) == to_module(target), symbol
    assert list(cne_layout[2:]) == [spec[3] for spec in CNE_SPECS]
    assert sym['mk8_cne_off'] % 4 == 0
    # CNE-units: both stubs are leaves reached by BL records (generate_patch.HOOKS) and end in a plain ret; the zero record holds
    # its own address at +0x58 and the empty list its count at +0xE0, both inside module BSS.
    view = struct.unpack_from('<6I', image, sym['mk8_hook_cne_unit_view'])
    assert view[0] == 0xB4000000 | (3 << 5) | 8 and view[1] == W(0x150D08), view      # cbz x8, 1f; the displaced load
    assert view[2] == 0xB5000000 | (3 << 5) | 8 and view[5] == 0xD65F03C0, view      # cbnz x8, 2f; adrp; add; ret
    record = struct.unpack_from('<4I', image, sym['mk8_hook_cne_unit_record'])
    assert record[2] == 0xF9002EB5 and record[3] == 0xD65F03C0, record                 # str x21, [x21, #0x58]; ret
    assert sym['__bss_start'] <= sym['mk8_cne_empty_list'] and sym['mk8_cne_empty_list'] + 0xF0 <= sym['__bss_end']
    assert sym['__bss_start'] <= sym['mk8_cne_zero_record'] and sym['mk8_cne_zero_record'] + 0xA0 <= sym['__bss_end']
    # V3: the view stub returns the helper's count in w8; the two Out stubs replay their displaced strb, then call the helper.
    views = struct.unpack_from('<6I', image, sym['mk8_hook_v3_views'])
    assert decode_call(views[2], sym['mk8_hook_v3_views'] + 8) == sym['mk8_v3_model_views'] and views[3] == 0x2A0003E8
    for symbol, displaced in (('mk8_hook_v3_out', W(0x442BDC)), ('mk8_hook_v3_out_handler', W(0x442C68))):
        words = struct.unpack_from('<7I', image, sym[symbol])
        assert words[0] == displaced and decode_call(words[4], sym[symbol] + 16) == sym['mk8_v3_cursor_out'], symbol
        assert words[6] == 0xD65F03C0, symbol
    assert sym['mk8_v3'] % 8 == 0 and sym['mk8_v3_off'] % 4 == 0 and sym['mk8_v3_cur_off'] % 4 == 0
    # V3-parts: the kind stub replays the displaced load for counts 1..4 and answers the Lyt M6/M8 ids above.
    kind = struct.unpack_from('<9I', image, sym['mk8_hook_v3_lyt_kind'])
    assert kind[0] == W(0x4695D4) and kind[2] == W(0x4695E4) and kind[3] == 0xD65F03C0, kind
    assert kind[5] == 0x52801188 and kind[7] == 0x528011A8 and kind[8] == 0xD65F03C0, kind
    assert sym['mk8_v3_dummy_record'] % 16 == 0 and sym['mk8_v3p'] % 8 == 0
    cne_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in CNE_SPECS}
    for site, contract in selection_contract.items():
        offset = sym[contract['symbol']]
        original = int.from_bytes(bytes.fromhex(contract['original_bytes_le']), 'little')
        if contract['operation'] == 'capture':
            assert struct.unpack_from('<3I', image, offset) == (
                0xB90003F3, original, 0xD65F03C0)
            continue
        words = struct.unpack_from('<64I', image, offset)
        end = words.index(0xD65F03C0)
        body = words[:end + 1]
        assert body[:3] == (0xA9BE47F0, 0xD53B4210, 0xF9000BF0)
        assert original in body
        assert body[-4:] == (0xF9400BF0, 0xD51B4210,
                             0xA8C247F0, 0xD65F03C0)
    assert len(status_contract) == 53
    for site, contract in status_contract.items():
        offset = sym[contract['symbol']]
        original = int.from_bytes(bytes.fromhex(contract['original_bytes_le']), 'little')
        # The stub must preserve scratch registers and flags, execute either
        # the displaced instruction or redirected access, and branch directly
        # back to main. In particular, it cannot use RET on leaf call sites.
        words = struct.unpack_from('<64I', image, offset)
        assert words[:3] == (0xA9BE47F0, 0xD53B4210, 0xF9000BF0)
        assert words.count(original) >= 1
        assert 0xD65F03C0 not in words
        branch = next((i for i, word in enumerate(words)
                       if word & 0xFC000000 == 0x14000000
                       and (offset + i * 4 +
                            ((word & 0x3FFFFFF) if word & 0x2000000 == 0
                             else (word & 0x3FFFFFF) - 0x4000000) * 4)
                       == site + 4 - 0x1A4F000), None)
        assert branch is not None
        assert words[branch - 3:branch] == (
            0xF9400BF0, 0xD51B4210, 0xA8C247F0)
    layout = struct.unpack_from('<42I', image, sym['mk8_row_trace_layout'])
    m5a_layout = struct.unpack_from('<23I', image, sym['mk8_m5a_layout'])
    m5b_layout = struct.unpack_from('<8I', image, sym['mk8_m5b_layout'])
    ar_layout = struct.unpack_from('<17I', image, sym['mk8_ar_layout'])
    assert ar_layout[0] == 1 and ar_layout[1] == 0x70
    ar_specs = (('magic', 'u64', 1), ('version', 'u32', 1), ('calls', 'u64', 1),
                ('widened', 'u64', 1), ('last_r', 'u32', 1), ('last_n', 'u32', 1),
                ('last_bound', 'u32', 1), ('ready_mask', 'u32', 1), ('applied', 'u32', 4),
                ('skip_scene', 'u32', 1), ('skip_off', 'u32', 1), ('skip_humans', 'u32', 1),
                ('skip_owner', 'u32', 1), ('skip_page', 'u32', 4), ('status', 'u32', 4))
    ar_fields = {name: {'offset': ar_layout[2 + i], 'type': kind, 'count': count}
                 for i, (name, kind, count) in enumerate(ar_specs)}
    cur_layout = struct.unpack_from(f'<{CUR_LAYOUT_WORDS}I', image, sym['mk8_cur_layout'])
    assert cur_layout[0] == 1 and cur_layout[1] == CUR_SIZE and sym['mk8_cur'] % 8 == 0
    assert list(cur_layout[2:2 + len(CUR_SPECS)]) == [spec[3] for spec in CUR_SPECS]
    assert cur_layout[2 + len(CUR_SPECS):] == (7, 16, 32, 16, 16)
    cur_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in CUR_SPECS}
    bind_layout = struct.unpack_from(f'<{BIND_LAYOUT_WORDS}I', image, sym['mk8_bind_layout'])
    assert bind_layout[0] == 1 and bind_layout[1] == BIND_SIZE and sym['mk8_bind'] % 8 == 0
    assert list(bind_layout[2:]) == [spec[3] for spec in BIND_SPECS]
    bind_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                   for name, kind, count, offset in BIND_SPECS}
    draw_layout = struct.unpack_from(f'<{DRAW_LAYOUT_WORDS}I', image, sym['mk8_draw_layout'])
    n_head, n_rec = len(DRAW_SPECS), len(DRAW_REC_SPECS)
    assert draw_layout[0] == 1 and draw_layout[1] == DRAW_SIZE and sym['mk8_draw'] % 8 == 0
    assert list(draw_layout[2:2 + n_head]) == [spec[3] for spec in DRAW_SPECS]
    assert list(draw_layout[2 + n_head:2 + n_head + n_rec]) == [spec[3] for spec in DRAW_REC_SPECS]
    assert draw_layout[2 + n_head + n_rec:] == (DRAW_RING_CAP, DRAW_REC_SIZE, DRAW_TYPES)
    draw_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                   for name, kind, count, offset in DRAW_SPECS}
    draw_rec_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                       for name, kind, count, offset in DRAW_REC_SPECS}
    cs1_layout = struct.unpack_from(f'<{CS1_LAYOUT_WORDS}I', image, sym['mk8_cs1_layout'])
    assert cs1_layout[0] == 5 and cs1_layout[1] == CS1_SIZE and sym['mk8_cs1'] % 8 == 0   # version 5: CX9 heap choice fields
    assert list(cs1_layout[2:]) == [spec[3] for spec in CS1_SPECS]
    cs1_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                  for name, kind, count, offset in CS1_SPECS}
    # S2: the compiled layout, the C7-S1 offsets it reads, and every stub inside the text segment. The `b`/`bl` placeholders of the
    # stubs are resolved and checked by the generic loops above (M5A_RESUMES, M5A_BL_CALLS).
    s2_layout = struct.unpack_from(f'<{S2_LAYOUT_WORDS}I', image, sym['mk8_s2_layout'])
    assert s2_layout[0] == 2 and s2_layout[1] == S2_SIZE and sym['mk8_s2'] % 8 == 0   # version 2: the S2-D fields
    assert list(s2_layout[2:]) == [spec[3] for spec in S2_SPECS]
    s2_fields = {name: {'offset': offset, 'type': kind, 'count': count}
                 for name, kind, count, offset in S2_SPECS}
    assert all(cs1_fields[name]['offset'] == offset for name, offset in S2_CS1_OFFSETS.items())
    assert all(0 < sym[symbol] < sym['__rodata_start'] for _site, symbol, *_ in S2_SITES)
    assert sym['mk8_s2_off'] % 4 == 0 and sym['mk8_s2_emit_off'] % 4 == 0 and sym['mk8_s2_tick_native_off'] % 4 == 0
    vld_head = struct.unpack_from('<2I', image, sym['mk8_vld_layout'])
    vld_words = list(struct.unpack_from(f'<{vld_head[1]}I', image, sym['mk8_vld_layout']))
    counts = [len(VLD_HEADER), len(VLD_REC), len(VLD_ROUND), len(VLD_PAD)]
    assert vld_head[0] == 1 and vld_head[1] == 12 + sum(counts)
    vld_magic = vld_words[10] | (vld_words[11] << 32)
    assert vld_magic == 0x4D4B38564C443031 and vld_words[2] <= 0x1000
    assert sym['mk8_vld'] % 8 == 0
    cursor = 12
    vld_sizes = {'rec': vld_words[3], 'round': vld_words[4], 'pad': vld_words[5]}
    vld_tables = []
    for specs, size, kinds in ((VLD_HEADER, vld_words[2], vld_sizes), (VLD_REC, vld_words[3], {}),
                               (VLD_ROUND, vld_words[4], {}), (VLD_PAD, vld_words[5], {})):
        vld_tables.append(vld_table(specs, vld_words[cursor:cursor + len(specs)], kinds, size))
        cursor += len(specs)
    vld_fields, vld_rec_fields, vld_round_fields, vld_pad_fields = vld_tables
    assert vld_fields['ticks']['offset'] == 0x10
    assert vld_fields['scene_changes']['offset'] == 0xDC   # C9 keys the attach once per scene on it
    assert m5b_layout[0] == 1 and m5b_layout[1] == 0x28
    assert layout[0] == 2 and layout[1] == 16 and layout[2] == 112
    assert layout[3] == 112 and layout[4] == 0
    ro_start = sym['__rodata_start']
    data_start = sym['__data_start']
    assert ro_start % 0x1000 == 0 and data_start % 0x1000 == 0
    assert 0 < sym['dynamic_table'] - ro_start < data_start - ro_start
    # NSO requires a nonzero data segment. Since C6 it holds the two build-time constants of the
    # dev scaffold (mk8_dev_autoready, mk8_autoready_pick); BSS starts on the next page, so the
    # data must stay inside one page.
    data_size = max(8, align(sym['__data_end'] - data_start, 8))
    assert data_size <= 0x1000
    image = image.ljust(data_start + data_size, b'\0')
    sections = [(0, ro_start), (ro_start, data_start - ro_start),
                (data_start, data_size)]
    assert image[4:8] == struct.pack('<I', 8)
    assert image[8:12] == b'MOD0'
    assert all(size > 0 for _, size in sections)
    header = bytearray(0x100)
    struct.pack_into('<4sIII', header, 0, b'NSO0', 0, 0, 0x38)
    cursor = 0x100
    chunks = []
    for i, (start, size) in enumerate(sections):
        chunk = image[start:start + size]
        assert len(chunk) == size
        bss_size = sym['__bss_end'] - data_start - data_size if i == 2 else (0x100 if i == 0 else 1)
        struct.pack_into('<4I', header, 0x10 + i * 16, cursor, start, size, bss_size)
        struct.pack_into('<I', header, 0x60 + i * 4, size)
        header[0xA0 + i * 32:0xC0 + i * 32] = hashlib.sha256(chunk).digest()
        chunks.append(chunk)
        cursor += size
    build_id = hashlib.sha256(image).digest()
    header[0x40:0x60] = build_id
    struct.pack_into('<II', header, 0x90, sym['dynstr_table'] - ro_start,
                     sym['dynstr_end'] - sym['dynstr_table'])
    struct.pack_into('<II', header, 0x98, sym['dynsym_table'] - ro_start, 24)
    output = OUT / 'subsdk1'
    output.write_bytes(header + b''.join(chunks))
    check = output.read_bytes()
    assert check[:4] == b'NSO0' and len(check) == cursor
    for i, (_, size) in enumerate(sections):
        offset = struct.unpack_from('<I', check, 0x10 + i * 16)[0]
        assert hashlib.sha256(check[offset:offset + size]).digest() == check[0xA0 + i * 32:0xC0 + i * 32]
    manifest = {
        'nso': output.name,
        'size': len(check),
        'sha256': hashlib.sha256(check).hexdigest(),
        'build_id': build_id.hex(),
        # The loader maps .bss past the file image, so module-owned runtime
        # state (including mk8_row_trace) is validated against these bounds
        # rather than the on-disk size.
        'bss_start': sym['__bss_start'],
        'bss_end': sym['__bss_end'],
        'image_end': sym['__bss_end'],
        'entry_offsets': {name: sym[name] for name in (
            'mk8_hook_v3_ui_init', 'mk8_hook_v3_ui_dispatch', 'mk8_hook_v3_ui_flush', 'mk8_v3_ui_defer',
            'mk8_guest_self_test', 'mk8_guest_self_base', 'mk8_guest_state',
            'mk8_expanded_heap_size',
            'mk8_hook_global_init', 'mk8_hook_chara_init', 'mk8_find_free_local',
            'mk8_append_local_pool', 'mk8_hook_pool_append',
            'mk8_high_race_backing', 'mk8_hook_row_lookup',
            'mk8_hook_row_lookup_resume',
            'mk8_extend_player_table', 'mk8_hook_player_table',
            'mk8_extended_get_handle', 'mk8_extended_map_id',
            'mk8_hook_capture_global', 'mk8_hook_multimode',
            'mk8_hook_pref_read', 'mk8_hook_pref_write',
            'mk8_update_handles', 'mk8_register_extra_chara', 'mk8_get_ui_page',
            'mk8_hook_ui_registry_capacity', 'mk8_hook_ui_factory_select',
            'mk8_hook_register_extra_chara', 'mk8_hook_chara_id_decode',
            'mk8_hook_cursor_builder_offset', 'mk8_update_eight_cursors',
            'mk8_set_eight_cursor_target',
            'mk8_row_trace_enter', 'mk8_row_trace_return',
            'mk8_row_trace_invalid', 'mk8_row_trace_check',
            'mk8_hook_scene_count', 'mk8_hook_null_local', 'mk8_hook_layout_kind',
            'mk8_hook_ctx_record',
            'mk8_hook_scene_valid', 'mk8_valid_pre', 'mk8_valid_post',
            'mk8_hook_applet_result', 'mk8_applet_mirror', 'mk8_hook_ctrl_tick',
            'mk8_call_pad_type', 'mk8_hook_ready_bound', 'mk8_autoready_bound',
            *(f'mk8_hook_row_skip_{site:x}' for site, _ in M5A_ROW_THUNKS),
            'mk8_c7_note', 'mk8_c7_note_getter', 'mk8_hook_c7_getter',
            *(f'mk8_hook_c7_{site:x}' for site, *_ in C7_GUARDS),
            'mk8_hook_bind_dmap_store', 'mk8_hook_bind_loop_bound', 'mk8_hook_bind_getter',
            'mk8_hook_bind_setkind', 'mk8_bind_loop_bound', 'mk8_bind_commit',
            'mk8_hook_v1_draw', 'mk8_hook_v1_frame',
            *(symbol for _site, symbol, *_ in C7S1_SITES),
            'mk8_c7s1_poll_high', 'mk8_c7s1_reset', 'mk8_c7s1_build', 'mk8_c7s1_tick',
            'mk8_c7s1_focus', 'mk8_c7s1_cursor', 'mk8_c7s1_row', 'mk8_c7s1_phase_sync',
            *(symbol for _site, symbol, *_ in C9_SITES), 'mk8_c9_assigned', 'mk8_c9_reset_extra',
            *(symbol for _site, symbol, *_ in C10_SITES), 'mk8_c10_unsuspend',
            *(symbol for _site, symbol, *_ in C12_SITES), 'mk8_c12_geometry', 'mk8_c12_frame', 'mk8_c12_owner_bind',
            'mk8_c12_owner_count', 'mk8_c12_v2c_frame',
            *(symbol for _site, symbol, *_ in S2_SITES), 'mk8_s2_desc', 'mk8_s2_desc_ev', 'mk8_s2_isel', 'mk8_s2_push',
            'mk8_s2_guard', 'mk8_s2_curtick', 'mk8_s2_post_poll', 'mk8_hi_status_step', 'mk8_s2_ready_bound',
            'mk8_s2d_gate', 'mk8_s2d_lock', 'mk8_c7s1_lock', S2_REFUSED_SITE[1],
            *(symbol for _site, symbol, *_ in V21_SITES), 'mk8_v21_zcount', 'mk8_v21_frame',
            *(symbol for _site, symbol, *_ in CS2_SITES), *CS2_HELPERS.values(), 'mk8_cs2_name_call',
            *(symbol for _site, symbol, *_ in V22_SITES), 'mk8_v22_race', 'mk8_v22_frame',
            'mk8_hook_spare_publish', 'mk8_hook_spare_withdraw',
            *(symbol for _site, symbol, *_ in P8_SITES), *P8_RESUMES, 'mk8_p8_extend',
            *(symbol for _site, symbol, *_ in CS2G_SITES), *CS2G_RESUMES, 'mk8_cs2g_lname',
            *(symbol for _site, symbol, *_ in SCM_SITES), *SCM_HELPERS,
            *(symbol for _site, symbol, *_ in CHN_SITES), *CHN_RESUMES, *CHN_HELPERS,
            *(symbol for _site, symbol, *_ in CNE_SITES), *CNE_RESUMES, *CNE_HELPERS, 'mk8_hook_cne_unit_view',
            'mk8_hook_cne_unit_record', *V3_ENTRIES, 'mk8_hook_v3_lyt_kind', 'mk8_v3_desc_guard', 'mk8_v3_place_row', 'mk8_v3_parts_row', '__wrap_mk8_c7s1_poll_high', '__wrap_mk8_s2_desc',
            'mk8_hook_v3_stand_preset', 'mk8_v3_stand_preset', '__wrap_mk8_c12_geometry',
            'mk8_hook_v3_preview_rec', 'mk8_v3_preview_rec', 'mk8_hook_v3_stand_place', 'mk8_v3_stand_place',
            'mk8_v3l_lower', 'mk8_hook_v3_name_init', 'mk8_v3_name_init', 'mk8_hook_v3_guest_parts', 'mk8_v3_guest_parts',
            'mk8_hook_v3_buffers', 'mk8_v3_buffers_kind', *(f'__wrap_{helper}' for helper in V3B_WRAPPED),
            'mk8_hook_v3_cell_cursor', 'mk8_v3_cell_cursor',
            'mk8_v3k_bind', 'mk8_v3k_show', 'mk8_v3k_row', 'mk8_v3k_anim_base', 'mk8_v3k_phase', 'mk8_hook_v3k_row',
            'mk8_hook_v3k_confirm', 'mk8_hook_v3k_cancel', 'mk8_hook_v3k_phase', 'mk8_v3k_phase_sync',
            'mk8_hook_v3h_gate', 'mk8_v3h_gate', '__wrap_mk8_v3_stand_place', 'mk8_hook_v3m_holder', 'mk8_v3m_holder_views',
            'mk8_hook_v3f_camera', 'mk8_v3f_camera', 'mk8_v3_start_place', '__wrap_mk8_v3f_camera', '__wrap_mk8_c12_owner_count',
            'mk8_hook_v3e_layers', 'mk8_v3e_layers', 'mk8_v3e_hide', 'mk8_v3e_frame', 'mk8_v3u_setup', 'mk8_v3u_map',
            'mk8_hook_v3_pause_page', 'mk8_v3_pause_page', 'mk8_v3w_humans',
            'mk8_hook_v3pg_count', 'mk8_hook_v3pg_name', 'mk8_hook_v3pg_loop', 'mk8_hook_v3pg_frame', 'mk8_hook_v3pg_mask', 'mk8_hook_v3pg_bits',
            'mk8_hook_v3_voice_skip', 'mk8_hook_v3_award_count', 'mk8_hook_v3_item_owner', 'mk8_hook_v3_view_target',
            'mk8_hook_v3po_owner', 'mk8_hook_v3po_poll', 'mk8_hook_v3po_poll_native_b', 'mk8_hook_v3po_desc_hk',
            'mk8_hook_v3po_desc_btn', '__wrap_mk8_v3h_gate', 'mk8_v3po_desc', 'mk8_v3po_poll',
            'mk8_hook_v3po_dlgb', 'mk8_hook_v3po_dlgb_native_b', 'mk8_v3po_dlgb',
            *V3GE_ENTRIES, *V3DL_ENTRIES, *V3TT_ENTRIES, *V3PI_ENTRIES, *V3PF_ENTRIES, *V3CM_ENTRIES, V3MS_SITES[0][1],
            *V3MP_ENTRIES, V3PP_SITES[0][1],
            'mk8_hook_v3w_register', 'mk8_hook_v3w_cell', 'mk8_hook_v3w_player', 'mk8_hook_v3w_scale', 'mk8_hook_v3w_pause', 'mk8_v3w_register', 'mk8_v3w_player', 'mk8_v3w_scale', 'mk8_v3w_close', 'mk8_v3w_pause',
            'mk8_hook_v3w_records', 'mk8_hook_v3w_select', 'mk8_v3w_records', 'mk8_hook_v3w_padcolour', 'mk8_hook_v3w_hudcolour', 'mk8_hook_v3w_start', 'mk8_hook_v3w_update', 'mk8_v3w_start', 'mk8_v3w_update',
            'mk8_v3q_tab98', 'mk8_v3q_taba0', 'mk8_v3q_taba8', '__wrap_mk8_valid_pre',
            'mk8_v3z_ctor', 'mk8_v3z_create', 'mk8_v3z_lookup', 'mk8_v3z_preload', 'mk8_hook_v3z_entry', 'mk8_hook_v3z_refcount', 'mk8_v3z_tick', 'mk8_hook_v3z_mark', 'mk8_v3z_entry', 'mk8_v3z_refcount', 'mk8_v3z_mark',
            'mk8_v3z_ctor_p4', 'mk8_v3z_create_p4', 'mk8_v3z_lookup_p4', 'mk8_v3z_preload_p4', 'mk8_hook_v3z_entry_p4', 'mk8_hook_v3z_refcount_p4', 'mk8_hook_v3z_mark_p4', 'mk8_v3z_ctor_p5', 'mk8_v3z_create_p5', 'mk8_v3z_lookup_p5', 'mk8_v3z_preload_p5', 'mk8_hook_v3z_entry_p5', 'mk8_hook_v3z_refcount_p5', 'mk8_hook_v3z_mark_p5',
            'mk8_v3z_ctor_p2', 'mk8_v3z_create_p2', 'mk8_v3z_lookup_p2', 'mk8_v3z_preload_p2', 'mk8_hook_v3z_release_p2', 'mk8_hook_v3z_mark_p2', 'mk8_v3z_ctor_p3', 'mk8_v3z_create_p3', 'mk8_v3z_lookup_p3', 'mk8_v3z_preload_p3', 'mk8_hook_v3z_release_p3', 'mk8_hook_v3z_mark_p3', 'mk8_v3z_release',
            'mk8_hook_v3x_register', 'mk8_v3x_register', 'mk8_v3x_flags', 'mk8_hook_v3c_slot', 'mk8_hook_v3c_read', 'mk8_v3c_read',
            'mk8_v3z_ctor_p6', 'mk8_v3z_create_p6', 'mk8_v3z_lookup_p6', 'mk8_v3z_preload_p6', 'mk8_hook_v3z_entry_p6', 'mk8_hook_v3z_refcount_p6', 'mk8_hook_v3z_mark_p6',
            'mk8_v3_parts_color_init',
            'mk8_hook_v3_entry_row_4c17bc',
            'mk8_hook_v3_entry_row_4c1998', 'mk8_hook_v3_row_4c2a68',
            'mk8_hook_v3_page27', 'mk8_hook_v3_ps_4c13f4', 'mk8_hook_v3_ps_4c27e4', 'mk8_hook_v3_ps_4c28bc', 'mk8_hook_v3_ps_4c2948', 'mk8_hook_v3_ps_4c2a0c', 'mk8_hook_v3_ps_4c2dbc', 'mk8_hook_v3_ps_4c2ea4', 'mk8_hook_v3_ps_4c3c20', 'mk8_hook_v3_ps_4c3d7c', 'mk8_hook_v3_ps_4c3e88', 'mk8_hook_v3_row_4c3c60', 'mk8_hook_v3_row_4c3cdc')},
        'state_offsets': {name: sym[name] for name in (
            'module_state', 'mk8_global_owner', 'mk8_extra_prefs',
            'sidecar_descriptors', 'sidecar_storage', 'mk8_fake_ui_table',
            'mk8_ui_state', 'mk8_extra_selection',
            'mk8_player_allocator', 'mk8_row_trace',
            'mk8_row_trace_layout', 'extra_race_backing',
            'extra_race_parent', 'mk8_m5a', 'mk8_m5a_layout',
            'mk8_m5b', 'mk8_m5b_layout', 'mk8_vld', 'mk8_vld_layout',
            'mk8_ar', 'mk8_ar_layout', 'mk8_dev_autoready', 'mk8_autoready_pick',
            'mk8_cur', 'mk8_cur_layout', 'mk8_bind', 'mk8_bind_layout',
            'mk8_draw', 'mk8_draw_layout', 'mk8_cs1', 'mk8_cs1_layout', 'mk8_c7s1_dev_off',
            'mk8_c9', 'mk8_c9_layout', 'mk8_c9_rebind_assigned', 'mk8_c7s1_lazy_off',
            'mk8_c10', 'mk8_c10_layout',
            'mk8_c12', 'mk8_c12_layout', 'mk8_c12_v1_off', 'mk8_c12_v2_on', 'mk8_c12_v2_noactive',
            'mk8_s2', 'mk8_s2_layout', 'mk8_s2_off', 'mk8_s2_emit_off', 'mk8_s2_tick_native_off',
            'mk8_c12_count_off',
            'mk8_v21', 'mk8_v21_layout', 'mk8_v21_on', 'mk8_v21_src', 'mk8_v21_novisible',
            'mk8_cs2', 'mk8_cs2_layout',
            'mk8_v22', 'mk8_v22_layout', 'mk8_v22_on',
            'mk8_p8', 'mk8_p8_layout',
            'mk8_cs2g', 'mk8_cs2g_layout',
            'mk8_scm', 'mk8_scm_layout', 'mk8_scm_n_native', 'mk8_scm_parts_vt',
            'mk8_chn', 'mk8_chn_layout', 'mk8_chn_queue_off', 'mk8_chn_preview_off',
            'mk8_cne', 'mk8_cne_layout', 'mk8_cne_off', 'mk8_v3', 'mk8_v3_off', 'mk8_v3_cur_off',
            'mk8_v3p', 'mk8_v3_dummy_record', 'mk8_v3r', 'mk8_v3s', 'mk8_v3v', 'mk8_v3_preview_off', 'mk8_v3l', 'mk8_v3l_off', 'mk8_v3n', 'mk8_v3_names_off', 'mk8_v3b', 'mk8_v3_buffers_off', 'mk8_v3c', 'mk8_v3c_off', 'mk8_v3k', 'mk8_v3k_off',
            'mk8_v3k_colour', 'mk8_v3h', 'mk8_v3h_off', 'mk8_v3a', 'mk8_v3a_off', 'mk8_v3m', 'mk8_v3m_off', 'mk8_v3f',
            'mk8_v3f_cam_off', 'mk8_v3t', 'mk8_v3t_off', 'mk8_v3t_views_off', 'mk8_v3g', 'mk8_v3g_off', 'mk8_v3g_race_cam_off',
            'mk8_v3e', 'mk8_v3e_off', 'mk8_v3u', 'mk8_v3u_off', 'mk8_v3w', 'mk8_v3w_off', 'mk8_v3q', 'mk8_v3z', 'mk8_v3z_off', 'mk8_v3x_side', 'mk8_v3c_side', 'mk8_v3pg',
            'mk8_v3po', 'mk8_v3po_off', 'mk8_v3ge', 'mk8_v3ge_off', 'mk8_v3dl', 'mk8_v3dl_off',
            'mk8_v3tt', 'mk8_v3tt_off', 'mk8_v3pi', 'mk8_v3pi_off', 'mk8_v3pf', 'mk8_v3pf_off', 'mk8_v3cm', 'mk8_v3cm_off', 'mk8_v3op', 'mk8_v3op_off')},
        # Live-identity contract for the row-hook entry: the host asserts the
        # patched main hook branch derives this exact module base and that the
        # emitted entry words and resume branch match, so an unlisted module
        # cannot be confused with a stale or foreign mapping.
        'row_hook_wire': {
            'main_hook_offset': '0x430cec',
            'main_resume_offset': '0x430cf0',
            'entry_symbol': 'mk8_hook_row_lookup',
            'resume_symbol': 'mk8_hook_row_lookup_resume',
            'entry_words': list(row_words),
            'enter_symbol': 'mk8_row_trace_enter',
            'return_symbol': 'mk8_row_trace_return',
            'invalid_symbol': 'mk8_row_trace_invalid',
            'enter_telemetry_index': enter_index,
            'helper_call_index': helper_index,
            'return_telemetry_index': return_index,
            'invalid_telemetry_index': invalid_index,
        },
        # R1c dedicated telemetry schema: the versioned block lives at the
        # traced module instance; fields and record stride come straight from
        # the compiled struct layout, not a hand-written copy.
        'row_trace': {
            'symbol': 'mk8_row_trace',
            'offset': sym['mk8_row_trace'],
            'size': layout[41],
            'layout_symbol': 'mk8_row_trace_layout',
            'layout_offset': sym['mk8_row_trace_layout'],
            # The complete emitted contract array and its length, so the reader
            # validates against the same bytes the compiler produced instead of
            # re-deriving indices that can drift independently.
            'layout_word_count': len(layout),
            'layout_words': list(layout),
            'magic': layout[39] | (layout[40] << 32),
            'block_size': layout[41],
            'version': layout[0],
            'capacity': layout[1],
            'record_size': layout[2],
            'records_offset': layout[3],
            'fields': {
                'magic': layout[4], 'hook_calls': layout[5],
                'ordinary_index_calls': layout[6], 'high_index_calls': layout[7],
                'invalid_index_calls': layout[8], 'records_used': layout[9],
                'records_dropped': layout[10], 'helper_entered': layout[11],
                'helper_returned': layout[12], 'sequence': layout[13],
                'invalid_falls': layout[14], 'version': layout[15],
                'capacity': layout[16], 'last_ordinary_index': layout[17],
                'overlap_inconclusive': layout[18], 'invalid_records': layout[19],
                'reserved0': layout[20],
            },
            'record_fields': {
                'seq': layout[21], 'entry_sp': layout[22], 'entry_lr': layout[23],
                'original': layout[24], 'allocator': layout[25],
                'allocated': layout[26], 'raw_return': layout[27],
                'post_x0': layout[28], 'entry_x19': layout[29],
                'index': layout[30], 'category': layout[31],
                'phase': layout[32], 'helper_phase': layout[33],
                'outcome': layout[34], 'post_w1': layout[35],
                'signed_index': layout[36], 'invalid_fallthrough': layout[37],
                'reserved': layout[38],
            },
            'phases': {
                'empty': 0, 'open': 0x52000001,
                'helper_returned': 0x52000002, 'complete': 0x52000003,
            },
            'outcomes': {
                'none': 0, 'rejected_arguments': 1, 'allocator_missing': 2,
                'allocation_failed': 3, 'new_backing': 4, 'cached': 5,
            },
            'helper_phases': {
                'not_entered': 0, 'entered': 1, 'returned': 2,
            },
            'categories': {
                'ordinary': 0, 'high': 1, 'invalid': 2,
            },
            'return_not_called': 0xFFFFFFFFFFFFFFFF,
        },
        'selection_hooks': {f'0x{site:08x}': {
            **contract, 'module_offset': sym[contract['symbol']]}
            for site, contract in sorted(selection_contract.items())},
        'status_hooks': {f'0x{site:08x}': {
            **contract, 'module_offset': sym[contract['symbol']]}
            for site, contract in sorted(status_contract.items())},
        'hook_replay': {
            'mk8_hook_global_init': {'main_offset': '0x402bbc', 'instruction': I(0x402BBC)},
            'mk8_hook_chara_init': {'main_offset': '0x4bc7fc', 'instruction': I(0x4BC7FC)},
            'mk8_hook_pool_append': {'main_offset': '0xca504', 'instruction': 'complete original epilogue'},
            'mk8_hook_capture_global': {'main_offset': '0x402c24', 'instruction': I(0x402C24)},
            'mk8_hook_multimode': {'main_offset': '0x4d97b4', 'instruction': I(0x4D97B4) + '; overridden with mov w22, w21'},
            'mk8_hook_pref_read': {'main_offset': '0x3fdbe0', 'instruction': '; '.join(I(0x3FDBE0 + 4 * i).split(',')[0] for i in range(4))},
            'mk8_hook_pref_write': {'main_offset': '0x3fdef8', 'instruction': '; '.join(I(0x3FDEF8 + 4 * i).split(',')[0] for i in range(4))},
            'mk8_hook_ui_registry_capacity': {'main_offset': '0x7365e4', 'original_bytes': B(0x7365E4), 'instruction': I(0x7365E4), 'expected_vptr_main_offset': '0x12d55a0', 'derived_vptr_got_image_offset': '0x1311c88'},
            'mk8_hook_ui_factory_select': {'main_offset': '0x8cd100', 'original_bytes': B(0x8CD100), 'instruction': I(0x8CD100)},
            'mk8_hook_register_extra_chara': {'main_offset': '0x404c04', 'original_bytes': B(0x404C04), 'instruction': I(0x404C04).replace('bl ', 'bl main+')},
            'mk8_hook_chara_id_decode': {'main_offset': '0x4b2768', 'original_bytes': B(0x4B2768), 'instruction': I(0x4B2768)},
            'mk8_hook_cursor_builder_offset': {'main_offset': '0x49ac28', 'original_bytes': B(0x49AC28), 'instruction': I(0x49AC28) + '; add x26, x26, #0x28'},
            'mk8_hook_scene_count': {'main_offset': '0x4bcb04', 'original_bytes': B(0x4BCB04), 'instruction': I(0x4BCB04) + '; w8 = R when 5 <= R <= 8'},
            'mk8_hook_null_local': {'main_offset': '0x875504', 'original_bytes': B(0x875504), 'instruction': I(0x875504).replace('bl ', 'bl main+') + '; skipped when x0 is NULL'},
            'mk8_hook_layout_kind': {'main_offset': '0x13e40c', 'original_bytes': B(0x13E40C), 'instruction': I(0x13E40C) + '; clamped to 3'},
            'mk8_hook_scene_valid': {'main_offset': '0x4ba894', 'original_bytes': B(0x4BA894), 'instruction': I(0x4BA894).replace('bl ', 'bl main+') + '; observed, F0 before it, result returned unchanged'},
            'mk8_hook_applet_result': {'main_offset': '0x872348', 'original_bytes': B(0x872348), 'instruction': I(0x872348).replace('bl ', 'bl main+') + '; then mirrored to locals 4..'},
            'mk8_hook_ctrl_tick': {'main_offset': '0xcb418', 'original_bytes': B(0xCB418), 'instruction': I(0xCB418) + '; entries counted per [x0+0x768]'},
            'mk8_hook_ready_bound': {'main_offset': '0x4ba6b0', 'original_bytes': B(0x4BA6B0), 'instruction': I(0x4BA6B0) + '; w27 = max(N, R) for 5 <= R <= 8 (TEST SCAFFOLD)'},
        },
        'function_replacement': {
            'mk8_find_free_local': {
                'main_offset': '0x87aaa8',
                'main_to_guest_stride': '0x1a4f000',
                'pool_getter_main_offset': '0x8bd320',
            },
            'mk8_extended_get_handle': {
                'callsite_main_offset': '0x3fdbb4',
                'original_getter_main_offset': '0x8cf66c',
                'constructor_main_offset': '0x8ce338',
                'storage_stride': '0x2d0',
            },
            'mk8_extended_map_id': {
                'entry_main_offset': '0x87f10c',
                'manager_getter_main_offset': '0x8bd33c',
                'pool_getter_main_offset': '0x8bd320',
            },
            'mk8_update_handles': {
                'entry_main_offset': '0x8cf56c',
                'refresh_main_offset': '0x8ceb88',
            },
            'mk8_get_ui_page': {
                'entry_main_offset': '0x8cf600',
                'original_first_instruction': I(0x8CF600),
                'original_first_bytes': B(0x8CF600),
                'registry_getter_main_offset': '0x8ce1a0',
                'lookup_main_offset': '0x8cd5fc',
                'source_caller_count': 17,
            },
            'mk8_update_eight_cursors': {
                'entry_main_offset': '0x49ad24',
                'original_first_bytes': B(0x49AD24),
                'visibility_main_offset': '0x8be498',
                'visible_update_main_offset': '0x4435f0',
                'finalize_main_offset': '0x443610',
                'cursor_pointer_base_offset': '0x1f8',
                'cursor_count': 8,
            },
            'mk8_set_eight_cursor_target': {
                'entry_main_offset': '0x49adec',
                'original_first_bytes': B(0x49ADEC),
                'cursor_pointer_base_offset': '0x1f8',
                'cursor_count': 8,
            },
        },
        'pool_append_contract': {
            'allocator_main_offset': '0x60b16c',
            'allocation_size': '0x7b8',
            'constructor_main_offset': '0xcb3c4',
            'local_initializer_main_offset': '0x7de638',
            'initial_local_capacity': 4,
            'initial_local_pointer_buffer_offset': '0x60',
            'local_pointer_buffer_offset': '0x198',
            'final_local_capacity': 8,
        },
        # M5a guest package v1: the versioned telemetry schema is read from the
        # compiled layout array (like row_trace), and the thunk/allocator
        # contracts document what each counter and stub is bound to.
        'm5a': {
            'version': m5a_layout[0],
            'counters': {
                'symbol': 'mk8_m5a',
                'offset': sym['mk8_m5a'],
                'size': m5a_layout[1],
                'layout_symbol': 'mk8_m5a_layout',
                'layout_offset': sym['mk8_m5a_layout'],
                'layout_word_count': len(m5a_layout),
                'layout_words': list(m5a_layout),
                'fields': {
                    'p1_calls': m5a_layout[2], 'p1_last_r': m5a_layout[3],
                    'p1_last_n': m5a_layout[4], 'p1_widened': m5a_layout[5],
                    'p3_null_hits': m5a_layout[6], 'd1_skips': m5a_layout[7],
                    'd1_last_index': m5a_layout[10], 'layout_hits': m5a_layout[11],
                    'layout_last_n': m5a_layout[12], 'alloc_source': m5a_layout[13],
                    'alloc_table_e9': m5a_layout[14], 'alloc_heap': m5a_layout[15],
                    'alloc_span': m5a_layout[16], 'ext_stage': m5a_layout[17],
                    'ext_row': m5a_layout[18], 'ext_entry': m5a_layout[19],
                    'ext_view': m5a_layout[20], 'ext_view_object': m5a_layout[21],
                    'ext_entry_heap': m5a_layout[22],
                },
                'd1_skip_stride': m5a_layout[8],
                'd1_skip_count': m5a_layout[9],
                'p1_last_r_no_owner': 0xFFFFFFFF,
                'alloc_sources': {'none': 0, 'table_d0': 1, 'injected': 2},
            },
            'p1_scene_count': {
                'main_offset': '0x4bcb04', 'call': 'bl',
                'owner_symbol': 'mk8_global_owner', 'owner_count_offset': '0x1fa4',
                'min_count': 5, 'max_count': 8, 'default_count': 4,
            },
            'p3_null_local': {
                'main_offset': '0x875504', 'call': 'bl',
                'skipped_main_offset': '0x7df028',
            },
            'd1_row_thunks': [{
                'slot': slot,
                'main_offset': f'0x{site:x}', 'call': 'b',
                'symbol': f'mk8_hook_row_skip_{site:x}',
                'accessor_main_offset': f'0x{accessor:x}',
                'resume_main_offset': f'0x{site + 4:x}',
                'original_bytes': B(site),
                'skip_return': 'x0 = 0',
            } for slot, (site, accessor) in enumerate(M5A_ROW_THUNKS)],
            'layout_clamp': {
                'main_offset': '0x13e40c', 'call': 'bl',
                'kind_table_main_offset': '0x132032c', 'kind_table_entries': 4,
                'clamp_index': 3,
            },
            'allocator': {
                'table_arena_offset': '0xd0', 'heap_span_offset': '0x38',
                'expected_span': '0x30c8000', 'table_flag_offset': '0xe9',
                'builder_main_offset': '0x13d588',
                'error_null_arena': 6, 'error_span_mismatch': 7,
            },
            # mk8_extend_player_table's native-shaped per-index sequence. The
            # builder addresses are the ones it mirrors; ext_stage is the last
            # completed step (1 checked, 2 view object allocated, 3 arena current,
            # 4 table extended, 5 entry constructed, 6 entry heap current,
            # 7 entry initialized, 8 row stored, 9 enabled, 10 heaps restored,
            # 11 done).
            'extension': {
                'entry_ctor_main_offset': '0x16e1ec',
                'entry_ctor_flag': 'byte [table+0xe9] (0x13d8d8)',
                'entry_heap_offset': '0x340',
                'entry_init_main_offset': '0x16c838',
                'enable_main_offset': '0x119af4', 'enable_argument': '[entry+0x20]',
                'view_descriptor_offset': '0x30', 'view_row_offset': '0xc0',
                'view_array_offset': '0x50', 'view_array_capacity': 12,
                'view_object_size': '0x60', 'view_ctor_main_offset': '0x14186c',
                'error_no_view_descriptor': 8, 'error_view_object_alloc': 9,
                'stages': {'checked': 1, 'view_object': 2, 'arena_current': 3,
                           'table_extended': 4, 'entry_constructed': 5,
                           'entry_heap_current': 6, 'entry_initialized': 7,
                           'row_stored': 8, 'enabled': 9, 'heaps_restored': 10,
                           'done': 11},
            },
        },
        # M5b race package: the context-record stub (D2/D5) and the census counters.
        'm5b': {
            'version': m5b_layout[0],
            'counters': {
                'symbol': 'mk8_m5b',
                'offset': sym['mk8_m5b'],
                'size': m5b_layout[1],
                'layout_symbol': 'mk8_m5b_layout',
                'layout_offset': sym['mk8_m5b_layout'],
                'layout_word_count': len(m5b_layout),
                'layout_words': list(m5b_layout),
                'fields': {
                    'ctx_kept': m5b_layout[2], 'viewless_marked': m5b_layout[3],
                    'd5_clamps': m5b_layout[4], 'getter_calls': m5b_layout[5],
                },
                'getter_call_stride': m5b_layout[6],
                'getter_call_count': m5b_layout[7],
            },
            'ctx_record': {
                'main_offset': f'0x{M5B_CTX_RECORD:x}', 'call': 'b',
                'symbol': 'mk8_hook_ctx_record',
                'original_bytes': B(M5B_CTX_RECORD),
                'original_instruction': I(M5B_CTX_RECORD),
                'resume_main_offset': f'0x{M5B_CTX_RECORD + 4:x}',
                'skip_main_offset': f'0x{M5B_CTX_SKIP:x}',
                'builder_main_offset': '0x7f7d44',
                'view_map_main_offset': '0x7f8184',
                'hud_loop_main_offset': '0x406600',
                'kept_records': 4, 'viewless_record': 4, 'clamp_from_record': 5,
            },
        },
        # M5a-v2: validity telemetry (observe hook 0x4BA894), F0 direct assign, F2
        # applet-result mirror, vt[0x30] entry counter and the handheld ordinal patch.
        'vld': {
            'version': vld_words[0],
            'counters': {
                'symbol': 'mk8_vld',
                'offset': sym['mk8_vld'],
                'size': vld_words[2],
                'layout_symbol': 'mk8_vld_layout',
                'layout_offset': sym['mk8_vld_layout'],
                'layout_word_count': len(vld_words),
                'layout_words': vld_words,
                'magic': vld_magic,
                'slots': vld_words[6], 'rounds': vld_words[7], 'pads': vld_words[8],
                'skip_count': vld_words[9],
                'rec_size': vld_words[3], 'round_size': vld_words[4],
                'pad_size': vld_words[5],
                'ticks_offset': vld_fields['ticks']['offset'],
                'fields': vld_fields,
                'rec_fields': vld_rec_fields,
                'round_fields': vld_round_fields,
                'pad_fields': vld_pad_fields,
                'struct_arrays': {'latest': 'rec', 'first_fail': 'rec', 'ring': 'round',
                                  'pads': 'pad', 'pads_first': 'pad'},
                'flag_bits': VLD_FLAG_BITS,
                'skip_reasons': list(VLD_SKIP_REASONS),
            },
            'scene_valid': {
                'main_offset': f'0x{M5A_V2_SCENE_VALID:x}', 'call': 'bl',
                'symbol': 'mk8_hook_scene_valid',
                'original_bytes': B(M5A_V2_SCENE_VALID), 'original_instruction': I(M5A_V2_SCENE_VALID),
                'callee_main_offset': '0x8ce75c',
                'call_symbol': 'mk8_hook_scene_valid_call',
                'registers': {'desc': 'x0', 'flag': 'w1', 'scene': 'x19', 'r': 'w22',
                              'j': 'w23'},
                'loop_main_offset': '0x4ba81c', 'loop_end_main_offset': '0x4ba8a4',
            },
            'f0': {
                'assign_main_offset': '0x7def50', 'assign_signature': '(ctrl, slot, req*)',
                'get_pad_main_offset': '0x6298f4', 'pad_type_main_offset': '0x7df70c',
                'pad_type_result': 'one word stored at [x8]',
                'padmgr_slot_main_offset': '0x12fccb0', 'pad_kind': '0x11',
                'min_r': 5, 'first_slot': 4, 'pool_positions': 7,
                'req': ['pad type', 'slot'],
            },
            'applet_result': {
                'main_offset': f'0x{M5A_V2_APPLET_RESULT:x}', 'call': 'bl',
                'symbol': 'mk8_hook_applet_result',
                'original_bytes': B(M5A_V2_APPLET_RESULT), 'original_instruction': I(M5A_V2_APPLET_RESULT),
                'callee_main_offset': '0x7d68a4',
                'call_symbol': 'mk8_hook_applet_result_call',
                'mirrored_offsets': ['0x270', '0x610'], 'mirrored_bit': 8,
                'first_local': 4,
            },
            'ctrl_tick': {
                'main_offset': f'0x{M5A_V2_CTRL_TICK:x}', 'call': 'b',
                'symbol': 'mk8_hook_ctrl_tick',
                'original_bytes': B(M5A_V2_CTRL_TICK), 'original_instruction': I(M5A_V2_CTRL_TICK),
                'resume_main_offset': f'0x{M5A_V2_CTRL_TICK + 4:x}',
                'index_offset': '0x768', 'counter': 'ticks',
            },
            'handheld': {
                'sites': [f'0x{site:x}' for site in M5A_V2_HANDHELD_SITES],
                'original_bytes': B(M5A_V2_HANDHELD_SITES[0]), 'new_bytes': '02018052',
                'original_instruction': IM(M5A_V2_HANDHELD_SITES[0]), 'new_instruction': 'mov w2, #8',
                'get_pad_main_offset': '0x6298f4', 'pad_kind': '0x11',
                'old_ordinal': 4, 'new_ordinal': 8,
                'array_builder_main_offset': '0x7d5a78',
                'array_capacity_patch_main_offset': '0x629764',
            },
        },
        # C6 dev scaffold. TEST SCAFFOLD: remove it, or write mk8_dev_autoready = 0, once real
        # cursors exist for players 5..8.
        'autoready': {
            'version': ar_layout[0],
            'test_scaffold': True,
            'flag': {'symbol': 'mk8_dev_autoready', 'offset': sym['mk8_dev_autoready'],
                     'initial': 1, 'segment': 'data'},
            'picks': {'symbol': 'mk8_autoready_pick', 'offset': sym['mk8_autoready_pick'],
                      'slots': 4, 'stride': 16,
                      'fields': ['character', 'body', 'tire', 'glider'],
                      'initial': autoready_picks},
            'counters': {
                'symbol': 'mk8_ar', 'offset': sym['mk8_ar'], 'size': ar_layout[1],
                'layout_symbol': 'mk8_ar_layout', 'layout_offset': sym['mk8_ar_layout'],
                'layout_word_count': len(ar_layout), 'layout_words': list(ar_layout),
                'magic': 0x4D4B384155544F31, 'fields': ar_fields,
            },
            'ready_bound': {
                'main_offset': '0x4ba6b0', 'call': 'bl', 'symbol': 'mk8_hook_ready_bound',
                'c_symbol': 'mk8_autoready_bound', 'original_bytes': B(0x4BA6B0),
                'original_instruction': I(0x4BA6B0),
                'registers': {'scene': 'x19', 'owner': 'x8', 'result': 'w27'},
                'scene_vptr_main_offset': '0x1278940', 'min_r': 5, 'max_r': 8,
                'owner_count_offset': '0x1fa4', 'scene_count_offset': '0x8c0',
            },
            'storage': {
                'arrays': {'character': '0x1fb4', 'last_character': '0x1fc4', 'body': '0x1fd4',
                           'tire': '0x1fe4', 'glider': '0x1ff4'},
                'sidecar_selection_symbol': 'mk8_extra_selection', 'sidecar_shape': [5, 4],
                'status': {'native_base': '0x904', 'sidecar_base': '0xa28', 'stride': 8,
                           'aux_offset': 4, 'ready': 7},
                'page': {'ids': ['0x88', '0x89', '0x8a', '0x8b'],
                         'registry_main_offset': '0x8ce1a0', 'lookup_main_offset': '0x8cd5fc',
                         'guard_slot_main_offset': '0x1309cd8',
                         'typeinfo_slot_main_offset': '0x1309ce0', 'cast_vtable_offset': '0x10'},
            },
        },
    }
    # C7-S0: record-only entry guards and getter census, and their mk8_cur telemetry block.
    manifest['cur'] = {
        'version': cur_layout[0],
        'record_only': True,
        'counters': {
            'symbol': 'mk8_cur', 'offset': sym['mk8_cur'], 'size': cur_layout[1],
            'layout_symbol': 'mk8_cur_layout', 'layout_offset': sym['mk8_cur_layout'],
            'layout_word_count': len(cur_layout), 'layout_words': list(cur_layout),
            'magic': CUR_MAGIC, 'fields': cur_fields,
            'guards': cur_layout[2 + len(CUR_SPECS)], 'players_per_guard': 4,
            'ring_capacity': cur_layout[3 + len(CUR_SPECS)],
            'hist_capacity': cur_layout[4 + len(CUR_SPECS)],
            'guard_names': [name for _site, name, _word, _text in C7_GUARDS],
            'guard_sites': [f'0x{site:x}' for site, _name, _word, _text in C7_GUARDS],
            'struct_arrays': {
                'ring': {'stride': cur_layout[5 + len(CUR_SPECS)],
                         'fields': {'lr': {'offset': 0, 'type': 'u64'},
                                    'guard': {'offset': 8, 'type': 'u32'},
                                    'p': {'offset': 12, 'type': 'u32'}}},
                'getter_hist': {'stride': cur_layout[6 + len(CUR_SPECS)],
                                'fields': {'lr': {'offset': 0, 'type': 'u64'},
                                           'count': {'offset': 8, 'type': 'u64'}}},
            },
        },
        'guards': [{
            'slot': slot, 'name': name, 'main_offset': f'0x{site:x}', 'call': 'b',
            'symbol': f'mk8_hook_c7_{site:x}', 'index_register': 'w1',
            'original_bytes': original.to_bytes(4, 'little').hex(),
            'original_instruction': text, 'resume_main_offset': f'0x{site + 4:x}',
            'fast_path': 'tbz w1, #2', 'counted_indices': [4, 5, 6, 7],
        } for slot, (site, name, original, text) in enumerate(C7_GUARDS)],
        'getter': {
            'main_offset': f'0x{C7_GETTER[0]:x}', 'call': 'b', 'symbol': 'mk8_hook_c7_getter',
            'index_register': 'w0', 'original_bytes': C7_GETTER[1].to_bytes(4, 'little').hex(),
            'original_instruction': C7_GETTER[2],
            'resume_main_offset': f'0x{C7_GETTER[0] + 4:x}',
            'counted': 'index >= 4 (unsigned): getter_hi[p - 4] for 4..7, getter_other above',
            'native_result': 'table[p < 5 ? p : 0], table = [[[main + 0x1307e78]] + 0x58]',
        },
        'note_symbols': ['mk8_c7_note', 'mk8_c7_note_getter'],
    }
    # C8: the race-binding fixes F1..F5 and their mk8_bind telemetry block.
    manifest['bind'] = {
        'version': bind_layout[0],
        'counters': {
            'symbol': 'mk8_bind', 'offset': sym['mk8_bind'], 'size': bind_layout[1],
            'layout_symbol': 'mk8_bind_layout', 'layout_offset': sym['mk8_bind_layout'],
            'layout_word_count': len(bind_layout), 'layout_words': list(bind_layout),
            'magic': BIND_MAGIC, 'fields': bind_fields,
        },
        'guards': {'min_r': 5, 'max_r': 8, 'owner_count_offset': '0x1fa4',
                   'scene_vptr_main_offset': '0x1278940', 'first_index': 4},
        'dmap': {
            'call': 'bl', 'symbol': 'mk8_hook_bind_dmap_store',
            'sites': [f'0x{site:x}' for site in C8_DMAP_SITES],
            'original_bytes': C8_DMAP_WORD.to_bytes(4, 'little').hex(),
            'original_instruction': I(C8_DMAP_SITES[0]),
            'registers': {'manager': 'x19', 'address': 'x12', 'value': 'w11'},
            'native_indices': [0, 1, 2, 3], 'sidecar_indices': [4, 5, 6, 7],
            'map_offset': '0x17c', 'p_map_offset': '0x18c', 'sidecar_field': 'dmap_hi',
            'saved': ['x9', 'x10', 'x13', 'x14', 'nzcv'], 'lost': ['x30'],
        },
        'loop_bound': {
            'main_offset': f'0x{C8_LOOP_BOUND[0]:x}', 'call': 'bl',
            'symbol': 'mk8_hook_bind_loop_bound', 'c_symbol': 'mk8_bind_loop_bound',
            'original_bytes': C8_LOOP_BOUND[1].to_bytes(4, 'little').hex(),
            'original_instruction': C8_LOOP_BOUND[2],
            'registers': {'scene': 'x19', 'result': 'w25'},
            'clamp_sites': ['0x4baf9c', '0x4bafa0'], 'clamp_left_alone': True,
            'clamp_note': 'x8 only feeds the status load at 0x4bafa8, whose shim reads x21',
            'status_shim_main_offset': '0x4bafa8',
        },
        'getter': {
            'main_offset': f'0x{C8_GETTER[0]:x}', 'call': 'bl', 'symbol': 'mk8_hook_bind_getter',
            'original_bytes': C8_GETTER[1].to_bytes(4, 'little').hex(),
            'original_instruction': C8_GETTER[2], 'tail_symbol': 'mk8_extended_get_handle',
            'index_register': 'w0', 'counted_indices': [4, 5, 6, 7],
        },
        'setkind': {
            'main_offset': f'0x{C8_SETKIND[0]:x}', 'call': 'bl', 'symbol': 'mk8_hook_bind_setkind',
            'c_symbol': 'mk8_bind_commit', 'native_symbol': 'mk8_hook_bind_setkind_native',
            'original_bytes': C8_SETKIND[1].to_bytes(4, 'little').hex(),
            'original_instruction': C8_SETKIND[2],
            'native_main_offset': f'0x{C8_SETKIND_NATIVE:x}',
            'registers': {'record': 'w0', 'kind_pointer': 'x1', 'player': 'x21', 'scene': 'x19'},
            'setters_before_setkind': True,
            'setters': [
                {'main_offset': '0x420188', 'record_offset': '0x21c', 'role': 'character',
                 'source': 'mk8_extra_selection[0][k], else (empty or locked) [1][k]',
                 'w2_w3': 'the suit colour and size of the seat for a Mii (0x1D), else 0'},
                {'main_offset': '0x420954', 'record_offset': '0x210', 'role': 'body',
                 'source': 'mk8_extra_selection[2][k]'},
                {'main_offset': '0x420a1c', 'record_offset': '0x214', 'role': 'tire',
                 'source': 'mk8_extra_selection[3][k]'},
                {'main_offset': '0x420ae4', 'record_offset': '0x218', 'role': 'glider',
                 'source': 'mk8_extra_selection[4][k]'},
            ],
        },
        'not_hooked': {
            'map_readers': 'no native reader indexes D by 4..7; 0x87F10C is replaced by '
                           'mk8_extended_map_id, which scans the records for ids 5..8',
            'descriptor_gate': '0x8CE554 is already cmp w0, #8 (DESCRIPTOR_GUARDS)',
            'four_player_block': '0x4906E4..0x4907EC stores zeros (a reset), not the selection',
        },
    }
    # V1: the draw-log hooks (R5 draw_log_hook) and their mk8_draw telemetry block.
    manifest['draw'] = {
        'version': draw_layout[0],
        'record_only': True,
        'counters': {
            'symbol': 'mk8_draw', 'offset': sym['mk8_draw'], 'size': draw_layout[1],
            'layout_symbol': 'mk8_draw_layout', 'layout_offset': sym['mk8_draw_layout'],
            'layout_word_count': len(draw_layout), 'layout_words': list(draw_layout),
            'magic': DRAW_MAGIC, 'fields': draw_fields, 'record_fields': draw_rec_fields,
            'ring_capacity': draw_layout[-3], 'record_size': draw_layout[-2],
            'type_slots': draw_layout[-1], 'valid_bits': DRAW_VALID_BITS,
            'struct_arrays': {'ring': 'rec'},
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`',
        },
        'draw_hook': {
            'main_offset': f'0x{V1_DRAW_SITE:x}', 'call': 'b', 'symbol': 'mk8_hook_v1_draw',
            'resume_symbol': 'mk8_hook_v1_draw_resume',
            'original_bytes': b''.join(w.to_bytes(4, 'little') for w in V1_DRAW_WORDS).hex(),
            'original_words': [f'0x{w:08x}' for w in V1_DRAW_WORDS],
            'displaced': list(V1_DRAW_TEXT),
            'resume_main_offset': f'0x{V1_DRAW_RESUME:x}',
            'single_caller': '0x691620 (bl in the task vfunc 0x6915b8)',
            'registers': {'exec': 'x0', 'ctx': 'x1', 'layer': 'x2', 'key': 'w3'},
            'scratch_frame': '0x50 bytes below SP: x9..x17 and nzcv, popped before the displaced words',
            'preserved': 'x0..x30, nzcv, sp (SP is exactly the entry SP when the displaced words run)',
            'written': 'mk8_draw and the scratch frame only',
            'sources': {
                'layer': {'rect': '0x30', 'bounds': '0x50', 'camera': '0x68', 'region': '0x70',
                          'd78': '0x78', 'type_id': '0x84'},
                'region': {'dirty': '0x8', 'aspect': '0xb0'},
                'exec': {'byte8': '0x8', 'target': '0x10', 'flags': '0xcb0'},
                'target': {'floats': '0x8..0x1c'},
            },
            'timestamp': 'cntpct_el0',
        },
        'frame_hook': {
            'main_offset': f'0x{V1_FRAME[0]:x}', 'call': 'b', 'symbol': 'mk8_hook_v1_frame',
            'resume_symbol': 'mk8_hook_v1_frame_resume',
            'original_bytes': V1_FRAME[1].to_bytes(4, 'little').hex(),
            'original_instruction': V1_FRAME[2],
            'resume_main_offset': f'0x{V1_FRAME[0] + 4:x}',
            'single_caller': '0x3c46ec', 'counter': 'frame',
        },
    }
    # C7-S1: the sidecar rows, cursors and focus for players 4..7 (S1a poll, S1b builder tail, S1c tick).
    manifest['cs1'] = {
        'version': cs1_layout[0],
        'counters': {
            'symbol': 'mk8_cs1', 'offset': sym['mk8_cs1'], 'size': cs1_layout[1],
            'layout_symbol': 'mk8_cs1_layout', 'layout_offset': sym['mk8_cs1_layout'],
            'layout_word_count': len(cs1_layout), 'layout_words': list(cs1_layout),
            'magic': CS1_MAGIC, 'fields': cs1_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`',
        },
        'guards': {'min_r': 5, 'max_r': 8, 'first_index': 4, 'owner_count_offset': '0x1fa4',
                   'scene_vptr_main_offset': '0x1278940'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': 'returns to site + 4' if call == 'bl' else 'returns to the caller of the wrapper',
        } for site, symbol, call, original, text in C7S1_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in C7S1_BL_CALLS.items()},
        'helpers': ['mk8_c7s1_poll_high', 'mk8_c7s1_reset', 'mk8_c7s1_build', 'mk8_c7s1_tick',
                    'mk8_c7s1_focus', 'mk8_c7s1_cursor', 'mk8_c7s1_row', 'mk8_c7s1_phase_sync'],
        'dev_scaffold': {
            'symbol': 'mk8_c7s1_dev_off', 'offset': sym['mk8_c7s1_dev_off'], 'segment': 'bss',
            'on_value': 0,
            'note': 'TEST SCAFFOLD: 0 = an idle sidecar row is activated by the poll; write 1 to leave '
                    'activation to the sidecar status word being 3',
        },
        'not_done': ['pane enter/leave events (vt[0x58]) of 0x8BF908', 'profile table store',
                     'input-consumed mask 0x8CF5B0()+0x30', 'focus gain/loss notifications 0x8CAB28/0x8CAB38',
                     'pick (0x8C04B8, 0x8C0D9C, 0x8CAD28): S2'],
    }
    # C9: the input attach for the locals 4..R-1 and the pool-reset rebind, and their mk8_c9 telemetry block.
    manifest['c9'] = {
        'version': c9_layout[0],
        'counters': {
            'symbol': 'mk8_c9', 'offset': sym['mk8_c9'], 'size': c9_layout[1],
            'layout_symbol': 'mk8_c9_layout', 'layout_offset': sym['mk8_c9_layout'],
            'layout_word_count': len(c9_layout), 'layout_words': list(c9_layout),
            'magic': C9_MAGIC, 'fields': c9_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`',
        },
        'guards': {'min_r': 5, 'max_r': 8, 'first_index': 4, 'owner_count_offset': '0x1fa4',
                   'local_index_offset': '0x768', 'pad_offset': '0x760',
                   'scene_key': 'mk8_vld.scene_changes', 'scene_key_offset': vld_fields['scene_changes']['offset']},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': 'tail branch to 0x7de8f4 for local 0..3 or R outside 5..8' if call == 'bl'
                      else 'replays the displaced word and continues as the native does',
        } for site, symbol, call, original, text in C9_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in C9_BL_CALLS.items()},
                         **{symbol: f'0x{target:x}' for symbol, target in C9_RESUMES.items()}},
        'helpers': ['mk8_c9_assigned', 'mk8_c9_reset_extra'],
        'attach': {'vtable_slot': '0xa8', 'target_main_offset': '0xcbe7c', 'block_offset': '0x3d8',
                   'block_pad_offset': '0x530', 'pad_listener_count_offset': '0x170',
                   'dedupe': 'native 0xa89584 unlinks the block from its pad first; module key (ctrl, pad, scene)'},
        'reset': {'function_main_offset': '0x7d5e20', 'rebind_main_offset': '0x7de7f4',
                  'tail_exit': '0x7d5f44', 'ret_exit': '0x7d5f50', 'native_locals': [0, 1, 2, 3],
                  'extra_locals': 'min(R, [pool+0x50], 8) - 1 down from 4',
                  'rebind_assigned_symbol': 'mk8_c9_rebind_assigned',
                  'rebind_assigned_offset': sym['mk8_c9_rebind_assigned'],
                  'rebind_assigned_note': 'BSS, 0: a local whose [ctrl+0x78c] is not 0 or 1 keeps its pad; write 1 to rebind it'},
    }
    manifest['cs1']['lazy'] = {
        'note': 'C9/C11: the first poll or tick with 5 <= R <= 8 on the live grid creates the sidecar cursors of the '
                'character-select cursor page (cm_Page_Cursor, cm_L_BtnCursor_0N panes); the builder tail 0x49AC90 '
                'belongs to the kart-parts page (cm_L_KPSlotCursor_0N, kind 14) and only records itself',
        'trigger': 'the page 0x8cf73c returns has no complete sidecar entry for R (make_done_r < R), or is a newer instance; '
                   'an incomplete pass is retried after 30 evaluations, at most 8 times per instance',
        'off_switch': {'symbol': 'mk8_c7s1_lazy_off', 'offset': sym['mk8_c7s1_lazy_off'], 'segment': 'bss',
                       'on_value': 0, 'note': 'write 1 to switch the creation off'},
        'owner': '0x8cf73c (cm_Page_Cursor, registry kind 13); no fallback to the builder owner',
        'fields': ['lazy_calls', 'lazy_builds', 'lazy_skip_owner', 'lazy_skip_dup', 'lazy_skip_cursor0',
                   'lazy_owner', 'lazy_from_poll', 'lazy_from_tick', 'lazy_last_r', 'lazy_src_builder',
                   'lazy_owner_diff', 'find_owner', 'native_owner', 'owner_shape_ok', 'make_attempts',
                   'make_retry_skips', 'make_shape_fail', 'make_done_r', 'heap_used', 'heap_previous',
                   'heap_found', 'heap_skip_no_heap', 'page_heap', 'page_heap_front', 'page_heap_back',
                   'page_heap_size', 'parent_heap', 'heap_free_before', 'heap_free_after', 'heap_max_before',
                   'alloc_result', 'page_heap_vptr', 'parent_heap_vptr', 'page_heap_class', 'parent_heap_class',
                   'heap_class', 'heap_choice', 'heap_skip_no_room'],
        'heap': {
            'note': 'CX9: the page heap [page+0x98] is a FrameHeap trimmed to its used size by 0x7369BC (no free byte), so the '
                    'cursors are made in the first heap of its parent chain with room (heap_choice 2 = [page_heap+0x40])',
            'frame_heap_vtable_got': '0x130d2d8', 'exp_heap_vtable_got': '0x130d2a0',
            'need_largest_free_block': '0x4000', 'chain_max': 4,
        },
    }
    # C10: the un-suspend of the locals 4..7 after the native inverse, and its mk8_c10 telemetry block.
    manifest['c10'] = {
        'version': c10_layout[0],
        'counters': {
            'symbol': 'mk8_c10', 'offset': sym['mk8_c10'], 'size': c10_layout[1],
            'layout_symbol': 'mk8_c10_layout', 'layout_offset': sym['mk8_c10_layout'],
            'layout_word_count': len(c10_layout), 'layout_words': list(c10_layout),
            'magic': C10_MAGIC, 'fields': c10_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`',
            'note': 'calls: hook entries; cleared_mask bit k: local 4 + k had bit 3 cleared by the latest call; '
                    'cleared_count[k]: calls that cleared bit 3 of local 4 + k',
        },
        'guards': {'first_index': 4, 'max_locals': 8, 'locals_count_offset': '0x50', 'locals_array_offset': '0x58',
                   'flag_bit': 3, 'flag_offsets': ['0x270', '0x610'],
                   'note': 'no R gate: the F2 mirror sets the bit on the locals 4..R-1 only, so with R <= 4 nothing is written'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': 'the native inverse runs first as a call; the caller continues at 0x87b654 with the native x0',
        } for site, symbol, call, original, text in C10_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in C10_BL_CALLS.items()},
        'helpers': ['mk8_c10_unsuspend'],
        'inverse': {'function_main_offset': '0x7d6948', 'setter_main_offset': '0x7d68a4',
                    'caller_function_main_offset': '0x87b5d0', 'sole_caller_main_offset': '0x87b650',
                    'native_locals': [0, 1, 2, 3], 'extra_locals': '4 .. min([pool+0x50], 8) - 1',
                    'mirror': 'mk8_applet_mirror (F2) sets the same bit for the locals 4..R-1'},
    }
    # C12: the fifth 3D view. V1 stores the 3x2 cells into geometry entries 4..7 (hooks A and B, before the native rect
    # writer); V2.0 (hook C, after the native camera bind) gives layer 11 a copy of P4's camera. Telemetry block mk8_c12.
    manifest['c12'] = {
        'version': c12_layout[0],
        'counters': {
            'symbol': 'mk8_c12', 'offset': sym['mk8_c12'], 'size': c12_layout[1],
            'layout_symbol': 'mk8_c12_layout', 'layout_offset': sym['mk8_c12_layout'],
            'layout_word_count': len(c12_layout), 'layout_words': list(c12_layout),
            'magic': C12_MAGIC, 'fields': c12_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name c12 --out c12.bin, decode with tools/c12_decode.py',
            'note': 'calls[0..2]: hooks A, B, C; guard_fail[]: rlm, layout, root, humans (last_reason = 1 + index); '
                    'v1_applied/v1_entries: the geometry write and its words; v2_copies/v2_skip_map_null: the layer 11 '
                    'passes and the null-map skips; l11_ok/l11_fail(+mask): the layer 11 checks; vis_set/vis_hide and '
                    'act_set/act_clear: the 0x675834 and 0x6757d0 calls on layer 11; last_rect/last_a/aspect_bits: what '
                    'was written; d11, shown_d11, bdc_bits, d11_flags78 (bit 0 visible, bit 1 active); '
                    'owner_bind_calls/owner_bind_skips and d11_owner/d11_slot/owner_expected: V2.0b native owner attach; '
                    'V2c: count_calls/count_applied/count_skips[switch, humans unreadable, humans outside 5..6, reserved]/'
                    'count_last/count_humans/count_mode: the owner-count helper at the owner creation; owner_count_f0/'
                    'owner_records_f8/rec_link_390: what the owner allocated and the record of the layer 11 slot (expect '
                    'D11); v2_skip_slot/v2_last_slot: the V2.0 interlock refusals',
        },
        'switches': {
            'v1_off': {'symbol': 'mk8_c12_v1_off', 'offset': sym['mk8_c12_v1_off'], 'size': 4, 'segment': 'bss',
                       'default': 0, 'on_value': 0,
                       'note': 'V1 is ON at 0 (the 3x2 cells are stored before each native rect write); write 1 to '
                               'switch it off (the next layout event restores nothing: entries keep the last cells)'},
            'v2_on': {'symbol': 'mk8_c12_v2_on', 'offset': sym['mk8_c12_v2_on'], 'size': 4, 'segment': 'bss',
                      'default': 0, 'on_value': 1,
                      'note': 'V2.0 is OFF at 0; write 1 (one 4-byte guest write, in a live race) to show layer 11 with '
                              "P4's camera in the fifth cell; write 0 to hide it again (once)"},
            'v2_noactive': {'symbol': 'mk8_c12_v2_noactive', 'offset': sym['mk8_c12_v2_noactive'], 'size': 4,
                            'segment': 'bss', 'default': 0, 'on_value': 1,
                            'note': 'V2.0 also sets the layer active bit with 0x6757d0 at 0; write 1 to call only 0x675834'},
            'count_off': {'symbol': 'mk8_c12_count_off', 'offset': sym['mk8_c12_count_off'], 'size': 4, 'segment': 'bss',
                          'default': 0, 'on_value': 1,
                          'note': 'V2c is ON at 0 (the race render owner is created with the kind-0 human count when it is 5 '
                                  'or 6); write 1 to keep the native count of 4. Read when the race scene creates the owner '
                                  '(0x3c49c4), so it only takes effect if written before a race loads'},
        },
        'guards': {'kind0_humans': [5, 6], 'layout': 2, 'rlm_self_offset': '0x18', 'layout_offset': '0xbd8',
                   'bdc_offset': '0xbdc',
                   'human_chain': 'main+0x12fc388 -> [svar] -> +0x28 (P) -> +0x248 -> +0x10 (S) -> u32 +0x188 '
                                  '(0x7f7aa8, 0x87fce8)',
                   'layer_table': 'LT = [[main+0x12fb5e0]], array [LT+0x48], capacity u32 [LT+0x40]',
                   'layer11_checks': ['[D11+0x84] == 11', '[D11+0x68] == RLM+0x8f8', '[D11+0x70] == RLM+0x778'],
                   'note': 'with four humans (or any failed check) the helpers only count; nothing is written to the game'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': ('count: the stub replaces the literal `' + IM(0x3C49C4) + '` (the per-view record count of the race render owner, '
                       'stored at 0x3c49c8) and returns w8 = the kind-0 human count when it is 5 or 6 and mk8_c12_count_off '
                       '== 0, else the native 4; only w8 and the dead x0..x18 change, the caller continues at site + 4'
                       if symbol == 'mk8_hook_c12_count' else
                       'owner: native 0x3ccbe8 runs exactly once, then the guarded V2.0b helper; caller continues '
                       'at site + 4 with the native x0' if symbol == 'mk8_hook_c12_owner' else
                       'A/B: the geometry helper runs first, then the native as a call with x0..x7 as the caller left them; '
                       'C: the native runs first, then the frame helper (the V2c wrapper mk8_c12_v2c_frame, which calls '
                       'mk8_c12_frame unless it interlocks the V2.0 enable path); the caller continues at site + 4'
                       + (' with the native x0' if symbol == 'mk8_hook_c12_frame' else '')),
        } for site, symbol, call, original, text in C12_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in C12_BL_CALLS.items()},
        'helpers': ['mk8_c12_geometry', 'mk8_c12_frame', 'mk8_c12_owner_bind', 'mk8_c12_owner_count',
                    'mk8_c12_v2c_frame'],
        'frame_wrap': {
            'link_flag': '--wrap=mk8_c12_frame',
            'wrapper': 'mk8_c12_v2c_frame (= __wrap_mk8_c12_frame)', 'original': 'mk8_c12_frame (= __real_...)',
            'record': '0x3c46ec (unchanged, mk8_hook_c12_frame)',
            'note': 'the hook C stub calls the wrapper; V2.0 off, four humans or any other guard failure run the original '
                    'helper unchanged; with V2.0 on, the guard holding and layer 11 not bound the wrapper counts '
                    'v2_skip_slot and does not call the original (the layer is neither activated nor shown)',
        },
        'owner_count': {
            'hook_site': '0x3c49c4', 'original': f'{W(0x3C49C4):08x} ({I(0x3C49C4)})', 'store': f'0x3c49c8 {I(0x3C49C8)}',
            'function': '0x3c48e4 owner creation (one caller, 0x3c41a4); x19 = G (0x3c48fc), x21 = &mode (0x3c4908)',
            'count_returned': 'kind-0 human count when 5..6 and mk8_c12_count_off == 0, else 4',
            'owner_records': '[O+0xf0] count, [O+0xf8] array of 0x3e0-byte records; +0x390 of a record is its bound layer',
            'registration': '0x6bb8ac: the index already holding the layer, else the first index whose +0x390 is null, else -1',
            'interlock': '[D11+0x1020] == [G+0x298] != 0 and u8 [D11+0x1088] < u32 [owner+0xf0], G = [P+0x1a0]',
        },
        'geometry': {
            'table_offset': '0xa38', 'entry_size': 16, 'field_order': ['x0', 'y0', 'x1', 'y1'],
            'base': '1280x720, y up', 'verified_by': '0x3c9bc0 (entry 1 = (0, 0, W, H), entry 4 = (0, H/2, W/2, H)) and '
                                                     '0x3ccf24 (ldp x0,y0 / x1,y1 -> D+0x30, 0x34, 0x38, 0x3c)',
            'entries_written': {'4': [0, 360, 426.6667, 720], '5': [426.6667, 360, 853.3333, 720],
                                '6': [853.3333, 360, 1280, 720], '7': [0, 0, 426.6667, 360]},
            'entries_words': {'4': ['00000000', '43b40000', '43d55555', '44340000'],
                              '5': ['43d55555', '43b40000', '44555555', '44340000'],
                              '6': ['44555555', '43b40000', '44a00000', '44340000'],
                              '7': ['00000000', '00000000', '43d55555', '43b40000']},
            'fifth_cell': [426.6667, 0, 853.3333, 360], 'fifth_cell_words': ['43d55555', '00000000', '44555555', '43b40000'],
            'sixth_cell_race_cam': [853.3333, 0, 1280, 360],
            'aspect_at_bdc_1': '0x3f97b426 (1.185)',
        },
        'layer11': {
            'create': '0x3ca6a8..0x3ca6f0: 0x1090-byte object, LT id 11, [D+0x68] = RLM+0x8f8, [D+0x70] = RLM+0x778, '
                      '0x6757d0(D, 0) and 0x675834(D, 0): created inactive and hidden',
            'camera_copy': 'camera[3] = [RLM+0x970] data words +8..+0x58 -> RLM+0x8f8 (the vptr is never written); '
                           'RLM+0x898 is 3D Back (layer 0) and is not written',
            'region_copy': 'r3 = RLM+0x478 bytes +0x10..+0xbf -> r7 = RLM+0x778, then [r7+0xb0] = aspect, [r7+8] = 1',
            'maps': {'camera3': '[RLM+0x970]', 'projection3': '[RLM+0x990]', 'null': 'skip, layer left as it is'},
            'flags': {'active_setter': '0x6757d0 (bit 1 of [D+0x78])', 'visible_setter': '0x675834 (bit 0)',
                      'draw_predicate': '0x676688 (needs both bits); sole caller 0x6777d4',
                      'native_rehide': '0x3ccd98 (called after each rect writer at 0x3cbd60 and 0x3cc604) sets both '
                                       'bits of the layers in [RLM+0x160] to [RLM+0xbe9] != 0; the frame helper '
                                       'reasserts them while V2.0 is on'},
            'owner_bind': {'hook_site': '0x3c6bbc', 'displaced_native': '0x3ccbe8', 'extra_binder': '0x3ccd18',
                           'owner_argument': 'G+0x298 (x1 at the hook)', 'owner_offset': '0x1020',
                           'slot_offset': '0x1088', 'dedupe': 'call the binder only while [D11+0x1020] == 0'},
            'bounds_a': {
                'object': 'D+0x48 (0x694558 passes it to 0x62e790); payload D+0x50 x0, +0x54 y0, +0x58 x1, +0x5c y1, '
                          '+0x60 rotation code',
                'native_derivation': '0x6758e4 (layer update, manager loop 0x677664..0x677688 for layers with [D+0x78] '
                                     'bit 1) at 0x6765ac..0x6765c8: A = the rect D+0x30..0x3c, [D+0x60] = [D+0x40]; '
                                     'a scaled variant at 0x6765d4..0x676634 when [D+0x7e] != 0',
                'this_module': 'writes A the same way (plain copy) right after the rect when [D+0x7e] == 0, else counts '
                               'a_skip_mode; the native update recomputes the same values once the layer is active',
            },
        },
    }
    # S2: P5 picks and confirms its own character natively. Twelve records (the getter reroutes, the IsSelected answer, the
    # guards of 0x4BBBAC, the wrap of the poll wrapper and the entry of the cursor update) plus the link-time wrap of the C6
    # ready hook. Telemetry block mk8_s2.
    manifest['s2'] = {
        'version': s2_layout[0],
        'counters': {
            'symbol': 'mk8_s2', 'offset': sym['mk8_s2'], 'size': s2_layout[1],
            'layout_symbol': 'mk8_s2_layout', 'layout_offset': sym['mk8_s2_layout'],
            'layout_word_count': len(s2_layout), 'layout_words': list(s2_layout),
            'magic': S2_MAGIC, 'fields': s2_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name s2 --out s2.bin, decode with tools/s2_decode.py',
            'note': 'index k of the [4] arrays is player 4 + k (local 4 = P5). ev_hist[mode][player] counts the events that reach the '
                    'tap at 0x4BBC7C (mode 0 enter, 1 leave, 2 decide); emit_enter/emit_leave/emit_first: the hover events this '
                    'module sent; hk_desc_calls/hk_bits_or/hk_bits_last: Hotkey::Update reroutes and the trigger bits it tests; '
                    'hk_isel_calls/hk_isel_true: IsSelected answers; push_calls/push_skipped, guard_skip_420274, guard_skip_13d: the '
                    'guards; pick_char: [cell + 0x3CC] of the latest enter; status_after/bit1a8_after: sidecar status word and '
                    'bit p of [scene + 0x1A8] after the latest poll wrapper; st_calls/st_hist/st_aux/st_case5_state/st_14a704/'
                    'st_page_missing: the S2b status step; ready_mask, humans_ready_frames, native_ready, scaffold_fallbacks, '
                    'fb_skip_master: the ready hook; tick_native_calls/tick_native_skipped: the cursor-update entry; unhide_*: the '
                    'sidecar cursors shown again. Version 2 (S2-D, appended at 0x470, nothing moved): gate_calls/gate_serve: entries of '
                    'the 0x8c4660 gate helper and those it served (5 <= R <= 8, a cell pane of the M4 scene); gate_true[k]: served '
                    'gate(4 + k) evaluations that were true; hi_updates[k]: Hotkey::Update(hk, 4 + k) caused by the gate (k >= 1 '
                    'called by the helper, k = 0 released by its true answer); lock_calls[k]: decide row locks served from the sidecar '
                    'row of player 4 + k; lock_native: locks of p >= 4 left to the native 0x8c04b8; top_is_m4_false: served reroutes '
                    'for which the old gate (the M4 scene is the top page of the registry list) would have said no',
        },
        'switches': {
            'off': {'symbol': 'mk8_s2_off', 'offset': sym['mk8_s2_off'], 'size': 4, 'segment': 'bss', 'default': 0, 'on_value': 0,
                    'note': '0 = S2 on; write 1 to switch every S2 path off (the earlier behaviour, the C6 scaffold acting at once)'},
            'emit_off': {'symbol': 'mk8_s2_emit_off', 'offset': sym['mk8_s2_emit_off'], 'size': 4, 'segment': 'bss', 'default': 0,
                         'on_value': 0, 'note': '0 = hover events on; write 1 to send none (emit_skip counts the changes)'},
            'tick_native_off': {'symbol': 'mk8_s2_tick_native_off', 'offset': sym['mk8_s2_tick_native_off'], 'size': 4,
                                'segment': 'bss', 'default': 0, 'on_value': 0,
                                'note': '0 = the native cursor update 0x8C074C runs for p >= 4 as before; write 1 to skip that call '
                                        '(the module tick keeps its state)'},
            'master': {'symbol': 'mk8_dev_autoready', 'offset': sym['mk8_dev_autoready'], 'segment': 'data', 'default': 1,
                       'note': 'unchanged C6 master switch: 0 = no scaffold and no timed fallback either'},
        },
        'guards': {'min_r': 5, 'max_r': 8, 'first_index': 4, 'owner_count_offset': '0x1fa4',
                   'scene_vptr_main_offset': '0x1278940',
                   'trigger_sites': 'S2-D: the own scene of the trigger is the M4 scene ([obj + 0x10], else [[obj + 0x18] + 0x20]; for '
                                    'IsSelected [pane + 0x20]); before S2-D the M4 scene had to be the top of the registry scene stack '
                                    '([registry + 0xB50] count, [+ 0xB58] array), which it never is in character select (kept as '
                                    'top_is_m4_false)',
                   'handler_sites': 'x20 (the scene of 0x4BBBAC) is the M4 scene',
                   'cs1_offsets': {name: f'0x{offset:x}' for name, offset in S2_CS1_OFFSETS.items()},
                   'note': 'index 0..3, R <= 4, another scene or mk8_s2_off = 1: the native path'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': 'entry of 0x8c074c: p < 4 replays the displaced word and resumes at 0x8c0750; p >= 4 may return at once '
                      '(mk8_s2_tick_native_off)' if call == 'b'
                      else 'S2-D gate: R outside 5..8, S2 off, another pane class or scene tail-branch to the native 0x8be5e4 with '
                           'x0, w1 and x30 as the caller left them; served, the stub returns the gate in w0 (bit 0) to the `tbz` at '
                           '0x8c4664 after calling Hotkey::Update(hk, p) for p = 5..R-1 whose gate is true'
                      if symbol == 'mk8_hook_s2d_gate' else
                      'S2-D lock: p outside 4..7, R outside 5..8, S2 off or another scene tail-branch to the native 0x8c04b8 with '
                      'x0, w1 and x30 as the caller left them; served, the sidecar row is locked and the stub returns to 0x435a88 '
                      '(x0..x18 dead there; x19 and x20 are kept)'
                      if symbol == 'mk8_hook_s2d_lock' else
                      'BL-for-BL: p outside 4..7 (or R <= 4, or a failed gate) tail-branches to the native with x30 untouched',
        } for site, symbol, call, original, text in S2_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in S2_BL_CALLS.items()},
                         **{symbol: f'0x{target:x}' for symbol, target in S2_RESUMES.items()}},
        'helpers': ['mk8_s2_desc', 'mk8_s2_desc_ev', 'mk8_s2_isel', 'mk8_s2_push', 'mk8_s2_guard', 'mk8_s2_curtick',
                    'mk8_s2_post_poll', 'mk8_hi_status_step', 'mk8_s2_ready_bound', 'mk8_s2d_gate', 'mk8_s2d_lock',
                    'mk8_c7s1_lock'],
        'refused': {'site': f'0x{S2_REFUSED_SITE[0]:x}', 'symbol': S2_REFUSED_SITE[1], 'native': f'0x{S2_REFUSED_SITE[2]:x}',
                    'serves': 'S2 on, 4 <= p < R, 5 <= R <= 8, the M4 scene: the module row and its cell are unlocked instead of row 0',
                    'notice_pad_checks': {f'0x{site:x}': 'mk8_extended_get_handle' for site in NOTICE_PAD_SITES}},
        'decide': {
            'gate': {'site': '0x8c4660', 'function': 'Hotkey::UpdateAll 0x8c454c (vt[0x20] of the Hotkey at cell + 0xd8)',
                     'native': '0x8be5e4(pane, 4): [pane + 0x78], bit 31 and bit p of [pane + 0x58], then 0x8cab48([pane + 0x20], p); '
                               'the cell panes are built with the mask 0x8000000f (0x8bdde8), so p = 4 is false and p = 5..7 is not '
                               'dispatched at all',
                     'serves': 'S2 on, 5 <= R <= 8, [pane] == main + 0x12688e8 (the M4 cell pane part), [pane + 0x20] is the M4 scene',
                     'then': 'Hotkey::Update 0x8c4688(hk, p) for p = 5..R-1 when gate(p); the answer is gate(4); the native tail '
                             '0x8c4678 then runs Update(hk, 4)',
                     'gate_p': 'u8 [pane + 0x78] and bit 31 of [pane + 0x58] and bit (p & 3) of [pane + 0x58] and '
                               '0x8cab48([pane + 0x20], p)',
                     'live_after_site': 'x19 (the Hotkey), x29, x30 and sp only'},
            'lock': {'site': '0x435a84', 'function': 'Cell::Decide 0x435a34 (x0 = [cell + 0x90], w1 = [event + 0x2c], x20 = the cell)',
                     'native': '0x8c04b8(mgr, p) clamps p >= 4 to row 0 (0x8c04e0 ' + I(0x8C04E0) + '; csel) and would lock the row of player 1',
                     'serves': 'S2 on, 4 <= p <= 7, 5 <= R <= 8, [cell + 0x50] is the M4 scene; mk8_c7s1_lock(mgr, p) on the sidecar '
                               'row: state 4 or 5 with a valid cursor plays 0x442df0(cursor, 1) and 0x4431b4(cursor); state = 6 if it '
                               'was 5, else 7; an idle row or a manager without sidecar rows is left alone',
                     'live_after_site': 'x19, x20, x29, x30 and sp only'},
            'reroute_gate': 'mk8_s2_desc: [obj + 0x10], else [[obj + 0x18] + 0x20]; mk8_s2_isel: [pane + 0x20]; both need the M4 scene '
                            'vptr, 5 <= R <= 8 and p < R',
        },
        'ready_wrap': {
            'link_flag': '--wrap=mk8_autoready_bound',
            'wrapper': 'mk8_s2_ready_bound (= __wrap_mk8_autoready_bound)', 'original': 'mk8_autoready_bound (= __real_...)',
            'record': '0x4ba6b0 (unchanged, mk8_hook_ready_bound)',
            'note': 'the C6 stub calls the wrapper; with S2 off, R outside 5..8 or another scene it is the C6 function unchanged; '
                    'otherwise mk8_hi_status_step runs, the timed fallback is decided, and the C6 function runs with '
                    'mk8_dev_autoready held at 0 (put back right after)',
        },
        'status_step': {'cases': {'4': '-> 1 when 0x14a704(p)', '5': '-> 6, aux 0, 0x14b27c(p) when [page(0x88 + k) + 0x120] <= 2 or >= 8',
                                  '6': 'aux < 10: aux + 1; else 7'},
                        'slots': 'scene + 0xa28 + 8k (status), +4 (aux)', 'gates': 'M4 scene, 5 <= R <= 8, [scene + 0x120] in {4, 6}'},
        'fallback': {'frames': 600, 'condition': 'players 1..4 all at status 7 for 600 ready hooks and the slot not at 7',
                     'writes': 'mk8_extra_selection[0..4][k] from mk8_autoready_pick[k], aux 0, status 7 (as the C6 scaffold)'},
    }
    # C12 V2.1: the view directors Z of the race camera director M. The M init gets six (0xCEE50), the ctx record flipper
    # 0x7F843C ignores k >= 5, and the frame helper (last link of the frame-hook chain) makes Z_5 the race cam once per M and
    # feeds layer 11's camera, record 4's LOD scale and the E1 bisect. Telemetry block mk8_v21.
    manifest['v21'] = {
        'version': v21_layout[0],
        'counters': {
            'symbol': 'mk8_v21', 'offset': sym['mk8_v21'], 'size': v21_layout[1],
            'layout_symbol': 'mk8_v21_layout', 'layout_offset': sym['mk8_v21_layout'],
            'layout_word_count': len(v21_layout), 'layout_words': list(v21_layout),
            'magic': V21_MAGIC, 'fields': v21_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name v21 --out v21.bin, decode with tools/v21_decode.py',
            'zcount_skip_reasons': ['switch', 'humans_unreadable', 'humans_out_of_range', 'reserved'],
            'frame_skip_reasons': ['off', 'rlm', 'layout', 'root', 'humans', 'chain', 'shape', 'count', 'z', 'reserved'],
            'chain_fail_links': ['r20', 'x', 'x_flag', 'y', 'm', 'm_vptr', 'reserved6', 'reserved7'],
            'lod_skip_reasons': ['g', 'g_rlm', 'owner', 'records'],
            'z_fail_bits': {'z4_pointer': 0x01, 'z4_vptr': 0x02, 'z4_index': 0x04, 'z5_pointer': 0x08, 'z5_vptr': 0x10,
                            'z5_index': 0x20},
            'note': 'zcount_*: the M init count hook (0xcee50): calls, applied (returned 6), skips[switch, humans unreadable, '
                    'humans outside 5..6, reserved], M and its vptr, the human count read, the last count; ctxflip_*: written by '
                    'the 0x7f843c stub itself: entries by k (0..7, above in ctxflip_other), the k >= 5 entries that returned '
                    'without writing, the latest k and caller; frame_*: the frame helper: calls, frames with work, '
                    'v20_pass_frames (V2.0 made its pass), skips by reason, chain_fail by link, the roots X, Y, M (vptr, count, '
                    'capacity, data) and Z_4/Z_5; z_*: per-frame samples of Z_4 ([0]) and Z_5 ([1]): +0x08 k, +0xe8 mode, +0xf0 '
                    'target racer, +0xf4 spectator, +0xf5 cut, the nine camera words at +0x68..+0x8b and how often they '
                    'changed; spec_*: the 0x7e5320(M, 5) call (once per M); cam_*: layer 11 camera source; lod_*: record 4 LOD '
                    'scale; nv_*: bisect E1',
        },
        'switches': {
            'on': {'symbol': 'mk8_v21_on', 'offset': sym['mk8_v21_on'], 'size': 4, 'segment': 'bss', 'default': 0,
                   'on_value': 1, 'values': [0, 1],
                   'note': 'V2.1 is OFF at 0: every hook is native (the M init gets 4, 0x7f843c below 5 is the native, the frame '
                           'helper only counts). Write 1 BEFORE a race loads: the M init reads it once per race'},
            'src': {'symbol': 'mk8_v21_src', 'offset': sym['mk8_v21_src'], 'size': 4, 'segment': 'bss', 'default': 0,
                    'on_value': 1, 'values': [0, 1, 2],
                    'note': "layer 11's camera: 0 = V2.0's copy of P4 (unchanged), 1 = Z_4 (P5's chase camera), 2 = Z_5 (the "
                            'race cam); copied only on frames V2.0 made its pass and only when the two camera vptrs agree'},
            'novisible': {'symbol': 'mk8_v21_novisible', 'offset': sym['mk8_v21_novisible'], 'size': 4, 'segment': 'bss',
                          'default': 0, 'on_value': 1, 'values': [0, 1],
                          'note': 'bisect E1: 1 = when V2.0 made its pass this frame and layer 11 is visible, 0x675834(D11, 0) '
                                  'hides it again at once, so only the active bit remains'},
        },
        'guards': {'kind0_humans_count_hook': [5, 6], 'kind0_humans_frame': 5, 'layout': 2,
                   'm_count_min': 6, 'm_cap_max': 16,
                   'human_chain': 'main+0x12fc388 -> [svar] (R) -> +0x28 (P) -> +0x248 -> +0x10 (S) -> u32 +0x188',
                   'director_chain': 'R -> +0x20 -> +8 (X; u8 [X+0x180] bit 2, 0x7f7ac0) -> +0x1b0 (Y) -> +0x228 (M); '
                                     '0x87cfac..0x87d0d4 reach 0x7e5320(M, 3) the same way',
                   'm_vptr_main_offset': '0x11b8db0', 'z_vptr_main_offset': '0x11b8d50',
                   'note': 'with mk8_v21_on = 0, four humans or any failed check nothing is written to the game'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': ('the BL returns to 0xcee54 with w1 = mk8_v21_zcount(M): 6 with mk8_v21_on and 5..6 kind-0 humans, else '
                       'the native 4; x0, x2..x29, sp and NZCV as the caller left them (x30, dead there, = 0xcee54)'
                       if call == 'bl' else
                       'k = w1 >= 5 (unsigned): returns to the caller without writing (x0..x30, sp, NZCV unchanged); k < 5: '
                       'the displaced `' + I(0x7F843C) + '`, then 0x7f8440 with every register and NZCV as at the entry'),
        } for site, symbol, call, original, text in V21_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in V21_RESUMES.items()},
                         'race_cam': '0x7e5320', 'visible': '0x675834'},
        'helpers': ['mk8_v21_zcount', 'mk8_v21_frame'],
        'frame_chain': {
            'record': '0x3c46ec (unchanged, mk8_hook_c12_frame) -> mk8_c12_v2c_frame (V2c interlock, --wrap=mk8_c12_frame) -> '
                      'mk8_v21_frame -> mk8_c12_frame (V2.0, as __real_mk8_c12_frame), then the V2.1 work',
            'build_step': "llvm-objcopy --redefine-sym __real_mk8_c12_frame=mk8_v21_frame c12_v2c.o (the interlock's one "
                          'reference to the V2.0 helper, its tail call)',
            'note': 'a frame the V2c interlock refuses reaches neither V2.0 nor V2.1',
        },
        'work': {
            'a': 'once per M (spec_m; the M init hook clears it): 0x7e5320(M, 5), Z_5 spectator + leader; Z_4 target recorded',
            'b': 'mk8_v21_src 1/2 and V2.0 passed this frame: [Z+0x20] words +8..+0x58 -> RLM+0x8f8 if [[Z+0x20]] == [RLM+0x8f8]',
            'c': 'owner [G+0x298] (G = [P+0x1a0], [G+0x420] == RLM) with >= 5 records: u32 [rec3+0x3a8] -> [rec4+0x3a8]',
            'd': 'mk8_v21_novisible and V2.0 passed this frame: 0x675834(D11, 0) when bit 0 of [D11+0x78] is set',
            'never_called': '0x7e528c (setViewTarget; it clamps k >= 5 to ctx record 0 at 0x7e52e0)',
        },
    }
    # CS2: the 5..8 player character select as on Switch 2 (layout, child count and mask, L_Name toggle, no L_CameraPlay for
    # 6pl/8pl). Telemetry block mk8_cs2.
    manifest['cs2'] = {
        'version': cs2_layout[0],
        'counters': {
            'symbol': 'mk8_cs2', 'offset': sym['mk8_cs2'], 'size': cs2_layout[1],
            'layout_symbol': 'mk8_cs2_layout', 'layout_offset': sym['mk8_cs2_layout'],
            'layout_word_count': len(cs2_layout), 'layout_words': list(cs2_layout),
            'magic': CS2_MAGIC, 'fields': cs2_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name cs2 --out cs2.bin, decode with tools/cs2_decode.py',
            'pick_layouts': ['native', '6pl', '8pl'],
            'note': 'pick_*: the layout-name picker 0x4be6e8 (calls, answers by layout, the latest scene id, R and answer); '
                    'count_*: the Multi child count 0x4be8ec (N = 4, 6 or 8; widened = 6 or 8); mask_*: the child mask '
                    '0x4bed74; name_*: the L_Name toggle 0x4bebc0 (toggles = N > 4 calls that alternated 1.0/0 over all N '
                    'children, sets = 0x8bd8d8 calls, misses = children skipped); camera_*: the L_CameraPlay guard 0x4bece4 '
                    '(skips = N > 4); cursor_frame: the BtnCursor colour frame of slots 0..7 (1..4, 7..10); last_r: R at '
                    'the latest helper call; layout_mismatch: count calls whose N disagreed with the latest picker answer',
        },
        'guards': {'r': '[mk8_global_owner + 0x1fa4]', 'native': 'R <= 4, no owner or R > 8', 'layout_6pl': [5, 6],
                   'layout_8pl': [7, 8], 'scene_multi': '0x16', 'children': {'6pl': 6, '8pl': 8, 'native': 4},
                   'pane': 'mn_CharaKartSlct_Multi (unchanged; the part pane of all three Multi layouts)'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol, 'helper': CS2_HELPERS[symbol],
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
        } for site, symbol, call, original, text in CS2_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in CS2_RESUMES.items()}, 'set_frame': '0x8bd8d8'},
        'helpers': [*CS2_HELPERS.values(), 'mk8_cs2_name_call'],
        'cursor_frames': {'slots_0_3': [1, 2, 3, 4], 'slots_4_7': [7, 8, 9, 10],
                          'note': 'the C7-S1 sidecar cursors (slots 4..7) call 0x442b34(cursor, slot + 3), as the Switch 2 '
                                  'builder 0x53ef80 does'},
        'replaces': {'0xeeb550': 'Multi -> 8pl (dropped)', '0x4be8ec': 'mov w20, #8 (now the count hook)',
                     '0x4bed74': 'orr w8, w8, #0xff (now the mask hook)'},
    }
    # C12 V2.2: race cameras for five and six humans. Race state 1 (0x87CF9C) gives Z_4 racer 4 and makes Z_5 the race cam
    # (five humans) or gives it racer 5 (six); the frame helper keeps Z_4 off -1, copies the LOD scale to records 4..count-1,
    # suppresses V2.1's early race cam and samples the crash diagnostic. Telemetry block mk8_v22.
    manifest['v22'] = {
        'version': v22_layout[0],
        'counters': {
            'symbol': 'mk8_v22', 'offset': sym['mk8_v22'], 'size': v22_layout[1],
            'layout_symbol': 'mk8_v22_layout', 'layout_offset': sym['mk8_v22_layout'],
            'layout_word_count': len(v22_layout), 'layout_words': list(v22_layout),
            'magic': V22_MAGIC, 'fields': v22_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name v22 --out v22.bin, decode with tools/v22_decode.py',
            'race_skip_reasons': ['off', 'range', 'root', 'chain', 'shape', 'count', 'z', 'reserved'],
            'frame_skip_reasons': ['off', 'rlm', 'root', 'humans', 'chain', 'shape', 'count', 'z'],
            'lod_skip_reasons': ['g', 'g_rlm', 'owner', 'records'],
            'diag_fail_links': ['g', 'owner', 'factory', 'reserved'],
            'z_fail_bits': {'z4_pointer': 0x01, 'z4_vptr': 0x02, 'z4_index': 0x04, 'z5_pointer': 0x08, 'z5_vptr': 0x10,
                            'z5_index': 0x20},
            'note': 'race_*: the race-state hook 0x87cf9c (calls, calls by human count w8 0..6 and 7+, applied, skips by '
                    'reason, the latest n, M, its count and the Z check bits); z4_writes / z5_writes / spec_calls: what it '
                    'wrote; frame_*: the frame helper (calls, frames with work, skips by reason, the latest kind-0 human count); '
                    'retargets: frames that found Z_4 at -1 and wrote 4 back; v21_spec_suppressed: frames that set V2.1\'s '
                    'spec_m to a new M; lod_*: records 4..count-1 given record 3\'s LOD scale; z_*: the latest Z_4 ([0]) and Z_5 '
                    '([1]) target, spectator and cut bytes; diag_*: read-only while mk8_c12_v2_on == 1: the race render owner '
                    '[G+0x298], its record count [owner+0xf0] (and the largest seen), the model factory [owner+0x5660] and its '
                    'view byte [factory+0x9a] (0xffffffff: unreachable) and how often that byte changed',
        },
        'switches': {
            'on': {'symbol': 'mk8_v22_on', 'offset': sym['mk8_v22_on'], 'size': 4, 'segment': 'bss', 'default': 0,
                   'on_value': 1, 'values': [0, 1],
                   'note': 'V2.2 is OFF at 0: the race hook only counts and the frame chain is V2.1\'s. Needs mk8_v21_on = 1 '
                           'too (the six view directors come from V2.1\'s M init hook); write both before a race loads'},
        },
        'guards': {'race_humans': [5, 6], 'frame_kind0_humans': [5, 6], 'm_count_min': 6, 'm_cap_max': 16,
                   'lod_records': [5, 16],
                   'race_count': 'w8 = [x0 + 0x184] at 0x87cf98 (x0 = 0x87fcd0())',
                   'director_chain': 'main+0x12fc388 -> [svar] (R) -> +0x20 -> +8 (X; u8 [X+0x180] bit 2) -> +0x1b0 (Y) -> '
                                     '+0x228 (M)',
                   'm_vptr_main_offset': '0x11b8db0', 'z_vptr_main_offset': '0x11b8d50',
                   'note': 'with mk8_v22_on = 0, any count but 5..6 or any failed check the hook writes nothing to the game'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'resume': 'the BL returns to 0x87cfa0 with the flags of `' + I(0x87CF9C) + '` and x0..x29, sp as the caller left them '
                      '(x30, dead there, = 0x87cfa0); the native b.ne decides as before',
        } for site, symbol, call, original, text in V22_SITES],
        'native_calls': {'race_cam': '0x7e5320'},
        'helpers': ['mk8_v22_race', 'mk8_v22_frame'],
        'frame_chain': {
            'record': '0x3c46ec (unchanged, mk8_hook_c12_frame) -> mk8_c12_v2c_frame (V2c interlock, --wrap=mk8_c12_frame) -> '
                      'mk8_v22_frame -> mk8_v21_frame -> mk8_c12_frame (V2.0, as __real_mk8_c12_frame) and the V2.1 work, '
                      'then the V2.2 work',
            'build_step': "llvm-objcopy --redefine-sym __real_mk8_c12_frame=mk8_v22_frame c12_v2c.o (was mk8_v21_frame)",
        },
        'work': {
            'race': 'mk8_v22_on, w8 5..6, M with >= 6 directors, Z_4/Z_5 checks: [Z_4+0xf0] = 4, [Z_4+0xf5] = 1; w8 5: '
                    '0x7e5320(M, 5); w8 6: [Z_5+0xf0] = 5, [Z_5+0xf5] = 1',
            'frame': 'mk8_v22_on: mk8_v21.spec_m = M before V2.1 runs (no early race cam); 5..6 kind-0 humans, >= 6 directors: '
                     '[Z_4+0xf0] == -1 -> 4 (and +0xf5 = 1); records 4..count-1 [rec+0x3a8] = [rec3+0x3a8]',
            'diag': 'mk8_c12_v2_on == 1: reads only',
            'never_written': '0x3c4914',
        },
    }
    # P8: the player table extended for players 6..8 (entries 5..7 of the scene's player table). Telemetry block mk8_p8.
    manifest['p8'] = {
        'version': p8_layout[0],
        'counters': {
            'symbol': 'mk8_p8', 'offset': sym['mk8_p8'], 'size': p8_layout[1],
            'layout_symbol': 'mk8_p8_layout', 'layout_offset': sym['mk8_p8_layout'],
            'layout_word_count': len(p8_layout), 'layout_words': list(p8_layout),
            'magic': P8_MAGIC, 'fields': p8_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name p8 --out p8.bin, decode with tools/p8_decode.py',
            'gate_skip_reasons': ['no_owner', 'index_ge_r', 'r_above_8', 'reserved'],
            'fail_codes': {'1': 'count is not the index or no entry array', '3': 'no manager (0x8bd358)',
                           '6': 'no heap at table+0xd0', '7': 'heap span is not the KartWork span',
                           '8': 'no view descriptor (table put back)', '9': 'view object allocation failed',
                           '10': 'null table'},
            'note': 'hist: entries of 0x13d234 by w1 (0..7, [8] any other value); ext_calls / ext_ok / ext_fail: helper calls '
                    'and answers by index 4..7 ([index - 4]; index 4 is guest.c mk8_extend_player_table, unchanged, whose own '
                    'telemetry is mk8_m5a); built / already / fail_reason / stage / entry / view_object: mk8_p8_extend for '
                    '5..7; slot_before / slot_after: [manager+0x2d8+4*index] around its write; update_object: the racer object '
                    'given to 0x8a284c; gate_skips: calls refused before the table was touched; last_r, last_index, '
                    'last_count: the latest call',
        },
        'guards': {'r': '[mk8_global_owner + 0x1fa4]', 'index_4': 'mk8_extend_player_table (unchanged, ungated as before)',
                   'index_5_7': 'index < R <= 8, table count == index (entries in order)',
                   'native': 'w1 outside 4..7 (four players): the displaced word and 0x13d238 only'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
            'replaces': 'mk8_hook_player_table (hooks.S; the record used to branch there, the stub stays unreached)',
        } for site, symbol, call, original, text in P8_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in P8_RESUMES.items()},
                         'get_manager': '0x8bd358', 'prepare': '0x8948bc', 'entry_ctor': '0x16e1ec', 'entry_init': '0x16c838',
                         'enable': '0x119af4', 'swap_allocator': '0x61a634', 'allocate': '0x60afec', 'view_ctor': '0x14186c',
                         'update': '0x8a284c'},
        'helpers': ['mk8_extend_player_table', 'mk8_p8_extend'],
        'per_index': {'prepare': '0x8948bc(manager, index): waits for bit 4 << index of [manager+0x5040]',
                      'slot': '[manager + 0x2d8 + 4 * index] = index (int[12], -1 = inactive; index 4 is manager+0x2e8)',
                      'update': '0x8a284c([manager + 0xf8 + 8 * index], manager + 0x4d1c + 0x1c * index)',
                      'count': 'table+0xc0: index -> index + 1', 'view_object': 'table + 0x50 + 8 * index',
                      'entries': 'module vector p8_vector[8] (earlier entries copied), entry p8_entries[index - 5]'},
    }
    # CS2-G: no null L_Name pane handed to native code for players 5..8 (the per-player name setter 0x4B4248). Telemetry block
    # mk8_cs2g.
    manifest['cs2g'] = {
        'version': cs2g_layout[0],
        'counters': {
            'symbol': 'mk8_cs2g', 'offset': sym['mk8_cs2g'], 'size': cs2g_layout[1],
            'layout_symbol': 'mk8_cs2g_layout', 'layout_offset': sym['mk8_cs2g_layout'],
            'layout_word_count': len(cs2g_layout), 'layout_words': list(cs2g_layout),
            'magic': CS2G_MAGIC, 'fields': cs2g_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name cs2g --out cs2g.bin, decode with '
                    'tools/cs2_decode.py --section cs2g',
            'skip_reasons': {'0': 'ran (the page has L_Name child p)', '1': 'scene or page [scene+0x728] unusable',
                             '2': '[page+0x1e8] <= p (no child p: the four-child Multi layout)',
                             '3': 'array [page+0x1f0] or its entry p null or unusable'},
            'note': 'calls: entries of 0x4b4248 with p >= 4 (p < 4 never reaches the helper); native: of those, run natively; '
                    'skips: skipped by p - 4; skip_wild: skipped with p >= 8; last_*: the latest guarded call (last_r = '
                    '[mk8_global_owner + 0x1fa4], last_count = [page + 0x1e8] or 0xffffffff, last_sel = *sel, the case)',
        },
        'guards': {'p_lt_4': 'the displaced word and 0x4b424c only (four players: nothing is read or counted)',
                   'p_ge_4': 'native only when [scene+0x728] is usable, p < [page+0x1e8] and [[page+0x1f0]+8p] is usable; '
                             'otherwise the setter returns at once'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
        } for site, symbol, call, original, text in CS2G_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in CS2G_RESUMES.items()},
        'helpers': ['mk8_cs2g_lname'],
    }
    # SCM: the 5..8 player character-select scenes registered, initialised and selected as on Switch 2. Telemetry block mk8_scm.
    manifest['scm'] = {
        'version': scm_layout[0],
        'counters': {
            'symbol': 'mk8_scm', 'offset': sym['mk8_scm'], 'size': scm_layout[1],
            'layout_symbol': 'mk8_scm_layout', 'layout_offset': sym['mk8_scm_layout'],
            'layout_word_count': len(scm_layout), 'layout_words': list(scm_layout),
            'magic': SCM_MAGIC, 'fields': scm_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name scm --out scm.bin',
            'scenes': ['lyt6 0x8c', 'lyt8 0x8d', 'chara6 0x8e', 'chara8 0x8f', 'parts6 0x90', 'parts8 0x91'],
            'selector_sites': ['0x4b0f38', '0x4cba08', '0x4cbb6c', '0x4ccc5c', '0x495bd0', '0x4b89c0', '0x4cdec4'],
            'range_sites': [f'0x{site:x}' for site, symbol, *_ in SCM_SITES if 'range' in symbol or 'lyt_self' in symbol],
            'answers': ['native', 'm6', 'm8'],
            'note': 'reg_*: the registration hooks (ok_mask bit k = the registry holds id 0x8c + k); obj: the six scenes; '
                    'n_set: N the factories wrote (chara6, chara8, parts6, parts8); vt_*: the PartsM4 vtable copy (init slot '
                    '+0x248 = mk8_scm_parts_init); init_*: what the PartsM6/M8 init stored at +0x3a8/+0x3b0/+0x3b8; '
                    'lyt_id_calls: the CharaM4 init Lyt id by answer; sel_*: selector calls, answers rewritten to an M6/M8 id '
                    'and the latest answer per site; range_*: id-range reads and those that saw an M6/M8 id; cs2_*: the '
                    'wrapped CS2 picker/count by answer',
        },
        'ids': {'lyt6': 0x8C, 'lyt8': 0x8D, 'chara6': 0x8E, 'chara8': 0x8F, 'parts6': 0x90, 'parts8': 0x91},
        'sizes': {'chara': 0xB88, 'parts': 0x4C0, 'lyt': 0x200, 'parts_vtable_words': SCM_PARTS_VT_WORDS},
        'switches': {
            'n_native': {'symbol': 'mk8_scm_n_native', 'offset': sym['mk8_scm_n_native'], 'size': 4, 'segment': 'bss',
                         'default': 0, 'on_value': 1,
                         'note': '1: the factories (when poked before boot) and every rewritten selector answer write N = 4 '
                                 'into the Chara/Parts M6/M8 object; 0: N = 6 / 8 as on Switch 2'},
        },
        'guards': {'r': '[mk8_global_owner + 0x1fa4]', 'native': 'R <= 4, no owner or R > 8 (and an unregistered object)',
                   'm6': [5, 6], 'm8': [7, 8]},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
        } for site, symbol, call, original, text in SCM_SITES],
        'retired': [{'main_offset': f'0x{site:x}', 'symbol': symbol, 'original_bytes': original.to_bytes(4, 'little').hex(),
                     'original_instruction': text, 'note': 'N = R in the CharaM4 constructor; the M6/M8 factories set N'}
                    for site, (symbol, original, text) in SCM_RETIRED.items()],
        'repointed': {'0x404c04': {'was': 'mk8_hook_register_extra_chara', 'now': 'mk8_hook_scm_reg_a'}},
        'wrapped': {'mk8_cs2_pick': '__wrap_mk8_cs2_pick', 'mk8_cs2_count': '__wrap_mk8_cs2_count'},
        'helpers': list(SCM_HELPERS),
    }
    # CNE: the menu's player table built with eight entries at boot. Telemetry block mk8_cne.
    manifest['cne'] = {
        'version': cne_layout[0],
        'counters': {
            'symbol': 'mk8_cne', 'offset': sym['mk8_cne'], 'size': cne_layout[1],
            'layout_symbol': 'mk8_cne_layout', 'layout_offset': sym['mk8_cne_layout'],
            'layout_word_count': len(cne_layout), 'layout_words': list(cne_layout),
            'magic': CNE_MAGIC, 'fields': cne_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name cne --out cne.bin',
            'note': 'builds / eager_builds: table builds (count reads) and those raised to 8; last_*: the latest build '
                    '(table, [setup + 8], [setup + 0x180], the count used, the menu flag); eager_table: the table built '
                    'with 8; arena / arena_span: [table + 0xd0] and its +0x38 at the first eager entry; prepare_calls: '
                    'loader waits by index; slot_before / slot_restored / racer / update_calls: manager slot i and the '
                    'racer update for i = 4..7; entry / view / entry_heap / row_set: entries 4..7 and their view row; '
                    'entry_calls, built_mask (bit i: entry i exists), final_count: the loop ends; version 2: '
                    'slot_before / slot_restored / update_calls stay 0 (no manager slot or racer update any more), '
                    'racer only records [manager + 0xf8 + 8i]; seat_*: 0x8B0194 nulls handed player 1\'s seat record '
                    '(fallbacks) or still null (nulls), the latest seat index / A[0] / record; seat_ok_mask / '
                    'seat_borrow_mask: per eager entry, A[i] a seat record or A[0] borrowed; aborts / abort_index: builds '
                    'stopped before an entry with no seat at all; version 3: heap_cur / heap_size / heap_free_before: the '
                    'current heap at the eager count read (the arena\'s parent, x2 = 0), its +0x38 size and vt[0x80](heap, 8) '
                    'before the arena; heap_free_after: the same at the first loop end; scene_heap_class / scene_heap_mb: '
                    'the menu scene\'s heap size class and its patched table entry (MB); arena_parent: heap_cur once the '
                    'arena exists; version 4: elem_*: 0x58848 (the view-list count of [table + 0xb0], ctor 0x5876c): '
                    'reads, the native [setup + 0x180], the count answered, reads raised to the eager count; version 5: '
                    'tree_*: the director create tree 0x4dd70 at depth 0 (tree_top), those that ran with [setup + 0x180] '
                    'raised 4 -> 8 for a menu (tree_raised), put back to 4 (tree_restored) or found changed '
                    '(tree_changed), the deepest nesting',
        },
        'switches': {'off': {'symbol': 'mk8_cne_off', 'offset': sym['mk8_cne_off'], 'size': 4, 'segment': 'bss',
                             'default': 0, 'on_value': 1,
                             'note': '1, poked before boot: the menu table keeps the native count 4 (lazy builders then '
                                     'serve players 5..8 as before)'}},
        'arena': {'menu': '0x30c8000 (natively 0x1864000; 0x2064000 since M5a)', 'race': '0x2c64000 (unchanged since M5a; '
                  'natively 0x2464000)', 'records': [{'main_offset': f'0x{site:x}', 'original_bytes':
                  original.to_bytes(4, 'little').hex(), 'patched_bytes': patched.to_bytes(4, 'little').hex()}
                  for site, original, patched in CNE_STATIC]},
        'boot_heap': {'note': 'the arena is carved from the menu scene task heap (sead TaskMgr 0x613918, size table[n] << 20 '
                              'set by 0x398670); v4.0.0 table {0,190,190,210,190,180,1,190,1,190} MB, Switch 2 '
                              '{0,230,230,230,230,220,1,190,1,190}; the root heap request 0x7f3ab8 grows by 256 MB with '
                              'mk8_expanded_heap_size',
                      'records': [{'main_offset': f'0x{site:x}', 'original_bytes': original.to_bytes(4, 'little').hex(),
                                   'patched_bytes': patched.to_bytes(4, 'little').hex()}
                                  for site, original, patched in CNE_HEAP_STATIC]},
        'guards': {'count': '8 only for the menu table ((mode | 2) == 7) whose native count is 4, mk8_cne_off 0; every race '
                            'and every other count is native',
                   'entries': 'manager slot, racer update and view row only for i = 4..7 of the table built with 8'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
        } for site, symbol, call, original, text in CNE_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in CNE_RESUMES.items()},
        'helpers': list(CNE_HELPERS),
    }
    # V3: the race models' view records and the sidecar cursors' look and lifetime. Telemetry block mk8_v3.
    manifest['v3'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3', 'offset': sym['mk8_v3'], 'size': V3_SIZE, 'magic': V3_MAGIC,
                     'fields': {name: {'offset': offset, 'type': kind, 'count': count}
                                for name, kind, count, offset in V3_SPECS}},
        'switches': {'mk8_v3_off': '1 = the native 4 model views (before a race loads)',
                     'mk8_v3_cur_off': '1 = no sidecar cursor shape, colour or Out changes'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3_SITES],
    }
    manifest['v3s'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3s', 'offset': sym['mk8_v3s'], 'size': 0x50, 'magic': 0x4D4B385633535444,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count} for name, kind, count, off in (
                         ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_layout', 'u32', 1, 0x0C),
                         ('geo_calls', 'u64', 1, 0x10), ('cells_written', 'u64', 1, 0x18),
                         ('cells_restored', 'u64', 1, 0x20), ('preset_calls', 'u64', 1, 0x28),
                         ('preset_hits', 'u64', 1, 0x30), ('last_idx', 'u32', 4, 0x38), ('last_row', 'u32', 1, 0x48))}},
    }
    manifest['v3l'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3l', 'offset': sym['mk8_v3l'], 'size': 0xE0, 'magic': 0x4D4B3856334C4159,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3L_SPECS}},
        'switches': {'mk8_v3l_off': '1 = the per-frame placement leaves every preview native'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3L_SITE,)],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in V3L_RESUMES.items()},
    }
    manifest['v3n'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3n', 'offset': sym['mk8_v3n'], 'size': 0x48, 'magic': 0x4D4B3856334E414D,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3N_SPECS}},
        'switches': {'mk8_v3_names_off': '1 = the name passes and the profile load stay native for players 5..8'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3N_SITES],
        'native_calls': {**{symbol: f'0x{target:x}' for symbol, target in V3N_RESUMES.items()},
                         'mk8_hook_v3_guest_parts_call': '0x3fd334'},
    }
    manifest['v3b'] = {
        'version': 2,
        'counters': {'symbol': 'mk8_v3b', 'offset': sym['mk8_v3b'], 'size': 0x80, 'magic': 0x4D4B385633425546,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3B_SPECS}},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3B_SITE,)],
        'wraps': {helper: f'__wrap_{helper}' for helper in V3B_WRAPPED},
        'switches': {'mk8_v3_buffers_off': '1 = players 5..8 keep the native single model holder and the borrowed racer '
                                           '(poke before boot)'},
    }
    manifest['v3c'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3c', 'offset': sym['mk8_v3c'], 'size': 0x68, 'magic': 0x4D4B385633435552,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3C_SPECS}},
        'switches': {'mk8_v3c_off': '1 = the cell virtual 0x8BEB3C gives players 5..8\'s cell to player 1\'s cursor (native)'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3C_SITE,)],
    }
    manifest['v3k'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3k', 'offset': sym['mk8_v3k'], 'size': 0x110, 'magic': 0x4D4B3856334B4355,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3K_SPECS}},
        'switches': {'mk8_v3k_off': '1 = every kart-select cursor site stays native (players 5..8 have no cursor)',
                     'mk8_v3k_colour': "u32[4]; nonzero = the ColorChange frame of player 5 + k's cursor (default slot + 1)"},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3K_SITES],
        'native_calls': {'mk8_v3k_phase_native_call': '0x4435f0'},
    }
    manifest['v3f'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3f', 'offset': sym['mk8_v3f'], 'size': 0x70, 'magic': 0x4D4B385633564635,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3F_SPECS}},
        'switches': {'mk8_v3f_cam_off': '1 = layer 11 keeps V2.0\'s copy of player 4\'s camera'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3F_SITES],
        'native_calls': {'look_at_update': '0x62a094', 'set_fovy': '0x62c45c'},
    }
    manifest['v3g'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3g', 'offset': sym['mk8_v3g'], 'size': 0x90, 'magic': 0x4D4B385633565736,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3G_SPECS}},
        'switches': {'mk8_v3g_off': '1 = layer 0 is left native (no sixth race view)',
                     'mk8_v3g_race_cam_off': '1 = disable the spare spectator view before loading the race'},
        'wraps': {'mk8_v3f_camera': '__wrap_mk8_v3f_camera', 'mk8_c12_owner_count': '__wrap_mk8_c12_owner_count'},
        'chained': {'mk8_c12_geometry': "mk8_v3g_geometry (V3-stands' __real call, via llvm-objcopy --redefine-sym)"},
        'native_calls': {'bind_3d_back': '0x3ccca4', 'look_at_update': '0x62a094', 'set_fovy': '0x62c45c',
                         'set_active': '0x6757d0', 'set_visible': '0x675834'},
    }
    manifest['v3e'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3e', 'offset': sym['mk8_v3e'], 'size': 0x300, 'magic': 0x4D4B385633453738,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3E_SPECS}},
        'switches': {'mk8_v3e_off': '1 = layers 14 and 15 are built but never shown'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3E_SITE,)],
        'native_calls': {'alloc': '0x60b234', 'layer3d_ctor': '0x69d770', 'register': '0x678120', 'bind_owner': '0x69db80',
                         'look_at_update': '0x62a094', 'set_fovy': '0x62c45c', 'set_active': '0x6757d0',
                         'set_visible': '0x675834'},
    }
    manifest['v3u'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3u', 'offset': sym['mk8_v3u'], 'size': 0x50, 'magic': 0x4D4B385633485544,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3U_SPECS}},
        'switches': {'mk8_v3u_off': '1 = the native HUD (four-player cross, native map placement)'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3U_SITES],
        'native_calls': {'map_builder': '0x532a04', 'map_place': '0x5331e0', 'find_pane': '0x8bddfc',
                         'set_visible': '0x8be388', 'race_ctx': '0x87fcd0'},
    }
    manifest['v3_pause_page'] = {
        'version': 2, 'stage': 'A (Ounce page) + B (one guide panel per player, own input) for 5..8 players',
        'site': {'main_offset': '0x53c6bc', 'call': 'bl', 'symbol': 'mk8_hook_v3_pause_page',
                 'original_bytes': B(0x53C6BC), 'resume': '0x53c6c0'},
        'guard': 'native Sg pointer and V3-hudp enabled and kind-0 humans 5..8; Stage B acts only when mk8_v3pg[0] != 0',
        'resource': 'rc_Page_RacePause_SgOunce',
        'disable_symbol': 'mk8_v3w_off',
        'disable_word': 'mk8_v3pg[1] = 1 (before the race loads) keeps the native page and every Stage B hook idle',
        'stage_b_sites': {'0x53d1e4': 'guide count -> humans', '0x53d210': 'L_SwitchBtns8pl_0N name (create)',
                          '0x53d4e8': 'L_SwitchBtns8pl_0N name (hide)', '0x53d504': 'loop bound 4 -> 8',
                          '0x51bad4': 'SingleMultiChange frame 2 (5..6) / 3 (7..8)',
                          '0x51c200': 'guide child mask 1 << p for p 4..7',
                          '0x53e27c': 'page+0x1A8 scene bits 4..n-1 (multiplayer)',
                          '0x51c2dc/0x51c904/0x51cbd0': 'guide child getters -> mk8_extended_get_handle'},
        'input': 'mk8_s2d_gate (0x8C4660) runs Hotkey::Update for p 5..n-1 on guide panes; __wrap_mk8_s2_desc gives them pad p+1',
        'telemetry': 'mk8_v3pg[16], see runtime/v3_pause_page.c',
        'measured': 'claude-pauseguide-20261116: 4p native 4 panels; 5p/6p 3x2 and 8p 4x2 panels; P5..P8 Y/L/R toggle only their own panel',
    }
    manifest['v3po'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3po', 'offset': sym['mk8_v3po'], 'size': V3PO_SIZE, 'magic': 0x4D4B385633504F31,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3PO_SPECS}},
        'switches': {'mk8_v3po_off': '1 = P5..P8 never pause (Stage 1 A/B idle), the owner hook records none, no reroute',
                     'mk8_v3w_off': '1 = the same (shared with V3-hudp and the pause guide)'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol} for site, symbol, *_ in V3PO_SITES],
        'repointed': {f'0x{site:x}': symbol for site, symbol in V3PO_REPOINTED.items()},
        'wraps': {'mk8_v3h_gate': '__wrap_mk8_v3h_gate'},
        'stage1': 'race page (vptr 0x1287160 / 0x1287a48) Hotkey +0x2B8: Update for p 5..n-1 and pad p+1 for p 4..n-1; '
                  'pause open owner 4..7 -> proxy slot owner & 3, real owner recorded',
        'stage2': 'proxy active, p == slot: the cursor poll of the recorded page, its Hotkey +0x4E8 and Hotkeys/Buttons of its '
                  'menu children ([pp+0x1F0]) read the real owner\'s pad; guide panes untouched',
        'dialog': 'proxy active, p == slot, the page 7 dialog (vptr 0x12723e0) with [dlg+0x1E4] == slot, [dlg+0x1D0] == '
                  '[pp+0xE8], [dlg+0x1E0] == [pp+0x3D0]: its cursor poll, its window buttons [dlg+0x15D0]/[dlg+0x15D8] '
                  '(pane = button + 0x30) and its B cancel read (0x49de38) read the real owner\'s pad',
        'clear': 'an open with owner 0..3, a switch, a changed page vptr (stale), [race+0x3F3] <= 0 on the race Hotkey pass, '
                 'or at any Stage 2 match the race page no longer of its class or no longer paused (gone)',
        'guard': 'n = 5..8 kind-0 humans (mk8_v3w_humans) for every reroute; inert at 1..4',
        'native_calls': {'scene_gate': '0x8cab48', 'hotkey_update': '0x8c4688', 'getter': '0x8cf66c'},
    }
    manifest['v3ge'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3ge', 'offset': sym['mk8_v3ge'], 'size': V3GE_SIZE, 'magic': 0x4D4B385633474531,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3GE_SPECS}},
        'switches': {'mk8_v3ge_off': '1 = package 431 behaviour: award count capped at 4, replay voice skipped for 5..8 humans, '
                                     'view target without the slot-count bound, replays get no local seat'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol} for site, symbol in V3GE_SITES],
        'repointed': {f'0x{site:x}': symbol for site, symbol in V3GE_REPOINTED.items()},
        'dropped': [f'0x{site:x}' for site in V3GE_DROPPED],
        'award': 'count cap 8; D[i] for i 4..11 = A[i] at mgr+0x1CC (negative or i >= 12: D[0]); status slots 4..7 in '
                 'mk8_v3ge.status; inert while the human count is at most 4',
        'voice': '5..8 humans (mk8_v3pg[0]): frame event count <= [rec+0x278]; event played only if Race or idx < [KD+0xC0], '
                 'slot/D chain sane, [D+0x258] == slot and the slot vt+0x50 in main text',
        'view': 'null slot or vt+0x150 outside main text: slot 0 (any count); 5..8 humans: idx >= [KD+0xC0]: slot 0',
        'replay': 'loader 0x87A4E8: the last local seats count as free while humans + recorded racers > 16 seats; the native '
                  'restore 0x87A7D0 puts them back',
        'native_calls': {'current_sequence': '0x7f7ac0', 'sound_object': '0x142574', 'voice_play': '0xb135c'},
    }
    manifest['v3tt'] = {
        'version': 2,
        'counters': {'symbol': 'mk8_v3tt', 'offset': sym['mk8_v3tt'], 'size': V3TT_SIZE, 'magic': 0x4D4B385633545431,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3TT_SPECS}},
        'switches': {'mk8_v3tt_off': '1 = no extra turntable rows at the next menu build; live: discs 5..8 hidden, pushes skipped'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': kind, 'symbol': symbol, 'native': f'0x{target:x}'}
                  for site, symbol, kind, target in V3TT_SITES],
        'repointed': {f'0x{site:x}': symbol for site, symbol in V3TT_ROWS},
        'refuse': {'none': 0, 'switched_off': 1, 'owner_unexpected': 2, 'roots_missing': 3, 'resident_heap_short': 4,
                   'current_heap_short': 5, 'model_scene_short': 6, 'row_allocation': 7, 'later_row_short': 8},
        'native_calls': {'menu_root': '0x398628', 'heap_current': '0x61a5f0', 'alloc': '0x60afec', 'rlm': '0x7f7a64',
                         'view_get': '0x6a01ac', 'view_set': '0x430b58'},
    }
    manifest['v3pi'] = {
        'version': 3,
        'counters': {'symbol': 'mk8_v3pi', 'offset': sym['mk8_v3pi'], 'size': V3PI_SIZE, 'magic': 0x4D4B385633504931,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3PI_SPECS}},
        'switches': {'mk8_v3pi_off': '1 = the native four-player icon load the next time character select is left'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol, 'native': f'0x{target:x}'}
                  for site, symbol, target in V3PI_SITES],
        'refuse': {'none': 0, 'parent_unexpected': 1, 'parent_short': 2, 'allocation': 3},
        'native_calls': {'icon_index': '0x40f614', 'exp_heap': '0x6157b4', 'unit_heap': '0x61aacc'},
    }
    manifest['v3pf'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3pf', 'offset': sym['mk8_v3pf'], 'size': V3PF_SIZE, 'magic': 0x4D4B385633504631,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3PF_SPECS}},
        'switches': {'mk8_v3pf_off': '1 = players 5..8 move between kart parts without the cell events (live)'},
        'called_by': 'parts_poll (v3_parts_row.c)',
        'native_calls': {'event_defaults': '0x8c4484', 'input_state': '0x8cf5b0', 'scene_handler': '0x4c3b70'},
    }
    manifest['v3cm'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3cm', 'offset': sym['mk8_v3cm'], 'size': V3CM_SIZE, 'magic': 0x4D4B385633434D31,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3CM_SPECS}},
        'switches': {'mk8_v3cm_off': "1 = a character cell's plate and raised look count players 1..4 only (live)"},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol, 'native': f'0x{target:x}'}
                  for site, symbol, target in V3CM_SITES],
    }
    manifest['v3ms'] = {
        'version': 1,
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol, 'native': f'0x{target:x}'}
                  for site, symbol, target in V3MS_SITES],
    }
    manifest['v3mp'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3mp', 'offset': sym['mk8_v3mp'], 'size': 0x28},
        'switches': {'mk8_v3_mii_pick_off': '1 = players 5..8 keep the Mii their seat started with (live)'},
    }
    manifest['v3pp'] = {
        'version': 1,
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol, 'native': f'0x{target:x}'}
                  for site, symbol, target in V3PP_SITES],
    }
    manifest['v3op'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3op', 'offset': sym['mk8_v3op'], 'size': V3OP_SIZE, 'magic': 0x4D4B3856334F5031,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3OP_SPECS}},
        'switches': {'mk8_v3op_off': '1 = players 5..8 start behind their karts and the fade misses views 7 and 8 (live)'},
        'wraps': {'mk8_v3e_frame': '__wrap_mk8_v3e_frame', 'mk8_v3_is_spare_director': '__wrap_mk8_v3_is_spare_director'},
    }
    manifest['v3dl'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3dl', 'offset': sym['mk8_v3dl'], 'size': V3DL_SIZE, 'magic': 0x4D4B385633444C31,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3DL_SPECS}},
        'switches': {'mk8_v3dl_off': '1 = every dialog open puts the dialog back on layer 12 (layer 18 is still built)'},
        'sites': [{'main_offset': f'0x{V3DL_SITE[0]:x}', 'call': 'bl', 'symbol': V3DL_SITE[1]}],
        'wraps': {'mk8_v3e_layers': '__wrap_mk8_v3e_layers'},
        'layer': {'id': 18, 'name': '2D Sub5', 'built_as': 'layer 16 (V3-view78 create_2d): 2D Front camera/projection, '
                  'active and visible', 'draw_order': 'after 14, 15 (views 7, 8), 16 (mod pages) and 17 (2D Overlay)'},
        'rule': 'dialog page (vptr 0x12723e0) open: requester [dlg+0x1D0] looked up; layer 18 if its [rp+0xDC] is 13..0xFE, '
                'layer 18 is live and the switch clear, else 12; the setter runs only when [dlg+0xDC] differs',
        'native_calls': {'getter': '0x8cf5b0', 'page_lookup': '0x8cf600', 'set_layer': '0x7360a8', 'alloc': '0x60b234',
                         'layer2d_ctor': '0x3c84c4', 'register': '0x678120', 'draw_pass': '0x3c88c4',
                         'set_active': '0x6757d0', 'set_visible': '0x675834'},
    }
    manifest['v3w'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3w', 'offset': sym['mk8_v3w'], 'size': 0xA0, 'magic': 0x4D4B385633485550,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3W_SPECS}},
        'switches': {'mk8_v3w_off': '1 = no HUD pages for P5..P8 (write before the race loads)'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3W_SITES],
        'page_ids': '0x92..0x95', 'layer': 12,
        'native_calls': {'register_page': '0x8c41c4', 'race_ctx': '0x87fcd0', 'cell_player': '0x87f098',
                         'set_scale': '0x8be534', 'set_translate': '0x8be504', 'close_page': '0x8c26f0',
                         'pause_page': '0x547a40', 'registry': '0x8ce1a0', 'lookup': '0x8cd5fc', 'page_lookup': '0x8cf600'},
    }
    manifest['v3q'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3q', 'offset': sym['mk8_v3q'], 'size': 0x48, 'magic': 0x4D4B385633504144,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3Q_SPECS}},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3Q_SITES],
        'entries': 16, 'native_calls': {'alloc': '0x60b04c'},
    }
    manifest['v3z'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3z', 'offset': sym['mk8_v3z'], 'size': 0xC8, 'magic': 0x4D4B3856335A3136,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3Z_SPECS}},
        'switch': {'symbol': 'mk8_v3z_off', 'offset': sym['mk8_v3z_off'], 'size': 4},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3Z_SITES],
        'pools': [{'loader_offset': '0x5060', 'slot_size': '0xc0', 'key_words': 2, 'counter': '0x990'},
                  {'loader_offset': '0x77f8', 'slot_size': '0xc8', 'key_words': 3, 'counter': '0xc58'},
                  {'loader_offset': '0x8458', 'slot_size': '0xc8', 'key_words': 3, 'counter': '0xc58'},
                  {'loader_offset': '0x59f8', 'slot_size': '0xb0', 'key_words': 2, 'counter': '0x8c0', 'answers': 'pointer'},
                  {'loader_offset': '0x62c0', 'slot_size': '0xb0', 'key_words': 2, 'counter': '0x8c0', 'answers': 'pointer'},
                  {'loader_offset': '0x90b8', 'slot_size': '0xc0', 'key_words': '2, or 3 and a byte', 'counter': '0x990'}],
        'native_slots': 12, 'slots': 16,
        'parent_heap': {'site': '0x892224', 'native': '0x13b00000', 'size': '0x17500000'},
        'task_heap': {'site': '0x3d6560', 'native': '0x15b00000', 'size': '0x19500000'},
    }
    manifest['v3c'] = {
        'version': 1,
        'state': {'symbol': 'mk8_v3c_side', 'offset': sym['mk8_v3c_side'], 'size': 8},
        'sites': [{'main_offset': f'0x{site:x}', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3C_SITES],
        'slots': {'native': 4, 'total': 8, 'stride': '0x40', 'base': 'G+0x570'},
    }
    manifest['v3x'] = {
        'version': 1,
        'state': {'symbol': 'mk8_v3x_side', 'offset': sym['mk8_v3x_side'], 'size': 8},
        'sites': [{'main_offset': f'0x{site:x}', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in V3X_SITES],
        'group': {'members': '0xa0', 'count': '0x104', 'native_members': 4, 'members_total': 8},
    }
    manifest['v3t'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3t', 'offset': sym['mk8_v3t'], 'size': 0xA8, 'magic': 0x4D4B385633535441,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3T_SPECS}},
        'switches': {'mk8_v3t_off': "1 = every player starts on its saved character's cell",
                     'mk8_v3t_views_off': '1 = the race-view switches (V2.0/V2.1/V2.2) are not set at the character page'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3T_SITE,)],
        'native_calls': {'select': '0x8bf908'},
    }
    manifest['v3m'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3m', 'offset': sym['mk8_v3m'], 'size': 0x80, 'magic': 0x4D4B3856334D444C,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3M_SPECS}},
        'switches': {'mk8_v3m_off': '1 = every model holder keeps the view count it was built with'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3M_SITE,)],
    }
    manifest['v3a'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3a', 'offset': sym['mk8_v3a'], 'size': 0x138, 'magic': 0x4D4B385633424153,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3A_SPECS}},
        'switches': {'mk8_v3a_off': "1 = V3-layout's slot is the absolute stand base (m5-v54..v59)"},
        'wraps': {'mk8_v3_stand_place': '__wrap_mk8_v3_stand_place'},
    }
    manifest['v3h'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3h', 'offset': sym['mk8_v3h'], 'size': 0x58, 'magic': 0x4D4B385633484B59,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3H_SPECS}},
        'switches': {'mk8_v3h_off': '1 = Hotkey::UpdateAll serves players 1..5 only (native)'},
        'sites': [{'main_offset': f'0x{site:x}', 'call': 'bl', 'symbol': symbol,
                   'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text}
                  for site, symbol, original, text in (V3H_SITE,)],
    }
    manifest['v3v'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3v', 'offset': sym['mk8_v3v'], 'size': 0x50, 'magic': 0x4D4B385633505256,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count}
                                for name, kind, count, off in V3V_SPECS}},
        'switches': {'mk8_v3_preview_off': '1 = every record setter of players 5..8 goes to S2\'s guard (skipped)'},
        'sites': [{'main_offset': f'0x{V3V_SITE[0]:x}', 'call': 'bl', 'symbol': V3V_SITE[1],
                   're_pointed_from': 'mk8_hook_s2_guard_420274',
                   'original_bytes': V3V_SITE[2].to_bytes(4, 'little').hex(), 'original_instruction': V3V_SITE[3]}],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in V3V_RESUMES.items()},
    }
    manifest['v3r'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3r', 'offset': sym['mk8_v3r'], 'size': 0x78, 'magic': 0x4D4B385633524F57,
                     'fields': {name: {'offset': off, 'type': kind, 'count': count} for name, kind, count, off in (
                         ('magic', 'u64', 1, 0x00), ('version', 'u32', 1, 0x08), ('last_p', 'u32', 1, 0x0C),
                         ('place_calls', 'u64', 1, 0x10), ('places', 'u64', 1, 0x18), ('poll_calls', 'u64', 1, 0x20),
                         ('gate_scene', 'u64', 1, 0x28), ('no_input', 'u64', 1, 0x30), ('moves', 'u64', 1, 0x38),
                         ('desc_reroutes', 'u64', 1, 0x40), ('last_sel', 'u32', 4, 0x48), ('last_bits', 'u32', 4, 0x58),
                         ('place_cell', 'u32', 4, 0x68))}},
    }
    manifest['v3p'] = {
        'version': 1,
        'counters': {'symbol': 'mk8_v3p', 'offset': sym['mk8_v3p'], 'size': 0x28, 'magic': 0x4D4B385633504152,
                     'fields': {'magic': {'offset': 0x00, 'type': 'u64', 'count': 1},
                                'version': {'offset': 0x08, 'type': 'u32', 'count': 1},
                                'last_id': {'offset': 0x0C, 'type': 'u32', 'count': 1},
                                'guard_calls': {'offset': 0x10, 'type': 'u64', 'count': 1},
                                'guard_null': {'offset': 0x18, 'type': 'u64', 'count': 1},
                                'guard_dummies': {'offset': 0x20, 'type': 'u64', 'count': 1}}},
        'sites': {'lyt_kind': ['0x4695d4 (cmp #3 -> #7)', '0x4695e4 (mk8_hook_v3_lyt_kind)'],
                  'getters': [f'0x{site:x}' for site in (0x4C037C, 0x4C0508, 0x4C1AB8, 0x4C2714, 0x4C2868, 0x4C3778,
                                                           0x4C3FDC)],
                  'guards': ['0x4c0380', '0x4c050c', '0x4c377c']},
    }
    # CHN: character select with N = 6 / 8 for five to eight players. Telemetry block mk8_chn.
    manifest['chn'] = {
        'version': chn_layout[0],
        'counters': {
            'symbol': 'mk8_chn', 'offset': sym['mk8_chn'], 'size': chn_layout[1],
            'layout_symbol': 'mk8_chn_layout', 'layout_offset': sym['mk8_chn_layout'],
            'layout_word_count': len(chn_layout), 'layout_words': list(chn_layout),
            'magic': CHN_MAGIC, 'fields': chn_fields,
            'read': 'module base = main base + 0x1a4f000; read `size` bytes at base + `offset`; '
                    'python tools/rsp_probe.py dump_block --name chn --out chn.bin',
            'queue_sites': ['push 0x4b4da4', 'reset 0x4bc388', 'consume 0x4b907c', 'cell 0x4b5260', 'any 0x4bb124'],
            'note': 'per-player arrays are [p - 4]; tbl_*: 0x13D238 (the entry writer after the P8 builders): skip = no entry, '
                    'the writer returned; pass = the native ran, tbl_entry the entry it found; bc_*: 0x13D2BC (the model '
                    'setter): calls, skips (no entry after the builders), the latest count and index; preview_pass: S2 guard '
                    '(which 1) answered native for an M6/M8 object, preview_guard: handed to the S2 guard; q_*: queue clamps '
                    'with p >= 4 by site: calls, redirected to the sidecar (consume: the empty record plus the drain), kept '
                    'on the native clamp; q_init_mask bit 0/1: Chara M6/M8 sidecar queues set up; q_used_mask bit k: player '
                    '4+k queued an event; drain_*: events popped, 0x13D234 calls made, the latest character id (0xffffffff '
                    '= reset), events with no table',
        },
        'sidecar': {'queues': '0xa68 + 0x28 * (p - 4), p = 4..7 (virtual index p + 4 from scene + 0x928)',
                    'empty_record': '0xb08 (virtual index 12)', 'init_word': '0xb30 = 0x4e48434d once set up',
                    'object': 'Chara M6/M8, 0xb88 bytes (SCM); the native record of player p is scene + 0x928 + 0x28 p'},
        'switches': {
            'queue_off': {'symbol': 'mk8_chn_queue_off', 'offset': sym['mk8_chn_queue_off'], 'size': 4, 'segment': 'bss',
                          'default': 0, 'on_value': 1, 'note': '1: every queue site keeps the native clamp (p >= 4 -> player 1)'},
            'preview_off': {'symbol': 'mk8_chn_preview_off', 'offset': sym['mk8_chn_preview_off'], 'size': 4,
                            'segment': 'bss', 'default': 0, 'on_value': 1,
                            'note': '1: the S2 guard skips the 0x4BBBAC preview writes for p >= 4 as before'},
        },
        'guards': {'p_lt_4': 'every stub: the native word or answer (four players never reach a CHN helper body)',
                   'table': '4 <= p <= 7 and p >= [table + 0xc0] after the P8 builders: return (no switch)',
                   'queue': '4 <= p < min(N, 8) on the SCM Chara M6/M8 object and queue_off 0',
                   'preview': '4 <= p < R, 5 <= R <= 8, which 1, an M6/M8 object and preview_off 0'},
        'sites': [{
            'main_offset': f'0x{site:x}', 'call': call, 'symbol': symbol,
            'original_bytes': original.to_bytes(4, 'little').hex(), 'original_instruction': text,
        } for site, symbol, call, original, text in CHN_SITES],
        'native_calls': {symbol: f'0x{target:x}' for symbol, target in CHN_RESUMES.items()},
        'wrapped': {'mk8_s2_guard': '__wrap_mk8_s2_guard'},
        'helpers': list(CHN_HELPERS),
    }
    (OUT / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'{output} ({len(check)} bytes; BSS {sym["__bss_end"]-sym["__bss_start"]} bytes)')
    print('entry offsets:', ' '.join(f'{name}=0x{offset:x}' for name, offset in manifest['entry_offsets'].items()))


if __name__ == '__main__':
    main()
