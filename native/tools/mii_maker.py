# SPDX-License-Identifier: GPL-3.0-or-later
"""The Mii maker: a window to make the Miis the native build offers. play.pyw opens it with its "Miis..." button.

  python mii_maker.py FOLDER/runtime/user/mii.bin MII.romfs     the window on its own
The game reads the file when it starts.
"""
import sys, tkinter as tk
from pathlib import Path
from tkinter import messagebox, ttk
sys.path.insert(0, str(Path(__file__).resolve().parent))
import mii_draw as md

TITLE = 'Mii maker'
BACK, EDGE, PICKED = '#eceff5', '#ffffff', '#1e88e5'
VIEW, SMALL, TILE = 340, 56, 68
DARK_SKIN_BACK = (236, 240, 245)
# Each page: its title, then what is on it. types: (field, how many, how the small pictures are made); colours: (fields, the list);
# slides: (label, field, turned round: to the right is the smaller number).
PAGES = [
    ('Face', [('types', 'faceline_type', 12, 'face'), ('colours', ('faceline_color',), 'skin', 'Skin'), ('types', 'faceline_wrinkle', 12, 'face', 'Lines'), ('types', 'faceline_make', 12, 'face', 'Make-up')]),
    ('Hair', [('colours', ('hair_color',), md.HAIR_COLORS, 'Color'), ('check', 'hair_flip', 'Mirrored'), ('types', 'hair_type', 132, 'head')]),
    ('Eyebrows', [('types', 'eyebrow_type', 24, 'flat'), ('colours', ('eyebrow_color',), md.HAIR_COLORS, 'Color'),
                  ('slides', ('Height', 'eyebrow_y', True), ('Distance', 'eyebrow_x', False), ('Size', 'eyebrow_scale', False), ('Turn', 'eyebrow_rotate', False), ('Thickness', 'eyebrow_aspect', False))]),
    ('Eyes', [('types', 'eye_type', 60, 'flat'), ('colours', ('eye_color',), md.EYE_COLORS, 'Color'),
              ('slides', ('Height', 'eye_y', True), ('Distance', 'eye_x', False), ('Size', 'eye_scale', False), ('Turn', 'eye_rotate', False), ('Openness', 'eye_aspect', False))]),
    ('Nose', [('types', 'nose_type', 18, 'face'), ('slides', ('Height', 'nose_y', True), ('Size', 'nose_scale', False))]),
    ('Mouth', [('types', 'mouth_type', 36, 'flat'), ('colours', ('mouth_color',), md.MOUTH_COLORS, 'Color'), ('slides', ('Height', 'mouth_y', True), ('Size', 'mouth_scale', False), ('Thickness', 'mouth_aspect', False))]),
    ('Beard', [('types', 'mustache_type', 6, 'face', 'Mustache'), ('slides', ('Height', 'mustache_y', True), ('Size', 'mustache_scale', False)), ('types', 'beard_type', 6, 'face', 'Beard'), ('colours', ('beard_color',), md.HAIR_COLORS, 'Color')]),
    ('Glasses', [('types', 'glass_type', 20, 'face'), ('colours', ('glass_color',), md.GLASS_COLORS, 'Color'), ('slides', ('Height', 'glass_y', True), ('Size', 'glass_scale', False))]),
    ('Mole', [('check', 'mole_type', 'A mole'), ('slides', ('Height', 'mole_y', True), ('To the side', 'mole_x', False), ('Size', 'mole_scale', False))]),
    ('Body', [('colours', ('favorite_color',), 'shirt', 'Favorite color'), ('choice', 'gender', ('Male', 'Female')), ('slides', ('Tall', 'height', False), ('Wide', 'build', False))]),
]
FLAT = {'eye_type': 'eye', 'eyebrow_type': 'eyebrow', 'mouth_type': 'mouth'}


