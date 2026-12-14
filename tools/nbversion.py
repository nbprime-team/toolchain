#!/usr/bin/env python3
"""nbversion -- 平台版本汇总与门禁。

    nbversion.py            打印平台版本 + 各模块 ABI + 工具链基线
    nbversion.py --check    门禁：格式、单调性、与 ledger 一致

规范见 toolchain/sdk/docs/VERSIONING.md。

为什么要一个工具而不是一条 cat：版本散在四个地方（`VERSION`、`nbapp.h` 的
`NBL_ABI_*`、`toolchain/abi/*.json`、各 `pkg.cfg`），漂移的时候没有任何一处会报错。
这里把它们收成一份可比较的清单，`--check` 只报**矛盾**，不报"看起来不整齐"。
"""
import json
import os
import re
import sys

# 工具在 toolchain/tools/ 下；VERSION 与 repos.txt 也在 toolchain/ 里。
SDK = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))   # <repo>/toolchain
ROOT = os.path.dirname(SDK)                                          # 工作区根


def read_platform():
    path = os.path.join(SDK, 'VERSION')
    if not os.path.isfile(path):
        return None
    with open(path, 'r', encoding='utf-8') as f:
        return f.read().strip()


def parse_semver(text):
    m = re.match(r'^(\d+)\.(\d+)\.(\d+)$', text or '')
    if not m:
        return None
    return tuple(int(x) for x in m.groups())


def sdk_abi():
    path = os.path.join(ROOT, 'toolchain', 'sdk', 'include', 'nbapp.h')
    if not os.path.isfile(path):
        return None
    major = minor = None
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            m = re.match(r'#define\s+NBL_ABI_MAJOR\s+(\d+)', line)
            if m:
                major = int(m.group(1))
            m = re.match(r'#define\s+NBL_ABI_MINOR\s+(\d+)', line)
            if m:
                minor = int(m.group(1))
    return (major, minor) if major is not None else None


def ledgers():
    d = os.path.join(ROOT, 'toolchain', 'abi')
    out = {}
    if not os.path.isdir(d):
        return out
    for name in sorted(os.listdir(d)):
        if not name.endswith('.json'):
            continue
        with open(os.path.join(d, name), 'r', encoding='utf-8') as f:
            rec = json.load(f)
        out[rec.get('module', name[:-5])] = rec
    return out


def toolchain_baseline():
    path = os.path.join(ROOT, 'toolchain', 'VERSIONS.md')
    if not os.path.isfile(path):
        return None
    with open(path, 'r', encoding='utf-8') as f:
        for line in f:
            m = re.match(r'\|\s*`gcc-arm-none-eabi`\s*\|\s*`([^`]+)`', line)
            if m:
                return m.group(1)
    return None


def packages():
    d = os.path.join(ROOT, 'nb-package-index', 'packages')
    out = []
    if not os.path.isdir(d):
        return out
    for name in sorted(os.listdir(d)):
        cfg = os.path.join(d, name, 'pkg.cfg')
        if not os.path.isfile(cfg):
            continue
        fields = {}
        with open(cfg, 'r', encoding='utf-8') as f:
            for line in f:
                if '=' in line and not line.strip().startswith('#'):
                    k, v = line.split('=', 1)
                    fields[k.strip()] = v.strip()
        out.append((fields.get('name', name), fields.get('version', '?')))
    return out


def report():
    version = read_platform()
    print('platform   : %s' % (version or '(missing VERSION)'))
    abi = sdk_abi()
    print('sdk abi    : %s' % ('%d.%d' % abi if abi else '(missing)'))
    tc = toolchain_baseline()
    print('toolchain  : %s' % (tc or '(not pinned)'))
    led = ledgers()
    print('modules    : %d' % len(led))
    for name, rec in led.items():
        print('   %-14s abi %d.%d  %d entries'
              % (name, rec.get('abi_major', -1), rec.get('abi_minor', -1),
                 len(rec.get('entries', []))))
    pkgs = packages()
    print('packages   : %d' % len(pkgs))
    bad_names = [n for n, _ in pkgs if not n.startswith('nb-')]
    if bad_names:
        print('   not nb- prefixed: %s' % ', '.join(bad_names))


def check():
    problems = []
    version = read_platform()
    sv = parse_semver(version)
    if sv is None:
        problems.append('VERSION 缺失或不是 X.Y.Z：%r' % version)
    abi = sdk_abi()
    if abi is None:
        problems.append('nbapp.h 里找不到 NBL_ABI_MAJOR/MINOR')
    led = ledgers()
    if not led:
        problems.append('toolchain/abi/ 没有任何 ledger')
    # 模块 major 必须与 SDK 的 ABI major 一致：模块就是按这套 ABI 打包的。
    if abi:
        for name, rec in led.items():
            # NBL1 是遗留样板（libmath），它的版本号自成一套，不参与这条比较。
            if rec.get('container') != 'NBL2':
                continue
            if rec.get('abi_major') != abi[0]:
                problems.append('%s: abi_major %s != SDK %d'
                                % (name, rec.get('abi_major'), abi[0]))
    # 平台 MAJOR 必须 >= SDK ABI MAJOR 的第一位（0.x 期间允许 SDK 领先）
    if sv and abi and abi[0] > sv[0] and sv[0] != 0:
        problems.append('SDK ABI major %d > 平台 MAJOR %d' % (abi[0], sv[0]))
    if toolchain_baseline() is None:
        problems.append('toolchain/VERSIONS.md 未固定 gcc-arm-none-eabi 版本')
    if problems:
        for p in problems:
            print('  ERROR %s' % p)
        print('version: %d 处不一致' % len(problems))
        return 1
    print('version: ok (%s)' % version)
    return 0


def main(argv):
    if '--check' in argv[1:]:
        return check()
    report()
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
