#!/usr/bin/env python3
"""nbabi -- the ABI ledger for loadable modules.

WHY THIS EXISTS
---------------
A module is called **by index**, not by name: the container header carries an
array of entry offsets and the caller does `nb_lib_entry(lib, i)`.  That makes
the *order* of the entry list part of the ABI, and makes two failure modes
invisible at build time:

  * someone reorders `ENTRIES :=` in a Makefile -> every caller silently calls
    the wrong function, with the right number of arguments, on the wrong
    signature;
  * someone removes an entry -> callers that pass index 7 now read past the
    table.

Both produce crashes that look random and reproduce on one binary only.  This
tool turns the entry table into a checked artifact: a snapshot lives in
`<repo>/abi/<module>.json`, `--check` compares the freshly built module against
it, and any reorder/removal is a build failure with the name of the entry.

VERSION RULES (see toolchain/sdk/docs/MODULE-ABI.md)
----------------------------------------------------
    api_version = (major << 16) | minor

  * **major** changes when an existing entry changes meaning or disappears.
    The loader refuses a module whose major it does not implement
    (NB_LIB_E_VERSION) -- it never guesses.
  * **minor** only ever grows, and only by APPENDING entries.  The loader
    accepts a module whose minor is >= the minor the caller requires, so an
    old app keeps working on a newer library.
  * `build` is free-form and never compared.

USAGE
-----
    nbabi.py emit  build/x.nbl                      # print the record
    nbabi.py check abi/ build/x.nbl [more.nbl ...]  # fail on ABI break
    nbabi.py write abi/ build/x.nbl                 # update/seed the ledger
    nbabi.py diff  abi/x.json build/x.nbl           # explain the difference

Exit code is 0 when every module is compatible, 1 otherwise.
"""
import json
import os
import struct
import sys

MAGIC1 = 0x314C424E          # 'NBL1'
MAGIC2 = 0x324C424E          # 'NBL2'
HDR1 = 40
HDR2 = 28


def read_header(path):
    """Return (magic, api_version, entries_count, entries) for a module file."""
    with open(path, 'rb') as f:
        blob = f.read(HDR2)
        if len(blob) < 8:
            raise SystemExit('%s: too short to be a module' % path)
        magic, version = struct.unpack('<II', blob[:8])
        if magic == MAGIC1:
            blob = blob + f.read(HDR1 - len(blob))
            _m, _v, _code, _bss, _rel, n_funcs = struct.unpack('<6I', blob[:24])
            entries = list(struct.unpack('<%dI' % n_funcs,
                                         blob[24:24 + 4 * n_funcs]))
            return magic, version, n_funcs, entries
        if magic == MAGIC2:
            blob = blob + f.read(HDR2 - len(blob))
            (_m, _v, _code, _bss_off, _bss, _rel,
             n_funcs) = struct.unpack('<7I', blob[:HDR2])
            f.seek(HDR2)
            entries = list(struct.unpack('<%dI' % n_funcs,
                                         f.read(4 * n_funcs)))
            return magic, version, n_funcs, entries
    raise SystemExit('%s: not an NBL1/NBL2 container' % path)


def name_of(path):
    base = os.path.basename(path)
    for suffix in ('.nso', '.nbl', '.elf'):
        if base.endswith(suffix):
            return base[:-len(suffix)]
    return base


def record(path, names=None):
    magic, version, n_funcs, entries = read_header(path)
    if names is not None and len(names) != n_funcs:
        raise SystemExit('%s: %d entry names given but the module declares %d'
                         % (path, len(names), n_funcs))
    rec = {
        'module': name_of(path),
        'container': 'NBL1' if magic == MAGIC1 else 'NBL2',
        'abi_major': (version >> 16) & 0xFFFF,
        'abi_minor': version & 0xFFFF,
        'entries': names if names else ['#%d' % i for i in range(n_funcs)],
        'entry_offsets': entries,
    }
    return rec


def load_ledger(directory, module):
    path = os.path.join(directory, module + '.json')
    if not os.path.exists(path):
        return None, path
    with open(path, 'r', encoding='utf-8') as f:
        return json.load(f), path


def compare(old, new):
    """Return a list of human-readable ABI breakages (empty = compatible)."""
    problems = []
    if old['container'] != new['container']:
        problems.append('container changed %s -> %s'
                        % (old['container'], new['container']))
    if old['abi_major'] != new['abi_major']:
        problems.append('major changed %d -> %d (allowed only with a deliberate '
                        'bump; every caller must be re-checked)'
                        % (old['abi_major'], new['abi_major']))
    elif new['abi_minor'] < old['abi_minor']:
        problems.append('minor went backwards %d -> %d'
                        % (old['abi_minor'], new['abi_minor']))
    o, n = old['entries'], new['entries']
    for i, name in enumerate(o):
        if i >= len(n):
            problems.append('entry %d (%s) was REMOVED; minor must only append'
                            % (i, name))
        elif n[i] != name:
            problems.append('entry %d changed %s -> %s (reordering the entry '
                            'table is an ABI break)' % (i, name, n[i]))
    if len(n) > len(o) and new['abi_minor'] == old['abi_minor'] and \
            o and o[0] != '#0':
        problems.append('entries appended (%d -> %d) but minor stayed %d'
                        % (len(o), len(n), new['abi_minor']))
    return problems


def cmd_emit(args):
    names = args.names.split(',') if args.names else None
    print(json.dumps(record(args.module, names), indent=1))
    return 0


