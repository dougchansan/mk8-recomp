#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make the three system files the game asks the console for, without anything from a console.

  native-font-bundle.bin   the shared fonts: this PC's own Arial, with button icons drawn by fonts/make_button_font.py
  title.nacp               the application record; only its version text is used
  mii.romfs                the archive of Mii face parts, with nothing to see in it: Miis race without a head

usage: make_system_files.py OUTDIR [--font FONT.ttf] [--version 4.0.0]
The font file holds a copy of the PC's font: keep it on this PC. Chinese, Japanese and Korean text needs a --font that
has those letters. Requires fontTools.
"""
import argparse, os, struct, subprocess, sys, zlib
from pathlib import Path

SIZE, HEADER, MARK, KEY = 0x1100000, 0x100, 0x18029A7F, 0x49621806  # mark and key of a shared font in memory
FONTS = (os.environ.get('WINDIR', '') + '/Fonts/arial.ttf', '/System/Library/Fonts/Supplemental/Arial.ttf',
         '/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf', '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf')


def bundle(fonts):
    """NFB1: the count, the size of the shared memory and each font's place, then the memory itself."""
    memory = bytearray(SIZE); header = bytearray(HEADER); at = 0
    struct.pack_into('<4sII', header, 0, b'NFB1', len(fonts), SIZE)
    for i, data in enumerate(fonts):
        if at + 8 + len(data) > SIZE: raise SystemExit('the font is too large: all seven copies must fit in 17 MB')
        struct.pack_into('<II', memory, at, MARK, len(data) ^ KEY)
        memory[at + 8:at + 8 + len(data)] = data
        struct.pack_into('<II', header, 16 + 8 * i, at + 8, len(data))
        at = (at + 8 + len(data) + 3) & ~3
    return bytes(header + memory)


def table(magic, parts, align, largest, entries, data=b''):
    """A table of Mii parts: for each part its largest size and its alignment, then its entries, then their data."""
    size = 12 + 8 * parts + len(entries) + len(data)
    return struct.pack('<4sII', magic, 1, size) + struct.pack('<I', largest) * parts + struct.pack('<I', align) * parts + entries + data


def no_textures(): return table(b'NFTR', 11, 0x200, 0x200, bytes(327 * 28))  # zeros: no such texture


def no_shapes():
    """The game takes every shape for present, so each is the same triangle without a size."""
    corners, shapes, places = 4, 849, 9936  # the places say where hair and hats sit
    mesh = bytes(8 * corners + 4 * corners + 4 * corners) + bytes(8)  # positions, normals, texture places; indices
    packed = zlib.compress(mesh); start = 12 + 8 * 12 + shapes * 0x58 + places
    entry = struct.pack('<4I', start, len(mesh), len(packed), 0x806)
    entry += struct.pack('<5I5I', 0, 8 * corners, 12 * corners, 0, 0, 8 * corners, 4 * corners, 4 * corners, 0, 0)
    entry += struct.pack('<2I6f', 16 * corners, 6, *[0.0] * 6)
    return table(b'NFSR', 12, 4, 0x200, entry * shapes + bytes(places), packed.ljust(len(packed) + 3 & ~3, b'\0'))


def romfs(files):
    """A RomFS image of one folder."""
    none = 0xFFFFFFFF; names = b''; body = b''
    for i, (name, data) in enumerate(files):
        text = name.encode(); n = 32 + len(text) + 3 & ~3
        body += bytes(-len(body) % 16)
        names += (struct.pack('<IIQQII', 0, none if i == len(files) - 1 else len(names) + n, len(body), len(data), none, len(text)) + text).ljust(n, b'\0')
        body += data
    dirs = struct.pack('<6I', 0, none, none, 0, none, 0); buckets = struct.pack('<I', none)
    at = [0x50, 0x54, 0x54 + len(dirs), 0x58 + len(dirs)]; start = at[3] + len(names) + 15 & ~15
    # The lookup tables are left empty: the native runtime reads the names themselves.
    head = struct.pack('<10Q', 0x50, at[0], 4, at[1], len(dirs), at[2], 4, at[3], len(names), start)
    return (head + buckets + dirs + buckets + names).ljust(start, b'\0') + body


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('out', type=Path); ap.add_argument('--font', type=Path); ap.add_argument('--version', default='4.0.0')
    a = ap.parse_args(); a.out.mkdir(parents=True, exist_ok=True)
    font = a.font or next((Path(f) for f in FONTS if Path(f).is_file()), None)
    if not font: ap.error('no font found: give one with --font')
    buttons = a.out / 'buttons.ttf'
    subprocess.run([sys.executable, str(Path(__file__).with_name('fonts') / 'make_button_font.py'), '--base', str(font), '--out', str(buttons)], check=True)
    plain, icons = font.read_bytes(), buttons.read_bytes(); buttons.unlink()
    (a.out / 'native-font-bundle.bin').write_bytes(bundle([plain] * 5 + [icons] * 2))  # five languages, two sets of button icons
    nacp = bytearray(0x4000); text = a.version.encode()
    if not 0 < len(text) < 16: ap.error('--version: 1 to 15 letters')
    nacp[0x3060:0x3060 + len(text)] = text
    (a.out / 'title.nacp').write_bytes(nacp)
    faces = [(f'NXTexture{n}.dat', no_textures()) for n in ('LowLinear', 'LowSRGB', 'MidLinear', 'MidSRGB')]
    faces += [(f'Shape{n}.dat', no_shapes()) for n in ('High', 'Mid')]
    (a.out / 'mii.romfs').write_bytes(romfs(faces)); print('made native-font-bundle.bin, title.nacp and mii.romfs in', a.out)


if __name__ == '__main__': main()
