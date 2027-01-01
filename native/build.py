#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the native PC version of Mario Kart 8 Deluxe from your own copy of the game. README.md says what you need.

usage: build.py --exefs FOLDER --romfs FILE [options]

  --exefs FOLDER   your decrypted ExeFS of update 4.0.0: main, sdk, subsdk0 and main.npdm
  --romfs FILE     your RomFS, update 4.0.0 applied, as one file. It is used where it is: do not move it afterwards

Each step that is done is kept in local/, so a second start goes on where the first one stopped. Everything in local/ is
made from your game: keep it on this PC.
"""
import argparse, hashlib, json, os, re, shutil, struct, subprocess, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
MOD = HERE.parent / 'mods/local-multiplayer'
BASES = {'main': '0x4000000000', 'subsdk1': '0x4001A4F000', 'subsdk0': '0x4020000000', 'sdk': '0x4010000000'}
SOURCES = {'sdl': ('https://github.com/libsdl-org/SDL', 'release-3.4.18'),
           'vulkan-headers': ('https://github.com/KhronosGroup/Vulkan-Headers', 'v1.4.345')}  # the version vk_gen was made from
SDL_OFF = ('TEST_LIBRARY', 'TESTS', 'EXAMPLES', 'VIDEO', 'RENDER', 'GPU', 'AUDIO', 'CAMERA', 'INSTALL_DOCS')  # only controllers
sys.path[:0] = [str(HERE), str(HERE / 'tools')]


def run(*args, cwd=HERE, env=None, log=None):
    args = [str(a) for a in args]; print('>', ' '.join(args)[:200], flush=True)
    if log is None: subprocess.run(args, cwd=cwd, env=env, check=True); return
    with open(log, 'w', encoding='utf-8') as f: code = subprocess.run(args, cwd=cwd, env=env, stdout=f, stderr=subprocess.STDOUT).returncode
    if code: raise SystemExit(f'This step failed (code {code}). What happened is in {log}')


def sha(path):
    with open(path, 'rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()


def compiler():
    """The environment of Visual Studio's C++ tools, and LLVM's clang-cl and lld-link."""
    where = Path(os.environ.get('ProgramFiles(x86)', '')) / 'Microsoft Visual Studio/Installer/vswhere.exe'
    if not where.is_file(): raise SystemExit('Visual Studio (or its Build Tools) with "Desktop development with C++" is missing.')
    found = subprocess.run([str(where), '-latest', '-products', '*', '-requires', 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'],
                           capture_output=True, text=True, check=True).stdout.strip()
    if not found: raise SystemExit('Visual Studio is there, but without "Desktop development with C++".')
    text = subprocess.run(f'"{found}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul && set', shell=True, capture_output=True, text=True, check=True).stdout
    env = dict(line.split('=', 1) for line in text.splitlines() if '=' in line)
    bins = [os.environ.get('LLVM_BIN'), str(Path(os.environ.get('ProgramFiles', '')) / 'LLVM/bin')]
    llvm = next((Path(b) for b in bins if b and (Path(b) / 'clang-cl.exe').is_file()), None)
    if not llvm: raise SystemExit('LLVM is missing: install it, or set LLVM_BIN to its bin folder.')
    for tool in ('cmake', 'ninja'):
        if not shutil.which(tool, path=next(v for k, v in env.items() if k.upper() == 'PATH')): raise SystemExit(f'{tool} is missing: Visual Studio\'s "C++ CMake tools" has it.')
    return env, llvm


class Build:
    def __init__(self, a):
        self.a = a; self.local = a.work.resolve(); self.local.mkdir(parents=True, exist_ok=True)
        self.inputs = self.local / 'inputs'; self.env, self.llvm = compiler()
        self.clang = [f'-DCMAKE_{n}_COMPILER={(self.llvm / "clang-cl.exe").as_posix()}' for n in ('C', 'CXX')]

    def step(self, name, what, work, *depends):
        """Do `work` once; again when something it was made from changed."""
        mark = self.local / 'done' / name; state = json.dumps([str(d) for d in depends])
        if mark.is_file() and mark.read_text() == state: print(f'[{name}] done before'); return
        print(f'[{name}] {what}', flush=True); mark.parent.mkdir(exist_ok=True); mark.unlink(missing_ok=True); work(); mark.write_text(state)

    def cmake(self, name, source, build, *options, target=None):
        run('cmake', '-S', source, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release', *options, env=self.env, log=self.local / f'{name}-configure.log')
        run('cmake', '--build', build, '--parallel', self.a.jobs, *(['--target', target] if target else []), env=self.env, log=self.local / f'{name}-build.log')

    def fetch(self):
        for name, (url, tag) in SOURCES.items():
            to = self.local / name
            if to.exists(): shutil.rmtree(to, onexc=lambda f, p, e: (os.chmod(p, 0o700), f(p)))
            run('git', '-c', 'advice.detachedHead=false', 'clone', '-q', '--depth', '1', '-b', tag, url, to)

    def sdl(self):
        to = self.local / 'sdl3'; build = self.local / 'sdl3-build'
        self.cmake('sdl', self.local / 'sdl', build, *self.clang, f'-DCMAKE_INSTALL_PREFIX={to.as_posix()}', '-DSDL_SHARED=ON', '-DSDL_STATIC=ON', *(f'-DSDL_{n}=OFF' for n in SDL_OFF))
        run('cmake', '--install', build, env=self.env, log=self.local / 'sdl-install.log')

    def mod(self):
        for args in (('runtime/build.py', self.a.exefs), ('generate_patch.py', self.a.exefs), ('verify.py', self.a.exefs / 'main')): run(sys.executable, *args, cwd=MOD)

    def image(self, path, name):
        """The module as it is in memory, after checking each part against the hash in its header."""
        from recomp import nso
        raw = Path(path).read_bytes(); m = nso.load(str(path), name); flags = struct.unpack_from('<I', raw, 12)[0]
        for i, (at, size) in enumerate((m.text, m.ro, m.data)):
            if flags & 8 << i and hashlib.sha256(m.image[at:at + size]).digest() != raw[0xa0 + 32 * i:0xc0 + 32 * i]: raise SystemExit(f'{path} is damaged')
        return m.image

    def generate(self):
        made = self.local / 'mod'; analysis = self.local / 'analysis'; gen = self.local / 'gen'
        for d in (made, analysis, gen): shutil.rmtree(d, ignore_errors=True); d.mkdir()
        exefs = self.a.exefs; patch = MOD / 'exefs/eight-player.pchtxt'; module = MOD / 'exefs/subsdk1'; main = made / 'main'
        (self.inputs / 'main-unpatched.bin').write_bytes(self.image(exefs / 'main', 'main'))
        run(sys.executable, 'tools/apply_pchtxt.py', exefs / 'main', patch, main)
        run(sys.executable, 'tools/mod_entries.py', main, module, MOD / 'runtime/build/guest.elf', '--offset', '0x1A4F000', '--pchtxt', patch,
            '--out-main', made / 'main.entries', '--out-module', made / 'subsdk1.entries')
        run(sys.executable, 'tools/mod_extra_main_entries.py', main, MOD / 'exefs/module-manifest.json', patch, made / 'main.entries')
        for name, path in (('main', main), ('subsdk1', module), ('subsdk0', exefs / 'subsdk0'), ('sdk', exefs / 'sdk')):
            entries = ['--entries', made / f'{name}.entries'] if name in ('main', 'subsdk1') else []
            run(sys.executable, '-B', '-m', 'recomp', path, gen / name, '--name', name, '--base', BASES[name], *entries, log=self.local / f'generate-{name}.log')
            if entries and 'unhandled 0' not in (gen / name / 'report.txt').read_text(): raise SystemExit(f'{name}: some instructions are not supported, see {gen / name / "report.txt"}')
            (analysis / f'{name}.bin').write_bytes(self.image(path, name))

    def game(self):
        self.cmake('game', HERE, self.local / 'build', *self.clang, f'-DCMAKE_LINKER={(self.llvm / "lld-link.exe").as_posix()}', '-DNX_GAME=mk8d', '-DNX_LTO=ON',
                   f'-DNX_GEN_DIR={(self.local / "gen").as_posix()}', f'-DNX_VULKAN_SDK={(self.local / "vulkan-headers").as_posix()}',
                   f'-DSDL3_DIR={(self.local / "sdl3/cmake").as_posix()}', f'-DNX_TESTS={"ON" if self.a.tests else "OFF"}')

    def shader_tools(self): self.cmake('shader-tools', HERE / 'tools/game_shaders', self.local / 'shader-tools')

    def shaders(self):
        out = self.local / 'shaders'; shutil.rmtree(out, ignore_errors=True)
        run(sys.executable, 'tools/make_shaders.py', self.a.romfs, self.inputs / 'main-unpatched.bin', self.local / 'shader-tools', out, '--jobs', self.a.jobs)

    def system(self):
        run(sys.executable, 'tools/make_system_files.py', self.inputs, *(['--font', self.a.font] if self.a.font else []))
        if self.a.mii_romfs: shutil.copy2(self.a.mii_romfs, self.inputs / 'mii.romfs')
        shutil.copy2(self.a.exefs / 'main.npdm', self.inputs)
        names = {'NX_NPDM': 'main.npdm', 'NX_FONT_BUNDLE': 'native-font-bundle.bin', 'NX_NACP': 'title.nacp', 'NX_MII_ROMFS': 'mii.romfs'}
        made = {'romfs': str(self.a.romfs), 'files': {k: [n, sha(self.inputs / n)] for k, n in names.items()}}
        dlc = self.local / 'dlc'; shutil.rmtree(dlc, ignore_errors=True); dlc.mkdir(); lines = ['mk8-addons 1']
        for path in sorted(self.a.dlc.iterdir()) if self.a.dlc else ():
            if not re.fullmatch(r'[0-9a-f]{16}\.romfs', path.name): continue
            shutil.copy2(path, dlc); lines.append(f'{path.stem} 65536 {path.stat().st_size} {sha(path)} {path.name}')
        (dlc / 'addons.txt').write_text('\n'.join(lines) + '\n', newline='\n')
        (self.inputs / 'inputs.json').write_text(json.dumps(made, indent=1), encoding='utf-8')

    def all(self):
        a = self.a; self.inputs.mkdir(exist_ok=True)
        game = [sha(a.exefs / n) for n in ('main', 'sdk', 'subsdk0', 'main.npdm')]
        code = sorted((p.relative_to(HERE).as_posix(), sha(p)) for d in ('recomp', 'tools', 'runtime', 'games') for p in (HERE / d).rglob('*') if p.is_file() and '__pycache__' not in p.parts)
        part = lambda *starts: hashlib.sha256(repr([c for c in code if c[0].startswith(starts)]).encode()).hexdigest()
        mod = hashlib.sha256(repr(sorted((p.name, sha(p)) for p in [*MOD.glob('*.py'), *(MOD / 'runtime').glob('*.*')] if p.is_file())).encode()).hexdigest()
        rom = (a.romfs, a.romfs.stat().st_size, a.romfs.stat().st_mtime_ns)
        self.step('fetch', 'download the sources of SDL and the Vulkan headers', self.fetch, SOURCES)
        self.step('sdl', 'build SDL (controllers)', self.sdl, SOURCES)
        self.step('mod', 'build the 2-8 player mod from your main', self.mod, game, mod)
        recomp = part('recomp/', 'tools/apply_pchtxt', 'tools/mod_')
        self.step('generate', 'translate the game\'s program to C++ (several minutes)', self.generate, game, mod, recomp)
        self.step('shader-tools', 'download and build the shader translator', self.shader_tools, part('tools/game_shaders/'))
        self.step('shaders', 'translate the game\'s shaders (several minutes)', self.shaders, game, rom, part('tools/game_shaders/', 'tools/make_shaders', 'tools/maxwell/'))
        self.step('system', 'make the fonts and the other system files', self.system, game, rom, a.font, a.mii_romfs, a.dlc, part('tools/make_system', 'tools/make_mii', 'tools/fonts/'))
        print('[game] compile (the first time takes long; 32 GB of memory or --jobs 4)', flush=True); self.game()
        run(sys.executable, 'tools/play.pyw', '--home', self.local / 'play', '--install', env={**os.environ, 'MK8_NATIVE_LOCAL': str(self.local)})
        print(f'\nReady. Start it with:\n  python "{HERE / "tools/play.pyw"}"' + ('' if self.local == HERE / 'local' else f' --home "{self.local / "play"}"'))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exefs', type=Path, required=True); ap.add_argument('--romfs', type=Path, required=True)
    ap.add_argument('--work', type=Path, default=HERE / 'local', help='where everything is built (about 15 GB; default: local/)')
    ap.add_argument('--jobs', type=int, default=max(1, (os.cpu_count() or 2) * 3 // 4), help='how much runs at once')
    ap.add_argument('--font', type=Path, help='a font (.ttf) for the few texts the game draws with a system font; default: Arial')
    ap.add_argument('--mii-romfs', type=Path, help='your own RomFS image of the Mii face parts; without it Miis get heads drawn by this project')
    ap.add_argument('--dlc', type=Path, help='a folder with the RomFS images of your add-on content, each named TITLEID.romfs')
    ap.add_argument('--tests', action='store_true', help='build the unit tests too (then: ctest --test-dir local/build)')
    a = ap.parse_args()
    if os.name != 'nt': ap.error('this script is for Windows; README.md says what to change for Linux and macOS')
    if sys.version_info < (3, 12): ap.error('Python 3.12 or newer is needed')
    for m in ('capstone', 'fontTools', 'numpy'):
        try: __import__(m)
        except ImportError: ap.error('first: python -m pip install capstone fonttools numpy')
    a.exefs = a.exefs.resolve(); a.romfs = a.romfs.resolve()
    for n in ('main', 'sdk', 'subsdk0', 'main.npdm'):
        if not (a.exefs / n).is_file(): ap.error(f'{a.exefs} has no {n}')
    with open(a.romfs, 'rb') as f:
        if f.read(8) != struct.pack('<Q', 0x50): ap.error(f'{a.romfs} is not a decrypted RomFS image')
    for n in ('font', 'mii_romfs', 'dlc'):
        if getattr(a, n): setattr(a, n, getattr(a, n).resolve())
    Build(a).all()


if __name__ == '__main__': main()
