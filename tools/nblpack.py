#!/usr/bin/env python3
"""nblpack -- pack a library image into an .nbl container the runtime can load.

TWO CONTAINER FORMATS, ONE RULE
-------------------------------
Format 1 (legacy, 'NBL1', 40-byte header) still means what it always meant: a
render-only image with NO relocations at all.  A format-1 image that contains a
relocation is refused, and the refusal names the relocations -- the loader has
no dynamic linker, and quietly loading a broken image is how you get a crash
that looks random.

Format 2 ('NBL2') is the honest generalisation, and it exists because FreeType
cannot keep that promise: its module and driver class tables are structures of
absolute pointers, so the image contains words that are meaningless until it is
placed somewhere.  So format 2 DECLARES them:

    +0   u32 magic        'NBL2'
    +4   u32 api_version  what the library provides
    +8   u32 code_size    bytes copied into the image
    +12  u32 bss_off      where the zeroed window starts (image-relative)
    +16  u32 bss_size     how many bytes to zero there
    +20  u32 reloc_count  words the runtime must add its base to
    +24  u32 n_funcs
    +28  u32 func[n_funcs]      offset of entry i from the image base
    ...  u32 reloc[reloc_count] offsets of the words to rebase
    ...  code[code_size]        the flat image

Only R_ARM_ABS32 / R_ARM_RELATIVE / R_ARM_TARGET1 are accepted -- those are the
"add the load address to this word" family, which is the one relocation a
loader without a dynamic linker can apply correctly.  Everything else (symbol
lookups, GOT slots, TLS, veneers) is still refused BY NAME, with the count, so
the failure is diagnosable instead of mysterious.

Relocations that fall inside the .bss window are dropped: .bss is not in the
image, the loader zeroes it, and a pointer there is null and must stay null.

ABI LEDGER
----------
`--abi-ledger DIR` makes every build compare its entry table against
`DIR/<module>.json` (written on first use, see tools/nbabi.py):

  * a changed/reordered/removed entry -> the build FAILS and names the entry;
  * appended entries require a minor bump (`--version 0x10001`);
  * a major change requires `--abi-allow-break` (and is the only case that
    needs it).

Without that flag the module is packed as before, so the option is additive.
"""
import os
import re
import struct
import subprocess
import tempfile
import sys

# The tools live in the vendored cross toolchain; put them on PATH if the caller
# has not.  (The old version of this script built a path to arm-none-eabi-objcopy
# and then called the bare name anyway, so it only worked with PATH set.)
_TOOLS = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                      'armtc-tools')
if os.path.isdir(_TOOLS):
    os.environ['PATH'] = _TOOLS + os.pathsep + os.environ.get('PATH', '')

# The loader's entry-table capacity.  Kept in sync by hand with
# NB_LIB_MAX_ENTRIES in toolchain/sdk/include/nbapp.h; a module that exceeds it
# is refused at load time, so refusing it here is the same rule one step earlier.
MAX_ENTRIES = 16

MAGIC1 = 0x314C424E          # 'NBL1'
MAGIC2 = 0x324C424E          # 'NBL2'
HDR1 = 40
HDR2 = 28

LEGACY_ENTRIES = ['nbl_add', 'nbl_mul', 'nbl_bump', 'nbl_api_version']

ADDRESS_RELOCS = ('R_ARM_ABS32', 'R_ARM_RELATIVE', 'R_ARM_TARGET1')

# Relocations that carry no absolute address: the linker has already applied
# them, and the result is a PC-relative offset that is true wherever the image
# lands.  They need nothing at run time, so they are dropped -- and counted, so
# "ignored" never means "unnoticed".
PC_RELATIVE_RELOCS = ('R_ARM_NONE', 'R_ARM_V4BX', 'R_ARM_PC24', 'R_ARM_CALL',
                      'R_ARM_JUMP24', 'R_ARM_THM_CALL', 'R_ARM_THM_JUMP24',
                      'R_ARM_PREL31')


