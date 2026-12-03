# SPDX-License-Identifier: MIT
"""Generate guarded AArch64 first-five selection-array shims from reviewed sites."""
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent
CONTRACT = ROOT / 'selection_sites.json'


def regnum(name):
    if name == 'wzr':
        return 31
    match = re.fullmatch(r'[wx](\d+)', name)
    if not match:
        raise ValueError(f'unsupported register {name}')
    value = int(match.group(1))
    if value in (16, 17) or not 0 <= value <= 30:
        raise ValueError(f'unsafe register {name}')
    return value


def emit_offset_sub(lines, amount):
    if amount >= 0x1000:
        lines.append('    sub x17, x17, #0x1000')
        amount -= 0x1000
    if amount:
        lines.append(f'    sub x17, x17, #0x{amount:x}')


def owner_code(recovery):
    lines = []
    match = re.fullmatch(r'direct_x(\d+)', recovery)
    if match:
        lines.append(f'    mov x17, x{match.group(1)}')
        return lines
    match = re.fullmatch(r'x(\d+) - 4\*x(\d+)', recovery)
    if match:
        lines.append(f'    sub x17, x{match.group(1)}, x{match.group(2)}, lsl #2')
        return lines
    match = re.fullmatch(r'x(\d+) - 0x([0-9A-Fa-f]+) - 4\*x(\d+)', recovery)
    if match:
        lines.append(f'    sub x17, x{match.group(1)}, x{match.group(3)}, lsl #2')
        emit_offset_sub(lines, int(match.group(2), 16))
        return lines
    match = re.fullmatch(r'x(\d+) - 4\*\(([wx])(\d+) if \2\3<4 else 0\) - 0x([0-9A-Fa-f]+)', recovery)
    if match:
        base, kind, index, offset = match.groups()
        lines += [f'    mov x17, x{base}', f'    cmp {kind}{index}, #4',
                  '    b.hs 8f', f'    sub x17, x17, x{index}, lsl #2', '8:']
        emit_offset_sub(lines, int(offset, 16))
        return lines
    match = re.fullmatch(r'x(\d+) - 0x([0-9A-Fa-f]+) - 4\*\(x(\d+) if x\3<4 else 0\)', recovery)
    if match:
        base, offset, index = match.groups()
        lines += [f'    mov x17, x{base}', f'    cmp x{index}, #4',
                  '    b.hs 8f', f'    sub x17, x17, x{index}, lsl #2', '8:']
        emit_offset_sub(lines, int(offset, 16))
        return lines
    raise ValueError(f'unsupported owner recovery: {recovery}')


def index_code(source):
    if source == 'saved_original_w19_at_guest_sp_0':
        return '    ldr w16, [sp, #32]'
    match = re.fullmatch(r'([wx])(\d+)', source)
    if match:
        return f'    mov {"w" if match.group(1)=="w" else "x"}16, {source}'
    match = re.fullmatch(r'\[x(\d+)\+0x([0-9A-Fa-f]+)\]', source)
    if match:
        return f'    ldr w16, [x{match.group(1)}, #0x{match.group(2)}]'
    raise ValueError(f'unsupported index source: {source}')


def validate(site, original):
    address = int(site['site'], 16)
    word = original.word(address)
    operation = site['operation']
    opcode = word & 0xFFC00000
    expected = 0xB9400000 if operation == 'load' else 0xB9000000
    if opcode != expected or site['width_bits'] != 32:
        raise ValueError(f'{address:#x}: not the expected 32-bit LDR/STR')
    target = regnum(site['value_or_destination_register'])
    base = regnum(site['effective_base_register'])
    if target != (word & 31) or base != ((word >> 5) & 31):
        raise ValueError(f'{address:#x}: original opcode operands disagree with contract')
    if operation == 'store_zero' and target != 31:
        raise ValueError(f'{address:#x}: store_zero must use WZR')
    if not 0 <= site['field_number'] < 5:
        raise ValueError(f'{address:#x}: invalid field')
    if int(site['field_offset'], 16) != (0x1FB4 + 0x10 * site['field_number']):
        raise ValueError(f'{address:#x}: field offset mismatch')
    if site['owner_check'] != 'recovered_owner == mk8_global_owner':
        raise ValueError(f'{address:#x}: owner guard missing')
    operands = (site['unclamped_index'] + ' ' + site['owner_recovery'] + ' ' +
                site['clamped_index_register'])
    if re.search(r'\b[wx](?:16|17)\b', operands):
        raise ValueError(f'{address:#x}: scratch register in metadata operands')
    return address, word


