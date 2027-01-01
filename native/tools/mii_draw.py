# SPDX-License-Identifier: GPL-3.0-or-later
"""Miis for the Mii maker: the records the game reads, and a picture of one.

The picture is made from the same archive of face parts the game gets (NX_MII_ROMFS_IMAGE): the one make_mii_parts.py
draws, or your own console's. So what the maker shows is what the game has. Requires numpy.
"""
import os, random, struct, uuid, zlib
from pathlib import Path
import numpy as np

# ---------------------------------------------------------------- the record: 88 bytes, CharInfo in runtime/src/native_mii/random.h
SIZE = 88
# Every value after the name, in order: (name, lowest, highest, where it starts on a new Mii).
FIELDS = [('font_region', 0, 3, 0), ('favorite_color', 0, 11, 0), ('gender', 0, 1, 0), ('height', 0, 127, 64), ('build', 0, 127, 64), ('type', 0, 1, 0), ('region_move', 0, 3, 0),
          ('faceline_type', 0, 11, 0), ('faceline_color', 0, 9, 0), ('faceline_wrinkle', 0, 11, 0), ('faceline_make', 0, 11, 0), ('hair_type', 0, 131, 33), ('hair_color', 0, 99, 1), ('hair_flip', 0, 1, 0),
          ('eye_type', 0, 59, 2), ('eye_color', 0, 99, 8), ('eye_scale', 0, 7, 4), ('eye_aspect', 0, 6, 3), ('eye_rotate', 0, 7, 4), ('eye_x', 0, 12, 2), ('eye_y', 0, 18, 12),
          ('eyebrow_type', 0, 23, 6), ('eyebrow_color', 0, 99, 1), ('eyebrow_scale', 0, 8, 4), ('eyebrow_aspect', 0, 6, 3), ('eyebrow_rotate', 0, 11, 6), ('eyebrow_x', 0, 12, 2), ('eyebrow_y', 3, 18, 10),
          ('nose_type', 0, 17, 1), ('nose_scale', 0, 8, 4), ('nose_y', 0, 18, 9), ('mouth_type', 0, 35, 23), ('mouth_color', 0, 99, 19), ('mouth_scale', 0, 8, 4), ('mouth_aspect', 0, 6, 3), ('mouth_y', 0, 18, 13),
          ('beard_color', 0, 99, 1), ('beard_type', 0, 5, 0), ('mustache_type', 0, 5, 0), ('mustache_scale', 0, 8, 4), ('mustache_y', 0, 16, 10), ('glass_type', 0, 19, 0), ('glass_color', 0, 99, 8),
          ('glass_scale', 0, 7, 4), ('glass_y', 0, 20, 10), ('mole_type', 0, 1, 0), ('mole_scale', 0, 8, 4), ('mole_x', 0, 16, 2), ('mole_y', 0, 30, 20)]
LIMITS = {n: (a, b) for n, a, b, _ in FIELDS}
NAME = 10  # letters, each one UTF-16 unit
MOST = 60  # Miis in the file; the runtime reads no more (kMostMiis in svc_misc.cpp)


def new(name='Mii'):
    return {'id': uuid.uuid4().bytes, 'name': name, **{n: v for n, _, _, v in FIELDS}}


def good_name(text):
    """The name as the game can hold it: no control characters, at most ten units and no half of a pair."""
    text = ''.join(c for c in text if c.isprintable() and not 0xD800 <= ord(c) < 0xE000).strip()
    while len(text.encode('utf-16le')) > 2 * NAME: text = text[:-1]
    return text.strip()


def pack(m):
    name = good_name(m['name'])
    if not name: raise ValueError('a Mii needs a name')
    for n, (a, b) in LIMITS.items():
        if not a <= m[n] <= b: raise ValueError(f'{n} is {m[n]}: it must be {a} to {b}')
    if len(m['id']) != 16 or not any(m['id']): raise ValueError('the Mii has no number of its own')
    return m['id'] + name.encode('utf-16le').ljust(2 * NAME + 2, b'\0') + bytes(m[n] for n in LIMITS) + b'\0'


def unpack(data):
    name = data[16:16 + 2 * NAME].decode('utf-16le', 'replace').split('\0')[0]
    m = {'id': bytes(data[:16]), 'name': name, **dict(zip(LIMITS, data[38:87]))}; pack(m); return m


def load(path):
    """(the Miis in the file, how many records could not be read)"""
    try: data = Path(path).read_bytes()
    except FileNotFoundError: return [], 0
    found, bad, seen = [], 1 if len(data) % SIZE else 0, set()
    for at in range(0, len(data) - SIZE + 1, SIZE):
        try: m = unpack(data[at:at + SIZE])
        except ValueError: bad += 1; continue
        if m['id'] in seen: bad += 1; continue
        seen.add(m['id']); found.append(m)
    return found[:MOST], bad + max(0, len(found) - MOST)


def save(path, miis):
    """Write beside the file first, and keep the one before as mii-before.bin."""
    if len(miis) > MOST: raise ValueError(f'at most {MOST} Miis')
    path = Path(path); data = b''.join(map(pack, miis)); path.parent.mkdir(parents=True, exist_ok=True); fresh = path.with_name('mii.bin.new'); fresh.write_bytes(data)
    if path.exists() and path.read_bytes() != data: path.with_name('mii-before.bin').write_bytes(path.read_bytes())
    os.replace(fresh, path)


