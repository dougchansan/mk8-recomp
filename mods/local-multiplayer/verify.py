"""Check the prototype against an original local main NSO; never modify the input."""

from collections.abc import Mapping
import hashlib
import json
from pathlib import Path
import struct
import sys

BUILD_ID = bytes.fromhex('2C336A9BCF79C3040CE506CDD391B578').ljust(32, b'\0')
SITES = {
    # Stage A pause parent resource selector.
    0x53C6BC: 4,
    # Stage B pause guide (runtime/v3_pause_guide.S).  (x2);
    #;;.
    0x53D1E4: 4,
    0x53D210: 4,
    0x53D4E8: 4,
    0x53D504: 4,
    0x51BAD4: 4,
    0x51C200: 4,
    # Pause guide child descriptor getters.
    0x51C2DC: 4,
    0x51C904: 4,
    0x51CBD0: 4,
    # Pause init, after the players 0..3 loop.
    0x53E27C: 4,
    # V3-pause-owner: the pause open's owner decrement and the cursor poll's descriptor read.
    0x53E06C: 4,
    0x8C0660: 4,
    # V3-pause-owner: the dialog page's B cancel descriptor read. V3-dialog-layer: the dialog page open's unused getter call.
    0x49DE38: 4,
    0x49D418: 4,
    # V3-turntables: the menu row owner's init, setup and update calls.
    0x425B90: 4, 0x426010: 4, 0x42624C: 4,
    # V3-parts-icons: the four calls of the part icon load at the end of character select.
    0x4BB2F0: 4, 0x4BB320: 4, 0x4BB34C: 4, 0x4BB360: 4, 0x40C3D8: 4,
    # V3-cell-mark: three tests in the character cell's look functions.
    0x43B77C: 4, 0x43B654: 4, 0x43B6D0: 4,
    # V3-mii-seat: the three seat lookups in the driver's constructor.
    0xD4F14: 4, 0xD51E8: 4, 0xD5310: 4,
    # V3-preview-pad: the pad lookup of a kart's race controls.
    0x179770: 4,
    # RecorderVoice playback entry and its two calls.
    0x3A8484: 4, 0x3A8528: 4, 0x3A8538: 4,
    # Award evaluator setup, the evaluators' seat reads and status-slot addresses.
    0x5519E4: 4,
    0x551A08: 4, 0x551BA0: 4, 0x552088: 4, 0x552E9C: 4, 0x553158: 4, 0x5534D8: 4, 0x553AA4: 4,
    0x551A44: 4, 0x551A70: 4, 0x551A8C: 4, 0x551AA4: 4, 0x551BE0: 4, 0x552110: 4, 0x552F24: 4, 0x553034: 4,
    # Keep/Throw item owner lookup..
    0x17A98: 4, 0x17A9C: 4,
    # Racer-position helper view slot.
    0xD0CD8: 4,
    # Replay loader: the local-seat test.
    0x87A628: 4,
    0x406DB8: 4,
    0x406C7C: 4,
    0x8CE11C: 4,
    0x8CE17C: 4,
    0x8CE18C: 4,
    # Native descriptor pool constructor: texture count from the device setup.
    0x614B78: 4,
    0x150D08: 4,
    # CNE-units: the native instruction (the null seat record) and the native instruction in the KartUnit update 0x150A90.
    0x150D2C: 4,
    0x150CD0: 4,
    # V3: the native instruction in the model-holder helpers 0x890BD8 / 0x890CBC, and the byte-store tails of the BtnCursor Outs.
    0x890C18: 4,
    0x890CE8: 4,
    0x821428: 4,
    0x442BDC: 4,
    0x442C68: 4,
    # V3-stands: the native instruction, the stand camera preset address in the row writer 0x147488.
    0x147544: 4,
    # V3-layout: the native instruction, the preview placement call of 0x147FD8.
    0x148040: 4,
    0x4B8738: 4,
    0x4B1C1C: 4,
    0x4B72EC: 4,
    # V3-buffers: the native instruction, the setup kind of player i in 0x8950EC.
    0x8951B0: 4,
    # V3-cursor: the native instruction, the cursor of player p in the cell virtual 0x8BEB3C.
    0x8BEB6C: 4,
    # V3-kart cursors: the two native instructions (bind, unbind), the native instruction (show), the Calc row the native instruction,
    # the decide/cancel cursor bases and the phase store the native instruction.
    0x4C1700: 4,
    0x4C3AD0: 4,
    0x4C2688: 4,
    0x44342C: 4,
    0x4C2E34: 4,
    0x4C2A38: 4,
    0x49ADD8: 4,
    # V3-hotkey: the native instruction, player 5's gate in Hotkey::UpdateAll 0x8C454C.
    0x8C4648: 4,
    # V3-models: the native instruction, the model holder's view count in 0x69ED94.
    0x69EE64: 4,
    # V3-view5: the native instruction, right after the frame hook in 0x3C46A8.
    0x3C46F0: 4,
    # V3-start: the native instruction, the chara page's saved-pick placement of player p in 0x4B7338.
    0x4B7A60: 4,
    # V3-view78: the native instruction, the ThumbnailHeap store in the RLM init 0x3CA1DC.
    0x3CBA4C: 4,
    # V3-hud: the native instruction (the HUD setup's map builder call) and the two native instructions (the map placement).
    0x532244: 4,
    0x532AB4: 4,
    0x536338: 4,
    # V3-hudp: the HUD page registration, init (cell, HUD-data index, root scale) and the close and pause walks.
    0x406B6C: 4,
    0x547BD4: 4,
    0x547C6C: 4,
    0x547D30: 4,
    0x533750: 4,
    0x5357BC: 4,
    0x5327EC: 4,
    0x87AC1C: 4,
    0x420C24: 4,
    0x534838: 4,
    0x534F34: 4,
    # V3-pads: the three native instructions of the pad pool init.
    0x7D6450: 4,
    0x7D6460: 4,
    0x7D646C: 4,
    # V3-pool16: the character pool's sites.
    0x891764: 4,
    0x3DA568: 4,
    0x89EB18: 4,
    0x3DC128: 4,
    0x89EB30: 4,
    0x89EF3C: 4,
    0x3DEFD4: 4,
    0x3DBDF8: 4,
    0x891B74: 4,
    0x3DA5D0: 4,
    0x89F9D0: 4,
    0x3DC190: 4,
    0x89F9E8: 4,
    0x89FE28: 4,
    0x3DBEB8: 4,
    0x891C30: 4,
    0x3DA5F4: 4,
    0x8A078C: 4,
    0x3DC204: 4,
    0x8A07A4: 4,
    0x8A0BE8: 4,
    0x3DBF78: 4,
    0x89187C: 4,
    0x3DA58C: 4,
    0x89F594: 4,
    0x3DC154: 4,
    0x89F904: 4,
    0x3DBE4C: 4,
    0x891994: 4,
    0x3DA5AC: 4,
    0x8A0390: 4,
    0x3DC1BC: 4,
    0x8A06C8: 4,
    0x3DBF10: 4,
    0x891C3C: 4,
    0x3DA618: 4,
    0x8A0D54: 4,
    0x3DC258: 4,
    0x8A0D6C: 4,
    0x8A1210: 4,
    0x3DC098: 4,
    0xAC1B4: 4,
    0xAB314: 4,
    0x3C72D8: 4,
    0x3C7374: 4,
    0x3C5E68: 4,
    # V3-layout: the call of the model matrix setter of 0x14805C.
    # V3-parts row: the native instruction, the parts entry's row placement.
    0x4C16CC: 4,
    # V3-parts state: the parts-state bases, the page-0x27 pane stores and the cursor-row bases of the parts class.
    0xCE0AC: 4,
    0xCE1BC: 4,
    0x4BFC8C: 4,
    0x4C17BC: 4,
    0x4C1998: 4,
    0x4C13F4: 4,
    0x4C2500: 4,
    0x4C2574: 4,
    0x4C25F0: 4,
    0x4C27E4: 4,
    0x4C28BC: 4,
    0x4C2948: 4,
    0x4C2A0C: 4,
    0x4C2A68: 4,
    0x4C2DBC: 4,
    0x4C2EA4: 4,
    0x4C3C20: 4,
    0x4C3C60: 4,
    0x4C3CDC: 4,
    0x4C3D7C: 4,
    0x4C3E88: 4,
    # V3-parts: the Lyt kind compare and load in 0x469390, the parts scene's descriptor getters and record lookups.
    0x4695D4: 4,
    0x4695E4: 4,
    0x4C037C: 4,
    0x4C0508: 4,
    0x4C1AB8: 4,
    0x4C2714: 4,
    0x4C2868: 4,
    0x4C3778: 4,
    0x4C3FDC: 4,
    0x4C0380: 4,
    0x4C050C: 4,
    0x4C377C: 4,
    0x4BA6B0: 4,
    0x4D92F4: 4,
    0x4D97B4: 4,
    0x7D5B1C: 4,
    0x7D5B30: 4,
    0x7D5B34: 4,
    0x7D5B3C: 4,
    0x7D5C44: 4,
    0x629764: 4,
    0x3DE7C4: 4,
    0x408F54: 4,
    0x408F80: 4,
    0x408FAC: 4,
    0x4BC7FC: 4,
    0x0CA20C: 4,
    0x0CA220: 4,
    0x87AAA8: 4,
    0x0CA504: 4,
    0x3FDBB4: 4,
    0x87F10C: 4,
    0x8CF56C: 4,
    0x402C24: 4,
    0x3FDBE0: 4,
    0x3FDBE4: 4,
    0x3FDBE8: 4,
    0x3FDBEC: 4,
    0x3FDEF8: 4,
    0x3FDEFC: 4,
    0x3FDF00: 4,
    0x3FDF04: 4,
    0x3FD358: 4,
    0x3FDE74: 4,
    0x4B9564: 4,
    0x4BA82C: 4,
    0x7365E4: 4,
    0x8CD100: 4,
    0x404C04: 4,
    0x4B2768: 4,
    0x8CF600: 4,
    0x430CEC: 4,
    0x13D234: 4,
    0x13D820: 4,
    0x7F3A28: 4,
    0x7F3AB8: 4,
    0x892224: 4,
    0x3D6560: 4,
    0x3C72DC: 4,
    0x3C5E6C: 4,
    0x3CB7F0: 4,
    0x4068C0: 4,
    0x406BD0: 4,
    0x406CCC: 4,
    # M5a guest package v1: seat-join call, layout-kind index and the six row-owner thunk loads
    # The scene-count constant 0x4BCB04 is retired by SCM (the M6/M8 factories set N).
    0x875504: 4,
    0x13E40C: 4,
    0x4274DC: 4,
    0x4274E8: 4,
    0x4274F0: 4,
    0x4274F8: 4,
    0x42750C: 4,
    0x42752C: 4,
    # M5b: the native instruction in the race screen context builder's record loop.
    0x7F7ED0: 4,
    # M5a-v2: the validity BL, the applet-result BL, the vt[0x30] entry and the five
    # handheld ordinals.
    0x4BA894: 4,
    0x872348: 4,
    0xCB418: 4,
    0xC9E74: 4,
    0x7DEA7C: 4,
    0x7DEBA0: 4,
    0x7DED64: 4,
    0x7DEE78: 4,
    # C7-S0: first instruction of the seven guarded manager natives and of the UI input getter.
    0x8BF908: 4,
    0x8CAD28: 4,
    0x8C04B8: 4,
    0x8C0D9C: 4,
    0x8C0478: 4,
    0x8C0548: 4,
    0x8C0004: 4,
    0x8CF66C: 4,
    # C8: the five D-map stores, the kind-0 loop bound
    #, the getter call and the SetKind call.
    0x879314: 4,
    0x8793C8: 4,
    0x879B68: 4,
    0x879ED0: 4,
    0x87BE24: 4,
    0x4BAF8C: 4,
    0x4BAFB8: 4,
    0x4BAFC8: 4,
    # V1: the first four words of the kind-0 layer draw ( and three stp: all PC-independent,
    # replayed by the trampoline, of which only the first is patched) and the first word of the per-frame
    # camera rebind.
    0x694558: 16,
    0x3CBFA8: 4,
    # C7-S1: the poll wrapper's tail the native instruction, the Chara manager reset call the native instruction, the cursor
    # builder's native instruction, the tick's native instruction and the three instructions of
    # the cursor update 0x8C074C that read the focus owner, the cursor and the row base.
    0x8C05E4: 4,
    0x4B5DE4: 4,
    0x49AC90: 4,
    0x8C073C: 4,
    0x8C0798: 4,
    0x8C07E4: 4,
    0x8C0800: 4,
    # C9: the SetPad call the native instruction in the assign virtual 0xCBECC and the native instruction
    # at each of the two exits of the pool reset 0x7D5E20.
    0xCBF1C: 4,
    0x7D5F44: 4,
    0x7D5F50: 4,
    # C10: the native instruction (native inverse of the applet-result setter) at 0x87B650 inside 0x87B5D0.
    0x87B650: 4,
    # C12: the two rect-writer calls, the per-frame camera bind, V2.0b's ordinary race owner attach
    # at 0x3C6BBC, and V2c's per-view record count of the race render owner, the literal
    # the native instruction at 0x3C49C4 on the default path of the owner creation 0x3C48E4.
    0x3CBD38: 4,
    0x3CC5FC: 4,
    0x3C46EC: 4,
    0x3C6BBC: 4,
    0x3C49C4: 4,
    # S2: the getter calls the native instruction in Hotkey::Update (0x8C46A8), the touch helpers (0x8C4AA0, 0x8C4DF0), Button::Update
    # (0x8C527C) and the scene handler 0x4BBBAC (0x4BBC7C); the IsSelected call the native instruction (0x8C472C); the native instruction (0x4BC4DC),
    # the native instruction (0x4BC124), the native instruction (0x4BC554), the native instruction (0x4BC574) in 0x4BBBAC; the poll wrapper call
    # the native instruction (0x8CC970) in the scene tick; and the first word the native instruction of the cursor update 0x8C074C.
    0x8C46A8: 4,
    0x8C472C: 4,
    0x4BBC7C: 4,
    0x4BC4DC: 4,
    0x4BC124: 4,
    0x4BC554: 4,
    0x4BC574: 4,
    0x8C4AA0: 4,
    0x8C4DF0: 4,
    0x8C527C: 4,
    0x8CC970: 4,
    0x8C074C: 4,
    # S2-D: the p = 4 pane gate the native instruction of Hotkey::UpdateAll 0x8C454C at 0x8C4660 and the row lock the native instruction of
    # Cell::Decide 0x435A34 at 0x435A84.
    0x8C4660: 4,
    0x435A84: 4,
    # DLC pick: the row unlock after a refused pick, in the scene's page-closed handler.
    0x4B93C4: 4,
    # ... and the two controller checks of the notice page (their descriptor getter calls).
    0x492194: 4,
    0x492550: 4,
    # C12 V2.1: the capacity literal the native instruction of M's view-director array in the M init 0xCEDC4 (0xCEE50), and the first word
    # the native instruction of the ctx record flipper 0x7F843C(ctx, k).
    0xCEE50: 4,
    0x7F843C: 4,
    # CS2: the first word the native instruction of the layout-name picker 0x4BE6E8; in the layout loader 0x4BE764 the Multi child
    # count the native instruction (0x4BE8EC), the L_Name toggle selector the native instruction (0x4BEBC0), the L_CameraPlay guard
    # the native instruction (0x4BECE4) and the child mask the native instruction (0x4BED74).
    0x4BE6E8: 4,
    0x4BE8EC: 4,
    0x4BEBC0: 4,
    0x4BECE4: 4,
    0x4BED74: 4,
    # C12 V2.2: the native instruction of race state 1 in the race-state handler 0x87CB78 (after the native instruction at 0x87CF98).
    0x87CF9C: 4,
    # CS2-G: the first word the native instruction of the character-select scene's per-player name setter 0x4B4248.
    0x4B4248: 4,
    # SCM: the native instruction after the Parts M4 registration (0x404DE4); the CharaM4 init's Lyt id the native instruction (0x4BCB2C); the
    # selector answers the native instruction (0x4B0F38, 0x4CBA08, 0x4CBB6C), the native instruction (0x4CCC5C) and the native instruction
    # (0x495BD0, 0x4B89C0, 0x4CDEC4); the id-range reads (base 0x2F / 0x2C); the Lyt loader's native instruction.
    0x404DE4: 4,
    0x4BCB2C: 4,
    0x4B0F38: 4,
    0x4CBA08: 4,
    0x4CBB6C: 4,
    0x4CCC5C: 4,
    0x495BD0: 4,
    0x4B89C0: 4,
    0x4CDEC4: 4,
    0x4B70DC: 4,
    0x4B73E8: 4,
    0x4B8D00: 4,
    0x4BA9DC: 4,
    0x4BADF0: 4,
    0x4BB3C0: 4,
    0x4BB564: 4,
    0x4C07DC: 4,
    0x4C2324: 4,
    0x4C2F10: 4,
    0x4C3194: 4,
    0x4C3218: 4,
    0x4C3378: 4,
    0x4C3428: 4,
    0x4BE78C: 4,
    # CHN: the native instruction of the entry writer 0x13D234 (0x13D238, the P8 stub's resume); the first word
    # the native instruction of the model setter 0x13D2BC; the five preview-queue clamps (0x4B4DA4,
    # 0x4BC388, 0x4B907C, 0x4B5260, 0x4BB124).
    0x13D238: 4,
    0x13D2BC: 4,
    0x4B4DA4: 4,
    0x4BC388: 4,
    0x4B907C: 4,
    0x4B5260: 4,
    0x4BB124: 4,
    # CNE: the native instruction and the native instruction of the KartWork arena size (0x13D820 above is the first
    # word); the builder's count read the native instruction, its loop's native instruction and the loop-end the native instruction.
    0x13D824: 4,
    0x13D828: 4,
    0x13D5C8: 4,
    # CNE-heap: the scene task heap table entries 1..5 (MB) at 0xF252E0.
    0xF252E0: 4,
    0xF252E4: 4,
    0xF252E8: 4,
    0xF252EC: 4,
    0xF252F0: 4,
    0x13D8CC: 4,
    0x13D960: 4,
    # CNE v2: the native instruction in 0x8B0160.
    0x8B0194: 4,
    # CNE-layout: the native instruction in 0x5876C.
    0x58848: 4,
    # CNE-units: the native instruction, the entry of the director create tree 0x4DD70.
    0x4DD70: 4,
}
DESCRIPTOR_GUARDS = (
    0x8CE554,0x8CE58C,0x8CE5E0,0x8CE64C,0x8CE6C0,0x8CE770,
    0x8CE810,0x8CE89C,0x8CE914,0x8CEBD0,0x8CECA8,0x8CF0A4,
)
SITES.update({address: 4 for address in DESCRIPTOR_GUARDS})
_selection = json.loads((Path(__file__).resolve().parent / 'runtime/selection_sites.json').read_text())
SELECTION_SITES = set()
for _site in [*_selection['hooks'], _selection['index_capture']]:
    _address = int(_site['site'], 16)
    if _address in SITES or _address in SELECTION_SITES:
        raise ValueError(f'Duplicate selection hook at {_address:#x}')
    SELECTION_SITES.add(_address)
