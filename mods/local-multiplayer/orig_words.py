"""Original MK8D 4.0.0 main words, read from the user's own dump at build time; none is stored in this repo.

The dump is named by a path argument (an ExeFS directory holding `main`, or the `main` NSO itself), else by the
environment: MK8_ORIGINAL_MAIN (the main NSO) or MK8_EXEFS (the ExeFS directory). Opening it checks the build ID, the
segment hashes and the fingerprint of the patch locations (verify.py), so every word handed out is the reviewed one.
"""

import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

import verify

_LOADED = {}


def _llvm_bin():
    """LLVM_BIN if set, else the default Windows install (%ProgramFiles%/LLVM/bin), else the clang on PATH."""
    if os.environ.get('LLVM_BIN'):
        return Path(os.environ['LLVM_BIN'])
    if os.environ.get('ProgramFiles') and (Path(os.environ['ProgramFiles']) / 'LLVM' / 'bin').is_dir():
        return Path(os.environ['ProgramFiles']) / 'LLVM' / 'bin'
    clang = shutil.which('clang')
    return Path(clang).parent if clang else Path('.')


LLVM = _llvm_bin()


def tool(name):
    """Path of an LLVM tool (clang, ld.lld, llvm-objcopy, ...), with .exe on Windows."""
    return LLVM / (name + ('.exe' if os.name == 'nt' else ''))
_PC_RELATIVE = {'b', 'bl', 'cbz', 'cbnz', 'tbz', 'tbnz', 'adr', 'adrp'}


def main_path(source=None):
    """The original main NSO named by `source` (ExeFS directory or main file) or the environment."""
    if source is None:
        source = os.environ.get('MK8_ORIGINAL_MAIN') or (
            Path(os.environ['MK8_EXEFS']) / 'main' if os.environ.get('MK8_EXEFS') else None)
    if source is None:
        raise SystemExit('The original MK8D 4.0.0 main is required: pass the ExeFS directory, or set MK8_EXEFS '
                         '(ExeFS directory) or MK8_ORIGINAL_MAIN (main NSO).')
    path = Path(source)
    return path / 'main' if path.is_dir() else path


class OriginalMain:
    """The verified segments of the original main, addressed by main offset."""

    def __init__(self, path):
        self.path = Path(path)
        self.segments = verify.verify(self.path, quiet=True)
        self._text = {}

    def bytes(self, address, size):
        for base, data in self.segments:
            if base <= address and address + size <= base + len(data):
                return data[address - base:address - base + size]
        raise ValueError(f'main+0x{address:X} (+{size}) is outside the original main segments')

    def word(self, address):
        return int.from_bytes(self.bytes(address, 4), 'little')

    def text(self):
        """(base, bytes) of the text segment."""
        return self.segments[0]

    def disassemble(self, addresses):
        """{address: llvm-objdump text of the original word there}, PC-relative targets made absolute (lowercase hex)."""
        todo = sorted({a for a in addresses if a not in self._text})
        if todo:
            with tempfile.TemporaryDirectory() as temp:
                source, obj = Path(temp) / 'w.s', Path(temp) / 'w.o'
                source.write_text(''.join(f'.section .w{a:x},"ax",%progbits\n.inst 0x{self.word(a):08x}\n' for a in todo))
                subprocess.run([str(tool('clang')), '--target=aarch64-none-elf', '-c', str(source), '-o', str(obj)],
                               check=True)
                listing = subprocess.check_output([str(tool('llvm-objdump')), '-d', '--no-show-raw-insn', str(obj)],
                                                  text=True)
            address = None
            for row in listing.splitlines():
                section = re.match(r'^Disassembly of section \.w([0-9a-f]+):', row)
                if section:
                    address = int(section.group(1), 16)
                    continue
                insn = re.match(r'^\s+0:\s+(\S+)(?:\s+(.*?))?\s*$', row)
                if insn and address is not None:
                    mnemonic, operands = insn.group(1), re.sub(r'\s*(?://.*|<.*>)$', '', insn.group(2) or '')
                    if mnemonic in _PC_RELATIVE or mnemonic.startswith('b.'):
                        page = address & ~0xFFF if mnemonic == 'adrp' else address
                        operands = re.sub(r'0x[0-9a-f]+$', lambda m: f'{(int(m.group(0), 16) + page) & 0xFFFFFFFFFFFFFFFF:#x}', operands)
                    operands = re.sub(r'#0x([0-9])\b', r'#\1', operands)   # immediates below 10 in decimal
                    self._text[address] = f'{mnemonic} {operands}'.strip()
                    address = None
        return {a: self._text[a] for a in addresses}

    def instruction(self, address):
        """The disassembly of one original word (the first miss disassembles every patch location at once)."""
        if address not in self._text:
            self.disassemble([address] + [a + i for a, size in verify.SITES.items() for i in range(0, size, 4)])
        return self._text[address]


def load(source=None):
    """The OriginalMain for `source` (see main_path), opened and verified once per path."""
    path = main_path(source).resolve()
    if path not in _LOADED:
        _LOADED[path] = OriginalMain(path)
    return _LOADED[path]


def word(address, source=None):
    return load(source).word(address)