def cmd_write(args):
    os.makedirs(args.dir, exist_ok=True)
    names = args.names.split(',') if args.names else None
    for path in args.modules:
        rec = record(path, names)
        out = os.path.join(args.dir, rec['module'] + '.json')
        with open(out, 'w', encoding='utf-8') as f:
            json.dump(rec, f, indent=1)
            f.write('\n')
        print('ledger: wrote %s (abi %d.%d, %d entries)'
              % (out, rec['abi_major'], rec['abi_minor'], len(rec['entries'])))
    return 0


def symbol_addresses(elf):
    """符号名 -> 链接期地址（来自 ELF，用仓库自带 nm）。"""
    import subprocess
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    nm = os.path.join(here, 'armtc-tools', 'arm-none-eabi-nm')
    if not os.path.isfile(nm):
        from shutil import which
        nm = which('arm-none-eabi-nm')
    if not nm:
        return None
    out = subprocess.run([nm, '--defined-only', elf], capture_output=True,
                         text=True)
    if out.returncode != 0:
        return None
    table = {}
    for line in out.stdout.splitlines():
        parts = line.split(None, 2)
        if len(parts) < 3:
            continue
        try:
            table[parts[2].strip()] = int(parts[0], 16)
        except ValueError:
            pass
    return table


def check_entry_order(rec, elf):
    """The one check that actually proves the entry table's ORDER.

    The container stores offsets; the ELF stores symbol addresses.  If, for every
    ledger name, the container's offset for index i equals the ELF address of
    entries[i], then index i really is that function.  Anything else (a
    reorder, a swap, a rename) shows up here -- and this is the only place it
    can be caught after the fact, because a count-only comparison cannot see a
    permutation.
    """
    syms = symbol_addresses(elf)
    if syms is None:
        return ['cannot read symbols from %s (need arm-none-eabi-nm)' % elf]
    problems = []
    for i, name in enumerate(rec['entries']):
        if name.startswith('#'):
            continue
        want = syms.get(name)
        if want is None:
            problems.append('entry %d %s is not defined in %s' % (i, name, elf))
        elif i < len(rec['entry_offsets']) and rec['entry_offsets'][i] != want:
            problems.append('entry %d is at 0x%x in the container but %s is at '
                            '0x%x in the ELF -- the entry table was reordered'
                            % (i, rec['entry_offsets'][i], name, want))
    return problems


def cmd_check(args):
    names = args.names.split(',') if args.names else None
    bad = 0
    checked = 0
    for path in args.modules:
        rec = record(path, names)
        old, ledger = load_ledger(args.dir, rec['module'])
        checked += 1
        if old is None:
            print('  NEW   %-24s no ledger at %s (run: nbabi.py write %s ...)'
                  % (rec['module'], ledger, args.dir))
            bad += 1
            continue
        if names is None and len(old['entries']) == len(rec['entries']):
            # 没有给出入口名时，以 ledger 的名字为准，再用 ELF 符号表**验证
            # 顺序**：只看数量是看不出重排的（排列的数目是 n!，数量只有一个）。
            rec['entries'] = list(old['entries'])
        problems = compare(old, rec)
        elf = args.elf
        if elf is None:
            for ext in ('.nso', '.nbl'):
                if path.endswith(ext):
                    elf = path[:-len(ext)] + '.elf'
                    break
        if not problems:
            # 顺序必须验证。没有 ELF 就**不能**说 "ok"：容器里只有偏移，没有
            # 名字，数量一样完全可能是重排（n! 种排列，一个数量）。
            if elf is None or not os.path.isfile(elf):
                problems.append('cannot verify entry ORDER: no ELF next to %s '
                                '(pass --elf)' % os.path.basename(path))
            else:
                problems += check_entry_order(rec, elf)
        if problems:
            bad += 1
            print('  BREAK %s' % rec['module'])
            for p in problems:
                print('        %s' % p)
        else:
            print('  ok    %-24s abi %d.%d, %d entries'
                  % (rec['module'], rec['abi_major'], rec['abi_minor'],
                     len(rec['entries'])))
    print('abi: %d checked, %d broken' % (checked, bad))
    return 1 if bad else 0


def cmd_diff(args):
    rec = record(args.module, args.names.split(',') if args.names else None)
    old, ledger = load_ledger(args.dir, rec['module'])
    if old is None:
        print('no ledger for %s' % rec['module'])
        return 1
    problems = compare(old, rec)
    if not problems:
        print('%s: compatible' % rec['module'])
        return 0
    for p in problems:
        print('%s: %s' % (rec['module'], p))
    return 1


def main(argv):
    import argparse
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)

    p = sub.add_parser('emit', help='print the ABI record of a module')
    p.add_argument('module')
    p.add_argument('--names', help='comma separated entry names, in order')
    p.set_defaults(func=cmd_emit)

    p = sub.add_parser('write', help='write/refresh the ledger')
    p.add_argument('dir')
    p.add_argument('modules', nargs='+')
    p.add_argument('--names', help='comma separated entry names, in order')
    p.set_defaults(func=cmd_write)

    p = sub.add_parser('check', help='fail if a module breaks its ledger')
    p.add_argument('dir')
    p.add_argument('modules', nargs='+')
    p.add_argument('--names', help='comma separated entry names, in order')
    p.add_argument('--elf', help='ELF of one module, to verify entry ORDER '
                                 '(default: the module with .elf swapped in)')
    p.set_defaults(func=cmd_check)

    p = sub.add_parser('diff', help='explain the difference for one module')
    p.add_argument('dir')
    p.add_argument('module')
    p.add_argument('--names')
    p.set_defaults(func=cmd_diff)

    args = ap.parse_args(argv[1:])
    return args.func(args)


if __name__ == '__main__':
    sys.exit(main(sys.argv))