SITES.update({address: 4 for address in SELECTION_SITES})
_status = json.loads((Path(__file__).resolve().parent / 'runtime/status_sites.json').read_text())
STATUS_SITES = set()
for _site in _status['hooks']:
    _address = int(_site['site'], 16)
    if _address in SITES or _address in STATUS_SITES:
        raise ValueError(f'Duplicate status hook at {_address:#x}')
    STATUS_SITES.add(_address)
SITES.update({address: 4 for address in STATUS_SITES})
# SHA-256 of the original bytes of every patch location, concatenated in address order. It pins all of them as strongly
# as the bytes themselves would, without this repo carrying any original word: the words are read from the user's dump.
SITES_SHA256 = '166a4b1767bd1d563c1688e1fba41d0c743b06ff83f6be8389f29861b19531d5'


class _DumpWords(Mapping):
    """{address: original bytes as upper-case hex} for every patch location, read on first use from the dump named by
    MK8_ORIGINAL_MAIN or MK8_EXEFS (orig_words.py). The keys need no dump."""

    def __iter__(self):
        return iter(SITES)

    def __len__(self):
        return len(SITES)

    def __contains__(self, address):
        return address in SITES

    def keys(self):
        return SITES.keys()

    def __getitem__(self, address):
        import orig_words
        return orig_words.load().bytes(address, SITES[address]).hex().upper()


