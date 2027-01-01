"""Play the native build: a small window with the number of players, then the game with sound and real controllers.

Double-click it, or:
  play.pyw --install                              copy what build.py made into local/play (keeps the save; build.py does this)
  play.pyw --drive --home DIR --players N [--env K=V ...]   start without the window; prints the folder and the game's PID
The save is local/play/runtime/user/save/userdata.dat, save-backups the last ten before a start. What the graphics driver
compiled is in pipeline-cache: deleting that folder makes the next races stutter once.
"""
import argparse, ctypes, datetime, json, os, shutil, subprocess, sys, traceback
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from native_setup import LOCAL, environment, stage
from pads import Pads, Seats

NO_WINDOW = subprocess.CREATE_NO_WINDOW
SAVE_BYTES = 80736  # userdata.dat of game version 4.0.0
KEEP_BACKUPS = 10
TITLE = 'Mario Kart 8 Deluxe'
RATES = (60, 120, 240)
# What a rate above 60 needs to stay steady (IN-BETWEEN-FRAMES.md). With three or more players NX_ALL_VIEWS has every view
# drawn in every step while there is time (the game draws the first four in turns).
FAST = ('NX_REPORTS_ONCE', 'NX_PASS_BARRIER_LATE', 'NX_SUBMIT_THREAD', 'NX_RING_DEVICE', 'NX_CACHE_GROUP')
SIZES = {'720p': '1280 x 720', '1080p': '1920 x 1080', '1440p': '2560 x 1440', '2160p': '3840 x 2160 (4K)'}
KEYS = 'Keyboard, player 1: arrows or WASD steer, Space = A, Shift = B, J = X, K = Y,\nQ / E = L / R, Z / C = ZL / ZR, Enter = +, Esc = -.   F11 = full screen'


def replace_file(path, data):
    """Write beside the file first: a full disk or a crash half way leaves the old one whole."""
    new = path.with_name(path.name + '.new'); new.write_bytes(data); os.replace(new, path)


class Home:
    """The folder that is played from. It holds copies, so later builds and tests do not change it."""

    def __init__(self, folder):
        self.dir = Path(folder).resolve(); self.rt = self.dir / 'runtime'; self.exe = self.dir / 'mk8d.exe'
        self.save = self.rt / 'user/save/userdata.dat'; self.settings = self.dir / 'settings.json'

    def install(self, exe, first_save=None):
        self.dir.mkdir(parents=True, exist_ok=True); self.back_up_save()
        shutil.copy2(LOCAL / 'sdl3/bin/SDL3.dll', self.dir)  # for the list of controllers. First: it fails while a launcher is open
        self.exe.unlink(missing_ok=True)  # until everything else is in place there is nothing to start
        stage(self.rt, None if self.save.exists() else first_save)
        shutil.copytree(LOCAL / 'dlc', self.dir / 'dlc', dirs_exist_ok=True)
        replace_file(self.exe, Path(exe).read_bytes())

    def back_up_save(self):
        if not self.save.exists(): return
        folder = self.dir / 'save-backups'; folder.mkdir(exist_ok=True)
        old = sorted(folder.glob('userdata-*.dat'))
        if old and old[-1].read_bytes() == self.save.read_bytes(): return
        shutil.copy2(self.save, folder / f'userdata-{datetime.datetime.now():%Y%m%d-%H%M%S-%f}.dat')
        for f in sorted(folder.glob('userdata-*.dat'))[:-KEEP_BACKUPS]: f.unlink()

    def import_save(self, path):
        data = Path(path).read_bytes()  # before the backup: that removes the oldest one, which may be the file chosen
        if len(data) != SAVE_BYTES: raise ValueError(f'This is not a save of game version 4.0.0: it should be {SAVE_BYTES} bytes.')
        self.back_up_save(); replace_file(self.save, data)

    def load(self):
        try: s = json.loads(self.settings.read_text(encoding='utf-8'))
        except (OSError, ValueError): s = {}
        if not isinstance(s, dict): s = {}
        players = s.get('players')
        rate = s.get('rate', 240 if s.get('smooth', True) is True else 60)  # 'smooth': the settings of the first launcher
        size = s.get('size')
        return {'players': players if players in range(1, 9) else 1, 'fullscreen': s.get('fullscreen', True) is True,
                'rate': rate if rate in RATES else 240, 'size': size if isinstance(size, str) and size in SIZES else '1080p',
                'sharpen': s.get('sharpen', False) is True, 'wide': s.get('wide', True) is True}

    def start(self, s, extra=(), order=()):
        self.back_up_save()
        env = environment(self.rt, self.dir / 'native.log', s['players'])
        env.update(NX_ADDON_MANIFEST=str(self.dir / 'dlc/addons.txt'), NX_FULLSCREEN='1' if s['fullscreen'] else '0')
        rate = s['rate']
        if rate > 60: env['NX_FRAME_RATE'] = str(rate); env.update(dict.fromkeys(FAST, '1'))
        if rate > 60 and s['players'] > 2: env['NX_ALL_VIEWS'] = '1'
        if s['size'] != '1080p': env['NX_RES_SCALE'] = s['size']
        if s['sharpen']: env['NX_FSR'] = '1'
        if s['wide']: env['NX_ULTRAWIDE'] = 'auto'
        if any(order): env['NX_PAD_ORDER'] = '|'.join(order)
        env.update(kv.split('=', 1) for kv in extra)
        with open(self.dir / 'stdout.log', 'w') as out:
            return subprocess.Popen([str(self.exe)], cwd=self.dir, env=env, stdout=out, stderr=subprocess.STDOUT, creationflags=NO_WINDOW)