def small(parts, m, field, value, how):
    """The little picture of one choice."""
    m = {**m, field: value}
    if how == 'head': return md.draw(parts, m, TILE - 8, turn=-.35, smooth=2, span=104, middle=28)
    if how == 'face':
        if field != 'glass_type': m['glass_type'] = 0
        if field in ('nose_type', 'faceline_type'): m['mustache_type'] = m['beard_type'] = 0
        if field == 'nose_type': return md.draw(parts, m, TILE - 8, turn=-.45, only='face', smooth=2, span=44, middle=26)
        near = field in ('mustache_type', 'beard_type'); return md.draw(parts, m, TILE - 8, only='face', smooth=2, span=50 if near else 70, middle=17 if near else 31)
    np = md.np; n = TILE - 8; page = np.ones((n, n, 4)); page[..., :3] = md.SKIN[m['faceline_color']]
    if field == 'eye_type': md.stamp(page, parts.picture(md.EYES, value), md.eye_paint(m), 34, 34, 58, 49)
    elif field == 'mouth_type': md.stamp(page, parts.picture(md.MOUTHS, value), md.mouth_paint(m), 32, 34, 58, 42)
    elif parts.picture(md.BROWS, value) is not None: md.stamp(page, parts.picture(md.BROWS, value), md.one_colour(md.colour(m['eyebrow_color'])), 32, 34, 58, 51)
    return page[..., :3].astype('u1')


def hexed(c): return '#%02x%02x%02x' % tuple(c)