ORIGINAL = _DumpWords()


def decompress_lz4(src, expected):
    out = bytearray()
    pos = 0
    while pos < len(src):
        token = src[pos]
        pos += 1
        literal_len = token >> 4
        if literal_len == 15:
            while True:
                extra = src[pos]
                pos += 1
                literal_len += extra
                if extra != 255:
                    break
        if pos + literal_len > len(src):
            raise ValueError('Truncated LZ4 literals')
        out.extend(src[pos:pos + literal_len])
        pos += literal_len
        if pos == len(src):
            break
        if pos + 2 > len(src):
            raise ValueError('Truncated LZ4 offset')
        offset = int.from_bytes(src[pos:pos + 2], 'little')
        pos += 2
        if not 0 < offset <= len(out):
            raise ValueError('Invalid LZ4 offset')
        length = (token & 15) + 4
        if token & 15 == 15:
            while True:
                extra = src[pos]
                pos += 1
                length += extra
                if extra != 255:
                    break
        if len(out) + length > expected:
            raise ValueError('LZ4 output exceeds NSO segment size')
        for _ in range(length):
            out.append(out[-offset])
    if len(out) != expected:
        raise ValueError('Incorrect LZ4 output size')
    return bytes(out)


def verify(path, quiet=False):
    """Check the original main; returns its (address, bytes) segments."""
    raw = Path(path).read_bytes()
    if len(raw) < 0x100 or raw[:4] != b'NSO0' or raw[0x40:0x60] != BUILD_ID:
        raise ValueError('Expected the original MK8D 4.0.0 main build 2C336A9BCF79C3040CE506CDD391B578')
    flags = struct.unpack_from('<I', raw, 0xC)[0]
    segments = []
    for i in range(3):
        offset, address, size, _ = struct.unpack_from('<4I', raw, 0x10 + i * 16)
        stored_size = struct.unpack_from('<I', raw, 0x60 + i * 4)[0] if flags & (1 << i) else size
        data = raw[offset:offset + stored_size]
        if len(data) != stored_size:
            raise ValueError('Truncated NSO segment')
        if flags & (1 << i):
            data = decompress_lz4(data, size)
        if flags & (1 << (i + 3)):
            if hashlib.sha256(data).digest() != raw[0xA0 + i * 32:0xC0 + i * 32]:
                raise ValueError('NSO segment checksum does not match')
        segments.append((address, data))
    found = []
    for address in sorted(SITES):
        size = SITES[address]
        data = next((d[address-base:address-base+size] for base,d in segments
                     if base <= address and address+size <= base+len(d)), None)
        if data is None:
            raise ValueError(f'Patch location main+0x{address:X} is outside the main segments')
        found.append(data)
    if hashlib.sha256(b''.join(found)).hexdigest() != SITES_SHA256:
        raise ValueError('Original instruction/data mismatch at the patch locations (fingerprint differs)')
    if not quiet:
        print(f'PASS: build ID, segment hashes, and {len(SITES)} original patch locations match.')
        print('This verifies patch compatibility only; gameplay and rendering require separate runtime validation.')
    return segments


if __name__ == '__main__':
    if len(sys.argv) != 2:
        raise SystemExit('Usage: python verify.py PATH_TO_ORIGINAL_MAIN_NSO')
    try:
        verify(sys.argv[1])
    except (ValueError, IndexError, OSError, struct.error) as exc:
        raise SystemExit(str(exc))