def game_running():
    out = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq mk8d*', '/NH', '/FO', 'CSV'], capture_output=True, text=True, creationflags=NO_WINDOW).stdout
    return '"mk8d' in out.lower()


def keep_screen_on(on):
    # A controller does not count as activity for Windows, so the screen would turn off during a race.
    ES_CONTINUOUS, ES_SYSTEM, ES_DISPLAY = 0x80000000, 1, 2
    ctypes.windll.kernel32.SetThreadExecutionState(ctypes.c_uint(ES_CONTINUOUS | (ES_SYSTEM | ES_DISPLAY if on else 0)))


def rows(players, seats, pads):
    """One line per player: the controller, and a mark while something on it is pressed."""
    name = {path: n for path, n, _ in pads}; pressed = {path for path, _, down in pads if down}; lines = []
    for n in range(players):
        path = seats.paths[n]
        if path: who = name.get(path, 'Controller') + (' or keyboard' if n == 0 else '') + ('   <- pressed' if path in pressed else '')
        else: who = 'press a button...' if seats.choosing else 'keyboard' if n == 0 else 'no controller yet'
        lines.append(f'Player {n + 1}:  {who}')
    return '\n'.join(lines)


def tell(text, error=False):
    """A message box that needs no window of ours: pythonw has no console to print to."""
    ctypes.windll.user32.MessageBoxW(None, text, TITLE, 0x10 if error else 0x40)