def run(*cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.stdout + r.stderr


def sections(elf):
    out = run('arm-none-eabi-readelf', '-SW', elf)
    secs = []
    for line in out.splitlines():
        m = re.match(r'\s*\[\s*(\d+)\]\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)'
                     r'\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s', line)
        if not m:
            continue
        rest = line[m.end():].split()
        secs.append({
            'name': m.group(2), 'type': m.group(3),
            'addr': int(m.group(4), 16), 'off': int(m.group(5), 16),
            'size': int(m.group(6), 16),
            'flags': rest[1] if len(rest) > 1 else '',
        })
    return secs


def symbols(elf):
    out = {}
    for line in run('arm-none-eabi-nm', elf).splitlines():
        p = line.split()
        if len(p) == 3:
            out[p[2]] = int(p[0], 16)
    return out


def image_shape(elf):
    """Return (code_size, bss_off, bss_size, raw) for the flat image.

    code_size is the end of the last PROGBITS allocatable section -- NOT
    text+data, which under-counts whenever the linker pads between sections and
    would silently truncate the last bytes of .data.
    """
    secs = sections(elf)
    code_size = 0
    bss_off = bss_size = 0
    for s in secs:
        if 'A' not in s['flags']:
            continue
        if s['type'] == 'PROGBITS':
            code_size = max(code_size, s['addr'] + s['size'])
        elif s['type'] == 'NOBITS' and s['name'] in ('.bss', '.bss.nbboot'):
            bss_off, bss_size = s['addr'], s['size']
    if not code_size:
        raise SystemExit('nblpack: no allocatable PROGBITS sections in %s' % elf)
    # 写临时文件而不是 /dev/stdout：objcopy 往不可 seek 的流里写会在某些大小上
    # 提前截断（1 MB 以上的模块就是在这里失败的，报"expected N got M"）。
    with tempfile.NamedTemporaryFile(suffix='.bin') as tmp:
        subprocess.run(['arm-none-eabi-objcopy', '-O', 'binary', elf, tmp.name],
                       check=True)
        raw = open(tmp.name, 'rb').read()
    if len(raw) < code_size:
        raise SystemExit('nblpack: objcopy produced %d bytes, expected %d'
                         % (len(raw), code_size))
    return code_size, bss_off, bss_size, raw[:code_size]


def relocations(elf, code_size, bss_off, bss_size):
    """Return (offsets_to_rebase, pc_relative_count, refused_list)."""
    out = run('arm-none-eabi-readelf', '-rW', elf)
    keep = []
    pc_rel = 0
    refused = []
    in_alloc = False
    # Only relocation sections that belong to a section placed in the image.
    # `.rel.debug_line` and friends have the same shape and 1-byte alignment;
    # parsing them as if they were image relocations is how you end up asking
    # the loader to patch offset 0x6.
    image_rels = ('.rel.text', '.rel.rodata', '.rel.data', '.rel.dyn',
                  '.rela.text', '.rela.rodata', '.rela.data')
    for line in out.splitlines():
        if line.startswith('Relocation section'):
            name = line.split("'")[1] if "'" in line else ''
            in_alloc = name.startswith(image_rels)
            continue
        p = line.split()
        if not in_alloc or len(p) < 3 or not p[0].startswith('0'):
            continue
        try:
            off = int(p[0], 16)
        except ValueError:
            continue
        kind = p[2]
        if kind in PC_RELATIVE_RELOCS:
            pc_rel += 1
            continue
        if kind not in ADDRESS_RELOCS:
            refused.append((kind, off))
            continue
        if bss_size and bss_off <= off < bss_off + bss_size:
            continue                      # null in .bss, must stay null
        if off & 3:
            refused.append(('misaligned:' + kind, off))
            continue
        if not (0 <= off < code_size):
            refused.append(('outside-image:' + kind, off))
            continue
        keep.append(off)
    return sorted(set(keep)), pc_rel, refused


def write(path, data):
    with open(path, 'wb') as f:
        f.write(data)


def abi_check(ledger_dir, out, version, names, fmt, allow_break=False):
    """Compare this build's entry table with the recorded ABI.

    The entry table is called by INDEX, so its order is the ABI.  A reorder or a
    removal is not a style question: every existing caller keeps calling the
    same index and lands in a different function.  That is why this is a build
    failure and not a warning.
    """
    import json
    os.makedirs(ledger_dir, exist_ok=True)
    module = os.path.basename(out)
    for suffix in ('.nso', '.nbl', '.elf'):
        if module.endswith(suffix):
            module = module[:-len(suffix)]
    path = os.path.join(ledger_dir, module + '.json')
    rec = {
        'module': module,
        'container': 'NBL1' if fmt == 1 else 'NBL2',
        'abi_major': (version >> 16) & 0xFFFF,
        'abi_minor': version & 0xFFFF,
        'entries': list(names),
    }
    if not os.path.exists(path):
        with open(path, 'w', encoding='utf-8') as f:
            json.dump(rec, f, indent=1)
            f.write('\n')
        print('nblpack: abi ledger seeded at %s (abi %d.%d, %d entries)'
              % (path, rec['abi_major'], rec['abi_minor'], len(names)))
        return True
    with open(path, 'r', encoding='utf-8') as f:
        old = json.load(f)
    problems = []
    o, n = old.get('entries', []), list(names)
    if old.get('abi_major') != rec['abi_major']:
        problems.append('major %s -> %d' % (old.get('abi_major'),
                                            rec['abi_major']))
    elif rec['abi_minor'] < old.get('abi_minor', 0):
        problems.append('minor went backwards %s -> %d'
                        % (old.get('abi_minor'), rec['abi_minor']))
    for i, name in enumerate(o):
        if i >= len(n):
            problems.append('entry %d (%s) removed' % (i, name))
        elif n[i] != name:
            problems.append('entry %d %s -> %s' % (i, name, n[i]))
    if len(n) > len(o) and rec['abi_minor'] == old.get('abi_minor'):
        problems.append('entries appended but minor stayed %d '
                        '(bump --version)' % rec['abi_minor'])
    if problems and not allow_break:
        print('nblpack: REFUSING: %s breaks its ABI ledger (%s)'
              % (module, path))
        for p in problems:
            print('    %s' % p)
        print('    the entry table is called by INDEX; see '
              'toolchain/sdk/docs/MODULE-ABI.md')
        return False
    if problems:
        print('nblpack: ABI break allowed for %s: %s' % (module, '; '.join(problems)))
    with open(path, 'w', encoding='utf-8') as f:
        json.dump(rec, f, indent=1)
        f.write('\n')
    return True


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 2
    elf, out = argv[0], argv[1]
    version = 1
    fmt = 1
    entries = None
    abi_ledger = None
    abi_allow_break = False
    i = 2
    while i < len(argv):
        a = argv[i]
        if a == '--version':
            version = int(argv[i + 1], 0); i += 2
        elif a == '--format':
            fmt = int(argv[i + 1], 0); i += 2
        elif a == '--entries':
            entries = [e for e in argv[i + 1].split(',') if e]; i += 2
        elif a == '--abi-ledger':
            abi_ledger = argv[i + 1]; i += 2
        elif a == '--abi-allow-break':
            abi_allow_break = True; i += 1
        else:
            print('nblpack: unknown option %s' % a)
            return 2
    if entries:
        fmt = 2                      # a v1 header holds four entries, no more

    code_size, bss_off, bss_size, code = image_shape(elf)
    relocs, pc_rel, refused = relocations(elf, code_size, bss_off, bss_size)

    if fmt == 1 and relocs:
        print('nblpack: REFUSING: %d relocation(s); format 1 images must contain '
              'none.  Rebuild without them, or pack with --format 2 so the '
              'loader rebases them.' % len(relocs))
        f = subprocess.run(['arm-none-eabi-objdump', '-r', elf],
                           capture_output=True, text=True).stdout
        shown = 0
        for line in f.splitlines():
            if 'R_ARM_' in line and shown < 8:
                print('   ', line.strip()); shown += 1
        return 1

    names = entries if entries else LEGACY_ENTRIES
    syms = symbols(elf)
    missing = [n for n in names if n not in syms]
    if missing:
        print('nblpack: missing entry point(s): %s' % ', '.join(missing))
        return 1
    if len(names) > MAX_ENTRIES:
        print('nblpack: %d entries; the loader holds at most %d '
              '(NB_LIB_MAX_ENTRIES in toolchain/sdk/include/nbapp.h)'
              % (len(names), MAX_ENTRIES))
        return 1

    if abi_ledger and not abi_check(abi_ledger, out, version, names, fmt,
                                    allow_break=abi_allow_break):
        return 1

    if refused:
        kinds = {}
        for k, off in refused:
            kinds[k] = kinds.get(k, 0) + 1
        print('nblpack: REFUSING: %d relocation(s) this loader cannot apply'
              % len(refused))
        for k, n in sorted(kinds.items()):
            print('    %-28s %d' % (k, n))
        print('    only R_ARM_ABS32/R_RELATIVE/R_TARGET1 (add base to a word) '
              'can be applied without a dynamic linker')
        return 1

    if fmt == 1:
        hdr = struct.pack('<IIIIIIII', MAGIC1, version, code_size, bss_size,
                          0, 4, syms[names[0]], syms[names[1]])
        hdr += struct.pack('<II', syms[names[2]], syms[names[3]])
        write(out, hdr + code)
        print('%s: NBL1 v%d, %d B header + %d B code (%d B bss), 4 entries, '
              'relocs 0' % (out, version, len(hdr), len(code), bss_size))
        return 0

    hdr = struct.pack('<IIIIIII', MAGIC2, version, code_size, bss_off,
                      bss_size, len(relocs), len(names))
    hdr += b''.join(struct.pack('<I', syms[n]) for n in names)
    hdr += b''.join(struct.pack('<I', o) for o in relocs)
    write(out, hdr + code)
    print('%s: NBL2 api %#x, %d B header (%d entries, %d relocs rebased, '
          '%d pc-relative ignored) + %d B code (%d B bss at +0x%x) = %d B total'
          % (out, version, len(hdr), len(names), len(relocs), pc_rel, len(code),
             bss_size, bss_off, len(hdr) + len(code)))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
