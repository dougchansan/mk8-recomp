"""Widen main's entry list with every main code offset the mod manifest names and each hook site + 4."""
import json, re, sys
from pathlib import Path
import capstone
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from recomp import nso
main_nso, manifest, pchtxt, entries = sys.argv[1:5]
m = nso.load(main_nso, 'main'); t0, tn = m.text
cs = capstone.Cs(capstone.CS_ARCH_ARM64, capstone.CS_MODE_ARM); cs.skipdata = True
ins = {a for a, _, mn, _ in cs.disasm_lite(bytes(m.image[t0:t0 + tn]), t0) if mn != '.byte'}
keys = ('main', 'resume', 'return', 'site', 'call', 'target', 'ret', 'hook')
vals = set()
def walk(x, key=''):
    if isinstance(x, dict):
        for k, v in x.items(): walk(v, k)
    elif isinstance(x, list):
        for v in x: walk(v, key)
    elif isinstance(x, str) and re.fullmatch(r'0x[0-9a-fA-F]+', x) and any(w in key.lower() for w in keys): vals.add(int(x, 16))
    elif isinstance(x, int) and not isinstance(x, bool) and any(w in key.lower() for w in keys if w != 'hook'): vals.add(x)
walk(json.load(open(manifest)))
for line in open(pchtxt):
    r = re.fullmatch(r'([0-9A-Fa-f]{8}) ([0-9A-Fa-f]+)\s*', line)
    if r: vals.add(int(r.group(1), 16) + 4)
old = {int(l, 16) for l in open(entries) if l.strip()}
new = {v for v in vals if t0 <= v < t0 + tn and v in ins}
open(entries, 'w').write(''.join(f'{x:x}\n' for x in sorted(old | new)))
print(f'main entries {len(old)} + {len(new - old)} = {len(old | new)}')
