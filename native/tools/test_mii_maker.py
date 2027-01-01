#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the Mii maker: the file it writes, the decoding of face parts, and the window itself. Run: python test_mii_maker.py"""
import random, struct, sys, tempfile, unittest
from pathlib import Path
from unittest import mock
import numpy as np
import make_mii_parts as made, mii_draw as md
from make_system_files import romfs

FOLDER = Path(tempfile.mkdtemp()); ARCHIVE = FOLDER / 'mii.romfs'; ARCHIVE.write_bytes(romfs(made.files()))


class Records(unittest.TestCase):
    def test_round_trip(self):
        r = random.Random(1); miis = [md.chance(f'Mii {i}', r) for i in range(md.MOST)]; path = FOLDER / 'user/mii.bin'; md.save(path, miis)
        self.assertEqual(path.stat().st_size, md.SIZE * md.MOST); self.assertEqual(md.load(path), (miis, 0)); md.save(path, miis[:3]); self.assertEqual(path.with_name('mii-before.bin').stat().st_size, md.SIZE * md.MOST)
        with self.assertRaises(ValueError): md.save(path, miis + miis[:1])
        self.assertEqual(len(md.load(path)[0]), 3); md.save(path, []); self.assertEqual(md.load(path), ([], 0)); self.assertEqual(md.load(FOLDER / 'none'), ([], 0))

    def test_damage(self):
        a, b = md.pack(md.new('A')), md.pack(md.new('B')); path = FOLDER / 'bad.bin'
        for data, good, bad in ((a + b[:50], 1, 1), (a + a, 1, 1), (bytes(88) + b, 1, 1), (b'x' * 200, 0, 3), (a[:40] + b'\xff' * 48 + b, 1, 1)):
            path.write_bytes(data); miis, lost = md.load(path); self.assertEqual((len(miis), lost), (good, bad))

    def test_names(self):
        for text, want in (('Abcdefghijklm', 'Abcdefghij'), ('  a\n b ', 'a b'), ('\U0001F600' * 6, '\U0001F600' * 5), ('abcdefghi\U0001F600', 'abcdefghi'), ('\n', ''), ('\ud800x', 'x')): self.assertEqual(md.good_name(text), want)
        with self.assertRaises(ValueError): md.pack(md.new(' '))
        self.assertEqual(md.unpack(md.pack(md.new('\u30de\u30ea\u30aa')))['name'], '\u30de\u30ea\u30aa')


class Pictures(unittest.TestCase):
    @classmethod
    def setUpClass(cls): cls.parts = md.Parts(ARCHIVE)

    def test_decoding(self):
        """What make_mii_parts.py draws comes back as it was drawn."""
        eye = made.eye(made.Page(152, 128), made.EYES.replace('\n', '').split(',')[3]); got = self.parts.picture(md.EYES, 3, 0); self.assertEqual(got.shape, eye.shape); self.assertLess(abs(got - eye).mean(), .02)
        brow = made.brow(made.Page(144, 128), made.BROWS.replace('\n', '').split(',')[1]); self.assertLess(abs(self.parts.picture(md.BROWS, 1, 0)[..., 0] - brow).mean(), .01)

    def test_every_part(self):
        for name, (low, high) in md.LIMITS.items():
            if name.endswith('_type') or name.startswith('faceline') or name == 'hair_flip':
                for v in range(low, high + 1):
                    with self.subTest(part=name, number=v): m = {**md.new(), 'hair_type': 0, name: v}; self.assertEqual(md.draw(self.parts, m, 24, smooth=1).shape, (24, 24, 3))

    def test_extremes(self):
        for end in (0, 1): m = {**md.new(), **{n: lim[end] for n, lim in md.LIMITS.items()}}; md.pack(m); md.draw(self.parts, m, 32, turn=3., tilt=.6)


class Window(unittest.TestCase):
    def test_use(self):
        import tkinter as tk, mii_maker
        try: root = tk.Tk()
        except tk.TclError as e: self.skipTest(str(e))
        root.attributes('-alpha', 0.); root.lower(); path = FOLDER / 'window/mii.bin'; w = mii_maker.Maker(root, path, ARCHIVE); self.assertIsNone(w.mii); self.assertFalse(w.changed())
        for page in range(len(mii_maker.PAGES)): w.book.select(page); root.update()
        with mock.patch.object(mii_maker, 'messagebox') as box:
            w.buttons['New'].invoke(); first = w.mii; w.name.set('Ann'); w.set('hair_color', 5); self.assertEqual((first['eyebrow_color'], first['beard_color']), (5, 5)); w.set('eyebrow_color', 2); w.set('hair_color', 7); self.assertEqual((first['eyebrow_color'], first['beard_color']), (2, 7))
            w.buttons['Copy'].invoke(); self.assertNotEqual(w.mii['id'], first['id']); w.name.set(''); self.assertFalse(w.save()); self.assertFalse(path.exists()); w.name.set('Ben'); w.set('eye_type', 9)
            for page in range(len(mii_maker.PAGES)):
                w.book.select(page); root.update()
                while w.work: root.update()
            self.assertTrue(w.save()); self.assertEqual([m['name'] for m in md.load(path)[0]], ['Ann', 'Ben']); self.assertFalse(w.changed())
            box.askyesno.return_value = True; w.buttons['Delete'].invoke(); self.assertEqual([m['name'] for m in w.miis], ['Ann']); box.askyesnocancel.return_value = None; w.close(); self.assertTrue(root.winfo_exists())
            box.askyesnocancel.return_value = False; w.close(); self.assertRaises(tk.TclError, root.winfo_exists); self.assertEqual(len(md.load(path)[0]), 2)


if __name__ == '__main__': unittest.main()
