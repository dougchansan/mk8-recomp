"""Apply an IPSwitch .pchtxt to an NSO and write an uncompressed NSO with the same build ID.

The generator then compiles the patched code directly, so the native build needs no load-time patching.
Only `@flag offset_shift` and plain `OFFSET HEXBYTES` records inside `@enabled` blocks are supported.
"""
import argparse
import re
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from recomp import lz4_checked  # noqa: E402


def parse(text):
    shift, enabled, build_id, records = 0, False, None, []
    for line in text.splitlines():
        line = line.split('//')[0].strip()
        if not line:
            continue
        if line.startswith('@nsobid-'):
            build_id = bytes.fromhex(line[8:])
        elif line.startswith('@flag offset_shift'):
            shift = int(line.split()[-1], 0)
        elif line == '@enabled':
            enabled = True
        elif line == '@disabled':
            enabled = False
        elif line.startswith('@'):
            continue
        elif enabled:
            m = re.fullmatch(r'([0-9A-Fa-f]{8})\s+([0-9A-Fa-f]+)', line)
            if not m:
                raise ValueError(f'unsupported record: {line}')
            # Loaders patch a buffer that starts with the 0x100-byte NSO header: buffer offset = record + shift.
            records.append((int(m.group(1), 16) + shift - 0x100, bytes.fromhex(m.group(2))))
    return build_id, records


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('nso')
    ap.add_argument('pchtxt')
    ap.add_argument('out')
    a = ap.parse_args()
    raw = bytearray(Path(a.nso).read_bytes())
    if raw[:4] != b'NSO0':
        raise SystemExit('not an NSO')
    build_id, records = parse(Path(a.pchtxt).read_text())
    if build_id is None or raw[0x40:0x40 + len(build_id)] != build_id:
        raise SystemExit('pchtxt build ID does not match the NSO')
    flags = struct.unpack_from('<I', raw, 0x0C)[0]
    segs = []
    for i in range(3):
        file_off, mem_off, size = struct.unpack_from('<III', raw, 0x10 + i * 0x10)
        comp = struct.unpack_from('<I', raw, 0x60 + i * 4)[0]
        blob = bytes(raw[file_off:file_off + comp])
        if flags & (1 << i):
            blob = lz4_checked.decompress(blob, size)
        segs.append([mem_off, bytearray(blob)])
    for off, data in records:
        for seg in segs:
            if seg[0] <= off and off + len(data) <= seg[0] + len(seg[1]):
                seg[1][off - seg[0]:off - seg[0] + len(data)] = data
                break
        else:
            raise SystemExit(f'record {off:#x} is outside every segment')
    header = bytearray(raw[:0x100])
    struct.pack_into('<I', header, 0x0C, flags & ~0x3F)  # uncompressed, no hash checks
    pos = 0x100
    for i, (mem_off, blob) in enumerate(segs):
        struct.pack_into('<III', header, 0x10 + i * 0x10, pos, mem_off, len(blob))
        struct.pack_into('<I', header, 0x60 + i * 4, len(blob))
        pos += len(blob)
    out = header + b''.join(bytes(b) for _, b in segs)
    Path(a.out).write_bytes(out)
    print(f'applied {len(records)} records; wrote {len(out)} bytes to {a.out}')


if __name__ == '__main__':
    main()
