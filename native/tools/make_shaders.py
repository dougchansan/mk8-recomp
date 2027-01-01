#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Translate every shader of your own Mario Kart 8 Deluxe to SPIR-V, for the native build.

usage: make_shaders.py ROMFS_IMAGE MAIN_IMAGE TOOLS_DIR OUTDIR [--jobs N]

  ROMFS_IMAGE   the game's RomFS as one file (update 4.0.0 applied)
  MAIN_IMAGE    analysis/main.bin, which generate.py made from your main (some shaders are inside the program)
  TOOLS_DIR     where the tools of tools/game_shaders were built
  OUTDIR        gets <hash>.spv, .profile and results.tsv, which the runtime reads

The output is made from the game: keep it on this PC, never publish it.
"""
import argparse, collections, hashlib, os, re, struct, subprocess, sys, tempfile, time
from concurrent.futures import ProcessPoolExecutor, ThreadPoolExecutor
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent / 'maxwell'))
import containers, exefs_shaders

KINDS = ('.szs', '.sarc', '.sharcb', '.ptcl', '.bfres', '.bfsha', '.bnsh')
# These two write whole numbers, which nothing in the shader itself says (BC texture compression for the Mii icons).
UINT_OUTPUT = {'b5794a5c9c2e7e4b', 'fe9d6de88f938e72'}
SUFFIX = {(4, 0): ':3d', (5, 0): ':cube', (3, 0): ':array2d', (6, 0): ':cube-array', (3, 1): ':array2d-shadow', (2, 1): ':2d-shadow'}
CONTROL = 0x880  # the runtime and the translator read only this much of a control section
EXE = '.exe' if os.name == 'nt' else ''
FLAGS = getattr(subprocess, 'CREATE_NO_WINDOW', 0) | getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0)
u32 = lambda d, o: struct.unpack_from('<I', d, o)[0]


def romfs_files(path):
    """(path, offset, size) of every file in a RomFS image."""
    with open(path, 'rb') as f:
        head = struct.unpack('<10Q', f.read(0x50))
        if head[0] != 0x50: raise SystemExit(f'{path} is not a RomFS image')
        f.seek(head[3]); dirs = f.read(head[4]); f.seek(head[7]); files = f.read(head[8])
    names, out, at = {0: ''}, [], 0
    while at < len(dirs):  # a parent always comes before what it holds
        parent, n = u32(dirs, at), u32(dirs, at + 20)
        if at: names[at] = names[parent] + dirs[at + 24:at + 24 + n].decode() + '/'
        at += 24 + (n + 3 & ~3)
    at = 0
    while at < len(files):
        parent, _, offset, size, _, n = struct.unpack_from('<IIQQII', files, at)
        out.append((names[parent] + files[at + 32:at + 32 + n].decode(), head[9] + offset, size)); at += 32 + (n + 3 & ~3)
    return out


def yaz0(tools, path, offset, tmp):
    out = Path(tmp) / 'decoded.bin'
    if subprocess.run([str(Path(tools) / f'yaz0_decode{EXE}'), str(path), str(offset), str(out)], capture_output=True, creationflags=FLAGS).returncode: return None
    data = out.read_bytes(); out.unlink(); return data


def scan(data, label, found):
    boxes = []
    try: boxes.append(containers.open_blob(data, 0, len(data), label))
    except Exception: pass  # not a container as a whole; shader files inside it are found by their mark
    for m in re.finditer(rb'BNSH\0\0\0\0', data):
        try: boxes.append(containers.parse_bnsh(data, m.start(), label))
        except Exception: pass
    for s in (s for box in boxes if box for s in containers.all_stages(box)):
        code = data[s.code_off:s.code_off + s.code_size]; control = data[s.ctrl_off:s.ctrl_off + min(s.ctrl_size, CONTROL)]
        if len(code) != s.code_size or len(control) < 0x758 or u32(control, 0) != containers.CONTROL_MAGIC or u32(control, 0x704) != s.code_size: continue
        raw = s.kind == 'compute' and s.start == 0  # raw compute code has no header
        if [p for p in s.problems if not (raw and p.startswith('code magic'))]: continue
        found.setdefault(hashlib.sha1(code).hexdigest()[:16], (s.kind, code, control))


def read_asset(job):
    image, tools, (path, offset, size) = job; found = {}
    with tempfile.TemporaryDirectory(prefix='mk8shader-') as tmp:
        if path.lower().endswith('.szs'): data = yaz0(tools, image, offset, tmp)
        else:
            with open(image, 'rb') as f: f.seek(offset); data = f.read(size)
        if data is None: return path, None
        scan(data, path, found)
        inside = [m.start() for m in re.finditer(b'Yaz0', data) if m.start() % 4 == 0]
        if inside:
            outer = Path(tmp) / 'outer.bin'; outer.write_bytes(data)
            for at in inside:
                inner = yaz0(tools, outer, at, tmp)
                if inner: scan(inner, path, found)
    return path, found


def graphics(run, h):
    """What a texture slot holds is not in the shader: the tool names each slot it meets, and is asked again."""
    args = ['--color-uint-mask=1'] if h in UINT_OUTPUT else []
    for _ in range(65):
        p = run('offline_nvn_shader', ['1'], args)
        if not p.returncode: return p
        wrong = re.search(r'sampled profile mismatch: type=(\d+) depth=(\d+) count=1 bank=2 offset=(\d+)', p.stderr)
        new = re.search(r'missing shader metadata key (\d+)', p.stderr)
        if wrong:
            slot = f'2:{wrong[3]}'; typed = slot + SUFFIX.get((int(wrong[1]), int(wrong[2])), '')
            if typed == slot or typed in args: return p
            args = [a for a in args if a != slot] + [typed] if slot not in args else [typed if a == slot else a for a in args]
        elif new and int(new[1]) >> 32 == 2:
            slot = f'2:{int(new[1]) & 0xffffffff}'
            if slot in args: return p
            args.append(slot)
        else: return p
    return p


def compute(run, h):
    args, seeded = [], False
    for _ in range(40):
        p = run('offline_compute', [], args)
        if not p.returncode: break
        need = re.search(r'constant metadata bank=2 offset=(\d+)', p.stderr); volume = re.search(r'profile mismatch type=4 depth=0 offset=(\d+)', p.stderr)
        if not args and 'explicit compute texture bank2 profile required' in p.stderr: new, seeded = ['2:32'], True  # any slot makes it name the real ones
        elif need: new = args + [f'2:{need[1]}']
        else: new = [a + ':3d' if volume and a == f'2:{volume[1]}' else a for a in args]
        if new == args: return p
        args = new
    if not p.returncode and seeded:  # the first slot may be one the shader does not read
        used = {str(int(n) * 4) for n in re.findall(r'c2:(\d+)\]', run.out.with_suffix('.resources').read_text())}
        exact = [a for a in args if a.split(':')[1] in used]
        if exact != args: p = run('offline_compute', [], exact)
    return p


def translate(tools, work, out, h, item):
    kind, code, control = item; base = Path(work) / h
    base.with_suffix('.code').write_bytes(code); base.with_suffix('.ctrl').write_bytes(control)
    def run(tool, fixed, args):
        return subprocess.run([str(Path(tools) / (tool + EXE)), str(base.with_suffix('.code')), str(base.with_suffix('.ctrl')), *fixed, str(run.out), *args],
                              capture_output=True, text=True, timeout=120, creationflags=FLAGS)
    run.out = base.with_suffix('.spv')
    p = (compute if kind == 'compute' else graphics)(run, h)
    row = None
    if p.returncode: run.out.unlink(missing_ok=True)
    else:
        row = base.with_suffix('.resources').read_text().strip()
        for s in ('.spv', '.profile'):
            if base.with_suffix(s).exists(): os.replace(base.with_suffix(s), out / (h + s))
    for s in ('.code', '.ctrl', '.resources'): base.with_suffix(s).unlink(missing_ok=True)
    return h, kind, row, p.stderr.strip()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for n in ('romfs', 'main', 'tools', 'out'): ap.add_argument(n, type=Path)
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) * 3 // 4))
    a = ap.parse_args(); began = time.monotonic()
    for t in ('yaz0_decode', 'offline_nvn_shader', 'offline_compute'):
        if not (a.tools / (t + EXE)).is_file(): ap.error(f'{a.tools / (t + EXE)} is missing: build tools/game_shaders first')
    if a.out.exists() and any(a.out.iterdir()): ap.error(f'{a.out} is not empty')
    a.out.mkdir(parents=True, exist_ok=True)
    files = [f for f in romfs_files(a.romfs) if f[0].lower().endswith(KINDS)]
    files.sort(key=lambda f: f[0].lower().endswith('.szs'))  # a shader found twice is taken from the plain files
    found, unread = {}, []
    with ProcessPoolExecutor(min(a.jobs, 60)) as pool:
        for n, (path, some) in enumerate(pool.map(read_asset, ((a.romfs, a.tools, f) for f in files), chunksize=4), 1):
            if some is None: unread.append(path)
            else:
                for h, item in some.items(): found.setdefault(h, item)
            if n % 500 == 0 or n == len(files): print(f'read {n} of {len(files)} files, {len(found)} shaders', flush=True)
    d = a.main.read_bytes(); pairs, _ = exefs_shaders.find(d)
    for p, c in pairs:
        code = d[p:p + u32(d, c + 0x704)]
        kind = 'compute' if u32(d, p) == containers.CODE_MAGIC_COMPUTE else containers.SPH_TYPE[(u32(d, p + 0x30) >> 10) & 15]
        found.setdefault(hashlib.sha1(code).hexdigest()[:16], (kind, code, d[c:c + CONTROL]))
    scan(d, 'main', found)
    print(len(found), 'different shaders', flush=True)
    rows, failed = {}, []
    with tempfile.TemporaryDirectory(prefix='mk8shader-', dir=a.out.parent) as work, ThreadPoolExecutor(a.jobs) as pool:
        for n, (h, kind, row, error) in enumerate(pool.map(lambda kv: translate(a.tools, work, a.out, *kv), found.items()), 1):
            if row is None: failed.append((h, kind, error))
            else: rows[h] = row
            if n % 1000 == 0 or n == len(found): print(f'translated {len(rows)} of {n}', flush=True)
    (a.out / 'results.tsv').write_text('hash\tresources\n' + ''.join(f'{h}\t{r}\n' for h, r in sorted(rows.items())), encoding='utf-8', newline='\n')
    for path in unread: print('could not read', path)
    for h, kind, error in failed: print('not translated:', h, kind, error[:160])
    print(f'{len(rows)} shaders in {time.monotonic() - began:.0f} s')
    # Geometry shaders are not supported; the game has one and does not use it in the menus or races tested.
    if unread or any(kind != 'geometry' for _, kind, _ in failed): sys.exit(1)


if __name__ == '__main__': main()