class Maker:
    def __init__(s, root, path, parts_file, running=lambda: False):
        s.root, s.path, s.running = root, Path(path), running; s.parts = md.Parts(parts_file); s.miis, bad = md.load(path); s.saved = [dict(m) for m in s.miis]
        s.at = 0; s.turn, s.tilt = -.35, 0.; s.icons, s.later, s.work, s.tiles, s.pictures, s.sync = {}, None, None, {}, {}, False; s.left = []
        root.title(TITLE); root.configure(bg=BACK); root.protocol('WM_DELETE_WINDOW', s.close); root.resizable(False, False)
        if bad:
            keep = s.path.with_name('mii-damaged.bin'); keep.write_bytes(s.path.read_bytes()); messagebox.showwarning(TITLE, f'{bad} of the Miis could not be read and are left out.\nThe file as it was is kept as {keep.name}.', parent=root)
        side = tk.Frame(root, bg=BACK); side.grid(row=0, column=0, sticky='ns', padx=(14, 6), pady=14)
        tk.Label(side, text='Your Miis', bg=BACK, font=('Segoe UI', 12, 'bold')).grid(row=0, column=0, columnspan=2, sticky='w')
        s.list = tk.Canvas(side, width=190, height=470, bg='white', highlightthickness=1, highlightbackground='#c8ccd6'); s.list.grid(row=1, column=0, pady=6); bar = ttk.Scrollbar(side, command=s.list.yview); bar.grid(row=1, column=1, sticky='ns', pady=6)
        s.list.config(yscrollcommand=bar.set); s.list.bind('<Button-1>', s.click); s.wheel(s.list, s.list)
        row = tk.Frame(side, bg=BACK); row.grid(row=2, column=0, columnspan=2, sticky='ew'); row.columnconfigure((0, 1), weight=1); s.buttons = {}
        for i, (text, do) in enumerate((('New', lambda: s.add(md.new())), ('Random', lambda: s.add(md.chance())), ('Copy', s.copy), ('Delete', s.delete))): b = ttk.Button(row, text=text, command=do); b.grid(row=i // 2, column=i % 2, sticky='ew', padx=2, pady=2); s.buttons[text] = b
        mid = tk.Frame(root, bg=BACK); mid.grid(row=0, column=1, sticky='n', padx=8, pady=14)
        s.view = tk.Label(mid, width=VIEW, height=VIEW, bd=0, bg=hexed(DARK_SKIN_BACK), cursor='fleur'); s.view.grid(row=0, column=0); s.blank = tk.PhotoImage(master=root, width=VIEW, height=VIEW); s.view.config(image=s.blank)
        s.view.bind('<Button-1>', lambda e: setattr(s, 'grab', (e.x, e.y, s.turn, s.tilt))); s.view.bind('<B1-Motion>', s.drag); s.view.bind('<Double-Button-1>', lambda e: s.look(0, 0))
        tk.Label(mid, text='Drag to turn. Double-click: from the front.', bg=BACK, fg='#667').grid(row=1, column=0, pady=(4, 12))
        row = tk.Frame(mid, bg=BACK); row.grid(row=2, column=0, sticky='w'); tk.Label(row, text='Name', bg=BACK, font=('Segoe UI', 10, 'bold')).grid(row=0, column=0, padx=(0, 8)); s.name = tk.StringVar(master=root); s.entry = ttk.Entry(row, textvariable=s.name, width=16, font=('Segoe UI', 11)); s.entry.grid(row=0, column=1)
        s.name.trace_add('write', lambda *_: s.named()); s.note = tk.Label(row, bg=BACK, fg='#b00020'); s.note.grid(row=0, column=2, padx=8)
        row = tk.Frame(mid, bg=BACK); row.grid(row=3, column=0, sticky='ew', pady=(26, 0)); row.columnconfigure(0, weight=1)
        s.state_ = tk.Label(row, bg=BACK, fg='#445', anchor='w', justify='left', wraplength=190); s.state_.grid(row=0, column=0, sticky='w'); s.keep = ttk.Button(row, text='Save', command=s.save); s.keep.grid(row=0, column=1, ipadx=18, ipady=4)
        s.book = ttk.Notebook(root); s.book.grid(row=0, column=2, sticky='n', padx=(6, 14), pady=14); s.pages = []; s.changers = []
        for title, things in PAGES: s.pages.append(s.page(title, things))
        s.book.bind('<<NotebookTabChanged>>', lambda e: s.fill()); s.show(); s.redraw_list(); s.tell()

    # ---- building
    def wheel(s, widget, canvas): widget.bind('<MouseWheel>', lambda e: canvas.yview_scroll(-e.delta // 60, 'units'))

    def page(s, title, things):
        outer = tk.Frame(s.book, bg=BACK); s.book.add(outer, text=title); canvas = tk.Canvas(outer, width=6 * (TILE + 6) + 12, height=560, bg=BACK, highlightthickness=0); canvas.grid(row=0, column=0); bar = ttk.Scrollbar(outer, command=canvas.yview); bar.grid(row=0, column=1, sticky='ns'); canvas.config(yscrollcommand=bar.set)
        inner = tk.Frame(canvas, bg=BACK); canvas.create_window(8, 6, window=inner, anchor='nw'); inner.bind('<Configure>', lambda e: canvas.config(scrollregion=(0, 0, inner.winfo_width() + 16, max(560, inner.winfo_height() + 12)))); grids = []; s.wheel(canvas, canvas); s.wheel(inner, canvas)
        for thing in things:
            kind, box = thing[0], tk.Frame(inner, bg=BACK); box.pack(anchor='w', pady=(0, 10)); s.wheel(box, canvas)
            heading = thing[4] if kind == 'types' and len(thing) > 4 else thing[3] if kind == 'colours' else None
            if heading: tk.Label(box, text=heading, bg=BACK, font=('Segoe UI', 10, 'bold')).pack(anchor='w')
            if kind == 'types':
                field, count, how = thing[1:4]; grid = tk.Frame(box, bg=BACK); grid.pack(anchor='w'); tiles = []
                for i in range(count):
                    b = tk.Label(grid, width=TILE - 8, height=TILE - 8, image=s.icon_blank(), bg=EDGE, bd=0, highlightthickness=3, highlightbackground=EDGE, cursor='hand2'); b.grid(row=i // 6, column=i % 6, padx=3, pady=3)
                    b.bind('<Button-1>', lambda e, f=field, v=i: s.set(f, v)); s.wheel(b, canvas); tiles.append(b)
                s.tiles[field] = tiles; grids.append((field, count, how)); s.changers.append(lambda m, f=field, t=tiles: [b.config(highlightbackground=PICKED if i == m[f] else EDGE) for i, b in enumerate(t)])
            elif kind == 'colours':
                fields, source = thing[1:3]; grid = tk.Frame(box, bg=BACK); grid.pack(anchor='w'); values = range(len(md.SKIN)) if source == 'skin' else range(len(md.SHIRT)) if source == 'shirt' else source; tint = md.SKIN if source == 'skin' else md.SHIRT if source == 'shirt' else md.COMMON; dots = []
                for i, v in enumerate(values):
                    b = tk.Frame(grid, width=34, height=34, bg=hexed(tint[v]), highlightthickness=4, highlightbackground=EDGE, cursor='hand2'); b.grid(row=i // 10, column=i % 10, padx=3, pady=3); b.bind('<Button-1>', lambda e, f=fields[0], v=v: s.set(f, v)); dots.append((v, b))
                s.changers.append(lambda m, f=fields[0], d=dots: [b.config(highlightbackground=PICKED if v == m[f] else EDGE) for v, b in d])
            elif kind == 'slides':
                for i, (text, field, round_) in enumerate(thing[1:]):
                    low, high = md.LIMITS[field]; var = tk.IntVar(master=s.root); tk.Label(s.line(box), text=text, bg=BACK, width=11, anchor='w').grid(row=0, column=0)
                    bar_ = tk.Scale(s.left[-1], from_=high if round_ else low, to=low if round_ else high, orient='horizontal', length=300, showvalue=False, variable=var, bg=BACK, highlightthickness=0, bd=0, width=16, sliderlength=22, command=lambda v, f=field: s.set(f, int(float(v)), True)); bar_.grid(row=0, column=1)
                    s.changers.append(lambda m, f=field, v=var: v.set(m[f]))
            elif kind == 'check':
                var = tk.BooleanVar(master=s.root); ttk.Checkbutton(box, text=thing[2], variable=var, command=lambda f=thing[1], v=var: s.set(f, int(v.get()))).pack(anchor='w'); s.changers.append(lambda m, f=thing[1], v=var: v.set(bool(m[f])))
            else:
                var = tk.IntVar(master=s.root); line = s.line(box)
                for i, text in enumerate(thing[2]): ttk.Radiobutton(line, text=text, value=i, variable=var, command=lambda f=thing[1], v=var: s.set(f, v.get())).grid(row=0, column=i, padx=(0, 14))
                s.changers.append(lambda m, f=thing[1], v=var: v.set(m[f]))
        return grids

    def line(s, box): f = tk.Frame(box, bg=BACK); f.pack(anchor='w', pady=2); s.left.append(f); return f

    def icon_blank(s):
        if 'tile' not in s.pictures: s.pictures['tile'] = tk.PhotoImage(master=s.root, width=TILE - 8, height=TILE - 8)
        return s.pictures['tile']

    # ---- the Mii that is being made
    @property
    def mii(s): return s.miis[s.at] if s.miis else None

    def set(s, field, value, slide=False):
        if s.sync or not s.mii or s.mii[field] == value: return
        old = s.mii[field]; s.mii[field] = value
        # Eyebrows and beard keep the colour of the hair until they are given one of their own; each eye and brow starts at its own turn.
        if field == 'hair_color':
            for f in ('eyebrow_color', 'beard_color'):
                if s.mii[f] == old: s.mii[f] = value
        for f, turn, table in (('eye_type', 'eye_rotate', md.EYE_TURN), ('eyebrow_type', 'eyebrow_rotate', md.BROW_TURN)):
            if field == f: low, high = md.LIMITS[turn]; s.mii[turn] = min(high, max(low, s.mii[turn] - table[old] + table[value]))
        s.show(keep_name=True)

    def named(s):
        if s.sync or not s.mii: return
        name = md.good_name(s.name.get()); s.note.config(text='' if name == s.name.get().strip() else f'at most {md.NAME} letters' if name else 'a name, please'); s.mii['name'] = s.name.get() if not name else name; s.tell(); s.entry_icon(s.at)

    def add(s, m):
        if len(s.miis) >= md.MOST: return messagebox.showinfo(TITLE, f'There is room for {md.MOST} Miis.', parent=s.root)
        s.miis.append(m); s.at = len(s.miis) - 1; s.redraw_list(); s.show(); s.entry.focus_set(); s.entry.select_range(0, 'end'); s.list.yview_moveto(1)

    def copy(s):
        if s.mii: s.add({**s.mii, 'id': md.new()['id']})

    def delete(s):
        if not s.mii or not messagebox.askyesno(TITLE, f'Delete {s.mii["name"]}?', parent=s.root): return
        del s.miis[s.at]; s.at = max(0, min(s.at, len(s.miis) - 1)); s.redraw_list(); s.show()

    # ---- showing
    def show(s, keep_name=False):
        m = s.mii; s.sync = True
        try:
            for b in ('Copy', 'Delete'): s.buttons[b].state(['!disabled' if m else 'disabled'])
            s.entry.state(['!disabled' if m else 'disabled'])
            if m:
                for c in s.changers: c(m)
                if not keep_name: s.name.set(m['name']); s.note.config(text='')
            elif not keep_name: s.name.set('')
        finally: s.sync = False
        s.look(s.turn, s.tilt); s.fill(); s.tell()

    def look(s, turn, tilt):
        s.turn, s.tilt = turn, max(-.6, min(.6, tilt))
        if s.later: s.root.after_cancel(s.later)
        s.picture(1); s.later = s.root.after(220, s.fine)

    def fine(s): s.later = None; s.picture(2); s.entry_icon(s.at)

    def picture(s, smooth):
        if not s.mii: s.view.config(image=s.blank); return
        s.pictures['view'] = tk.PhotoImage(master=s.root, data=md.ppm(md.draw(s.parts, s.mii, VIEW, s.turn, s.tilt, DARK_SKIN_BACK, smooth=smooth, span=112, middle=22))); s.view.config(image=s.pictures['view'])

    def drag(s, e): x, y, turn, tilt = s.grab; s.look(turn + (e.x - x) * .012, tilt + (e.y - y) * .008)

    def fill(s):
        """Make the small pictures of the open page, a few at a time, so that the window keeps answering."""
        if s.work: s.root.after_cancel(s.work); s.work = None
        if not s.mii: return
        m = dict(s.mii); jobs = []
        for field, count, how in s.pages[s.book.index('current')]:
            # Only what shows on the small picture counts: otherwise every move of a slider would make them all again.
            look = {'head': ('faceline_type', 'faceline_color', 'hair_color', 'hair_flip', 'favorite_color'), 'flat': {'eye_type': ('eye_color', 'faceline_color'), 'eyebrow_type': ('eyebrow_color', 'faceline_color')}.get(field, ('mouth_color', 'faceline_color')),
                    'face': {'nose_type': ('faceline_type', 'faceline_color', 'nose_scale'), 'glass_type': ('faceline_type', 'faceline_color', 'glass_color', 'eye_type', 'eye_color'), 'mustache_type': ('faceline_type', 'faceline_color', 'beard_color', 'beard_type', 'mouth_type'),
                             'beard_type': ('faceline_type', 'faceline_color', 'beard_color', 'mustache_type', 'mouth_type')}.get(field, ('faceline_type', 'faceline_color', 'faceline_make', 'faceline_wrinkle', 'eye_type', 'eye_color', 'mouth_type', 'nose_type'))}[how]
            base = {**md.new(), **{k: m[k] for k in look if k != field}}; near = sorted(range(count), key=lambda i: abs(i // 6 - m[field] // 6) if count > 60 else i); mark = tuple(base[k] for k in look if k != field); jobs += [(field, i, how, base, mark) for i in near if s.icons.get((field, i)) != mark]

        def some():
            s.work = None
            for _ in range(2 if jobs and jobs[0][2] != 'flat' else 6):
                if not jobs: return
                field, i, how, base, mark = jobs.pop(0); p = tk.PhotoImage(master=s.root, data=md.ppm(small(s.parts, base, field, i, how))); s.pictures[field, i] = p; s.icons[field, i] = mark; s.tiles[field][i].config(image=p)
            s.work = s.root.after(1, some)
        s.work = s.root.after(30, some)

    def redraw_list(s):
        s.list.delete('all'); s.list.config(scrollregion=(0, 0, 190, max(470, len(s.miis) * (SMALL + 8) + 4)))
        for i in range(len(s.miis)): s.entry_icon(i)
        if not s.miis: s.list.create_text(95, 60, text='None yet.\nNew starts with a plain one,\nRandom with a surprise.', fill='#667', justify='center')

    def entry_icon(s, i):
        if i >= len(s.miis): return
        m = s.miis[i]; y = i * (SMALL + 8) + 4; key = ('list', i); mark = tuple(v for k, v in m.items() if k not in ('id', 'name')); tag = f'mii{i}'
        if s.icons.get(key) != mark: s.pictures[key] = tk.PhotoImage(master=s.root, data=md.ppm(md.draw(s.parts, m, SMALL, turn=-.3, back=(255, 255, 255), span=110, middle=27))); s.icons[key] = mark
        s.list.delete(tag)
        if i == s.at: s.list.delete('picked'); s.list.create_rectangle(3, y - 1, 187, y + SMALL + 2, outline=PICKED, width=3, tags=('picked', tag))
        s.list.create_image(8, y + 1, image=s.pictures[key], anchor='nw', tags=tag); s.list.create_text(SMALL + 16, y + SMALL / 2, text=md.good_name(m['name']) or '(no name)', anchor='w', font=('Segoe UI', 10), tags=tag)

    def click(s, e):
        i = int((s.list.canvasy(e.y) - 2) // (SMALL + 8))
        if 0 <= i < len(s.miis) and i != s.at: s.at, old = i, s.at; s.entry_icon(old); s.entry_icon(i); s.show()

    # ---- the file
    def changed(s): return s.miis != s.saved

    def tell(s):
        s.keep.state(['!disabled' if s.changed() else 'disabled']); s.state_.config(text='Not saved yet.' if s.changed() else 'Saved. They are in the Mii list on the character screen.' if s.miis else '')

    def save(s):
        nameless = next((i for i, m in enumerate(s.miis) if not md.good_name(m['name'])), None)
        if nameless is not None: s.at = nameless; s.redraw_list(); s.show(); messagebox.showinfo(TITLE, 'This Mii needs a name first.', parent=s.root); return False
        try: md.save(s.path, s.miis)
        except (OSError, ValueError) as e: messagebox.showerror(TITLE, f'Not saved: {e}', parent=s.root); return False
        s.saved = [dict(m) for m in s.miis]; s.tell()
        if s.running(): messagebox.showinfo(TITLE, 'Saved. The game that is open now gets them when it is started again.', parent=s.root)
        return True

    def close(s):
        if s.changed():
            answer = messagebox.askyesnocancel(TITLE, 'Save the changes?', parent=s.root)
            if answer is None or answer and not s.save(): return
        for job in (s.later, s.work):
            if job: s.root.after_cancel(job)
        s.root.destroy()


def main():
    if len(sys.argv) != 3: sys.exit(__doc__)
    root = tk.Tk(); Maker(root, sys.argv[1], sys.argv[2]); root.mainloop()


if __name__ == '__main__': main()