# ---------------------------------------------------------------- colours; the record keeps a place in a list of 100, these are the usual ones
SKIN = [(255, 211, 173), (255, 182, 107), (222, 121, 66), (255, 170, 140), (173, 81, 41), (99, 44, 24), (255, 190, 165), (255, 197, 143), (140, 60, 35), (60, 45, 35)]
COMMON = {0: (24, 24, 24), 1: (64, 32, 16), 2: (92, 24, 10), 3: (124, 58, 20), 4: (120, 120, 128), 5: (78, 62, 16), 6: (136, 88, 24), 7: (208, 160, 74), 8: (0, 0, 0), 9: (108, 112, 112), 10: (102, 60, 44),
          11: (96, 94, 48), 12: (70, 84, 168), 13: (56, 112, 88), 14: (96, 56, 16), 15: (168, 16, 8), 16: (32, 48, 104), 17: (168, 96, 0), 18: (120, 112, 104), 19: (216, 82, 8), 20: (240, 12, 8), 21: (245, 72, 72),
          22: (240, 154, 116), 23: (140, 80, 64)}
UPPER_LIP = {19: (130, 40, 12), 20: (120, 12, 12), 21: (136, 40, 40), 22: (220, 120, 80), 23: (70, 30, 10)}
SHIRT = [(210, 30, 20), (255, 110, 25), (255, 216, 32), (120, 210, 32), (0, 120, 48), (10, 72, 180), (60, 170, 222), (245, 90, 125), (115, 40, 173), (72, 56, 24), (224, 224, 224), (24, 24, 20)]
HAIR_COLORS, EYE_COLORS, MOUTH_COLORS, GLASS_COLORS = (8, 1, 2, 3, 4, 5, 6, 7), (8, 9, 10, 11, 12, 13), (19, 20, 21, 22, 23), (8, 14, 15, 16, 17, 18, 0)
# How far each eye and eyebrow is turned when the record says nothing special (EyeRotateLookup, EyebrowRotateLookup in raw_data.inc).
EYE_TURN = [int(c) for c in '34443444344443344433434334344344433344333443333333334444344344']
BROW_TURN = [int(c) for c in '665767674768556677665675']


def colour(n): return np.array(COMMON.get(n, COMMON[1]), float)


def chance(name='Mii', pick=random):
    """A Mii made by chance, kept to values that go together."""
    m = new(name); hair, age = pick.choice((8, 1, 1, 2, 3, 3, 5, 6, 7, 4)), pick.random(); m['gender'] = pick.randrange(2)
    m.update(hair_type=pick.randrange(132), hair_color=hair, eyebrow_color=hair, beard_color=hair, hair_flip=pick.randrange(2), favorite_color=pick.randrange(12), faceline_type=pick.randrange(12), faceline_color=pick.randrange(10),
             eye_type=pick.randrange(60), eye_color=pick.choice(EYE_COLORS), eyebrow_type=pick.randrange(23), nose_type=pick.randrange(18), mouth_type=pick.randrange(36), mouth_color=pick.choice(MOUTH_COLORS),
             height=pick.randrange(20, 110), build=pick.randrange(20, 110), nose_scale=pick.randint(2, 5), mouth_scale=pick.randint(3, 5), eye_scale=pick.randint(3, 5), eye_y=pick.randint(10, 13), nose_y=pick.randint(8, 10))
    m.update(eye_rotate=EYE_TURN[m['eye_type']], eyebrow_rotate=BROW_TURN[m['eyebrow_type']], eyebrow_y=m['eye_y'] - pick.randint(1, 3))
    if pick.random() < .25: m.update(glass_type=pick.randint(1, 19), glass_color=pick.choice(GLASS_COLORS))
    if m['gender'] == 0 and pick.random() < .3: m.update(mustache_type=pick.randrange(6), beard_type=pick.randrange(6))
    if pick.random() < .1: m.update(mole_type=1)
    if pick.random() < .2: m.update(faceline_make=pick.randint(1, 9))
    if age > .8: m.update(faceline_wrinkle=pick.randint(1, 11))
    return m


# ---------------------------------------------------------------- ASTC 4x4 blocks, after the Khronos Data Format Specification (see runtime/src/nvn/nvn_astc.cpp)
RANGES = [(0, 0, 1), (1, 0, 0), (0, 0, 2), (0, 1, 0), (1, 0, 1), (0, 0, 3), (0, 1, 1), (1, 0, 2), (0, 0, 4), (0, 1, 2), (1, 0, 3), (0, 0, 5), (0, 1, 3), (1, 0, 4), (0, 0, 6), (0, 1, 4), (1, 0, 5), (0, 0, 7), (0, 1, 5), (1, 0, 6), (0, 0, 8)]
WRONG = np.tile(np.array([255, 0, 255, 255], 'u1'), (16, 1))