def window(home):
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
    try: ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except (AttributeError, OSError): pass
    root = tk.Tk(); root.title(TITLE + ', native')
    root.report_callback_exception = lambda *e: messagebox.showerror(TITLE, ''.join(traceback.format_exception(*e))[-1500:])
    root.resizable(False, False)
    seats = Seats(); timer = []  # the one pending call of watch
    maker = []  # the open Mii maker
    try: pads = Pads(home.dir / 'SDL3.dll'); pads.start()
    except (OSError, AttributeError): pads = None  # the game still finds them by itself
    s = home.load(); players = tk.IntVar(value=s['players']); full = tk.BooleanVar(value=s['fullscreen'])
    rate = tk.IntVar(value=s['rate']); size = tk.StringVar(value=SIZES[s['size']]); sharpen = tk.BooleanVar(value=s['sharpen']); wide = tk.BooleanVar(value=s['wide'])
    box = ttk.Frame(root, padding=18); box.grid()
    ttk.Label(box, text='Players', font=('Segoe UI', 12, 'bold')).grid(sticky='w')
    row = ttk.Frame(box); row.grid(sticky='w', pady=(4, 10))
    for n in range(1, 9): ttk.Radiobutton(row, text=str(n), value=n, variable=players, command=lambda: timer and watch(once=True)).grid(row=0, column=n, padx=(0, 12))
    who = ttk.Label(box, wraplength=520, justify='left'); who.grid(sticky='w')
    ttk.Button(box, text='Choose the order: each player presses a button', command=lambda: seats.choose()).grid(sticky='w', pady=(8, 0))
    ttk.Checkbutton(box, text='Full screen', variable=full).grid(sticky='w', pady=(12, 0))
    ttk.Checkbutton(box, text='Wide view: on a screen wider than 16:9, see more to the sides', variable=wide).grid(sticky='w')
    line = ttk.Frame(box); line.grid(sticky='w', pady=(10, 0))
    ttk.Label(line, text='Up to').grid(row=0, column=0, padx=(0, 8))
    for n, r in enumerate(RATES): ttk.Radiobutton(line, text=f'{r} fps', value=r, variable=rate).grid(row=0, column=n + 1, padx=(0, 12))
    ttk.Label(box, text='The game shows fewer pictures by itself while the PC has no time for all of them.', foreground='#555').grid(sticky='w')
    line = ttk.Frame(box); line.grid(sticky='w', pady=(10, 0))
    ttk.Label(line, text='Picture').grid(row=0, column=0, padx=(0, 8))
    ttk.Combobox(line, textvariable=size, values=list(SIZES.values()), state='readonly', width=20).grid(row=0, column=1, padx=(0, 12))
    ttk.Checkbutton(line, text='Sharper when the screen has more pixels (FSR)', variable=sharpen).grid(row=0, column=2)
    ttk.Label(box, text=KEYS, justify='left', foreground='#555').grid(sticky='w', pady=(12, 12))
    buttons = ttk.Frame(box); buttons.grid(sticky='ew'); buttons.columnconfigure(1, weight=1)
    ttk.Button(buttons, text='Use another save...', command=lambda: bring()).grid(row=0, column=0, sticky='w')
    ttk.Button(buttons, text='Miis...', command=lambda: miis()).grid(row=0, column=1, sticky='w', padx=8)
    go = ttk.Button(buttons, text='Play', command=lambda: play()); go.grid(row=0, column=2, ipadx=24, ipady=4)

    def watch(once=False):
        found = pads.read() if pads else []
        seats.update([path for path, _, _ in found], {path for path, _, down in found if down})
        who.config(text=rows(players.get(), seats, found))
        if not once: timer[:] = [root.after(50, watch)]

    def bring():
        path = filedialog.askopenfilename(title='Choose userdata.dat', filetypes=[('Mario Kart save', '*.dat')])
        if not path: return
        if game_running(): return messagebox.showinfo(TITLE, 'Close the game first.')
        try: home.import_save(path)
        except (OSError, ValueError) as e: return messagebox.showerror(TITLE, str(e))
        messagebox.showinfo(TITLE, 'The game will use this save. The one before is in play\\save-backups.')

    def miis():
        try: from mii_maker import Maker
        except ImportError as e: return messagebox.showerror(TITLE, f'The Mii maker needs {e.name}: python -m pip install numpy')
        if maker and maker[0].root.winfo_exists(): top = maker[0].root; top.deiconify(); top.lift(); return top.focus_force()
        top = tk.Toplevel(root)
        try: made = Maker(top, home.rt / 'user/mii.bin', environment(home.rt, home.dir / 'native.log', 1)['NX_MII_ROMFS_IMAGE'], game_running)
        except (OSError, ValueError) as e: top.destroy(); return messagebox.showerror(TITLE, f'The Mii maker could not open: {e}')
        maker[:] = [made]

    def play():
        if maker and maker[0].root.winfo_exists():
            maker[0].close()  # asks about changes that are not saved
            if maker[0].root.winfo_exists(): return
        if game_running(): return messagebox.showinfo(TITLE, 'The game is already running.')
        root.after_cancel(timer.pop()); order = list(seats.paths)
        if pads: pads.stop()
        try:
            now = {'players': players.get(), 'fullscreen': full.get(), 'rate': rate.get(), 'size': next(k for k, v in SIZES.items() if v == size.get()),
                   'sharpen': sharpen.get(), 'wide': wide.get()}
            home.settings.write_text(json.dumps(now), encoding='utf-8')
            game = home.start(now, order=order)
        except OSError as e:
            back(); return messagebox.showerror(TITLE, f'The game could not start: {e}')
        root.withdraw(); keep_screen_on(True); root.after(500, lambda: wait(game))

    def back():
        if pads: pads.start()
        watch()

    def wait(game):
        code = game.poll()
        if code is None: return root.after(500, lambda: wait(game))
        keep_screen_on(False); root.deiconify(); back()
        if code: messagebox.showerror(TITLE, f'The game stopped by itself (code {code & 0xFFFFFFFF:#x}).\nWhat happened is in {home.dir / "native.log"}')

    watch(); go.focus_set(); root.bind('<Return>', lambda e: play()); root.mainloop()
    if pads: pads.stop()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--home', type=Path, default=LOCAL / 'play')
    ap.add_argument('--install', action='store_true')
    ap.add_argument('--exe', type=Path, default=LOCAL / 'build/mk8d.exe')
    ap.add_argument('--first-save', type=Path, help='a userdata.dat to begin with; without it the game makes a new save')
    ap.add_argument('--drive', action='store_true')
    ap.add_argument('--players', type=int, choices=range(1, 9), default=1)
    ap.add_argument('--shm8', default='', help='with --drive: name of the 8-pad shared-memory input block')
    ap.add_argument('--env', action='append', default=[])
    a = ap.parse_args(); home = Home(a.home)
    if a.drive and home.dir == (LOCAL / 'play').resolve(): ap.error('--drive needs a --home of its own: tests must not change the save that is played with')
    if a.install:
        if game_running():
            if not sys.stderr: tell('Close the game first: nothing was installed.', error=True)
            ap.error('the game is running')
        home.install(a.exe, a.first_save); print('installed in', home.dir); return
    if not home.exe.exists():
        text = f'{home.dir} has no complete build: run build.py first'
        if a.drive: ap.error(text)
        tell(text, error=True); sys.exit(1)
    if a.drive:
        if game_running(): ap.error('the game is already running')
        game = home.start({**home.load(), 'players': a.players, 'fullscreen': False}, a.env + ([f'NX_INPUT_SHM8={a.shm8}'] if a.shm8 else [])); print(home.dir, game.pid, flush=True); return
    window(home)


if __name__ == '__main__':
    try: main()
    except Exception:
        if sys.stderr: raise
        tell(traceback.format_exc()[-1500:], error=True); sys.exit(1)
