"""Entry points for a patch module and for the main code it returns into.

subsdk1: every text symbol of the module's linked ELF.
main:    every address in main's text that the module branches to directly or forms with adrp/add (resume sites,
         function pointers). Main is mapped at 0 and the module at MAIN_TO_MODULE, as on Horizon.
"""
import argparse, struct, sys
from pathlib import Path
import capstone
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from recomp import nso

def elf_text_symbols(path):
    d = Path(path).read_bytes()
    shoff, = struct.unpack_from('<Q', d, 0x28); shentsize, shnum, shstrndx = struct.unpack_from('<HHH', d, 0x3A)
    secs = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + i * shentsize) for i in range(shnum)]
    def name(off, strsec): o = secs[strsec][4] + off; return d[o:d.index(b'\0', o)].decode()
    out = set()
    for s in secs:
        if s[1] != 2: continue  # SHT_SYMTAB
        for k in range(s[5] // 24):
            st_name, info, other, shndx, value, size = struct.unpack_from('<IBBHQQ', d, s[4] + k * 24)
            if shndx == 0 or shndx >= 0xff00: continue
            sec = secs[shndx]
            if not (sec[2] & 4): continue  # SHF_EXECINSTR
            n = name(st_name, s[6])
            if n.startswith('$') or (info & 0xf) == 4: continue  # mapping symbols, STT_FILE
            out.add(value)
    return out

ap = argparse.ArgumentParser(); ap.add_argument('main'); ap.add_argument('module'); ap.add_argument('elf')
ap.add_argument('--pchtxt', help='hook records whose branches into the module are entries too')
ap.add_argument('--offset', type=lambda x: int(x, 0), required=True); ap.add_argument('--out-main'); ap.add_argument('--out-module')
a = ap.parse_args()
main = nso.load(a.main, 'main'); mod = nso.load(a.module, 'subsdk1')
t0, tn = main.text
mcs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); mcs.skipdata = True
main_insns = {x for x, _, mn, _ in mcs.disasm_lite(bytes(main.image[t0:t0 + tn]), t0) if mn != '.byte'}
cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); cs.skipdata = True
mt0, mtn = mod.text
targets, adrp = set(), {}
for addr, size, mn, op in cs.disasm_lite(bytes(mod.image[mt0:mt0 + mtn]), a.offset + mt0):
    ops = [o.strip() for o in op.split(',')]
    if mn in ('b', 'bl') or mn.startswith('b.') or mn in ('cbz', 'cbnz', 'tbz', 'tbnz'):
        t = int(ops[-1].lstrip('#'), 0); targets.add(t)
    elif mn == 'adrp':
        adrp[ops[0]] = int(ops[1].lstrip('#'), 0)
    elif mn == 'add' and len(ops) == 3 and ops[1] in adrp and ops[2].startswith('#'):
        targets.add(adrp[ops[1]] + int(ops[2].lstrip('#'), 0))
    elif mn == 'adr':
        targets.add(int(ops[1].lstrip('#'), 0))
# Hooks that return past the code they replaced (add x30, x30, #n; ret) land at site + 4 + n.
skips = set()
for addr, size, mn, op in cs.disasm_lite(bytes(mod.image[mt0:mt0 + mtn]), a.offset + mt0):
    o = [x.strip() for x in op.split(',')]
    if mn == 'add' and len(o) == 3 and o[0] == 'x30' and o[1] == 'x30' and o[2].startswith('#'):
        skips.add(int(o[2].lstrip('#'), 0))
if a.pchtxt and skips:
    import re as _re
    for line in open(a.pchtxt):
        r = _re.fullmatch(r'([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8})\s*', line)
        if not r: continue
        w = struct.unpack('<I', bytes.fromhex(r.group(2)))[0]
        if (w & 0xFC000000) == 0x94000000:
            site = int(r.group(1), 16)
            targets |= {site + 4 + n for n in skips}
main_entries = sorted(t for t in targets if t0 <= t < t0 + tn and t in main_insns)
mod_set = {x for x in elf_text_symbols(a.elf) if mt0 <= x < mt0 + mtn}
if a.pchtxt:  # generated hook stubs carry no symbols; the patched branches name them
    import re
    for line in open(a.pchtxt):
        m = re.fullmatch(r'([0-9A-Fa-f]{8}) ([0-9A-Fa-f]+)\s*', line)
        if not m: continue
        site = int(m.group(1), 16); data = bytes.fromhex(m.group(2))  # offset_shift 0x100 cancels the NSO header
        for k in range(0, len(data) - 3, 4):
            w = struct.unpack_from('<I', data, k)[0]
            if (w & 0x7C000000) == 0x14000000:
                imm = w & 0x3FFFFFF; imm -= (1 << 26) if imm & (1 << 25) else 0
                t = site + k + imm * 4 - a.offset
                if mt0 <= t < mt0 + mtn: mod_set.add(t)
mod_entries = sorted(mod_set)
open(a.out_main, 'w').write(''.join(f'{x:x}\n' for x in main_entries))
open(a.out_module, 'w').write(''.join(f'{x:x}\n' for x in mod_entries))
print(f'main entries {len(main_entries)}, module entries {len(mod_entries)}')
