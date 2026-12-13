#!/usr/bin/env python3
"""mknso -- pack a linked application image into the NBL1 container.

    header(32) | reloc[count] | code

The loader needs three things from it and nothing else: how big the image is,
where to jump, and which words inside it are absolute addresses that have to be
rebased.  Everything else -- ELF headers, section tables, symbol names -- stays
on the development machine.

Relocations are R_ARM_ABS32 / R_ARM_RELATIVE: the loader adds the load address
to each word listed.  That is what lets an application contain string literals
and global data while still being loadable anywhere.
"""
import subprocess
import struct
import sys
import os

MAGIC = 0x314C424E   # 'NBL1'
HDR = 32

# Use the vendored cross toolchain when it is there, instead of requiring the
# caller to have exported PATH first.  Every build of every application goes
# through this script, so a missing `arm-none-eabi-nm` looked like an
# application error rather than an environment one.
_TOOLS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                      'armtc-tools')
if os.path.isdir(_TOOLS):
    os.environ['PATH'] = _TOOLS + os.pathsep + os.environ.get('PATH', '')


def run(*cmd):
    return subprocess.run(cmd, capture_output=True, text=True)


def symbols(elf):
    out = {}
    for line in run('arm-none-eabi-nm', elf).stdout.splitlines():
        parts = line.split()
        if len(parts) == 3:
            out[parts[2]] = int(parts[0], 16)
    return out


def bss_window(elf):
    """Start and size of .bss: NOBITS, so it is not in the flat image and the
    loader must zero it.  Pointers there are null and must stay null, which is
    why relocations inside this window are dropped."""
    text = run('arm-none-eabi-readelf', '-S', elf).stdout
    for line in text.splitlines():
        parts = line.split()
        if '.bss' not in parts:
            continue
        i = parts.index('.bss')
        # [Nr] Name Type Address Off Size ES Flg ...
        addr = parts[i + 2]
        size = parts[i + 4]
        return int(addr, 16), int(size, 16)
    return 0, 0


def relocations(elf):
    """Collect the offsets the loader must rebase."""
    text = run('arm-none-eabi-readelf', '-r', elf).stdout
    offsets = []
    keep = ('.rel.text', '.rel.rodata', '.rel.data', '.rel.nbboot',
            '.rel.dyn', '.rela.text', '.rela.rodata', '.rela.data')
    in_alloc = False
    for line in text.splitlines():
        if line.startswith("Relocation section"):
            # 'Relocation section '.rel.text' at offset ...'
            name = line.split("'")[1] if "'" in line else ''
            in_alloc = name in keep
            continue
        parts = line.split()
        if not in_alloc or len(parts) < 3 or not parts[0].startswith('0'):
            continue
        try:
            off = int(parts[0], 16)
        except ValueError:
            continue
        if parts[2] in ('R_ARM_ABS32', 'R_ARM_RELATIVE', 'R_ARM_TARGET1'):
            offsets.append(off)
    return sorted(set(offsets))


def main():
    if len(sys.argv) < 3:
        print('usage: mknso.py <elf> <out.nso> [major] [minor] [build]', file=sys.stderr)
        return 2
    elf, out = sys.argv[1], sys.argv[2]
    major = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    minor = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    build = int(sys.argv[5]) if len(sys.argv) > 5 else 1

    syms = symbols(elf)
    if 'nb_start' not in syms:
        print('mknso: %s has no nb_start -- link against nbapp' % elf, file=sys.stderr)
        return 1
    if 'nb_boot_area' in syms and syms['nb_boot_area'] != 0:
        print('mknso: the boot record is at 0x%x, not at offset 0' %
              syms['nb_boot_area'], file=sys.stderr)
        return 1
    entry = syms['nb_start']
    bss_off, bss_size = bss_window(elf)
    relocs = [o for o in relocations(elf)
              if not (bss_off <= o < bss_off + bss_size)]

    flat = out + '.bin'
    if run('arm-none-eabi-objcopy', '-O', 'binary', elf, flat).returncode != 0:
        print('mknso: objcopy failed', file=sys.stderr)
        return 1
    code = open(flat, 'rb').read()
    os.unlink(flat)

    for off in relocs:
        if off + 4 > len(code):
            print('mknso: relocation at 0x%x is outside the image' % off, file=sys.stderr)
            return 1

    hdr = struct.pack('<IHHIIIIII', MAGIC, major, minor, build, len(code),
                      entry, len(relocs), bss_off, bss_size)
    with open(out, 'wb') as f:
        f.write(hdr)
        for off in relocs:
            f.write(struct.pack('<I', off))
        f.write(code)

    print('%s: %d B code, %d reloc(s), bss %d B, entry @0x%x, abi %d.%d' %
          (out, len(code), len(relocs), bss_size, entry, major, minor))
    return 0


if __name__ == '__main__':
    sys.exit(main())
