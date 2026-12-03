# SPDX-License-Identifier: MIT
"""Generate guarded M4 status shims from the reviewed access-site contract."""
import json
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parent
CONTRACT = ROOT / 'status_sites.json'


def register(name):
    match = re.fullmatch(r'[wx](\d+)', name)
    if not match or not 0 <= int(match.group(1)) <= 30:
        raise ValueError(f'unsupported register: {name}')
    number = int(match.group(1))
    if number in (16, 17):
        raise ValueError(f'contract conflicts with scratch register: {name}')
    return number


def index_code(source):
    match = re.fullmatch(r'x(\d+)([+-]1)?', source)
    if match:
        number = register('x' + match.group(1))
        lines = [f'    mov x16, x{number}']
        if match.group(2):
            op = 'add' if match.group(2) == '+1' else 'sub'
            lines.append(f'    {op} x16, x16, #1')
        return lines
    match = re.fullmatch(r'\[x(\d+)\+0x([0-9a-fA-F]+)\]', source)
    if match:
        register('x' + match.group(1))
        offset = int(match.group(2), 16)
        if offset % 4 or offset > 0x3ffc:
            raise ValueError(f'index load offset out of range: {source}')
        return [f'    ldr w16, [x{match.group(1)}, #0x{offset:x}]']
    raise ValueError(f'unsupported index source: {source}')


def scene_code(source):
    if source in ('x19', 'x20',
                  'x20 (loaded from [event x0+0x1D8] at 0x4B54B8)'):
        number = register(source[:3])
        return [f'    mov x17, x{number}']
    if source == 'load [x19+0x3B8]':
        return ['    ldr x17, [x19, #0x3b8]']
    raise ValueError(f'unsupported scene recovery: {source}')


def validate(site, original):
    address = int(site['site'], 16)
    if address % 4:
        raise ValueError(f'{address:#x}: invalid instruction alignment')
    word = original.word(address)
    operation = site['operation']
    if operation not in ('load', 'store') or site['width_bits'] != 32:
        raise ValueError(f'{address:#x}: expected 32-bit load/store')
    # Both unsigned-immediate and register-offset 32-bit LDR/STR are present.
    expected = (0xB9400000, 0xB8600000) if operation == 'load' else (0xB9000000, 0xB8200000)
    if word & 0xFFE00000 not in expected:
        raise ValueError(f'{address:#x}: opcode does not match operation')
    target = site['value_or_destination_register']
    if target == 'wzr':
        number = 31
    else:
        number = register(target)
    if number != word & 31:
        raise ValueError(f'{address:#x}: target disagrees with instruction')
    if site['category'] not in ('dynamic_status', 'dynamic_aux_word'):
        raise ValueError(f'{address:#x}: not a dynamic status access')
    expected_source_offset = ('0x908' if site['category'] == 'dynamic_aux_word'
                              else '0x904')
    if (site['status_stride'] != 8
            or site['status_base_offset'] != expected_source_offset):
        raise ValueError(f'{address:#x}: unexpected source layout')
    expected_storage = ('scene+0xA28+8*(index-4)+4'
                        if site['category'] == 'dynamic_aux_word'
                        else 'scene+0xA28+8*(index-4)')
    if site['high_storage_address'] != expected_storage:
        raise ValueError(f'{address:#x}: unexpected destination layout')
    register(site['effective_base_register'])
    return address, word


def generate(output, original):
    """Write the shims; `original` is the verified original main (orig_words.OriginalMain)."""
    data = json.loads(CONTRACT.read_text())
    if (len(data['hooks']) != 53 or data['main_to_guest_stride'] != '0x1A4F000'
            or data['m4_vptr_main_offset'] != '0x1278940'
            or data['high_status_base_offset'] != '0xA28'):
        raise ValueError('status layout contract changed')
    # guest_base - main_to_guest_stride + M4_vptr_main_offset
    vptr_delta = 0x1A4F000 - 0x1278940
    lines = ['/* Generated from status_sites.json; do not hand-edit. */',
             '.section .text.status_hooks,"ax",%progbits']
    manifest = {}
    for site in data['hooks']:
        address, word = validate(site, original)
        label = f'mk8_status_{address:08x}'
        if address in manifest:
            raise ValueError(f'duplicate site {address:#x}')
        lines += ['', '.balign 4', f'.global {label}', f'.type {label},%function',
                  f'{label}:', '    stp x16, x17, [sp, #-32]!',
                  '    mrs x16, nzcv', '    str x16, [sp, #16]']
        lines += index_code(site['unclamped_index'])
        lines += ['    cmp x16, #4', '    b.lo 1f', '    cmp x16, #8',
                  '    b.hs 1f', '    str x16, [sp, #24]']
        lines += scene_code(site['scene_recovery'])
        lines += ['    cbz x17, 1f', '    adr x16, _start',
                  f'    movz x17, #0x{vptr_delta & 0xffff:x}',
                  f'    movk x17, #0x{vptr_delta >> 16:x}, lsl #16',
                  '    sub x16, x16, x17']
        # Reload the scene pointer, because the constant calculation uses x17.
        lines += scene_code(site['scene_recovery'])
        lines += ['    ldr x17, [x17]', '    cmp x17, x16', '    b.ne 1f',
                  '    ldr x16, [sp, #24]']
        lines += scene_code(site['scene_recovery'])
        lines += ['    sub x16, x16, #4',
                  '    add x17, x17, #0xa28',
                  '    add x17, x17, x16, lsl #3']
        if site['category'] == 'dynamic_aux_word':
            lines.append('    add x17, x17, #4')
        value = site['value_or_destination_register']
        lines.append(f'    {"ldr" if site["operation"] == "load" else "str"} {value}, [x17]')
        lines += ['    b 2f', '1:', f'    .inst 0x{word:08x}', '2:',
                  '    ldr x16, [sp, #16]', '    msr nzcv, x16',
                  '    ldp x16, x17, [sp], #32',
                  f'    b _start - 0x1a4f000 + 0x{address + 4:x}',
                  f'.size {label}, . - {label}']
        manifest[address] = {'symbol': label,
                             'original_bytes_le': original.bytes(address, 4).hex(),
                             'category': site['category'],
                             'operation': site['operation']}
    output.write_text('\n'.join(lines) + '\n')
    return manifest


if __name__ == '__main__':
    import sys
    sys.path.insert(0, str(ROOT.parent))
    import orig_words
    output = ROOT / 'build' / 'status_hooks.S'
    output.parent.mkdir(exist_ok=True)
    generate(output, orig_words.load(sys.argv[1] if len(sys.argv) > 1 else None))
    print(output)
