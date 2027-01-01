"""Write the small made-up RomFS images the tests read."""
import struct, sys
from pathlib import Path


def fixtures(root):
    root.mkdir(parents=True, exist_ok=True)
    end = 0xffffffff
    dirs = struct.pack('<6I', 0, end, 24, 0, end, 0)
    dirs += struct.pack('<6I', 0, end, end, 40, end, 3) + b'dir\0'
    files = struct.pack('<IIQQII', 0, end, 0, 4, end, 8) + b'root.bin'
    files += struct.pack('<IIQQII', 24, end, 4, 6, end, 8) + b'data.bin'
    header = struct.pack('<10Q', 80, 80, 0, 80, len(dirs), 80 + len(dirs), 0,
                         80 + len(dirs), len(files), 80 + len(dirs) + len(files))
    valid = header + dirs + files + b'ABCDhello!'
    (root / 'valid.bin').write_bytes(valid)
    for name, offset, fmt, value in [('cycle', 108, '<I', 24),
                                    ('range', 80 + len(dirs) + 8, '<Q', 2**64 - 1),
                                    ('name', 100, '<I', 0xfffffff0)]:
        data = bytearray(valid)
        struct.pack_into(fmt, data, offset, value)
        (root / f'{name}.bin').write_bytes(data)
    (root / 'short.bin').write_bytes(valid[:60])


fixtures(Path(sys.argv[1]))
