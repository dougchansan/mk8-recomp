"""The connected controllers, through the same SDL as the game, and which player has which (play.pyw)."""
import ctypes

PLAYERS = 8
INIT_GAMEPAD, BUTTONS = 0x2000, 26
HINTS = {b'SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS': b'1', b'SDL_JOYSTICK_THREAD': b'1', b'SDL_JOYSTICK_RAWINPUT': b'1'}  # as in pads_sdl.cpp


class Seats:
    """Who plays with what: paths by player. A controller that goes leaves its place free, and gets it back if it returns
    (as PadSeats in pads_sdl.cpp)."""

    def __init__(self): self.paths = [''] * PLAYERS; self.last = [''] * PLAYERS; self.choosing = False

    def choose(self): self.__init__(); self.choosing = True

    def seat(self, n, path): self.last = ['' if p == path else p for p in self.last]; self.paths[n] = self.last[n] = path

    def update(self, present, pressed):
        self.paths = [p if p in present else '' for p in self.paths]
        for path in present:
            if path not in self.paths and path in self.last and not self.paths[self.last.index(path)]: self.seat(self.last.index(path), path)
        for path in present:
            if path in self.paths or '' not in self.paths or (self.choosing and path not in pressed): continue
            self.seat(self.paths.index(''), path)
        if self.choosing and present and all(p in self.paths for p in present): self.choosing = False


class Pads:
    def __init__(self, dll):
        self.sdl = s = ctypes.CDLL(str(dll)); self.open = {}; self.on = False  # id -> (handle, path, name)
        P, U, B, S = ctypes.c_void_p, ctypes.c_uint32, ctypes.c_bool, ctypes.c_char_p
        for name, result, args in (('SetHint', B, (S, S)), ('Init', B, (U,)), ('Quit', None, ()), ('UpdateGamepads', None, ()), ('FlushEvents', None, (U, U)),
                                   ('GetGamepads', ctypes.POINTER(U), (ctypes.POINTER(ctypes.c_int),)), ('free', None, (P,)), ('OpenGamepad', P, (U,)), ('CloseGamepad', None, (P,)),
                                   ('GetGamepadPath', S, (P,)), ('GetGamepadName', S, (P,)), ('GetGamepadButton', B, (P, ctypes.c_int))):
            f = getattr(s, 'SDL_' + name); f.restype = result; f.argtypes = args

    def start(self):
        for k, v in HINTS.items(): self.sdl.SDL_SetHint(k, v)
        self.on = self.sdl.SDL_Init(INIT_GAMEPAD); return self.on

    def stop(self):
        """Let go of the controllers: the game opens them itself."""
        for handle, _, _ in self.open.values(): self.sdl.SDL_CloseGamepad(handle)
        self.open = {}
        if self.on: self.sdl.SDL_Quit(); self.on = False

    def read(self):
        """[(path, name, pressed)] in the order found; the paths are the ones the game makes (rescan in pads_sdl.cpp)."""
        if not self.on: return []
        s = self.sdl; s.SDL_UpdateGamepads(); s.SDL_FlushEvents(0, 0xFFFF)
        count = ctypes.c_int(); ids = s.SDL_GetGamepads(ctypes.byref(count))
        if not ids: return []
        now = ids[:count.value]; s.SDL_free(ids)
        for i in [i for i in self.open if i not in now]: s.SDL_CloseGamepad(self.open.pop(i)[0])
        for i in now:
            if i in self.open: continue
            handle = s.SDL_OpenGamepad(i)
            if not handle: continue
            base = (s.SDL_GetGamepadPath(handle) or b'?').decode('utf-8', 'replace') or '?'; path = base; twin = 2
            while any(path == p for _, p, _ in self.open.values()): path = f'{base}#{twin}'; twin += 1
            self.open[i] = (handle, path, (s.SDL_GetGamepadName(handle) or b'Controller').decode('utf-8', 'replace'))
        return [(path, name, any(s.SDL_GetGamepadButton(h, b) for b in range(BUTTONS))) for h, path, name in self.open.values()]
