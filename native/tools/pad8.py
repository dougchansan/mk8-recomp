"""Drive up to eight local players of a running native build and capture its window.

  python pad8.py NAME RUNDIR "wait 30; shot title.png; press 1 A; press all A 0.2; hold 2 RIGHT 1.5; shot x.png"

Commands (separated by ';'): wait SECONDS | press PLAYERS BUTTONS [HOLD] | hold PLAYERS DIR SECONDS | shot FILE
PLAYERS is 1-8, a comma list (1,5) or 'all'; BUTTONS is '+'-joined (A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, LEFT, UP,
RIGHT, DOWN). The block stays mapped while this runs, so start the game with NX_INPUT_SHM8=NAME and keep this alive
(the 'serve' command holds it open: python pad8.py NAME RUNDIR serve).
"""
import ctypes, mmap, struct, sys, time
from ctypes import wintypes
BITS = dict(A=1, B=2, X=4, Y=8, L=64, R=128, ZL=256, ZR=512, PLUS=1024, MINUS=2048, LEFT=4096, UP=8192, RIGHT=16384, DOWN=32768)
STICK = dict(LEFT=(-0x7FFF, 0), RIGHT=(0x7FFF, 0), UP=(0, 0x7FFF), DOWN=(0, -0x7FFF))
SIZE = 8 + 8 * 24

class Pads:
    def __init__(self, name):
        self.m = mmap.mmap(-1, SIZE, tagname='Local' + chr(92) + name)
        self.state = [[0, 0, 0, 0, 0] for _ in range(8)]; self.seq = 0; self.flush()
    def flush(self):
        self.seq += 1
        self.m.seek(0); self.m.write(struct.pack('<II', 0x3850584E, self.seq) + b''.join(struct.pack('<Qiiii', *s) for s in self.state))
    def set(self, players, buttons=0, lx=0, ly=0):
        for p in players: self.state[p] = [buttons, lx, ly, 0, 0]
        self.flush()

def players(spec): return list(range(8)) if spec == 'all' else [int(x) - 1 for x in spec.split(',')]

def window_rect(pid):
    u = ctypes.windll.user32; found = []
    @ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
    def cb(h, _):
        p = wintypes.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u.IsWindowVisible(h):
            r = wintypes.RECT(); u.GetWindowRect(h, ctypes.byref(r)); found.append(((r.right - r.left) * (r.bottom - r.top), (r.left, r.top, r.right, r.bottom)))
        return True
    u.EnumWindows(cb, 0)
    return max(found)[1] if found else None

def shot(run, path):
    """The next frame the game presents (the runtime's on-demand frame dump), whatever covers the window."""
    from pathlib import Path
    from PIL import Image
    root = Path(run) / 'runtime'; frames = root / 'frames'
    before = set(frames.glob('*.ppm')) if frames.exists() else set()
    (root / 'dump_frames').write_text('1 1')
    t = time.time()
    while time.time() - t < 15:
        new = (set(frames.glob('*.ppm')) if frames.exists() else set()) - before
        if new:
            time.sleep(0.5); Image.open(max(new)).save(path); print('shot', path, flush=True); return
        time.sleep(0.2)
    print('shot timed out', flush=True)

def main():
    name, run, script = sys.argv[1], sys.argv[2], sys.argv[3]
    pads = Pads(name)
    if script == 'serve':
        while True: time.sleep(60)
    for cmd in [c.split() for c in script.split(';') if c.strip()]:
        op = cmd[0]
        if op == 'wait': time.sleep(float(cmd[1]))
        elif op == 'press':
            bits = sum(BITS[b] for b in cmd[2].split('+')); pads.set(players(cmd[1]), bits)
            time.sleep(float(cmd[3]) if len(cmd) > 3 else 0.15); pads.set(players(cmd[1])); time.sleep(0.1)
        elif op == 'hold':
            lx, ly = STICK[cmd[2]]; pads.set(players(cmd[1]), 0, lx, ly); time.sleep(float(cmd[3])); pads.set(players(cmd[1]))
        elif op == 'shot': shot(run, cmd[1] if ':' in cmd[1] or cmd[1].startswith('/') else str(__import__('pathlib').Path(run) / cmd[1]))
        print(' '.join(cmd), flush=True)

if __name__ == '__main__':
    main()
