#!/usr/bin/env python3
"""nbdeps -- 从模块文件/版本化头文件生成应用的依赖清单。

    nbdeps.py <out.txt> [--src <app.c> ...] <module.nbl> [...]

依赖的 API 版本以**应用包含的版本化头文件**为准：源码里
`#include <lib/M.m/...>` 决定该库的 required = `M.m`（精确 minor，见
nb-pkg/README.md 的版本模型）；没有版本化头的老应用才退回模块容器头里的
`api_version`。两条来源都会互相校验：头要求的 API 不能比构建用的模块新，
major 必须一致；否则构建失败（这正是「头/源码按 1.4、cfg 写 1.3」这类漂移
要在构建期挡住的原因）。

每个模块写一行：`<name> <major>.<minor>`；应用用它写 `.hpappdir/deps.txt`，
也是 `pkg.cfg` 的 `requires` 应当对齐的 API 版本。PATCH 不进这一行——它是
包修订号，默认取同 API 下最高。
"""
import os
import re
import struct
import sys

MAGIC1 = 0x314C424E          # 'NBL1'
MAGIC2 = 0x324C424E          # 'NBL2'

# #include <lib/MAJ.MIN/xxx.h> 或 "lib/MAJ.MIN/xxx.h"
INC_RE = re.compile(r'#\s*include\s*[<"]([A-Za-z0-9_.+-]+)/(\d+)\.(\d+)/[^">]+[">]')


def info(path):
    with open(path, 'rb') as f:
        head = f.read(8)
        if len(head) < 8:
            raise SystemExit('%s: 太短，不是模块' % path)
        magic, version = struct.unpack('<II', head)
    if magic not in (MAGIC1, MAGIC2):
        raise SystemExit('%s: 不是 NBL1/NBL2 容器' % path)
    base = os.path.basename(path)
    for suffix in ('.nbl', '.nso'):
        if base.endswith(suffix):
            base = base[:-len(suffix)]
            break
    return base, (version >> 16) & 0xFFFF, version & 0xFFFF


def header_reqs(srcs):
    """源码包含的版本化头 -> {lib: (major, minor, 文件名)}。"""
    out = {}
    for path in srcs:
        try:
            text = open(path, 'r', encoding='utf-8', errors='replace').read()
        except OSError as e:
            raise SystemExit('%s: 读不了源码（%s）' % (path, e))
        for m in INC_RE.finditer(text):
            lib, ma, mi = m.group(1), int(m.group(2)), int(m.group(3))
            out.setdefault(lib, (ma, mi, os.path.basename(m.group(0))))
    return out


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    out = argv[1]
    srcs = []
    mods = []
    i = 2
    while i < len(argv):
        a = argv[i]
        if a == '--src':
            i += 1
            while i < len(argv) and not argv[i].endswith(('.nbl', '.nso')):
                srcs.append(argv[i])
                i += 1
            continue
        mods.append(a)
        i += 1
    hdr = header_reqs(srcs)
    lines = []
    seen = set()
    for m in mods:
        name, major, minor = info(m)
        if name in hdr:
            hma, hmi, hfile = hdr[name]
            if hma != major:
                raise SystemExit('nbdeps: %s: 头文件 %s 要求 major %d，构建用的模块是 %d.%d'
                                 % (m, hfile, hma, major, minor))
            if hmi > minor:
                raise SystemExit('nbdeps: %s: 头文件 %s 要求 API %d.%d，构建用的模块只有 %d.%d'
                                 % (m, hfile, hma, hmi, major, minor))
            if hmi < minor:
                print('nbdeps: %s: 头文件 %s 选择 API %d.%d（模块二进制是 %d.%d，同 major 只追加）'
                      % (name, hfile, hma, hmi, major, minor))
            lines.append('%s %d.%d' % (name, hma, hmi))
        else:
            lines.append('%s %d.%d' % (name, major, minor))
        seen.add(name)
    for name in sorted(set(hdr) - seen):
        raise SystemExit('nbdeps: 源码包含 %s 的版本化头，但 MODULES 里没有对应的模块文件' % name)
    with open(out, 'w', encoding='utf-8') as f:
        f.write('# 本应用运行时需要的共享库（版本化头优先，其次模块头）\n')
        for line in lines:
            f.write(line + '\n')
    for line in lines:
        print('dep', line)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