def generate(output, original):
    """Write the shims; `original` is the verified original main (orig_words.OriginalMain)."""
    data = json.loads(CONTRACT.read_text())
    if len(data['hooks']) != 48:
        raise ValueError('expected 48 reviewed field sites')
    lines = ['/* Generated from selection_sites.json; do not hand-edit. */',
             '.section .text.selection_hooks,"ax",%progbits']
    manifest = {}
    for site in data['hooks']:
        address, word = validate(site, original)
        label = f'mk8_sel_{address:08x}'
        if address in manifest:
            raise ValueError(f'duplicate site {address:#x}')
        lines += ['', '.balign 4', f'.global {label}', f'.type {label},%function', f'{label}:',
                  '    stp x16, x17, [sp, #-32]!', '    mrs x16, nzcv',
                  '    str x16, [sp, #16]', index_code(site['unclamped_index']),
                  '    cmp x16, #4', '    b.lo 1f', '    cmp x16, #8',
                  '    b.hs 1f', '    str x16, [sp, #24]']
        lines.extend(owner_code(site['owner_recovery']))
        lines += ['    adr x16, mk8_global_owner', '    ldr x16, [x16]',
                  '    cbz x16, 1f', '    cmp x17, x16', '    b.ne 1f',
                  '    ldr x16, [sp, #24]', '    sub x16, x16, #4',
                  '    adr x17, mk8_extra_selection',
                  '    add x17, x17, x16, lsl #2']
        field_displacement = 16 * site['field_number']
        if field_displacement:
            lines.append(f'    add x17, x17, #{field_displacement}')
        value = site['value_or_destination_register']
        if site['operation'] == 'load':
            lines.append(f'    ldr {value}, [x17]')
        else:
            lines.append(f'    str {value}, [x17]')
        lines += ['    b 2f', '1:', f'    .inst 0x{word:08x}', '2:',
                  '    ldr x16, [sp, #16]', '    msr nzcv, x16',
                  '    ldp x16, x17, [sp], #32', '    ret',
                  f'.size {label}, . - {label}']
        manifest[address] = {'symbol': label, 'original_bytes_le': original.bytes(address, 4).hex(),
                             'field_number': site['field_number'], 'operation': site['operation']}
    capture = data['index_capture']
    capture_site = int(capture['site'], 16)
    capture_word = original.word(capture_site)
    if capture_site != 0x4B6374 or capture_word & 0xFFC003FF != 0xB90003F8:   # str w24, [sp, #imm]
        raise ValueError('capture site contract changed')
    capture_label = 'mk8_sel_capture_004b6374'
    lines += ['', '.balign 4', f'.global {capture_label}',
              f'.type {capture_label},%function', f'{capture_label}:',
              '    str w19, [sp]', f'    .inst 0x{capture_word:08x}',
              '    ret', f'.size {capture_label}, . - {capture_label}']
    output.write_text('\n'.join(lines) + '\n')
    manifest[capture_site] = {'symbol': capture_label,
                              'original_bytes_le': original.bytes(capture_site, 4).hex(),
                              'operation': 'capture'}
    return manifest


if __name__ == '__main__':
    import sys
    sys.path.insert(0, str(ROOT.parent))
    import orig_words
    output = ROOT / 'build' / 'selection_hooks.S'
    output.parent.mkdir(exist_ok=True)
    generate(output, orig_words.load(sys.argv[1] if len(sys.argv) > 1 else None))
    print(output)
