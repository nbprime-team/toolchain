#!/usr/bin/env python3
"""nbdeps -- 从模块文件生成应用的依赖清单。

    nbdeps.py <out.txt> <module.nbl> [...]

每个模块写一行：`<name> <major>.<minor>`，版本取自容器头里的 `api_version`。
应用构建时把它写进 `.hpappdir/deps.txt`，打包和部署都据此解析依赖——这样
"应用需要哪个库的哪个版本"是**从二进制读出来的**，不是手写进 pkg.cfg 的
（手写的那份迟早和实际链接的版本不一致）。
"""
import os
import struct
import sys

MAGIC1 = 0x314C424E          # 'NBL1'
MAGIC2 = 0x324C424E          # 'NBL2'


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


def main(argv):
    if len(argv) < 3:
        raise SystemExit(__doc__)
    out = argv[1]
    lines = []
    for m in argv[2:]:
        name, major, minor = info(m)
        lines.append('%s %d.%d' % (name, major, minor))
    with open(out, 'w', encoding='utf-8') as f:
        f.write('# 本应用运行时需要的共享库（由 nbdeps.py 从模块头读出）\n')
        for line in lines:
            f.write(line + '\n')
    for line in lines:
        print('dep', line)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
