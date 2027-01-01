#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Draw a set of Mii heads: the archive a console keeps its Mii face parts in, made from formulas.

Nothing here comes from a console. The shapes and drawings are this project's own, so a Mii looks like itself (long or
short hair, round or narrow eyes, glasses, a beard) but not exactly as on a console. What has to agree with the game is
the file layout, how many parts of each kind there are, which colour channel means what, and the size of a head.

usage: make_mii_parts.py OUT.romfs        Requires numpy.
"""
import struct, sys, zlib
from pathlib import Path
import numpy as np

PI = np.pi


# ---------------------------------------------------------------- drawing: signed distances on a grid, 0..1 across
class Page:
    def __init__(s, w, h):
        s.w, s.h = w, h
        s.x, s.y = np.meshgrid((np.arange(w) + .5) / w, (np.arange(h) + .5) / w)

    def cover(s, d): return np.clip(.5 - d * s.w, 0, 1)
    def none(s): return np.full((s.h, s.w), 9.)

    def oval(s, cx, cy, a, b, turn=0):
        c, n = np.cos(turn), np.sin(turn); x, y = s.x - cx, s.y - cy; x, y = x * c + y * n, y * c - x * n
        k = np.hypot(x / a, y / b); g = np.hypot(x / a ** 2, y / b ** 2)
        return np.where(k < 1e-3, -min(a, b), k * (k - 1) / np.maximum(g, 1e-6))

    def box(s, cx, cy, a, b, r):
        x, y = abs(s.x - cx) - a + r, abs(s.y - cy) - b + r
        return np.hypot(np.maximum(x, 0), np.maximum(y, 0)) + np.minimum(np.maximum(x, y), 0) - r

    def line(s, points, w0, w1=None):
        """A stroke through the points; its width goes from w0 to w1."""
        p = np.array(points, float); w1 = w0 if w1 is None else w1; d = s.none(); n = len(p) - 1
        for i in range(n):
            a, v = p[i], p[i + 1] - p[i]; t = np.clip(((s.x - a[0]) * v[0] + (s.y - a[1]) * v[1]) / max(v @ v, 1e-9), 0, 1)
            d = np.minimum(d, np.hypot(s.x - a[0] - t * v[0], s.y - a[1] - t * v[1]) - (w0 + (w1 - w0) * (i + t) / n) / 2)
        return d

    def above(s, y, slope=0, x=.5): return s.y - y - slope * (s.x - x)  # inside where the page is above the line


def bend(a, b, c, n=12):
    t = np.linspace(0, 1, n + 1)[:, None]; a, b, c = map(np.array, (a, b, c))
    return a * (1 - t) ** 2 + 2 * b * t * (1 - t) + c * t ** 2


# Eyes: what kind, how open, tilt, lashes (below when negative), lid. The outer corner is on the left.
# dot: no white; round; dome: flat below; low: flat above; line; arc; squeeze; blob: all black; star: with sparkles
EYES = '''dome 9 0 1 0,dot 5 0 1 0,dot 6 0 0 1,round 10 0 0 0,dot 7 0 1 1,dot 5 3 0 2,round 5 2 0 0,round 8 0 0 0,dome 9 -1 0 0,dot 6 0 0 3,star 9 0 3 0,
dot 5 0 0 1,dot 6 0 0 1,blob 3 0 0 0,line 2 0 2 0,round 6 0 0 0,dot 5 -3 0 2,low 7 0 0 0,dot 6 0 0 0,round 9 0 -1 0,dot 6 0 2 1,line 3 -1 0 1,
round 3 2 0 0,line 2 1 1 0,dome 5 1 2 0,dot 6 0 1 1,line 2 0 0 0,round 6 2 0 0,round 9 0 1 0,round 7 -1 -2 0,round 6 3 1 0,dome 6 -1 0 0,
dot 7 0 0 1,round 9 0 0 0,blob 4 0 0 1,dome 8 0 3 0,round 3 1 0 0,dome 7 2 0 0,dome 7 0 0 0,round 7 -2 0 0,dome 7 0 2 0,dot 5 0 0 2,
round 7 0 2 0,low 7 0 0 0,round 6 0 0 0,round 8 0 -3 0,round 9 0 3 0,squeeze 0 0 0 0,dome 6 0 0 0,dome 7 1 0 0,round 4 0 0 0,low 9 0 0 1,
round 6 -1 0 0,dome 7 1 0 1,dome 8 0 1 1,round 6 -1 0 0,dome 8 0 0 0,dot 6 0 0 3,dome 7 0 2 0,dome 8 0 1 0,arc 0 0 0 0,round 10 0 0 -1'''


def eye(p, text):
    kind, size, tilt, lash, lid = text.split(); size, tilt, lash, lid = int(size), int(tilt) * .1, int(lash), int(lid)
    X, Y = .58, .43; c = p.cover; zero = np.zeros((p.h, p.w)); white = iris = zero; pen = .035
    if kind == 'squeeze': dark = np.minimum(p.line([(.34, .27), (.8, .43), (.34, .59)], .055), p.line([(.36, .43), (.78, .43)], .05))
    elif kind == 'arc': dark = p.line(bend((.28, .52), (.55, .1), (.82, .52)), .06)
    elif kind == 'line': dark = p.line(bend((.3, Y - tilt), (.56, Y - .06), (.82, Y + tilt)), .035 + .012 * size)
    elif kind == 'blob': dark = np.maximum(p.oval(X, Y, .2, size * .04), p.above(Y + .02) if lid else -p.none())
    else:
        a, b = (.17, .17 * min(1, size / 6)) if kind in ('dot', 'star') else (.27 if size < 9 else size * .029, size * .03)
        if kind == 'star': a = b = .28
        shape = p.oval(X, Y, a, b, tilt)
        if kind == 'dome': shape = np.maximum(shape, p.above(Y + b * .45, tilt, X))
        if kind == 'low': shape = np.maximum(shape, -p.above(Y - b * .25, -tilt, X))
        inside = c(shape); ring = .15 if kind == 'dot' else .22 if kind == 'star' else min(.15, .09 + size * .007) * (.7 if lid < 0 else 1)
        cx, cy = X + .02, Y - .01; iris = c(p.oval(cx, cy, ring, ring)) * inside; pupil = c(p.oval(cx, cy, ring * .5, ring * .5))
        glint = c(p.oval(cx + ring * .35, cy - ring * .4, ring * .22, ring * .22)) * inside
        if kind == 'star': glint = np.maximum(glint, c(p.oval(cx - .08, cy + .09, .035, .035)))
        white = zero if kind in ('dot', 'star') else inside * (1 - iris); iris = iris * (1 - pupil) * (1 - glint); white = np.maximum(white, glint)
        dark = shape - pen
        if kind != 'dot' and kind != 'low': dark = np.minimum(dark, np.maximum(shape - pen * 1.7, p.above(Y - b * .2, tilt, X)))  # a heavier upper lid
        if kind == 'low': dark = np.minimum(dark, p.line([(X - a, Y - b * .3), (X + a, Y - b * .3)], .06))
        top = Y - b
        if lid == 1: dark = np.minimum(dark, p.line(bend((X - .3, top + .17), (X, top - .2), (X + .29, top + .16)), .035, .05))
        if lid == 2: dark = np.minimum(dark, p.line([(X - .28, top + .04 - tilt * .4), (X + .26, top + .04 + tilt * .4)], .06))
        if lid == 3: dark = np.minimum(dark, np.maximum(p.oval(X, top + .12, .29, .16), p.above(top + .1)))
    for i in range(abs(lash)):
        y = Y - .1 + .1 * i - .05 * (abs(lash) - 1)
        if lash < 0: x = X - .2 + .1 * i; dark = np.minimum(dark, p.line([(x + .03, Y + size * .02), (x - .03, Y + size * .03 + .09)], .035, .02))
        else: dark = np.minimum(dark, p.line([(X - .2, y + .05), (X - .4, y - .02)], .05, .025))
    return np.stack([zero, white, iris, np.maximum(c(dark), np.maximum(white, iris))], -1)


# Mouths: kind, half width, curve (up at the ends when positive), height.
MOUTHS = '''lips 7 2 6,lips 7 5 5,open 2 0 4,dimple 6 0 0,lips 4 0 7,lips 8 6 3,teeth 4 -4 5,lips 8 -2 3,wave 8 1 0,line 8 7 0,wave 8 -3 0,lips 5 0 8,zigzag 7 0 0,
lips 6 0 8,teeth 8 8 9,smirk 7 5 0,jowl 7 0 0,teeth 7 6 4,line 7 -5 0,line 8 5 0,tongue 7 0 0,dimple 8 5 0,teeth 8 8 7,line 6 0 0,lips 7 1 7,dimple 7 2 0,
teeth 5 -3 5,lips 7 3 7,open 6 2 2,lips 7 6 7,line 6 -6 0,smirk 3 2 0,three 3 0 0,chin 8 4 0,teeth 8 0 7,wave 7 1 0,open 6 0 7'''


def mouth(p, text):
    kind, w, curve, h = text.split(); w, curve, h = int(w) * .052, int(curve) * .022, int(h) * .02; c = p.cover
    X, Y = .5, .36; zero = np.zeros((p.h, p.w)); low = up = tooth = zero; pen = .035
    smile = bend((X - w, Y - curve / 2), (X, Y + curve), (X + w, Y - curve / 2))
    dark = p.line(smile, pen)
    if kind in ('lips', 'open', 'teeth'):
        t = (p.x - X) / w; mid = Y + curve / 2 - curve * t ** 2; round_ = np.sqrt(np.clip(1 - t ** 2, 0, 1))
        over = mid - h * (.25 if kind == 'teeth' and curve > 0 else .7) * round_; under = mid + h * (1.3 if kind == 'teeth' and curve > 0 else .8) * round_
        if kind == 'lips': over = over + h * .3 * np.exp(-(t / .22) ** 2)  # the dip in the middle of an upper lip
        area = np.where(abs(t) < 1, np.maximum(over - p.y, p.y - under), 9.); dark = np.minimum(dark, area)
        if kind == 'lips':
            parting = c(abs(p.y - mid) - pen * .35); low = c(area) * (p.y > mid) * (1 - parting); up = c(area) * (p.y <= mid) * (1 - parting)
        if kind == 'teeth':
            tooth = c(np.maximum(area + .02, p.y - over - h * .62 - .02)) * (1 if curve > .15 or curve < 0 else c(.006 - abs((p.x * 18) % 1 - .5) * .06))
            dark = np.minimum(dark, area - .012)
    if kind == 'dimple':
        for s in (-1, 1): dark = np.minimum(dark, p.line(bend((X + s * (w + .02), Y - curve / 2 - .07), (X + s * (w - .03), Y - curve / 2), (X + s * (w + .02), Y - curve / 2 + .05)), pen))
    if kind == 'wave': u = np.linspace(-1, 1, 25); dark = p.line(np.c_[X + w * u, Y - .035 * np.cos(u * 2 * PI) * np.sign(curve)], pen)
    if kind == 'zigzag': dark = p.line([(X - w + 2 * w * i / 6, Y + (.03 if i % 2 else -.03)) for i in range(7)], pen)
    if kind == 'smirk': dark = p.line(bend((X - w, Y + .01), (X + w * .6, Y + .04), (X + w, Y - curve)), pen)
    if kind == 'jowl':
        for s in (-1, 1): dark = np.minimum(dark, p.line(bend((X + s * w * .85, Y - .12), (X + s * w, Y), (X + s * w * 1.1, Y + .17)), pen))
    if kind == 'tongue': area = np.maximum(p.oval(X + w * .55, Y, .07, .12), -p.above(Y)); low = c(area + .012); dark = np.minimum(dark, area - .015)
    if kind == 'three': dark = np.minimum(p.line(bend((.44, Y - .13), (.64, Y - .07), (.47, Y)), pen), p.line(bend((.47, Y), (.64, Y + .07), (.44, Y + .13)), pen))
    if kind == 'chin': dark = np.minimum(dark, p.line([(X - .1, Y + .17), (X + .1, Y + .17)], .025))
    return np.stack([low, up, tooth, np.maximum.reduce([c(dark), low, up, tooth])], -1)


# Eyebrows: start, middle, end (outer end on the left), width there and at the inner end; hundredths.
BROWS = '''8 34 45 6 92 38 5 7,8 34 50 8 90 42 4 15,14 38 50 38 86 38 18 18,8 28 45 -12 90 52 4 6,12 30 50 32 86 46 9 22,12 42 50 2 88 42 19 19,10 26 50 30 90 42 20 15,
30 46 55 12 80 46 9 9,12 54 40 30 84 38 15 11,10 22 55 14 88 46 17 15,8 12 50 26 86 38 9 9,12 30 60 8 82 42 5 24,10 38 45 20 86 32 8 22,32 42 60 66 84 26 7 7,
16 22 50 30 80 40 17 21,10 38 50 8 90 44 4 9,8 40 45 10 90 50 8 8,20 46 52 -4 84 46 18 18,14 44 50 32 90 30 16 8,10 32 45 12 90 40 4 11,10 48 40 24 88 34 16 18,
10 36 40 -4 88 42 5 15,12 40 42 -14 88 46 6 13'''


def brow(p, text):
    a = [int(v) / 100 for v in text.split()]; up = .08
    return p.cover(p.line(bend((a[0], a[1] + up), (a[2], a[3] + up), (a[4], a[5] + up)), a[6], a[7]))


# Glasses: lens, half width, half height, style (0 frame, 1 only below, 2 only above, 3 dark, 4 tinted).
GLASSES = '''box 30 21 0,box 29 15 0,oval 25 25 0,oval 30 21 0,oval 33 22 0,drop 32 23 3,box 31 21 3,drop 30 21 3,box 31 23 0,box 29 18 1,box 29 18 2,oval 27 26 0,
oval 25 25 3,oval 30 23 3,drop 32 23 4,box 31 21 4,drop 30 21 4,oval 25 25 4,oval 30 23 4'''


def glasses(p, text):
    kind, a, b, style = text.split(); a, b, style = int(a) / 100, int(b) / 100, int(style); X, Y = .55, .46; c = p.cover
    lens = p.box(X, Y, a, b, .09) if kind == 'box' else p.oval(X, Y, a, b)
    if kind == 'drop': lens = np.minimum(lens, p.oval(X - .05, Y + .03, a * .9, b, -.3))
    rim = abs(lens) - (.02 if style < 3 else .028); cut = Y - .01
    if style == 1: rim = np.maximum(rim, cut - p.y)
    if style == 2: rim = np.maximum(rim, p.y - cut)
    bridge = p.line(bend((X + a - .01, Y - .05), (.96, Y - .09), (1.02, Y - .08)), .035); temple = p.line([(X - a + .02, Y - .05), (X - a - .06, Y - .07)], .035)
    frame = c(np.minimum(np.minimum(rim, bridge), temple)); inside = c(lens)
    if style < 3: return np.stack([np.ones_like(frame), frame], -1)
    return np.stack([inside * (.86 if style == 3 else 1) * (1 - frame), np.maximum(frame, inside * (.72 if style == 3 else .4))], -1)


def whiskers(p, n):
    """Moustaches: the left half; the middle of the face is the right edge. The page is twice as high as wide."""
    X, Y = 1., 1.
    if n == 1: d = np.maximum(p.oval(X, Y + .03, .5, .27), p.y - (Y + .1 + .05 * np.sin(p.x * 34)))
    elif n == 2: d = p.line(bend((.5, Y + .14), (.75, Y - .06), (1.05, Y - .03)), .1, .15)
    elif n == 3: d = np.minimum(p.line(bend((.45, Y + .8), (.36, Y), (.8, Y - .06)), .1, .17), p.line([(.8, Y - .06), (1.05, Y - .05)], .17))
    elif n == 4: d = p.line(bend((.36, Y + .1), (.7, Y - .12), (1.05, Y)), .06, .24)
    else: d = np.maximum(p.box(X, Y + .1, .17, .11, .03), -p.none())
    return p.cover(d)


def nose_line(p, n):
    """Under a nose: nostrils, an arc, or a pointed or open outline."""
    w = (.11, .1, .1, .17, .17, .24, .15, .24, .17, .2, .2, .15, .1, .12, .15, .17, .2, .17)[n]; Y = .6
    if n in (0, 2): d = np.minimum(p.oval(.5 - w * .6, Y, .045, .04), p.oval(.5 + w * .6, Y, .045, .04))
    elif n in (1, 12, 13): d = p.line(bend((.5, .3), (.5 - w * 2, Y + .06), (.56, Y + .03)), .05)
    elif n in (6, 8, 11, 15): d = p.line([(.5 - w, Y - .08), (.5 - w * .2, Y + .07), (.5 + w * .2, Y + .07), (.5 + w, Y - .08)], .05)
    else: d = p.line(bend((.5 - w, Y - .06), (.5, Y + .15), (.5 + w, Y - .06)), .05)
    return p.cover(d)


# The skin is unrolled: 1 across is the middle of the face, 0 is behind the ear; down the page is 60 units of height.
def skin(height, across=1.): return across, (58 - height) / 30


def wrinkles(p, n):
    c = p.cover; w = .028; lines = {
        1: [bend((.6, .95), (.74, 1.12), (.7, 1.3))], 2: [bend((.5, .9), (.62, 1.05), (.6, 1.35))], 3: [bend((.64, 1.06), (.72, 1.14), (.82, 1.1))],
        4: [bend((.74, 1.28), (.8, 1.34), (.8, 1.44))], 5: [bend((.5, 1.1), (.62, 1.26), (.76, 1.12))], 6: [bend((.84, 1.84), (.92, 1.9), (1.02, 1.89))],
        7: [bend((.86, 1.78), (.94, 1.84), (1.02, 1.84))], 9: [bend((.8, 1.22), (.7, 1.34), (.72, 1.5))], 10: [[(.44, .98), (.54, 1.02)], [(.44, 1.1), (.54, 1.08)]],
        11: [bend((.8, 1.2), (.68, 1.34), (.7, 1.54)), bend((.6, 1.1), (.7, 1.16), (.8, 1.1)), [(.44, 1.0), (.54, 1.03)]]}
    if n == 8: return .22 * np.clip(-p.oval(.72, .9, .2, .13) * 9, 0, 1)
    return .28 * c(np.minimum.reduce([p.line(l, w) for l in lines[n]]))


def makeup(p, n):
    """Colour and strength: cheeks, eye shadow, freckles, stubble."""
    c = p.cover; zero = np.zeros((p.h, p.w)); pink, orange = (255, 120, 110), (255, 140, 70); cheek = p.oval(.62, 1.3, .15, .15); far = p.oval(.52, 1.28, .2, .12, .3); lid = p.oval(.7, .94, .15, .1)
    soft = lambda d, k: k * np.clip(-d * 11, 0, 1)
    both = {1: (pink, soft(cheek, .25), pink, zero), 2: (orange, soft(cheek, .25), pink, zero), 3: (pink, zero, (60, 190, 230), soft(lid, .35)), 4: (pink, soft(far, .28), pink, zero),
            5: (orange, soft(far, .28), pink, zero), 6: (pink, soft(cheek, .25), (60, 190, 230), soft(lid, .35)), 7: (pink, soft(cheek, .25), (190, 90, 40), soft(lid, .3)), 8: (pink, soft(far, .28), (120, 80, 90), soft(lid, .35))}
    if n in both: low, a, high, b = both[n]
    elif n == 9: d = np.minimum.reduce([p.oval(x, y, .02, .02) for x, y in ((.64, 1.18), (.72, 1.16), (.68, 1.25), (.77, 1.24), (.6, 1.25))]); low = high = (120, 70, 40); a = b = .4 * c(d)
    else: low = high = (80, 95, 95); a = b = .36 * c(beard_area(p, n == 11))
    upper = p.y < 1.05; return np.dstack([np.where(upper[..., None], high, low) / 255., np.where(upper, b, a)])


def beard_area(p, lip):
    """Jaw and sideburns with the mouth left free; with lip also above it."""
    _, jaw = skin(12); area = np.maximum(.18 - p.x, 1.02 - p.y); area = np.maximum(area, p.y - 1.97)
    free = np.maximum(.5 - p.x + np.clip(p.y - 1.25, 0, 1) * .5, p.y - (1.5 if lip else jaw + .17)); area = np.maximum(area, -free)
    if lip: area = np.minimum(area, np.maximum(p.line(bend((.6, 1.5), (.78, 1.3), (1.05, 1.36)), .1), -p.none())); area = np.maximum(area, -p.oval(1., 1.6, .22, .11))
    return area


# ---------------------------------------------------------------- texture files
def bits(codes, each):
    out = np.zeros(len(codes), 'u8')
    for i in range(codes.shape[1]): out |= codes[:, i].astype('u8') << np.uint64(each * i)
    return out


def blocks(a):
    h, w = a.shape[:2]; a = np.pad(a, ((0, -h % 4), (0, -w % 4)) + ((0, 0),) * (a.ndim - 2), 'edge'); H, W = a.shape[0] // 4, a.shape[1] // 4
    return a.reshape(H, 4, W, 4, -1).swapaxes(1, 2).reshape(H * W, 16, -1), W, H


def bc4(t):
    hi, lo = t.max(1).astype(int), t.min(1).astype(int); k = np.rint((hi[:, None] - t) * 7 / np.maximum(hi - lo, 1)[:, None]).astype(int)
    code = np.where(k == 0, 0, np.where(k == 7, 1, k + 1)) * (hi > lo)[:, None]
    return (hi.astype('u8') | lo.astype('u8') << np.uint64(8) | bits(code, 3) << np.uint64(16)).astype('<u8').reshape(-1, 1)


def astc(t):
    """4x4 blocks: one colour, or two colours with four steps between them."""
    t = t.astype(float); middle = t.mean(1, keepdims=True); d = t - middle; axis = d[np.arange(len(t)), (d ** 2).sum(2).argmax(1)]
    along = (d * axis[:, None]).sum(2); first, last = (np.rint(t[np.arange(len(t)), f(along, 1)]).astype(int) for f in (np.argmin, np.argmax))
    swap = last[:, :3].sum(1) < first[:, :3].sum(1); first[swap], last[swap] = last[swap], first[swap].copy()
    v = (last - first).astype(float); step = np.clip(np.rint(((t - first[:, None]) * v[:, None]).sum(2) / np.maximum((v ** 2).sum(1), 1e-9)[:, None] * 3), 0, 3).astype(int)
    ends = np.stack([first, last], 2).reshape(-1, 8); low = np.uint64(0x42 | 12 << 13) | bits(ends[:, :5], 8) << np.uint64(17)
    low |= ends[:, 5].astype('u8') << np.uint64(57); high = ends[:, 5].astype('u8') >> np.uint64(7) | ends[:, 6].astype('u8') << np.uint64(1) | ends[:, 7].astype('u8') << np.uint64(9)
    turned = (step & 1) << 1 | step >> 1  # the steps are written from the top bit down
    high |= bits(turned[:, ::-1], 2) << np.uint64(32); flat = (t == t[:, :1]).all((1, 2)); c = t[:, 0].astype('u8') * np.uint64(257)
    return np.stack([np.where(flat, np.uint64(0xFFFFFFFFFFFFFDFC), low), np.where(flat, bits(c, 16), high)], 1).astype('<u8')


def tiled(data, W, H, tall):
    """One level in the console's block order: 64x8 byte tiles, stacked 1 << tall high."""
    size = data.shape[1] * 8; row = W * size; x = np.arange(0, row, 8); y = np.arange(H); x, y = np.meshgrid(x, y)
    while tall and H <= 4 << tall: tall -= 1
    across = (row + 63) // 64; down = (H + (8 << tall) - 1) // (8 << tall) << tall
    at = ((y // 8 >> tall) * (across << tall) + ((x // 64) << tall) + (y // 8 & (1 << tall) - 1)) * 512 + (x % 64 // 32 * 256) + (y % 8 // 2 * 64) + (x % 32 // 16 * 32) + (y % 2 * 16) + x % 16
    out = np.zeros(across * down * 64, '<u8'); out[at // 8] = data.reshape(H, -1); return out.tobytes()


def half(a):
    if a.shape[0] > 1: a = (a[0:a.shape[0] // 2 * 2:2] + a[1::2]) / 2
    if a.shape[1] > 1: a = (a[:, 0:a.shape[1] // 2 * 2:2] + a[:, 1::2]) / 2
    return a


def texture(image, levels):
    """(packed size, data, entry without its place): one channel is BC4, two are BC5, four are ASTC 4x4."""
    a = np.rint(np.clip(image, 0, 1) * 255); h, w = a.shape[:2]; n = 1 if a.ndim == 2 else a.shape[2]; kind = {1: 3, 2: 4, 4: 6}[n]; out = b''; tall = 0
    while tall < 4 and 8 << tall < (h + 3) // 4: tall += 1
    for _ in range(levels):
        t, W, H = blocks(np.rint(a)); data = bc4(t[..., 0]) if n == 1 else np.hstack([bc4(t[..., 0]), bc4(t[..., 1])]) if n == 2 else astc(t)
        out += tiled(data, W, H, tall); a = half(a)
    return len(out), zlib.compress(out, 9), struct.pack('<IIHHBBBB', 0x806, 0x200, w, h, kind, levels, 0, 0)


def texture_file(fine, linear):
    size = lambda a, b: a if fine else b; page = lambda w, h: Page(w, h)
    def colour(a):
        if linear: a[..., :3] = np.where(a[..., :3] <= .04045, a[..., :3] / 12.92, ((a[..., :3] + .055) / 1.055) ** 2.4)
        return a
    hat = [None] * 132
    eyes = [texture(eye(page(*size((152, 128), (76, 64))), e), size(8, 7)) for e in EYES.replace('\n', '').split(',')]
    brows = [texture(brow(page(144, 128), b), 8) for b in BROWS.replace('\n', '').split(',')] + [None]
    stubble = [texture(page(256, 512).cover(beard_area(page(256, 512), lip)), 10) for lip in (False, True)] + [None]
    face = size((256, 512), (96, 192)); deep = size(10, 8)
    lines = [texture(wrinkles(page(*face), i), deep) for i in range(1, 12)] + [None]; paint = [texture(colour(makeup(page(*face), i)), deep) for i in range(1, 12)] + [None]
    glass = [texture(glasses(page(*size((256, 256), (128, 128))), g), 1) for g in GLASSES.replace('\n', '').split(',')] + [None]
    q = page(*size((128, 128), (32, 32))); mole = [texture(q.cover(q.oval(.5, .5, .39, .39)), size(8, 6))]
    mouths = [texture(mouth(page(*size((176, 128), (88, 64))), m), size(8, 7)) for m in MOUTHS.replace('\n', '').split(',')]
    lip = [None] + [texture(whiskers(page(*size((128, 256), (64, 128))), i), size(9, 8)) for i in range(1, 6)]
    nose = [texture(nose_line(page(*size((128, 128), (96, 96))), i), 1) for i in range(18)]
    return pack(b'NFTR', [hat, eyes, brows, stubble, lines, paint, glass, mole, mouths, lip, nose], 0x200, 28)


def pack(magic, parts, align, width, extra=b''):
    """One file: for each kind of part its largest size and alignment, the entries, the extra table, then the data."""
    start = 12 + 8 * len(parts) + width * sum(map(len, parts)) + len(extra); entries = b''; data = bytearray()
    for e in (e for kind in parts for e in kind):
        if e is None: entries += bytes(width); continue
        entries += struct.pack('<III', start + len(data), e[0], len(e[1])) + e[2]; data += e[1]
    largest = [max([e[0] for e in kind if e] or [0]) for kind in parts]; data += bytes(-len(data) % 4); n = len(parts)
    return struct.pack('<4sII', magic, 1, start + len(data)) + struct.pack(f'<{n}I', *largest) + struct.pack(f'<{n}I', *[align] * n) + entries + extra + bytes(data)


# ---------------------------------------------------------------- the head; units of the game: a head is about 60 high, chin at 0
MIDDLE, TOP, WIDE, FRONT, BACK = 32., 29.5, 26.2, 24.8, 28.
# For each face: how square the jaw is, how much it narrows, how far the chin reaches.
FACES = [(2.3, .1, 0), (2., .0, 0), (2., .34, -1), (2.8, -.04, -1), (3.4, .16, 0), (4.2, .0, 0), (2.6, .28, 0), (2.4, .2, 0), (2.2, .14, 0), (3., .02, 1.), (3., .24, 0), (3.6, .1, -1)]


def curve(t, n): return np.clip(1 - np.abs(t) ** n, 0, 1) ** (1 / n)


def outline(y, face):
    """Half width, depth in front and depth behind at a height."""
    square, narrow, chin = FACES[face]; up = np.clip((y - MIDDLE) / TOP, 0, 1); down = np.clip((MIDDLE - y) / (MIDDLE - chin), 0, 1); top = y >= MIDDLE
    return (WIDE * np.where(top, curve(up, 2.3), curve(down, square) * (1 - narrow * down ** 2)), FRONT * np.where(top, curve(up, 2.5), curve(down, 3.4) * (1 - .08 * down ** 2)),
            BACK * np.where(top, curve(up, 2.3), curve(down, 1.9) * (1 - .15 * down)))


def around(turn, w, f, b):
    s, c = np.sin(turn), np.cos(turn); r = 2 / 2.2
    return np.sign(s) * np.abs(s) ** r * w, np.where(c > 0, f, b) * np.sign(c) * np.abs(c) ** r


def sheet(rows, cols, flip=False):
    i, j = np.meshgrid(np.arange(rows - 1), np.arange(cols - 1), indexing='ij'); a = (i * cols + j).ravel(); q = np.stack([a, a + cols, a + 1, a + 1, a + cols, a + cols + 1], 1).reshape(-1, 3)
    return q[:, ::-1] if flip else q


def skull(face, fine):
    rows, cols = (34, 49) if fine else (22, 33); a = np.linspace(0, PI, rows); chin = FACES[face][2]
    y = np.where(a < PI / 2, MIDDLE + TOP * np.cos(a), MIDDLE + (MIDDLE - chin) * np.cos(a)); t = np.linspace(-PI, PI, cols); y, t = np.meshgrid(y, t, indexing='ij')
    x, z = around(t, *outline(y, face)); uv = np.stack([np.clip(1 + t / (.62 * PI), 0, 2), np.clip((58 - y) / 60, 0, 1)], -1)
    return np.stack([x, y, z], -1).reshape(-1, 3), sheet(rows, cols), uv.reshape(-1, 2)


def mask(face, fine):
    """The see-through sheet over the face that carries the eyes, brows and mouth: 1/100 of its picture for each unit."""
    n = 29 if fine else 23; u = np.linspace(-1, 1, n); x, y = np.meshgrid(42 * np.sign(u) * abs(u) ** 1.15, 30.5 + 47.5 * -u, indexing='xy')
    inner = np.clip(y, 2.5, 57); w, f, _ = outline(inner, face); t = np.minimum(abs(x) / w, .95)
    z = f * curve(t, 2.2) - np.maximum(abs(x) - .95 * w, 0) * 1.5 - abs(y - inner); p = np.stack([x, y, z], -1).reshape(-1, 3); tri = sheet(n, n)
    p = p + .6 * normals(p, tri); p[:, :2] = np.stack([x, y], -1).reshape(-1, 2)
    return p, tri, np.stack([.5 + .01 * x, .8035 - .01 * y], -1).reshape(-1, 2)


def ball(centre, radii, fine, lean=0):
    rows, cols = (12, 17) if fine else (8, 13); a, t = np.meshgrid(np.linspace(0, PI, rows), np.linspace(-PI, PI, cols), indexing='ij')
    x, y, z = np.sin(a) * np.sin(t) * radii[0], np.cos(a) * radii[1], np.sin(a) * np.cos(t) * radii[2]; c, s = np.cos(lean), np.sin(lean)
    return np.stack([x * c - y * s + centre[0], x * s + y * c + centre[1], z + centre[2]], -1).reshape(-1, 3), sheet(rows, cols)


def spike(base, way, length, wide, sides=5):
    way = way / np.linalg.norm(way); a = np.cross(way, [0, .3, 1]); a /= np.linalg.norm(a); b = np.cross(way, a); t = np.arange(sides) * 2 * PI / sides; i = np.arange(sides)
    return np.vstack([base + wide * (np.cos(t)[:, None] * a + np.sin(t)[:, None] * b), base + way * length]), np.stack([i, (i + 1) % sides, np.full(sides, sides)], 1)


def join(pieces):
    p, t, n = [], [], 0
    for q in pieces: p.append(q[0]); t.append(q[1] + n); n += len(q[0])
    return np.vstack(p), np.vstack(t)


# Hair, one word for each of the game's 132 styles. Length: S short, M to the jaw, L long, X none, D only round the back.
# Fringe: o high, s straight, p parted, w swept to one side, z jagged. Then: n jagged ends, c curls, f big curls,
# j spikes, b bun on top, k knot behind, t tail, g two low tails, h two high tails, r plaits; v mirrors it.
HAIR = '''Lw Sob Spk Lp Ls Mw Mpn Lpc Lpn Sot Mp Mzn Mw Mzn Lw Lpc Mwv Mpn Sob Spg Lzn Ms Mp So Loc Ms Ssb Lpv Spr Spbr X Soj Mz
Sz Ss Ss So Sz Soj So Szv D Lpf Sw Sp So Swh Sz Spv Soj Mzn Sw Sp Mpc Sof Sw Szj Ss Mp So Lzn Mwv Sw Mpn Sz So
Sp So Soc Sp Swv Lwn Ms Lzj Mw Mzj Soj Mwv Sph Szc Loc Mwn Lp Mpf Mwt Lwn So Mzn So Soc Lz Ssb Ssk Lw Sz Mwn Lwc Sot Mzn
Mw Ls Lwc Mwn Swb Ssg Lwn Mw Szj Mp Swb Lzn Swr Ssbr Ss Soh Szj Mwv Mpn So Ss Mzn Szn Ss Lwv Msn Mzj Szh Soc Lwv Ls Mpt Lpn'''.split()


def tooth(a): return 2 * abs(a / (2 * PI) % 1 - .5) * 2 - 1


def hair(word, fine, helmet):
    """A shell over the skull from the crown to an edge that depends on the style; its tails only without a helmet."""
    long, rest = word[0], word[1:]
    if long == 'X': return None
    side = -1 if 'v' in rest else 1; big = 'f' in rest; rows, cols = (17, 73) if fine else (11, 55); t = np.linspace(-PI, PI, cols); q = abs(t)
    front = {'o': 52 - 4 * (t / .7) ** 2, 's': np.full(cols, 42.), 'p': 51 - 13 * np.minimum(q / .7, 1) ** .8, 'w': 46 + 8 * np.clip(side * t / .7, -1, 1),
             'z': 43 + 4 * tooth(t * 7 + 1)}[rest[0] if rest else 'o']
    ear, nape = {'S': (26, 12), 'M': (5, 2), 'L': (-8, -11), 'D': (26, 12)}[long]; lower = ear + (nape - ear) * np.clip((q - 1.3) / 1.2, 0, 1)
    if 'n' in rest or 'j' in rest and long != 'S': lower = lower + 3.5 * tooth(t * 9)
    k = np.clip((q - .8) / .3, 0, 1); k = k * k * (3 - 2 * k); edge = front * (1 - k) + lower * k
    thick = (9 if big else 4.5 if long == 'L' else 3.6) * (1 if not helmet else .6); H = TOP + thick
    last = np.where(edge > MIDDLE, np.arccos(np.clip((edge - MIDDLE) / H, 0, 1) ** (2.3 / 2)), PI / 2 + (MIDDLE - edge) / H); first = 0
    if long == 'D': first = np.minimum(1.15, last); last = np.where(q < 1.1, first, last)
    s = np.linspace(0, 1, rows)[:, None]; a = first + (last - first) * s; below = np.maximum(a - PI / 2, 0); up = np.minimum(a, PI / 2); T, _ = np.meshgrid(t, s[:, 0])
    fat = thick * (1 - np.where(edge > MIDDLE - 12, .8, .2) * s ** 4); lump = np.sin(np.minimum(a, 2.2))
    if long == 'D': fat = fat * np.sin(PI * np.clip(s, .02, .98)) ** .5 * np.clip((q - 1.1) * 4, 0, 1)
    if 'c' in rest: fat = fat + 2.6 * lump * (np.cos(7 * T) * np.cos(5 * a) + .4)
    if big: fat = fat + 1.5 * lump * np.cos(8 * T) * np.cos(6 * a)
    flare = 1 + (.1 if long == 'L' else -.06) * below
    r = np.sin(up) ** (2 / 2.3) * flare; y = np.where(a < PI / 2, MIDDLE + (TOP + fat) * np.cos(up) ** (2 / 2.3), MIDDLE - below * H); x, z = around(T, WIDE + fat, FRONT + fat, BACK + fat)
    outer = np.stack([x * r, y, z * r], -1); pieces = [(outer.reshape(-1, 3), sheet(rows, cols))]
    # The inside, so that long hair has a back to it; short hair only gets a turned-in edge.
    rim = outer[-1:].copy(); inside = rim * [1, 1, 1]; reach = .93 if long in 'ML' else .9; inside[..., 0] *= reach; inside[..., 2] *= reach
    upper = inside.copy(); upper[..., ::2] *= .85 if long in 'ML' else 1; upper[..., 1] = np.maximum(inside[..., 1], np.minimum(MIDDLE, inside[..., 1] + 60)) if long in 'ML' else inside[..., 1] + 2
    wall = np.concatenate([rim, inside, upper])
    if long != 'D': pieces.append((wall.reshape(-1, 3), sheet(3, cols)))
    if not helmet:
        add = lambda c, r_, lean=0: pieces.append(ball(c, r_, fine, lean))
        if 'j' in rest:
            for i in range(22):  # spikes, spread evenly over the crown, leaning outwards
                up_ = .98 - .034 * i; turn = i * 2.4; w_ = (1 - up_ ** 2) ** .5; d = np.array([w_ * np.sin(turn), up_, w_ * np.cos(turn)])
                if d[2] > .35 and up_ < .8: continue  # not in the face
                pieces.append(spike(d * [WIDE, TOP, FRONT if d[2] > 0 else BACK] + [0, MIDDLE, 0], d * [1, 1, 1] + [0, .25, 0], 15, 6))
        if 'b' in rest: add((0, 66, -10), (9, 8, 9))
        if 'k' in rest: add((0, 24, -34), (10, 9, 8))
        if 't' in rest: add((0, 20, -34), (5, 5, 5)); add((0, 6, -37), (6, 13, 5))
        for m in (-1, 1):
            if 'g' in rest: add((m * 27, 12, -12), (5, 5, 5)); add((m * 34, 1, -12), (6, 12, 5), m * .5)
            if 'h' in rest: add((m * 31, 44, -6), (6, 6, 6)); add((m * 37, 28, -7), (7, 17, 7), m * .15)
            if 'r' in rest:
                for i in range(4): add((m * (27 + 2.5 * i), 12 - 8 * i, -6), (4.5 - .4 * i, 5.5, 4.5 - .4 * i), m * .3)
    return join(pieces)


def beard(n, fine):
    """1 a tuft on the chin, 2 along the chin, 3 a full one. The mouth stays free."""
    wide, low, high = ((.28, -3, 6), (.9, -3, 6), (1.5, -7, 5))[n - 1]; rows, cols = (9, 33) if fine else (7, 25); t = np.linspace(-wide, wide, cols); s = np.linspace(0, 1, rows)[:, None]
    k = abs(t / wide); top = high + ((k ** 2.5) * 23 if n == 3 else 3 * k ** 2); bottom = low + (top - low - 1) * k ** 3; y = top + (bottom - top) * s; T = np.broadcast_to(t, y.shape)
    w, f, b = outline(np.maximum(y, 7), 5); fat = (1.1 + (.9 if n == 3 else 0)) * np.sin(PI * np.clip(s * .8 + .03, 0, 1)) ** .6 * (1 - k ** 8) - .2; x, z = around(T, w + fat, f + fat, b + fat); shrink = 1 - .025 * np.maximum(5 - y, 0)
    p = np.stack([x * shrink, y, z * shrink], -1); inner = p[-1:] * [.8, 1, .8] + [0, 3, 0]
    return np.concatenate([p, inner]).reshape(-1, 3), sheet(rows + 1, cols)


NOSES = '0,0,0 3,4,5 0,0,0 4.5,3.6,5 4.5,3.3,5.5 6,4.2,6 4.2,5,6.5 5.6,3.8,5 4.6,5,7 5.4,4.4,7 5,3.2,4.5 3.6,4.6,7.5 3.1,5,8.5 4.5,3.4,6.5 4.2,4,6 4.6,5.4,9 4.8,5,8 4.2,5,8'.split()


def nose(n, fine):
    a, b, c = map(float, NOSES[n].split(','))
    return join([ball((0, 0, -3), (a, b, c), fine), ball((0, b * 1.3, -4.5), (a * .5, b * 1.7, c * .8), fine)]) if a else None


def normals(p, tri):
    """Smooth, also across the seams where two corners share a place."""
    face = np.cross(p[tri[:, 1]] - p[tri[:, 0]], p[tri[:, 2]] - p[tri[:, 0]]); _, same = np.unique(np.rint(p * 64).astype(int), axis=0, return_inverse=True); same = same.ravel(); n = np.zeros((same.max() + 1, 3))
    for i in range(3): np.add.at(n, same[tri[:, i]], face)
    n = n[same]; size = np.linalg.norm(n, axis=1, keepdims=True); return np.where(size > 1e-9, n / np.maximum(size, 1e-9), [0, 0, 1.])


def shape(mesh, uv=None, strands=False):
    if mesh is None: return None
    p, tri = mesh[:2]; uv = mesh[2] if len(mesh) > 2 else uv; p = p.astype('<f2').astype(float)
    tri = tri[np.linalg.norm(np.cross(p[tri[:, 1]] - p[tri[:, 0]], p[tri[:, 2]] - p[tri[:, 0]]), axis=1) > 1e-4]; used, tri = np.unique(tri, return_inverse=True); tri = tri.reshape(-1, 3); p = p[used]; n = normals(p, tri); count = len(p); q = np.rint(n * 511).astype(int) & 1023
    data = [np.c_[p, np.ones(count)].astype('<f2').tobytes(), (q[:, 0] | q[:, 1] << 10 | q[:, 2] << 20 | 1 << 30).astype('<u4').tobytes(), b'', b'', b'']
    if strands:  # the direction of the hair, for its shine, and how it takes the light
        down = np.array([0, -1, 0]) + n * n[:, 1:2]; size = np.linalg.norm(down, axis=1, keepdims=True); down = np.where(size > 1e-3, down / np.maximum(size, 1e-3), [0, 0, 1.])
        data[3] = np.c_[np.rint(down * 127), np.full(count, 127)].astype('i1').tobytes(); data[4] = np.tile(np.array([0, 128, 0, 255], 'u1'), (count, 1)).tobytes()
    else: data[2] = (np.zeros((count, 2)) if uv is None else uv[used]).astype('<f2').tobytes()
    at, places = 0, []; body = b''
    for d in data: places.append(at if d else 0); body += d + bytes(-len(d) % 8); at = len(body)
    index = tri.astype('<u2').tobytes(); body += index; assert count < 65536
    return len(body), zlib.compress(body, 9), struct.pack('<I5I5I2I6f', 0x806, *places, *map(len, data), at, len(index), *p.min(0), *p.max(0))


def flat(a, b, left, right, top, bottom):
    p = np.array([(-a, -b, 0), (a, -b, 0), (a, b, 0), (-a, b, 0)], float); return p, np.array([(0, 1, 2), (0, 2, 3)]), np.array([(left, bottom), (right, bottom), (right, top), (left, top)], float)


def shape_file(fine):
    none = [None] * 132; hairs = {h: [shape(hair(w, fine, h), strands=True) for w in HAIR] for h in (False, True)}
    parts = [[None] + [shape(beard(n, fine)) for n in (1, 2, 3)], [shape(skull(f, fine)) for f in range(12)], [shape(mask(f, fine)) for f in range(12)], none, none, none, none, hairs[False], hairs[True],
             [shape(flat(30, 15, 0, 2, 0, 1))], [shape(nose(n, fine)) for n in range(18)], [shape(flat(7, 7, 0, 1, 0, 1)) for _ in range(18)]]
    # Where a bow or a hat sits on the hair (in front, at the side, behind: place and turn), then hair, nose and beard on each face.
    places = np.tile([0, 67, 13, .35, 0, 0, -21, 60, 0, 0, 0, .8, 0, 67, -15, -.45, 0, 0], 132).tolist() + [0, 0, 0, 0, 24.5, 25.5, 0, 0, 0] * 12
    return pack(b'NFSR', parts, 4, 88, struct.pack(f'<{len(places)}f', *places))


def files():
    return [(f'NXTexture{"Mid" if m else "Low"}{"Linear" if l else "SRGB"}.dat', texture_file(m, l)) for m in (False, True) for l in (True, False)] + [(f'Shape{n}.dat', shape_file(n == 'High')) for n in ('High', 'Mid')]


if __name__ == '__main__':
    if len(sys.argv) != 2: sys.exit(__doc__)
    sys.path.insert(0, str(Path(__file__).parent)); from make_system_files import romfs
    Path(sys.argv[1]).write_bytes(romfs(files())); print('made', sys.argv[1])
