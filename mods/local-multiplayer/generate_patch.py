"""Generate a guarded experimental patch and our guest module from verified local inputs."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct

import orig_words
from verify import BUILD_ID, SITES, DESCRIPTOR_GUARDS, SELECTION_SITES, STATUS_SITES

ROOT = Path(__file__).resolve().parent
MAIN_TO_MODULE = 0x1A4F000
SUBSDK0_ID = bytes.fromhex('D9DE423EFC1512328C3C05378C7CB03173FACDE3').ljust(32, b'\0')
REPLACEMENTS = {
    # Foreground guides/favorites: compatible front layer, after pause/menu veils.
    0x406DB8: '02028052',
    # Pause page 0x6F: draw its veil/labels after added 3D views.
    0x406C7C: '02028052',
    # Eight views exceed the native 8192-entry texture registry (8190 usable).
    # Enlarge the descriptor pool through its constructor so both its allocation
    # and the derived power-of-two registry grow together to 16384 entries.
    # Verified exhaustion at 0x639890 previously returned handle index zero.
    0x614B78:'08009052',  # mov w8, #32768
    0x4D92F4:'B8000014',
    0x7D5B1C:'21018052', 0x7D5B30:'003C0090', 0x7D5B34:'00703391',
    0x7D5B3C:'01018052', 0x7D5C44:'1F230071', 0x629764:'01028052',
    0x3DE7C4:'003B8052',
    0x408F54:'004D8152', 0x408F80:'004D8152', 0x408FAC:'004D8152',
    0x0CA20C:'00098052', 0x0CA220:'28018052',
    0x3FDBE4:'1F2003D5',0x3FDBE8:'1F2003D5',0x3FDBEC:'1F2003D5',
    0x3FDEFC:'1F2003D5',0x3FDF00:'1F2003D5',0x3FDF04:'1F2003D5',
    # CNE: the menu KartWork arena 0x30C8000 (Switch 2's, eight entries; was 0x2064000 since M5a, natively 0x1864000), and
    # the race arena kept at 0x2C64000 (`sub x11, x10, #0x464, lsl #12` in place of the native instruction).
    0x13D820:'8A61A052', 0x13D824:'0A009072', 0x13D828:'4B9151D1',
    # CNE-heap: the root heap request grows with the memory heap (+256 MB over M5a's +128 MB: 0xC8500000; +128 MB more for
    # V3-pool16's loader parent heap: 0xD0500000), keeping v4.0.0's 0x11700000 gap to mk8_expanded_heap_size (0xE1C00000).
    0x7F3AB8:'080ABA52',
    # V3-pool16: the loader's pool parent heap 0x13B00000 -> 0x17500000 (`mov w0` at 0x892224, +58 MB): four more slots for
    # each of the six menu pools (per slot 0x500000 + 0x2147A + 0x100000 + 0x533333 + 0x1B3333 + 0x119999, about 14.2 MB).
    # It needs the root heap's +128 MB above: without it, +58 MB and even +20 MB fail at boot (m5-v82 y1a, x1a).
    0x892224:'00EAA252',
    # V3-pool16: the loader task's own heap 0x15B00000 -> 0x19500000 (`mov w8` at 0x3D6560, +58 MB), which holds that
    # parent heap (m5-v82 w1a: the parent grown alone still failed to allocate inside it).
    0x3D6560:'082AA352',
    # V3-camslot: the writer's native instruction after the slot stub -> nop.
    0x3C72DC:'1F2003D5',
    # V3-camslot: the reader's native instruction after the slot stub -> nop.
    0x3C5E6C:'1F2003D5',
    # V3-overlay: 2D Overlay (countdown, banners, pause) registers as layer 17, not 13, so the
    # id-ordered layer scan draws it after P7 and P8's views (14, 15) and their HUD (16), as Switch 2 draws every 2D
    # layer after its eight 3D views (m5-v88: P7's view covered the countdown).
    0x3CB7F0:'22028052',
    # Put the shared race HUD (page 0x69) on the full-screen 2D layer above views 14/15.
    0x4068C0:'02028052',
    # Standings pages 0x70/0x71 must draw above P5's layer11 and late views14/15.
    # A live page0x70 layer10->16->10 A/B restored/reproduced lower-name overdraw.
    0x406BD0:'02028052',
    # Next Race page0x72 owns the veil and menu labels. Page72-only live layer16
    # restores both; moving the separate page76 alone does not. Leave76 unchanged.
    0x406CCC:'02028052',
    # CNE-units: the native instruction -> `cbz x8, #0x150d08`, so a scene without a view manager reaches the 0x150D08 stub too.
    0x150CD0:'C80100B4',
    # V3-parts: the native instruction -> `cmp w8, #7` in 0x469390 (Switch 2 0x500A10), the Lyt page kind for counts up to 8.
    0x4695D4:'1F1D0071',
    # CNE-heap: the scene task heap table (MB, read by 0x398670 for every scene task) set to Switch 2's: classes 1..5 get
    # 230/230/230/230/220 MB (v4.0.0 190/190/210/190/180), so the menu scene heap holds the eight-entry KartWork arena and
    # the thread stacks it also hands out (the m5-v28 MapAliasStack abort).
    0xF252E0:'E6000000',
    0xF252E4:'E6000000',
    0xF252E8:'E6000000',
    0xF252EC:'E6000000',
    0xF252F0:'DC000000',
    # M5a-v2: the handheld pad lookups GetPad(padmgr, 0x11, 4) become ordinal 8, the
    # Handheld's place in the nine-handler list {Npad 0..7, Handheld}: `mov w2, #8`.
    0xC9E74:'02018052', 0x7DEA7C:'02018052', 0x7DEBA0:'02018052',
    0x7DED64:'02018052', 0x7DEE78:'02018052',
    # Keep/Throw item step: after the bounded owner lookup (BL at 0x17A98), go to its null test at 0x17AAC.
    0x017A9C:'04000014',  # b 0x17AAC
}
REPLACEMENTS.update({address:'1F200071' for address in DESCRIPTOR_GUARDS})
# Records whose replacement is the original word of another site (an instruction moved within its function), read from
# the user's dump at generation time: site -> the site whose original word it takes. None at present (V3-GP-end dropped the
# tier loop's moved increment).
MOVED = {}
HOOKS = {
    0x8CE11C: ('mk8_hook_v3_ui_init', True),
    0x8CE17C: ('mk8_hook_v3_ui_dispatch', True),
    0x8CE18C: ('mk8_hook_v3_ui_flush', True),
    # CNE-units: the KartUnit update 0x150A90 under the GDB stub (runtime/cne_unit.S). Both are BL records: the stubs return
    # with ret, so a B here would return to the last BL's 0x150CD8 and loop the main thread forever (the m5-v43/v44 logo stall).
    0x150D08:('mk8_hook_cne_unit_view',True),
    0x150D2C:('mk8_hook_cne_unit_record',True),
    # V3 (runtime/v3_views.c): the race model holders' view count (6 for 5-6 humans, 8 for 7-8, else 4), and the tails of
    # the two BtnCursor Out methods, which send the sidecar cursors Out with the page's four.
    0x890C18:('mk8_hook_v3_views',True),
    0x890CE8:('mk8_hook_v3_views',True),
    # The Mii's face is a model of its own, built outside both helpers and the holder, with the same fixed count of 4.
    0x821428:('mk8_hook_v3_views',True),
    0x442BDC:('mk8_hook_v3_out',True),
    0x442C68:('mk8_hook_v3_out_handler',True),
    # V3-parts (runtime/v3_parts.c): the Lyt page kind for 5..8 players, the parts scene's per-player descriptor
    # getters (players 5..8 get the module sidecars, as 0x3FDBB4 does) and its three unchecked record lookups.
    0x4695E4:('mk8_hook_v3_lyt_kind',True),
    # V3-parts row (runtime/v3_parts_row.c): the parts entry's row placement, which places players 5..8's module rows.
    0x4C16CC:('mk8_v3_place_row',True),
    # V3-stands (runtime/v3_stands.c): the stand camera preset of the menu row writer 0x147488.
    0x147544:('mk8_hook_v3_stand_preset',True),
    # V3-parts state (runtime/v3_parts_state.S): players 5..8's parts state at PartsM6 + 0x4A0, the page-0x27 pane
    # stores skipped for i >= 4, and their cursor rows from the C7-S1 sidecars.
    0xCE0AC:('mk8_hook_spare_publish',False),
    0xCE1BC:('mk8_hook_spare_withdraw',True),
    0x4BFC8C:('mk8_v3_parts_color_init',True),
    0x4C17BC:('mk8_hook_v3_entry_row_4c17bc',True),
    0x4C1998:('mk8_hook_v3_entry_row_4c1998',True),
    0x4C13F4:('mk8_hook_v3_ps_4c13f4',True),
    0x4C2500:('mk8_hook_v3_page27',True),
    0x4C2574:('mk8_hook_v3_page27',True),
    0x4C25F0:('mk8_hook_v3_page27',True),
    0x4C27E4:('mk8_hook_v3_ps_4c27e4',True),
    0x4C28BC:('mk8_hook_v3_ps_4c28bc',True),
    0x4C2948:('mk8_hook_v3_ps_4c2948',True),
    0x4C2A0C:('mk8_hook_v3_ps_4c2a0c',True),
    0x4C2A68:('mk8_hook_v3_row_4c2a68',True),                # the cancel's row: does the glider open again?
    0x4C2DBC:('mk8_hook_v3_ps_4c2dbc',True),
    0x4C2EA4:('mk8_hook_v3_ps_4c2ea4',True),
    0x4C3C20:('mk8_hook_v3_ps_4c3c20',True),
    0x4C3C60:('mk8_hook_v3_row_4c3c60',True),
    0x4C3CDC:('mk8_hook_v3_row_4c3cdc',True),
    0x4C3D7C:('mk8_hook_v3_ps_4c3d7c',True),
    0x4C3E88:('mk8_hook_v3_ps_4c3e88',True),
    0x4C037C:('mk8_extended_get_handle',True),
    0x4C0508:('mk8_extended_get_handle',True),
    0x4C1AB8:('mk8_extended_get_handle',True),
    0x4C2714:('mk8_extended_get_handle',True),
    0x4C2868:('mk8_extended_get_handle',True),
    0x4C3778:('mk8_extended_get_handle',True),
    0x4C3FDC:('mk8_extended_get_handle',True),
    0x4C0380:('mk8_v3_desc_guard',True),
    0x4C050C:('mk8_v3_desc_guard',True),
    0x4C377C:('mk8_v3_desc_guard',True),
    0x87AAA8:('mk8_find_free_local',False),
    0x0CA504:('mk8_hook_pool_append',False),
    0x3FDBB4:('mk8_extended_get_handle',True),
    0x87F10C:('mk8_extended_map_id',False),
    0x8CF56C:('mk8_update_handles',False),
    0x402C24:('mk8_hook_capture_global',True),
    0x4D97B4:('mk8_hook_multimode',True),
    0x3FDBE0:('mk8_hook_pref_read',True),
    0x3FDEF8:('mk8_hook_pref_write',True),
    0x3FD358:('mk8_extended_get_handle',True),
    0x3FDE74:('mk8_extended_get_handle',True),
    0x4B9564:('mk8_extended_get_handle',True),
    0x4BA82C:('mk8_extended_get_handle',True),
    0x4BC7FC:('mk8_hook_chara_init',True),
    0x7365E4:('mk8_hook_ui_registry_capacity',True),
    0x8CD100:('mk8_hook_v3w_select',True),   # V3-hudp: ids 0x92..0x95, else on to mk8_hook_ui_factory_select
    # SCM re-points this record: mk8_hook_scm_reg_a runs mk8_register_extra_chara (CharaList4..7) and then registers Lyt M6/M8
    # and Chara M6/M8 (mk8_hook_register_extra_chara stays in the module, unreached).
    0x404C04:('mk8_hook_scm_reg_a',True),
    0x4B2768:('mk8_hook_chara_id_decode',True),
    0x8CF600:('mk8_get_ui_page',False),
    0x430CEC:('mk8_hook_row_lookup',False),
    # P8: the 0x13D234 entry stub now covers indices 4..7 (index 4 still reaches mk8_extend_player_table unchanged).
    0x13D234:('mk8_hook_p8_table',False),
    0x7F3A28:('mk8_expanded_heap_size',True),
    0x875504:('mk8_hook_null_local',True),
    0x13E40C:('mk8_hook_layout_kind',True),
    0x7F7ED0:('mk8_hook_ctx_record',False),
    0x4BA894:('mk8_hook_scene_valid',True),
    0x4BA6B0:('mk8_hook_ready_bound',True),
    0x872348:('mk8_hook_applet_result',True),
    0xCB418:('mk8_hook_ctrl_tick',False),
    0x4274DC:('mk8_hook_v3tt_row_4274dc',False),
    0x4274E8:('mk8_hook_v3tt_row_4274e8',False),
    0x4274F0:('mk8_hook_v3tt_row_4274f0',False),
    0x4274F8:('mk8_hook_v3tt_row_4274f8',False),
    0x42750C:('mk8_hook_v3tt_row_42750c',False),
    0x42752C:('mk8_hook_v3tt_row_42752c',False),
    # C7-S0: entry guards on the character-select manager natives and the getter census.
    # Record only: every stub replays the displaced instruction and resumes at site + 4.
    0x8BF908:('mk8_hook_c7_8bf908',False),
    0x8CAD28:('mk8_hook_c7_8cad28',False),
    0x8C04B8:('mk8_hook_c7_8c04b8',False),
    0x8C0D9C:('mk8_hook_c7_8c0d9c',False),
    0x8C0478:('mk8_hook_c7_8c0478',False),
    0x8C0548:('mk8_hook_c7_8c0548',False),
    0x8C0004:('mk8_hook_c7_8c0004',False),
    0x8CF66C:('mk8_hook_c7_getter',False),
    # C8: race-binding fixes. F1 bounds the five D-map stores (index >= 4 goes to a sidecar, so
    # P[0..3] is never clobbered); F2 widens the kind-0 loop and serves p >= 4 from the sidecar
    # descriptors; F3 commits the sidecar ids to the record before SetKind. All inert for R <= 4.
    0x879314:('mk8_hook_bind_dmap_store',True),
    0x8793C8:('mk8_hook_bind_dmap_store',True),
    0x879B68:('mk8_hook_bind_dmap_store',True),
    0x879ED0:('mk8_hook_bind_dmap_store',True),
    0x87BE24:('mk8_hook_bind_dmap_store',True),
    0x4BAF8C:('mk8_hook_bind_loop_bound',True),
    0x4BAFB8:('mk8_hook_bind_getter',True),
    0x4BAFC8:('mk8_hook_bind_setkind',True),
    # V1: draw-log telemetry, record only. One B at the entry of the kind-0 layer draw runs a trampoline that
    # logs and replays its first four words before resuming at 0x694568; the second counts update frames
    # at the entry of the per-frame camera rebind.
    0x694558:('mk8_hook_v1_draw',False),
    0x3CBFA8:('mk8_hook_v1_frame',False),
    # C7-S1: the sidecar rows, cursors and focus for players 4..7, all inert for R <= 4 and for indices
    # 0..3 (each stub replays the displaced instruction). S1a: the tail B of the poll wrapper and the
    # BL-wrap of the Chara manager reset; S1b: the tail of the cursor builder; S1c: the tail of the tick
    # and three redirects inside the cursor update 0x8C074C.
    0x8C05E4:('mk8_hook_c7s1_poll_tail',False),
    0x4B5DE4:('mk8_hook_c7s1_reset',True),
    0x49AC90:('mk8_hook_c7s1_build',True),
    0x8C073C:('mk8_hook_c7s1_tick',True),
    0x8C0798:('mk8_hook_c7s1_focus',True),
    0x8C07E4:('mk8_hook_c7s1_cursor',True),
    0x8C0800:('mk8_hook_c7s1_row',True),
    # C9: the local controllers 4..R-1 get their input block attached to their pad: a BL-wrap of the
    # SetPad call in the assign virtual 0xCBECC, and the two exits of the pool reset 0x7D5E20, which
    # rebinds locals 0..3 only. All inert for R <= 4 and for local indices 0..3.
    0xCBF1C:('mk8_hook_c9_setpad',True),
    0x7D5F44:('mk8_hook_c9_reset_tail',False),
    0x7D5F50:('mk8_hook_c9_reset_ret',False),
    # C10: the sole call of the native inverse 0x7D6948 (bit 3 of locals 0..3 only), a BL-wrap inside 0x87B5D0.
    # Inert unless a local 4..7 carries the bit, which only the F2 applet mirror sets (R >= 5).
    0x87B650:('mk8_hook_c10_unsuspend',True),
    # C12: the fifth 3D view. A and B wrap the rect writer, C wraps the per-frame camera bind, and V2.0b wraps the
    # ordinary race owner attach so the native Extra-vector binder can register layer 11. Inert unless 5..6 humans
    # race in layout 2; the V2.0b helper also requires layer 11 to be unowned. V2c replaces the literal the native instruction
    # (the per-view record count of the race render owner) at 0x3C49C4 with a call that returns the kind-0 human count
    # when it is 5..6 and the native 4 otherwise, so the owner has a record for the fifth view.
    0x3CBD38:('mk8_hook_c12_a',True),
    0x3CC5FC:('mk8_hook_c12_b',True),
    0x3C46EC:('mk8_hook_c12_frame',True),
    0x3C6BBC:('mk8_hook_c12_owner',True),
    0x3C49C4:('mk8_hook_c12_count',True),
    # S2: P5 picks and confirms its own character. Getter reroutes (Hotkey::Update, Button::Update, the two touch helpers, the
    # scene handler 0x4BBBAC) give players 4..7 their sidecar descriptor; the IsSelected clamp is answered from the sidecar row;
    # the poll wrapper's call is wrapped (hover events); the special-page push, the record setter and the 3D preview writes of
    # 0x4BBBAC are guarded for p >= 4; the entry of the cursor update 0x8C074C carries the native-skip switch. All inert for
    # R <= 4 and for indices 0..3 (BL-for-BL records tail-branch to the native).
    # S2-D (the decide) adds 0x8C4660 and 0x435A84 at the end of the list below.
    # V3-pause-owner re-points the four descriptor-read records (0x8C46A8 here, the Button reads below): its stubs serve the race
    # page's + Hotkey for p = 4..7 and the proxied pause menu for p = 0..3, and hand every other call to S2's stubs unchanged.
    0x8C46A8:('mk8_hook_v3po_desc_hk',True),
    0x8C472C:('mk8_hook_s2_isel',True),
    0x4BBC7C:('mk8_hook_s2_desc_ev',True),
    0x4BC4DC:('mk8_hook_s2_push',True),
    # V3-preview re-points this record: mk8_hook_v3_preview_rec runs the record setter natively for players 5..8 with their
    # own descriptor (runtime/v3_preview.c) and hands every other call to mk8_hook_s2_guard_420274, which stays as before.
    0x4BC124:('mk8_hook_v3_preview_rec',True),
    # V3-layout (runtime/v3_layout.c): the preview placement call of 0x147FD8, which puts every player in its own slot.
    0x148040:('mk8_hook_v3_stand_place',True),
    0x4B8738:('mk8_hook_v3_name_init',True),
    0x4B1C1C:('mk8_hook_v3_name_init',True),
    0x4B72EC:('mk8_hook_v3_guest_parts',True),
    # V3-buffers (runtime/v3_buffers.c): the setup-kind gate of the menu player manager's double-buffered model holders.
    0x8951B0:('mk8_hook_v3_buffers',True),
    # V3-cursor (runtime/v3_cursor.c): the cursor the cell virtual 0x8BEB3C gives its cell's transform to.
    0x8BEB6C:('mk8_hook_v3_cell_cursor',True),
    # V3-kart cursors (runtime/v3_kpcursor.c): players 5..8's own KPSlotCursor in the five- to eight-player kart select.
    0x4C1700:('mk8_v3k_bind',True),
    0x4C3AD0:('mk8_v3k_bind',True),
    0x4C2688:('mk8_v3k_show',True),
    0x44342C:('mk8_hook_v3k_row',True),
    0x4C2E34:('mk8_hook_v3k_confirm',True),
    0x4C2A38:('mk8_hook_v3k_cancel',True),
    0x49ADD8:('mk8_hook_v3k_phase',True),
    # V3-hotkey (runtime/v3_hotkey.c): Hotkey::UpdateAll also serves players 6..8 of the kart-parts scene.
    0x8C4648:('mk8_hook_v3h_gate',True),
    # V3-models (runtime/v3_models.c): a race model holder built for four views gets the race's view count.
    0x69EE64:('mk8_hook_v3m_holder',True),
    # V3-view5 (runtime/v3_view5.c): player 5's camera on layer 11.
    0x3C46F0:('mk8_hook_v3f_camera',True),
    # V3-start (runtime/v3_start.c): each player's character-select cursor starts on a character of its own.
    0x4B7A60:('mk8_v3_start_place',True),
    # V3-view78 (runtime/v3_view78.c): race views 7 and 8 on layers 14 and 15, built in the RLM init.
    0x3CBA4C:('mk8_hook_v3e_layers',True),
    # V3-hud (runtime/v3_hud.c): 3x2 / 4x2 divider panes and the map placement for five to eight players.
    0x532244:('mk8_v3u_setup',True),
    0x532AB4:('mk8_v3u_map',True),
    0x536338:('mk8_v3u_map',True),
    # V3-hudp (runtime/v3_hudp.c): P5..P8's own race HUD pages 0x92..0x95.
    0x5327EC:('mk8_hook_v3w_records',True),
    # V3-hudp: Switch 2's player colours for pads 4..7 (a b at the entry of 0x87AC1C; a bl in 0x420BAC).
    0x87AC1C:('mk8_hook_v3w_padcolour',False),
    0x420C24:('mk8_hook_v3w_hudcolour',True),
    # V3-hudp: the Race page starts and updates HUD-data records 5..count-1 too.
    0x534838:('mk8_hook_v3w_start',True),
    0x534F34:('mk8_hook_v3w_update',True),
    # V3-pads (runtime/v3_pads.c): 16-entry pad tables (F3).
    0x7D6450:('mk8_v3q_tab98',True),
    0x7D6460:('mk8_v3q_taba0',True),
    0x7D646C:('mk8_v3q_taba8',True),
    # V3-pool16 (runtime/v3_pool16.c): the character pool's 16 slots.
    0x891764:('mk8_v3z_ctor',True),
    0x3DA568:('mk8_v3z_create',True),
    0x89EB18:('mk8_v3z_lookup',True),
    0x3DC128:('mk8_v3z_preload',True),
    0x89EB30:('mk8_hook_v3z_entry',True),
    0x89EF3C:('mk8_hook_v3z_refcount',True),
    0x3DEFD4:('mk8_v3z_tick',True),
    0x3DBDF8:('mk8_hook_v3z_mark',True),
    0x891B74:('mk8_v3z_ctor_p4',True),
    0x3DA5D0:('mk8_v3z_create_p4',True),
    0x89F9D0:('mk8_v3z_lookup_p4',True),
    0x3DC190:('mk8_v3z_preload_p4',True),
    0x89F9E8:('mk8_hook_v3z_entry_p4',True),
    0x89FE28:('mk8_hook_v3z_refcount_p4',True),
    0x3DBEB8:('mk8_hook_v3z_mark_p4',True),
    0x891C30:('mk8_v3z_ctor_p5',True),
    0x3DA5F4:('mk8_v3z_create_p5',True),
    0x8A078C:('mk8_v3z_lookup_p5',True),
    0x3DC204:('mk8_v3z_preload_p5',True),
    0x8A07A4:('mk8_hook_v3z_entry_p5',True),
    0x8A0BE8:('mk8_hook_v3z_refcount_p5',True),
    0x3DBF78:('mk8_hook_v3z_mark_p5',True),
    0x89187C:('mk8_v3z_ctor_p2',True),
    0x3DA58C:('mk8_v3z_create_p2',True),
    0x89F594:('mk8_v3z_lookup_p2',True),
    0x3DC154:('mk8_v3z_preload_p2',True),
    0x89F904:('mk8_hook_v3z_release_p2',True),
    0x3DBE4C:('mk8_hook_v3z_mark_p2',True),
    0x891994:('mk8_v3z_ctor_p3',True),
    0x3DA5AC:('mk8_v3z_create_p3',True),
    0x8A0390:('mk8_v3z_lookup_p3',True),
    0x3DC1BC:('mk8_v3z_preload_p3',True),
    0x8A06C8:('mk8_hook_v3z_release_p3',True),
    0x3DBF10:('mk8_hook_v3z_mark_p3',True),
    0x891C3C:('mk8_v3z_ctor_p6',True),
    0x3DA618:('mk8_v3z_create_p6',True),
    0x8A0D54:('mk8_v3z_lookup_p6',True),
    0x3DC258:('mk8_v3z_preload_p6',True),
    0x8A0D6C:('mk8_hook_v3z_entry_p6',True),
    0x8A1210:('mk8_hook_v3z_refcount_p6',True),
    0x3DC098:('mk8_hook_v3z_mark_p6',True),
    # V3-group (runtime/v3_group.c): the race's player group takes eight members (crash 2).
    0xAC1B4:('mk8_hook_v3x_register',True),
    0xAB314:('mk8_v3x_flags',False),
    # V3-camslot (runtime/v3_camslot.c): the render engine's per-view camera slots take eight views.
    0x3C72D8:('mk8_hook_v3c_slot',True),
    0x3C7374:('mk8_hook_v3c_slot',True),
    0x3C5E68:('mk8_hook_v3c_read',True),
    0x406B6C:('mk8_hook_v3w_register',True),
    0x547BD4:('mk8_hook_v3w_cell',True),
    0x547C6C:('mk8_hook_v3w_player',True),
    0x547D30:('mk8_hook_v3w_scale',True),
    0x533750:('mk8_v3w_close',True),
    0x5357BC:('mk8_hook_v3w_pause',True),
    # Stage A: guarded Ounce parent preload only; native CSEL replayed in stub.
    0x53C6BC:('mk8_hook_v3_pause_page',True),
    # Stage B pause guide on the Ounce page only (mk8_v3pg[0] != 0): count, 8pl names, loop to 8,
    # SingleMultiChange frame 2/3, ownership bits for players 4..7. Each BL stub replays its instruction.
    0x53D1E4:('mk8_hook_v3pg_count',True),
    0x53D210:('mk8_hook_v3pg_name',True),
    0x53D4E8:('mk8_hook_v3pg_name',True),
    0x53D504:('mk8_hook_v3pg_loop',True),
    0x51BAD4:('mk8_hook_v3pg_frame',True),
    0x51C200:('mk8_hook_v3pg_mask',True),
    # Pause guide children ask the descriptor getter for their player (+0xC8): players 4..7 get the
    # module's sidecar descriptors instead of the system descriptor (4) or player 1's (5..7).
    0x51C2DC:('mk8_extended_get_handle',True),
    0x51C904:('mk8_extended_get_handle',True),
    # Pause init, after its players 0..3 loop: scene gate bits 4..n-1 in page+0x1A8 (multiplayer only).
    0x53E27C:('mk8_hook_v3pg_bits',True),
    # V3-pause-owner (runtime/v3_pause_owner.S): the owner decrement of the pause open (owner 4..7 -> proxy slot owner & 3,
    # real owner recorded) and the cursor poll's descriptor read (the proxy slot reads the real owner's pad on that page).
    0x53E06C:('mk8_hook_v3po_owner',True),
    0x8C0660:('mk8_hook_v3po_poll',True),
    # V3-pause-owner, the Quit dialog (runtime/v3_pause_owner.S): the B cancel descriptor read of the dialog page's input
    # virtual (the dialog opened by the proxied pause page reads the real owner's pad for slot k).
    0x49DE38:('mk8_hook_v3po_dlgb',True),
    # V3-dialog-layer (runtime/v3_dialog_layer.S): the getter call of the dialog page open whose result is unused; the dialog
    # is put on layer 18 when its requester page is on a mod layer (13..0xFE), else back on 12, then the native getter runs.
    0x49D418:('mk8_hook_v3dl_open',True),
    # V3-turntables (runtime/v3_turntables.c): the menu row owner's init, setup (a tail branch) and update, each running the
    # native function and then the same step for the four extra rows of players 5..8. The six D1 row-thunk records above go to
    # its stubs, which fall back to the D1 stubs.
    0x425B90:('mk8_v3tt_init',True),
    0x426010:('mk8_v3tt_setup',False),
    0x42624C:('mk8_v3tt_update',True),
    # V3-parts-icons (runtime/v3_parts_icons.c): the part icon load when character select is left: the cache's reset, the
    # descriptor getter, the per-player request and the loader's start. Native at 1..4 players.
    0x4BB2F0:('mk8_v3pi_begin',True),
    0x4BB320:('mk8_v3pi_desc',True),
    0x4BB34C:('mk8_v3pi_request',True),
    0x4BB360:('mk8_v3pi_commit',True),
    0x40C3D8:('mk8_v3pi_cache_init',True),                   # ... and the cache's constructor call
    # V3-cell-mark (runtime/v3_cell_mark.c): a character cell keeps its chosen plate and its raised look for players 5..8 too.
    0x43B77C:('mk8_v3cm_decided',True),
    0x43B654:('mk8_v3cm_hovered',True),
    0x43B6D0:('mk8_v3cm_hovered',True),
    # V3-mii-seat (runtime/v3_mii_seat.c): the driver's constructor finds the Mii of a menu entry that shows player 1's racer.
    0xD4F14:('mk8_v3_mii_seat',True),
    0xD51E8:('mk8_v3_mii_seat',True),
    0xD5310:('mk8_v3_mii_seat',True),
    # V3-preview-pad (runtime/v3_preview_pad.c): the menu's preview karts of players 5..8 read no pad.
    0x179770:('mk8_v3_preview_pad',True),
    # End-of-GP at 5..8 humans (runtime/v3_gp_end.S, V3-GP-end; re-pointed from runtime/v3_voice_guard.S). The RecorderVoice
    # playback entry (B record): 1..4 humans run natively; 5..8 skip a frame whose event count exceeds the recorder's capacity.
    0x3A8484:('mk8_hook_v3ge_voice',False),
    # The award setup's human count: capped at 8 (4 with mk8_v3ge_off), so humans 5..8 count toward the cup's award grade.
    0x5519E4:('mk8_hook_v3ge_count',True),
    # Keep/Throw item step 0x17A28: the holder's ItemOwner lookup is bounded (v3_voice_guard.S); 0x17A9C skips the
    # native lookup (REPLACEMENTS).
    0x017A98:('mk8_hook_v3_item_owner',True),
    # Racer-position helper 0xD0C68: a stale view slot falls back to slot 0, and for 5..8 humans so does an index past the
    # table's built slot count (v3_gp_end.S, re-pointed from v3_voice_guard.S).
    0x0D0CD8:('mk8_hook_v3ge_view',True),
    # V3-GP-end (d): the replay loader's local-seat test. 5..8 humans leave fewer than 12 of the 16 seats: lend the last ones.
    0x87A628:('mk8_hook_v3ge_replay_seat',True),
    # V3-GP-end (a): the award evaluators' seven human -> seat reads (index 4..7 from the racer entry map) and eight status-slot
    # addresses (index 4..7 in the module shadow). Every stub replays the native word for index 0..3.
    0x551A08:('mk8_hook_v3ge_seat_551A08',True),
    0x551BA0:('mk8_hook_v3ge_seat_551BA0',True),
    0x552088:('mk8_hook_v3ge_seat_552088',True),
    0x552E9C:('mk8_hook_v3ge_seat_552E9C',True),
    0x553158:('mk8_hook_v3ge_seat_553158',True),
    0x5534D8:('mk8_hook_v3ge_seat_5534D8',True),
    0x553AA4:('mk8_hook_v3ge_seat_553AA4',True),
    0x551A44:('mk8_hook_v3ge_slot_551A44',True),
    0x551A70:('mk8_hook_v3ge_slot_551A70',True),
    0x551A8C:('mk8_hook_v3ge_slot_551A8C',True),
    0x551AA4:('mk8_hook_v3ge_slot_551AA4',True),
    0x551BE0:('mk8_hook_v3ge_slot_551BE0',True),
    0x552110:('mk8_hook_v3ge_slot_552110',True),
    0x552F24:('mk8_hook_v3ge_slot_552F24',True),
    0x553034:('mk8_hook_v3ge_slot_553034',True),
    # V3-GP-end (b): the RecorderVoice playback's two calls. 5..8 humans: the sound object only when its chain checks out, and
    # no play call without one; 1..4 tail-branch to the native callees.
    0x3A8528:('mk8_hook_v3ge_voice_d',True),
    0x3A8538:('mk8_hook_v3ge_voice_play',True),
    0x51CBD0:('mk8_extended_get_handle',True),
    0x4BC554:('mk8_hook_s2_guard_13d234',True),
    0x4BC574:('mk8_hook_s2_guard_13d2bc',True),
    0x8C4AA0:('mk8_hook_v3po_desc_btn',True),
    0x8C4DF0:('mk8_hook_v3po_desc_btn',True),
    0x8C527C:('mk8_hook_v3po_desc_btn',True),
    0x8CC970:('mk8_hook_s2_poll',True),
    0x8C074C:('mk8_hook_s2_curtick',False),
    # S2-D: P5 (and P6..P8) press A to choose a character. 0x8C4660 is the p = 4 pane gate the native instruction of Hotkey::UpdateAll
    # (the cell panes carry the mask 0x8000000F, so the native gate is false for every cell and p = 5..7 are not dispatched at all):
    # the stub serves the M4 cell panes for 5 <= R <= 8. 0x435A84 is the row lock the native instruction of Cell::Decide, which clamps
    # p >= 4 to row 0 (player 1's row): the stub locks the sidecar row for p = 4..7 and skips the native. Both tail-branch to the
    # native for R <= 4, for p < 4 and for any other pane class or scene.
    0x8C4660:('mk8_hook_s2d_gate',True),
    0x435A84:('mk8_hook_s2d_lock',True),
    # The "buy the Booster Course Pass" notice closes on a refused pick: the row unlock clamps p >= 4 to row 0 (runtime/s2_pick.c).
    0x4B93C4:('mk8_s2_refused',True),
    # ... and the notice asks for a valid controller of each of the R players; the native getter serves index 4 with an entry that is
    # not a player's and 5..7 with entry 0, so with R >= 5 the check never passed and the controller applet came back for ever.
    0x492194:('mk8_extended_get_handle',True),
    0x492550:('mk8_extended_get_handle',True),
    # C12 V2.1: the view directors Z of the race camera director M. 0xCEE50 is the capacity literal the native instruction of M's
    # view-director array in the M init 0xCEDC4 (one Z per unit): a BL to a stub that returns 6 with mk8_v21_on and five or six
    # humans, else the native 4, and keeps every other register and NZCV. 0x7F843C is the entry of the ctx record flipper,
    # whose clamp sends k >= 5 to record 0 (P1's view): a B to a stub that returns for k >= 5 and runs the native below.
    0xCEE50:('mk8_hook_v21_count',True),
    0x7F843C:('mk8_hook_v21_ctxflip',False),
    # CS2: the 5..8 player character select laid out as on Switch 2. They replace the static records 0xEEB550 (`Multi` ->
    # `8pl`), 0x4BE8EC (`mov w20, #8`) and 0x4BED74 (`orr w8, w8, #0xff`), which forced the 8pl layout on every Multi session.
    # 0x4BE6E8 is the entry of the layout-name picker (B: the module's _6pl/_8pl name for the Multi scene with R 5..6 / 7..8,
    # else the native); in the loader 0x4BE764, 0x4BE8EC is the Multi child count the native instruction (N = 4, 6 or 8), 0x4BEBC0 the
    # L_Name toggle selector the native instruction (the Switch 2 toggle over all N for N > 4), 0x4BECE4 the L_CameraPlay guard
    # the native instruction (skipped for N > 4) and 0x4BED74 the child mask the native instruction ((1 << N) - 1 for N > 4). Every
    # stub returns the native value for R <= 4.
    0x4BE6E8:('mk8_hook_cs2_pick',False),
    0x4BE8EC:('mk8_hook_cs2_count',True),
    0x4BEBC0:('mk8_hook_cs2_name',True),
    0x4BECE4:('mk8_hook_cs2_camera',True),
    0x4BED74:('mk8_hook_cs2_mask',True),
    # C12 V2.2: race cameras for five and six humans. 0x87CF9C is the native instruction in case 1 of the race-state handler 0x87CB78
    # (w8 = the human count): a BL to a stub that gives view director Z_4 racer 4 and makes Z_5 the race cam (five humans) or
    # gives it racer 5 (six) when mk8_v22_on is set, then executes the compare for the native `b.ne`.
    0x87CF9C:('mk8_hook_v22_race',True),
    # CS2-G: the entry of the character-select scene's per-player name setter 0x4B4248(scene, p, sel, arg), which hands 0x4BE204
    # the L_Name child p of the page [scene + 0x728], or 0 when the page has no child p. p < 4 runs the native unchanged; for
    # p >= 4 the stub returns at once when child p is missing or null (the page is built before the player count is chosen).
    0x4B4248:('mk8_hook_cs2g_lname',False),
    # SCM: the 5..8 player character-select scenes as on Switch 2. 0x404DE4 registers Parts M6/M8 after Parts M4 (0x404C04,
    # above, registers Lyt M6/M8 and Chara M6/M8); 0x4BCB2C gives Chara M6/M8 the Lyt M6/M8 in the CharaM4 init; the seven
    # selector answers become 0x8E/0x90 (R 5..6) or 0x8F/0x91 (R 7..8) in place of the M4 id; the fourteen id-range reads see
    # 0x8E/0x8F as 0x2E and 0x90/0x91 as 0x31, and the Lyt loader sees 0x8C/0x8D as 0x16. Every stub returns the native value
    # for R <= 4 and for any other id. The M5a scene-count record 0x4BCB04 is retired.
    0x404DE4:('mk8_hook_scm_reg_b',True),
    0x4BCB2C:('mk8_hook_scm_chara_lyt',True),
    0x4B0F38:('mk8_hook_scm_sel_0',True),
    0x4CBA08:('mk8_hook_scm_sel_1',True),
    0x4CBB6C:('mk8_hook_scm_sel_2',True),
    0x4CCC5C:('mk8_hook_scm_sel_3',True),
    0x495BD0:('mk8_hook_scm_sel_4',True),
    0x4B89C0:('mk8_hook_scm_sel_5',True),
    0x4CDEC4:('mk8_hook_scm_sel_6',True),
    0x4B70DC:('mk8_hook_scm_range_0',True),
    0x4B73E8:('mk8_hook_scm_range_1',True),
    0x4B8D00:('mk8_hook_scm_range_2',True),
    0x4BA9DC:('mk8_hook_scm_range_3',True),
    0x4BADF0:('mk8_hook_scm_range_4',True),
    0x4BB3C0:('mk8_hook_scm_range_5',True),
    0x4BB564:('mk8_hook_scm_range_6',True),
    0x4C07DC:('mk8_hook_scm_range_7',True),
    0x4C2324:('mk8_hook_scm_range_8',True),
    0x4C2F10:('mk8_hook_scm_range_9',True),
    0x4C3194:('mk8_hook_scm_range_10',True),
    0x4C3218:('mk8_hook_scm_range_11',True),
    0x4C3378:('mk8_hook_scm_range_12',True),
    0x4C3428:('mk8_hook_scm_range_13',True),
    0x4BE78C:('mk8_hook_scm_lyt_self',True),
    # CHN: character select with N = 6 / 8 for five to eight players. 0x13D238 (the P8 stub's resume inside the entry writer)
    # returns for a player 5..8 whose table entry was not built, instead of handing 0x147F18 a null view (the m5-v25 fault at
    # 0x147F4C); 0x13D2BC (the model setter) builds the entry as the P8 stub does and returns when it still does not exist. The
    # five preview-queue clamps give players 5..8 of the Chara M6/M8 objects their own queue in the object's sidecar. All B
    # records; every stub keeps the native word or answer for p < 4.
    0x13D238:('mk8_hook_chn_tbl',False),
    0x13D2BC:('mk8_hook_chn_bc',False),
    0x4B4DA4:('mk8_hook_chn_q_push',False),
    0x4BC388:('mk8_hook_chn_q_reset',False),
    0x4B907C:('mk8_hook_chn_q_consume',False),
    0x4B5260:('mk8_hook_chn_q_cell',False),
    0x4BB124:('mk8_hook_chn_q_any',False),
    # CNE: the menu's player table built with eight entries at boot, as Switch 2 does. 0x13D5C8 is the builder's count read
    # the native instruction (8 for the menu table whose native count is 4; every race keeps its count), 0x13D8CC the loop's
    # loader wait the native instruction (then manager slot i and the racer update for i = 4..7), 0x13D960 the loop-end count reload
    # the native instruction (the view row of entries 4..7 = i, manager slot i put back). All BL.
    0x13D5C8:('mk8_hook_cne_count',True),
    0x13D8CC:('mk8_hook_cne_prepare',True),
    0x13D960:('mk8_hook_cne_entry',True),
    # CNE v2: 0x8B0194 is the native instruction in 0x8B0160 (the racer of player i through its seat A[i]); a null seat record (A[i] = -1
    # before player i is seated, as for entries 4..7 at boot: the m5-v27 fault at 0x875EF4) becomes player 1's.
    0x8B0194:('mk8_hook_cne_seat',True),
    # CNE-layout: 0x58848 is the native instruction in 0x5876C, the ctor of the builder's view list [table + 0xB0] (one 0x2B0
    # element per entry); for the eager menu build it answers the table's own count, so entries 4..7 get their elements
    # (the m5-v30 boot fault at 0x5F9A4 through 0x13F430 -> 0x5AB7C -> 0x714A0).
    0x58848:('mk8_hook_cne_elements',True),
    # CNE-units: the entry of the director create tree 0x4DD70 (slot 0x60 of every director). The outermost tree of a menu
    # runs with the setup word [setup + 0x180] raised 4 -> 8, so every director of the menu scene sizes its per-racer lists
    # for eight as on Switch 2 (m5-v31: [[scene + 0x218] + 0x68] was four wide); the word is put back afterwards.
    0x4DD70:('mk8_hook_cne_tree',False),
}


def extent(path):
    with path.open('rb') as source:
        header = source.read(0x100)
    if len(header) != 0x100 or header[:4] != b'NSO0':
        raise ValueError(f'Invalid NSO header: {path.name}')
    _, address, size, bss = struct.unpack_from('<4I',header,0x30)
    return (address + size + bss + 0xFFF) & ~0xFFF, header[0x40:0x60]


def branch(source, target, link=False):
    delta = target-source
    if delta % 4 or not -(1<<27) <= delta < (1<<27):
        raise ValueError('Guest hook is out of AArch64 branch range')
    opcode=0x94000000 if link else 0x14000000
    return struct.pack('<I',opcode | ((delta >> 2) & 0x3FFFFFF)).hex().upper()


def generate(exefs):
    original = orig_words.load(exefs)
    main_size, _ = extent(exefs/'main')
    sdk_size, sdk_id = extent(exefs/'subsdk0')
    if sdk_id != SUBSDK0_ID or main_size+sdk_size != MAIN_TO_MODULE:
        raise ValueError('The ExeFS layout does not match the verified guest-module placement')
    build = ROOT/'runtime/build'
    manifest = json.loads((build/'manifest.json').read_text())
    module = build/'subsdk1'
    if hashlib.sha256(module.read_bytes()).hexdigest() != manifest['sha256']:
        raise ValueError('Guest module does not match its build manifest')
    patches = dict(REPLACEMENTS)
    patches.update({site: original.bytes(source, 4).hex().upper() for site, source in MOVED.items()})
    for site,(symbol,link) in HOOKS.items():
        patches[site] = branch(site,MAIN_TO_MODULE+manifest['entry_offsets'][symbol],link)
    selection_hooks = {int(site, 16): hook for site, hook in manifest['selection_hooks'].items()}
    if selection_hooks.keys() != SELECTION_SITES:
        raise ValueError('Selection hooks do not match the reviewed source contract')
    for site, hook in selection_hooks.items():
        if hook['original_bytes_le'] != original.bytes(site, 4).hex():
            raise ValueError(f'Selection hook contract mismatch at {site:#x}')
        patches[site] = branch(site, MAIN_TO_MODULE + hook['module_offset'], True)
    status_hooks = {int(site, 16): hook for site, hook in manifest['status_hooks'].items()}
    if status_hooks.keys() != STATUS_SITES:
        raise ValueError('Status hooks do not match the reviewed source contract')
    for site, hook in status_hooks.items():
        if hook['original_bytes_le'] != original.bytes(site, 4).hex():
            raise ValueError(f'Status hook contract mismatch at {site:#x}')
        patches[site] = branch(site, MAIN_TO_MODULE + hook['module_offset'], False)
    if patches.keys() != SITES.keys():
        raise ValueError('Patch locations and original-byte checks have diverged')
    lines = [f'@nsobid-{BUILD_ID.hex().upper()}', '@flag offset_shift 0x100',
             '@flag print_values', '', '// MK8D Local Multiplayer: 2-8 local players (MK8D 4.0.0 only). Tested in suyu; see INSTALL.md.',
             '// Generated by generate_patch.py; requires its paired subsdk1 module.', '@enabled']
    lines += [f'{site:08X} {replacement}' for site,replacement in sorted(patches.items())]
    output = ROOT/'exefs'
    output.mkdir(exist_ok=True)
    (output/'eight-player.pchtxt').write_text('\n'.join(lines)+'\n')
    shutil.copy2(module,output/'subsdk1')
    (output/'module-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'Generated {len(patches)} guarded records and the matching guest module at {output}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exefs',type=Path,help='Original local v4.0.0 ExeFS directory')
    args=parser.parse_args()
    generate(args.exefs)
