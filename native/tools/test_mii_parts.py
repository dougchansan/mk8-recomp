#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the made Mii parts as the game reads them: places, sizes, corners and picture sizes. Run: python test_mii_parts.py"""
import struct, unittest, zlib
import numpy as np
import make_mii_parts as m

SHAPES = (4, 12, 12, 132, 132, 132, 132, 132, 132, 1, 18, 18); TEXTURES = (132, 62, 24, 3, 12, 12, 20, 1, 37, 6, 18)


class Parts(unittest.TestCase):
    @classmethod
    def setUpClass(cls): cls.files = dict(m.files())

    def entries(self, name, counts, width):
        d = self.files[name]; n = len(counts); largest = struct.unpack_from(f'<{n}I', d, 12); self.assertEqual(struct.unpack_from('<I', d, 8)[0], len(d)); at = 12 + 8 * n
        for kind, count in enumerate(counts):
            for i in range(count):
                place, size, packed = struct.unpack_from('<III', d, at)
                if size:
                    raw = zlib.decompress(d[place:place + packed]); self.assertEqual(len(raw), size); self.assertLessEqual(size, largest[kind]); yield kind, i, d[at + 12:at + width], raw
                at += width

    def test_shapes(self):
        for name in ('ShapeMid.dat', 'ShapeHigh.dat'):
            seen = set()
            for kind, i, e, raw in self.entries(name, SHAPES, 88):
                with self.subTest(file=name, kind=kind, part=i):
                    seen.add((kind, i)); v = struct.unpack_from('<I5I5I2I6f', e); places, sizes, at, length = v[1:6], v[6:11], v[11], v[12]; count = sizes[0] // 8
                    self.assertEqual(at + length, len(raw)); self.assertEqual(length % 6, 0); self.assertLess(max(np.frombuffer(raw, '<u2', length // 2, at)), count)
                    self.assertEqual([s // 4 for s in sizes[1:]], [count, 0, count, count] if kind in (7, 8) else [count, count, 0, 0])
                    p = np.frombuffer(raw, '<f2', count * 4, places[0]).reshape(-1, 4)[:, :3]; self.assertTrue(np.isfinite(p).all()); self.assertLess(abs(p).max(), 100)
                    np.testing.assert_allclose(np.r_[p.min(0), p.max(0)], v[13:], atol=.05)
            for kind, count in ((1, 12), (2, 12), (9, 1)): self.assertTrue(all((kind, i) in seen for i in range(count)))
            self.assertEqual([i for i in range(132) if (7, i) not in seen], [30])  # the bald one

    def test_textures(self):
        for name in ('NXTextureMidLinear.dat', 'NXTextureMidSRGB.dat', 'NXTextureLowLinear.dat', 'NXTextureLowSRGB.dat'):
            for kind, i, e, raw in self.entries(name, TEXTURES, 28):
                with self.subTest(file=name, kind=kind, part=i):
                    _, align, w, h, form, levels, _, _ = struct.unpack('<IIHHBBBB', e); self.assertEqual(len(raw) % align, 0)
                    self.assertGreaterEqual(len(raw), sum(max(1, -(-(w >> k) // 4)) * max(1, -(-(h >> k) // 4)) * (8 if form == 3 else 16) for k in range(levels))); self.assertTrue(any(raw))

    def test_places(self):
        d = self.files['ShapeMid.dat']; n = 12 + 8 * 12 + 88 * sum(SHAPES); first = min(struct.unpack_from('<I', d, 108 + 88 * i)[0] for i in range(sum(SHAPES)) if struct.unpack_from('<2I', d, 108 + 88 * i)[1])
        self.assertEqual(first - n, 132 * 72 + 12 * 36)


if __name__ == '__main__': unittest.main()