def part_bits(count, r): t, q, b = RANGES[r]; return count * b + ((8 * count + 4) // 5 if t else (7 * count + 2) // 3 if q else 0)


def five(t):
    if t >> 2 & 7 == 7: c, d, e = (t >> 5 & 7) << 2 | t & 3, 2, 2
    else:
        c = t & 31
        if t >> 5 & 3 == 3: e, d = 2, t >> 7 & 1
        else: e, d = t >> 7 & 1, t >> 5 & 3
    if c & 3 == 3: return (c >> 3 & 1) << 1 | (c >> 2 & 1 & ~(c >> 3)), c >> 4 & 1, 2, d, e
    if c >> 2 & 3 == 3: return c & 3, 2, 2, d, e
    return (c >> 1 & 1) << 1 | (c & 1 & ~(c >> 1)), c >> 2 & 3, c >> 4 & 1, d, e


def three(q):
    if q >> 1 & 3 == 3 and q >> 5 & 3 == 0: n = ~q & 1; return 4, 4, (q & 1) << 2 | (q >> 4 & n) << 1 | q >> 3 & n
    if q >> 1 & 3 == 3: z, c = 4, (q >> 3 & 3) << 3 | (~q >> 5 & 3) << 1 | q & 1
    else: z, c = q >> 5 & 3, q & 31
    return (c >> 3 & 3, 4, z) if c & 7 == 5 else (c & 7, c >> 3 & 3, z)


def sequence(v, at, count, r):
    """[(trit or quint, plain bits)]; bits past the end of the sequence are zero."""
    t, q, m = RANGES[r]; v = v >> at & (1 << part_bits(count, r)) - 1; low = (1 << m) - 1; out = []; at = 0
    if not t and not q: return [(0, v >> i * m & low) for i in range(count)]
    steps = (2, 2, 1, 2, 1) if t else (3, 2, 2)
    for _ in range(0, count, len(steps)):
        plain, mixed, place = [], 0, 0
        for s in steps: plain.append(v >> at & low); at += m; mixed |= (v >> at & (1 << s) - 1) << place; at += s; place += s
        out += zip((five if t else three)(mixed), plain)
    return out[:count]


def widen(v, n, to):
    r = 0; left = to
    while left > 0: take = min(n, left); r = r << take | v >> n - take; left -= take
    return r


def colour_value(digit, low, r):
    t, q, m = RANGES[r]
    if not t and not q: return widen(low, m, 8)
    a = 511 if low & 1 else 0; x = low >> 1
    if t: c = (0, 204, 93, 44, 22, 11, 5)[m]; b = (0, 0, (x & 1) * 0x116, x << 7 | x << 2 | x, x << 6 | x, x << 5 | x >> 2, x << 4 | x >> 4)[m]
    else: c = (0, 113, 54, 26, 13, 6)[m]; b = (0, 0, (x & 1) * 0x10C, x << 7 | x << 1 | x >> 1, x << 6 | x >> 1, x << 5 | x >> 3)[m]
    return a & 128 | ((digit * c + b) ^ a) >> 2


def weight_value(digit, low, r):
    t, q, m = RANGES[r]
    if not t and not q: w = widen(low, m, 6)
    elif m == 0: w = ((0, 32, 63) if t else (0, 16, 32, 47, 63))[digit]
    else:
        a = 127 if low & 1 else 0; x = low >> 1
        if t: c = (0, 50, 23, 11)[m]; b = (0, 0, (x & 1) * 0x45, x << 5 | x)[m]
        else: c = (0, 28, 13)[m]; b = (0, 0, (x & 1) * 0x42)[m]
        w = a & 32 | ((digit * c + b) ^ a) >> 2
    return w + 1 if w > 32 else w


def ends(mode, v):
    """The two colours of a part of the block, or None for the kinds that hold brighter than white."""
    v = list(v) + [0] * (8 - len(v)); clip = lambda c: [min(255, max(0, x)) for x in c]; pull = lambda r, g, b, a: clip([(r + b) >> 1, (g + b) >> 1, b, a])

    def split(i):  # v[i + 1] becomes a signed step and v[i] the base it starts from
        a, b = v[i + 1], v[i]; v[i] = b >> 1 | a & 128; a = a >> 1 & 63; v[i + 1] = a - 64 if a & 32 else a
    if mode == 0: return [v[0]] * 3 + [255], [v[1]] * 3 + [255]
    if mode == 1: a = v[0] >> 2 | v[1] & 192; b = min(255, a + (v[1] & 63)); return [a] * 3 + [255], [b] * 3 + [255]
    if mode == 4: return [v[0]] * 3 + [v[2]], [v[1]] * 3 + [v[3]]
    if mode == 5: split(0); split(2); return clip([v[0]] * 3 + [v[2]]), clip([v[0] + v[1]] * 3 + [v[2] + v[3]])
    if mode in (6, 10): return [x * v[3] >> 8 for x in v[:3]] + [255 if mode == 6 else v[4]], v[:3] + [255 if mode == 6 else v[5]]
    if mode in (8, 12):
        a, b = (v[6], v[7]) if mode == 12 else (255, 255)
        return ([v[0], v[2], v[4], a], [v[1], v[3], v[5], b]) if v[1] + v[3] + v[5] >= v[0] + v[2] + v[4] else (pull(v[1], v[3], v[5], b), pull(v[0], v[2], v[4], a))
    if mode in (9, 13):
        for i in (0, 2, 4): split(i)
        if mode == 13: split(6)
        else: v[6], v[7] = 255, 0
        far = [v[0] + v[1], v[2] + v[3], v[4] + v[5], v[6] + v[7]]; near = [v[0], v[2], v[4], v[6]]
        return (clip(near), clip(far)) if v[1] + v[3] + v[5] >= 0 else (pull(*far), pull(*near))


def part_of(seed, count):
    """Which of the parts each of the 16 texels is in."""
    seed += (count - 1) * 1024; p = seed; M = 0xFFFFFFFF
    p ^= p >> 15; p = p - (p << 17) & M; p = p + (p << 7) & M; p = p + (p << 4) & M; p ^= p >> 5; p = p + (p << 16) & M; p ^= p >> 7; p ^= p >> 3; p ^= p << 6 & M; p ^= p >> 17
    s = [(p >> k & 15) ** 2 for k in (0, 4, 8, 12, 16, 20, 24, 28, 18, 22, 26)] + [((p >> 30 | p << 2) & 15) ** 2]
    first, second = ((4 if seed & 2 else 5), (6 if count == 3 else 5)) if seed & 1 else ((6 if count == 3 else 5), (4 if seed & 2 else 5)); third = first if seed & 16 else second
    s = [x >> (third if k > 7 else second if k & 1 else first) for k, x in enumerate(s)]; out = []
    for i in range(16):
        x, y = i % 4 * 2, i // 4 * 2
        a = [s[0] * x + s[1] * y + (p >> 14) & 63, s[2] * x + s[3] * y + (p >> 10) & 63, 0 if count < 3 else s[4] * x + s[5] * y + (p >> 6) & 63, 0 if count < 4 else s[6] * x + s[7] * y + (p >> 2) & 63]
        out.append(a.index(max(a)))
    return out


FILL = {}  # for each size of the grid of weights: what each of its points adds to each texel


def fill(wide, high):
    if (wide, high) not in FILL:
        k = np.zeros((16, wide * high), int)
        for i in range(16):
            s, t = (342 * (i % 4) * (wide - 1) + 32) >> 6, (342 * (i // 4) * (high - 1) + 32) >> 6; a, f, b, g = s >> 4, s & 15, t >> 4, t & 15; both = f * g + 8 >> 4
            for x, y, w in ((a, b, 16 - f - g + both), (a + 1, b, f - both), (a, b + 1, g - both), (a + 1, b + 1, both)): k[i, min(y, high - 1) * wide + min(x, wide - 1)] += w
        FILL[wide, high] = k
    return FILL[wide, high]


def astc_block(data):
    v = int.from_bytes(data, 'little'); mode = v & 2047
    if mode & 511 == 508: return WRONG if mode & 512 else np.tile(np.array([v >> 72 + 16 * k & 255 for k in range(4)], 'u1'), (16, 1))
    r, h, d, a = mode >> 4 & 1, mode >> 9 & 1, mode >> 10 & 1, mode >> 5 & 3
    if mode & 3:
        r |= (mode & 3) << 1; b = mode >> 7 & 3; k = mode >> 2 & 3
        x, y = ((b + 4, a + 2), (b + 8, a + 2), (a + 2, b + 8), ((b & 1) + 2, a + 2) if mode & 256 else (a + 2, (b & 1) + 6))[k]
    else:
        if not mode >> 2 & 3: return WRONG
        r |= (mode >> 2 & 3) << 1; k = mode >> 7 & 3
        if k == 2: x, y = a + 6, (mode >> 9 & 3) + 6; d = h = 0
        elif k == 3 and a > 1: return WRONG
        else: x, y = ((12, a + 2), (a + 2, 12), None, ((6, 10), (10, 6))[a & 1])[k]
    level = r - 2 + 6 * h; parts = (v >> 11 & 3) + 1; count = x * y * (1 + d); size = part_bits(count, level) if 0 <= level < 12 else 0
    if r < 2 or x > 4 or y > 4 or count > 64 or not 24 <= size <= 96 or d and parts == 4: return WRONG
    below = 128 - size
    if parts == 1: kinds, start = [v >> 13 & 15], 17
    else:
        start = 29; code = v >> 23 & 63
        if not code & 3: kinds = [code >> 2] * parts
        else: more = 3 * parts - 4; below -= more; code_ = code >> 2 | (v >> below & (1 << more) - 1) << 4; kinds = [((code_ >> p & 1) + (code & 3) - 1) << 2 | code_ >> parts + 2 * p & 3 for p in range(parts)]
    if d: below -= 2
    own = v >> below & 3; need = [((k >> 2) + 1) * 2 for k in kinds]; total = sum(need)
    if total > 18 or below < start: return WRONG
    step = next((k for k in range(20, 3, -1) if part_bits(total, k) <= below - start), None)
    if step is None: return WRONG
    values = [colour_value(a_, b_, step) for a_, b_ in sequence(v, start, total, step)]; pairs = []; at = 0
    for k, n in zip(kinds, need): pairs.append(ends(k, values[at:at + n])); at += n
    if None in pairs: return WRONG
    w = np.array([weight_value(a_, b_, level) for a_, b_ in sequence(int(f'{v:0128b}'[::-1], 2), 0, count, level)]).reshape(-1, 1 + d)
    w = (fill(x, y) @ w + 8) >> 4; w = np.repeat(w[:, :1], 4, 1) if not d else np.stack([w[:, 1 if c == own else 0] for c in range(4)], 1)
    e = np.array(pairs); e = e[part_of(v >> 13 & 1023, parts)] if parts > 1 else e[[0] * 16]; e = e * 257
    return ((e[:, 0] * (64 - w) + e[:, 1] * w + 32 >> 6) >> 8).astype('u1')


# ---------------------------------------------------------------- the archive
TEXTURES = (132, 62, 24, 3, 12, 12, 20, 1, 37, 6, 18); HATS, EYES, BROWS, STUBBLE, WRINKLES, MAKEUP, GLASS, MOLE, MOUTHS, LIPS, NOSE_LINES = range(11)
SHAPES = (4, 12, 12, 132, 132, 132, 132, 132, 132, 1, 18, 18); S_BEARD, S_FACE, S_MASK, S_HAT, S_BROW, S_HAIR, S_GLASS, S_NOSE, S_LINE = 0, 1, 2, 3, 5, 7, 9, 10, 11


def romfs_files(d):
    h = struct.unpack_from('<10Q', d); at = 0
    while at < h[8]:
        _, _, place, size, _, n = struct.unpack_from('<IIQQII', d, h[7] + at); start = h[7] + at + 32; yield d[start:start + n].decode(), d[h[9] + place:h[9] + place + size]; at += 32 + (n + 3 & ~3)


class Parts:
    """The face parts, unpacked when they are first asked for."""

    def __init__(s, path):
        files = dict(romfs_files(Path(path).read_bytes()))
        try: s.tex, s.shp = files['NXTextureMidSRGB.dat'], files['ShapeMid.dat']
        except KeyError as e: raise ValueError(f'{path} has no {e}: these are not Mii face parts') from None
        if s.tex[:4] != b'NFTR' or s.shp[:4] != b'NFSR': raise ValueError(f'{path} is not in the layout the game reads')
        s.pictures, s.meshes = {}, {}; at = 12 + 8 * 12 + 88 * sum(SHAPES) + 132 * 72; s.places = np.frombuffer(s.shp, '<f4', 12 * 9, at).reshape(12, 3, 3)  # on each face: hair, nose, beard

    def picture(s, kind, i, level=1):
        """Values 0..1, [down, across, channel], or None. One size smaller than it is stored, where there is one."""
        if (kind, i) in s.pictures: return s.pictures[kind, i]
        at = 12 + 8 * len(TEXTURES) + 28 * (sum(TEXTURES[:kind]) + i); place, size, packed, _, _, w, h, form, levels, _, _ = struct.unpack_from('<IIIIIHHBBBB', s.tex, at); out = None
        if size:
            raw = zlib.decompress(s.tex[place:place + packed]); each = 8 if form == 3 else 16; tall = 0; start = 0
            while tall < 4 and 8 << tall < (h + 3) // 4: tall += 1
            level = min(level, levels - 1)
            for k in range(level + 1):
                W, H = (max(1, w >> k) + 3) // 4, (max(1, h >> k) + 3) // 4; t = tall
                while t and H <= 4 << t: t -= 1
                across = (W * each + 63) // 64; down = (H + (8 << t) - 1) // (8 << t) << t
                if k < level: start += across * down * 512
            x, y = np.meshgrid(np.arange(0, W * each, 8), np.arange(H))  # the console's block order: 64x8 byte tiles, stacked 1 << t high
            at = ((y // 8 >> t) * (across << t) + (x // 64 << t) + (y // 8 & (1 << t) - 1)) * 512 + x % 64 // 32 * 256 + y % 8 // 2 * 64 + x % 32 // 16 * 32 + y % 2 * 16 + x % 16
            b = np.frombuffer(raw, '<u8', (len(raw) - start) // 8, start)[at // 8].reshape(W * H, -1)
            if form == 3: t = s.bc4(b[:, 0])[..., None]
            elif form == 4: t = np.stack([s.bc4(b[:, 0]), s.bc4(b[:, 1])], -1)
            elif form == 6: u, back = np.unique(b, axis=0, return_inverse=True); t = np.stack([astc_block(x.tobytes()) for x in u])[back.ravel()]
            else: raise ValueError(f'picture format {form} is not known')
            out = t.reshape(H, W, 4, 4, -1).swapaxes(1, 2).reshape(H * 4, W * 4, -1)[:max(1, h >> level), :max(1, w >> level)] / 255.
        s.pictures[kind, i] = out; return out

    @staticmethod
    def bc4(b):
        a, c = (b & np.uint64(255)).astype(float), (b >> np.uint64(8) & np.uint64(255)).astype(float); k = np.stack([(b >> np.uint64(16 + 3 * i) & np.uint64(7)).astype(int) for i in range(16)], 1)
        table = np.where((a > c)[:, None], np.stack([a, c] + [((7 - i) * a + i * c) / 7 for i in range(1, 7)], 1), np.stack([a, c] + [((5 - i) * a + i * c) / 5 for i in range(1, 5)] + [0 * a, 0 * a + 255], 1)); return np.take_along_axis(table, k, 1)

    def mesh(s, kind, i):
        """(corners, directions, places on the picture, triangles) or None"""
        if (kind, i) in s.meshes: return s.meshes[kind, i]
        at = 12 + 8 * len(SHAPES) + 88 * (sum(SHAPES[:kind]) + i); place, size, packed = struct.unpack_from('<III', s.shp, at); out = None
        if size:
            raw = zlib.decompress(s.shp[place:place + packed]); v = struct.unpack_from('<I5I5I2I6f', s.shp, at + 12); n = v[6] // 8
            p = np.frombuffer(raw, '<f2', n * 4, v[1]).reshape(-1, 4)[:, :3].astype(float); q = np.frombuffer(raw, '<u4', n, v[2]).astype(np.int64); d = np.stack([(q >> k & 1023 ^ 512) - 512 for k in (0, 10, 20)], 1) / 511.
            uv = np.frombuffer(raw, '<f2', n * 2, v[3]).reshape(-1, 2).astype(float) if v[8] else np.zeros((n, 2)); out = p, d, uv, np.frombuffer(raw, '<u2', v[12] // 2, v[11]).reshape(-1, 3).astype(int)
        s.meshes[kind, i] = out; return out


# ---------------------------------------------------------------- drawing
def sample(t, u, v, mirror=False):
    """The picture at each place, between its four nearest texels."""
    h, w = t.shape[:2]
    if mirror: u = 1 - abs(1 - u % 2)
    x, y = np.clip(u * w - .5, 0, w - 1), np.clip(v * h - .5, 0, h - 1); a, b = x.astype(int), y.astype(int); f, g = (x - a)[..., None], (y - b)[..., None]; c, d = np.minimum(a + 1, w - 1), np.minimum(b + 1, h - 1)
    return (t[b, a] * (1 - f) + t[b, c] * f) * (1 - g) + (t[d, a] * (1 - f) + t[d, c] * f) * g


def over(page, rgb, a): a = a[..., None]; page[..., :3] = page[..., :3] * page[..., 3:] * (1 - a) + rgb * a; page[..., 3:] = page[..., 3:] * (1 - a) + a; page[..., :3] /= np.maximum(page[..., 3:], 1e-6)


def stamp(page, t, paint, x, y, w, h, turn=0., side=0):
    """Put a picture on the sheet of 64 x 64. side -1 or 1: it ends at x and lies to that side of it; 1 is the mirrored one."""
    n = page.shape[0]; k = (np.arange(n) + .5) * 64 / n; X, Y = np.meshgrid(k - x, k - y); c, s = np.cos(turn), np.sin(turn) * (-1 if side == 1 else 1); X, Y = X * c + Y * s, Y * c - X * s
    u = X / w + .5 if not side else 1 + X / w if side < 0 else 1 - X / w; v = Y / h + .5; inside = (u > 0) & (u < 1) & (v > 0) & (v < 1)
    if inside.any(): rgb, a = paint(sample(t, u[inside], v[inside])); layer = page[inside]; over(layer, rgb, a); page[inside] = layer


def three_colours(a, b, c):
    """A picture whose red, green and blue each stand for a colour of the Mii."""
    return lambda t: (np.clip(t[..., :1] * a + t[..., 1:2] * b + t[..., 2:3] * c, 0, 255), t[..., 3])


def one_colour(c): return lambda t: (np.broadcast_to(c, t.shape[:-1] + (3,)), t[..., 0])


def eye_paint(m): return three_colours(np.zeros(3), np.full(3, 255.), colour(m['eye_color']))


def mouth_paint(m): low = colour(m['mouth_color']); return three_colours(low, np.array(UPPER_LIP.get(m['mouth_color'], low * .55), float), np.full(3, 255.))


def glass_paint(m): return lambda t: (t[..., :1] * np.maximum(colour(m['glass_color']), 24), t[..., 1])


def face_page(parts, m, n=256):
    """Everything drawn on the see-through sheet in front of the face. A head is 52 of its 100 units wide."""
    page = np.zeros((n, n, 4)); grow = lambda k: .4 * m[k] + 1; flat = lambda k: .12 * m[k] + .64; down = lambda k, base: m[k] * 1.0760943 + 4.629278 + base
    if m['mustache_type']:
        g = grow('mustache_scale'); t = parts.picture(LIPS, m['mustache_type'])
        for side in (-1, 1): stamp(page, t, one_colour(colour(m['beard_color'])), 32, down('mustache_y', 27.134275), 4.5 * g, 9 * g, 0, side)
    g = grow('mouth_scale'); stamp(page, parts.picture(MOUTHS, m['mouth_type']), mouth_paint(m), 32, down('mouth_y', 24.629572), 6.1875 * g, 4.5 * g * flat('mouth_aspect'))
    for kind, name, width, base, turns, paint in ((BROWS, 'eyebrow', 5.0625, 11.920528, BROW_TURN, one_colour(colour(m['eyebrow_color']))), (EYES, 'eye', 5.34375, 13.822246, EYE_TURN, eye_paint(m))):
        t = parts.picture(kind, m[name + '_type']); g = grow(name + '_scale'); turn = (m[name + '_rotate'] - turns[m[name + '_type']]) * 2 * np.pi / 32
        if t is not None:
            for side in (-1, 1): stamp(page, t, paint, 32 + side * m[name + '_x'] * .88961464, down(name + '_y', base), width * g, 4.5 * g * flat(name + '_aspect'), turn, side)
    if m['mole_type']: g = grow('mole_scale'); stamp(page, parts.picture(MOLE, 0), one_colour(np.array([24., 16, 16])), m['mole_x'] * 1.7792293 + 17.766165, down('mole_y', 11.178394), g, g)
    return page


def skin_page(parts, m):
    """The skin, unrolled: half of the face, its mirror image is the other half."""
    page = np.ones((256, 128, 4)); page[..., :3] = np.array(SKIN[m['faceline_color']], float)
    if m['faceline_make']: t = parts.picture(MAKEUP, m['faceline_make'] - 1); over(page, t[..., :3] * 255, t[..., 3])
    if m['faceline_wrinkle']: t = parts.picture(WRINKLES, m['faceline_wrinkle'] - 1); over(page, page[..., :3] * .35, t[..., 0])
    if m['beard_type'] > 3: over(page, colour(m['beard_color']), parts.picture(STUBBLE, m['beard_type'] - 4)[..., 0])
    return page


def cover(p, tri, n):
    """Every pixel each triangle covers: (pixel, depth, triangle, weights of its corners). Grouped by size, so numpy does the work."""
    a, b, c = p[tri[:, 0]], p[tri[:, 1]], p[tri[:, 2]]; area = (b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0]); low = np.floor(np.minimum(np.minimum(a, b), c)[:, :2] - .5).astype(int) + 1
    high = np.floor(np.maximum(np.maximum(a, b), c)[:, :2] - .5).astype(int); low = np.maximum(low, 0); high = np.minimum(high, n - 1); size = (high - low).max(1) + 1; use = (abs(area) > 1e-9) & (high >= low).all(1); out = []; least = 0
    for s in (1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 128, 256, 512, 1024, 2048):
        which = np.nonzero(use & (size > least) & (size <= s))[0]; least = s
        for some in np.array_split(which, max(1, len(which) * s * s // 2000000 + 1)) if len(which) else ():
            o = np.arange(s); ox, oy = np.meshgrid(o, o); x = low[some, :1] + ox.ravel(); y = low[some, 1:] + oy.ravel(); X, Y = x + .5, y + .5; A, B, C, k = a[some], b[some], c[some], area[some, None]
            w1 = ((X - A[:, :1]) * (C[:, 1:2] - A[:, 1:2]) - (Y - A[:, 1:2]) * (C[:, :1] - A[:, :1])) / k; w2 = ((B[:, :1] - A[:, :1]) * (Y - A[:, 1:2]) - (B[:, 1:2] - A[:, 1:2]) * (X - A[:, :1])) / k; w0 = 1 - w1 - w2
            i, j = np.nonzero((w0 >= 0) & (w1 >= 0) & (w2 >= 0) & (x < n) & (y < n)); w = np.stack([w0[i, j], w1[i, j], w2[i, j]], 1); out.append((y[i, j] * n + x[i, j], w[:, 0] * A[i, 2] + w[:, 1] * B[i, 2] + w[:, 2] * C[i, 2], some[i], w))
    if not out: return np.zeros(0, int), np.zeros(0), np.zeros(0, int), np.zeros((0, 3))
    return tuple(np.concatenate(q) for q in zip(*out))


def nearest(p, tri, n, depth):
    """The front fragment on each pixel, where it is in front of depth."""
    at, z, t, w = cover(p, tri, n); keep = np.nonzero(z > depth[at])[0]; keep = keep[np.argsort(z[keep], kind='stable')]; top = np.full(n * n, -1); top[at[keep]] = keep; got = top[top >= 0]
    return at[got], z[got], t[got], w[got]


def body(m):
    """A plain shirt under the head: its colour, and how tall and wide the Mii is."""
    wide, tall = 17 + m['build'] * .11, 26 + m['height'] * .12; rows, cols = 14, 29; a, t = np.meshgrid(np.linspace(0, np.pi, rows), np.linspace(-np.pi, np.pi, cols), indexing='ij')
    d = np.stack([np.sin(a) * np.sin(t), np.cos(a), np.sin(a) * np.cos(t)], -1).reshape(-1, 3); p = d * [wide, tall, wide * .7] + [0, 1 - tall, -4]; i, j = np.meshgrid(np.arange(rows - 1), np.arange(cols - 1), indexing='ij'); k = (i * cols + j).ravel()
    return p, d, np.zeros((len(p), 2)), np.stack([k, k + cols, k + 1, k + 1, k + cols, k + cols + 1], 1).reshape(-1, 3)


def draw(parts, m, size=320, turn=0., tilt=0., back=(236, 240, 245), only=None, smooth=2, middle=31., span=96.):
    """A picture of the Mii, [size, size, 3] bytes. turn and tilt in radians; only: draw without hair ('face')."""
    n = size * smooth; face = m['faceline_type']; hair_at, nose_at, beard_at = parts.places[face]; skin = np.array(SKIN[m['faceline_color']], float); hair = colour(m['hair_color']); solid, clear = [], []
    def put(mesh, where=(0, 0, 0), scale=1., flip=False):
        p, d, uv, tri = mesh; p = p * scale
        if flip: p = p * [-1, 1, 1]; d = d * [-1, 1, 1]
        return p + where, d, uv, tri
    page = skin_page(parts, m); solid.append((put(parts.mesh(S_FACE, face)), lambda u, v: sample(page, u, v, True)[:, :3], .12)); flip = bool(m['hair_flip'])
    def plain(c, shine): return lambda u, v: np.broadcast_to(c, (len(u), 3)), shine
    if only != 'face':
        for kind, c, shine in ((S_BROW, skin, .12), (S_HAIR, hair, .3)):
            mesh = parts.mesh(kind, m['hair_type'])
            if mesh: solid.append((put(mesh, hair_at, 1., flip), *plain(c, shine)))
        hat = parts.mesh(S_HAT, m['hair_type']); cloth = parts.picture(HATS, m['hair_type'], 0)
        if hat: shirt = np.array(SHIRT[m['favorite_color']], float); solid.append((put(hat, hair_at, 1., flip), (lambda u, v: sample(cloth, u % 1, v % 1)[:, :1] * shirt) if cloth is not None else plain(shirt, 0)[0], .15))
        solid.append((body(m), *plain(np.array(SHIRT[m['favorite_color']], float), .1)))
    if 0 < m['beard_type'] < 4: solid.append((put(parts.mesh(S_BEARD, m['beard_type']), beard_at), *plain(colour(m['beard_color']), .1)))
    g = .175 * m['nose_scale'] + .4; where = nose_at + [0, (m['nose_y'] - 8) * -1.5, 0]; nose = parts.mesh(S_NOSE, m['nose_type'])
    if nose: solid.append((put(nose, where, g), *plain(skin, .12)))
    sheet = face_page(parts, m); clear.append((put(parts.mesh(S_MASK, face)), lambda t: (t[:, :3], t[:, 3]), sheet, False))
    line = parts.picture(NOSE_LINES, m['nose_type']); clear.append((put(parts.mesh(S_LINE, m['nose_type']), where, g), one_colour(skin * .35), line, False))
    if m['glass_type']: g = .15 * m['glass_scale'] + .4; clear.append((put(parts.mesh(S_GLASS, 0), nose_at + [0, (m['glass_y'] - 11) * -1.5 + 5, 2], g), glass_paint(m), parts.picture(GLASS, m['glass_type'] - 1, 0), True))

    c, s, e, f = np.cos(turn), np.sin(turn), np.cos(tilt), np.sin(tilt); R = np.array([[1, 0, 0], [0, e, -f], [0, f, e]]) @ np.array([[c, 0, s], [0, 1, 0], [-s, 0, c]]); k = n / span
    def view(p): q = (p - [0, middle, 0]) @ R.T; return np.stack([n / 2 + q[:, 0] * k, n / 2 - q[:, 1] * k, q[:, 2]], 1)
    image = np.tile(np.array(back, float), (n * n, 1)); depth = np.full(n * n, -1e9); light = np.array([-.35, .55, .76])
    P, D, UV, T, which = [], [], [], [], []; count = 0
    for i, ((p, d, uv, tri), _, _) in enumerate(solid): P.append(view(p)); D.append(d @ R.T); UV.append(uv); T.append(tri + count); which.append(np.full(len(tri), i)); count += len(p)
    P, D, UV, T, which = map(np.concatenate, (P, D, UV, T, which)); at, z, t, w = nearest(P, T, n, depth); depth[at] = z; corner = T[t]; d = (D[corner] * w[..., None]).sum(1); uv = (UV[corner] * w[..., None]).sum(1)
    d /= np.maximum(np.linalg.norm(d, axis=1, keepdims=True), 1e-9); d = np.where(d[:, 2:] < 0, -d, d); lit = .68 + .36 * np.clip(d @ light, 0, 1); shine = np.clip(d @ np.array([-.2, .35, .915]), 0, 1) ** 24; rgb = np.zeros((len(at), 3))
    for i, (_, paint, gloss) in enumerate(solid):
        q = which[t] == i
        if q.any(): rgb[q] = paint(uv[q, 0], uv[q, 1]) * lit[q, None] + 255 * gloss * .35 * shine[q, None]
    image[at] = rgb
    for (p, d, uv, tri), paint, picture, mirror in clear:
        at, z, t, w = nearest(view(p), tri, n, depth - .15); q = (uv[tri[t]] * w[..., None]).sum(1)
        if len(at): rgb, a = paint(sample(picture, q[:, 0], q[:, 1], mirror)); image[at] = image[at] * (1 - a[:, None]) + rgb * a[:, None]
    return np.clip(image.reshape(size, smooth, size, smooth, 3).mean((1, 3)) + .5, 0, 255).astype('u1')


def ppm(image): h, w = image.shape[:2]; return b'P6 %d %d 255\n' % (w, h) + image.tobytes()
