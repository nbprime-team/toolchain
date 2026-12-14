#!/usr/bin/env python3
"""gen_stub -- fill in the loader stub from sdk/include/hp_fwtable.h.

The firmware layout numbers live in exactly one file; this reads them and
substitutes them into the Python stub, so the loader and the C side cannot
disagree.
"""
import re, sys

def numbers(header):
    text = open(header).read()
    def one(name):
        m = re.search(r'#define\s+%s\s+(0[xX][0-9A-Fa-f]+|\d+)u?' % name, text)
        if not m:
            sys.exit('gen_stub: %s not found in %s' % (name, header))
        return int(m.group(1), 0)
    rom = one('HP_ROM_BASE')
    return dict(base=one('HP_FW_IMAGE_BASE'), off=one('HP_FW_TABLE_OFFSET'),
                stride=one('HP_FW_STRIDE'), idmin=one('HP_FW_ID_MIN'),
                clean=rom + one('HP_ROM_CLEAN_LINE'),
                drain=rom + one('HP_ROM_DRAIN'),
                inval=rom + one('HP_ROM_INVALIDATE_I'))

def main():
    if len(sys.argv) != 6:
        sys.exit('usage: gen_stub.py <template> <out> <app> <image> <arena>')
    tpl, out, app, image, arena = sys.argv[1:6]
    # The name is substituted into a Python string literal, so it must not be
    # able to break out of it -- a quote here would produce a main.py that is
    # syntactically broken only on the calculator.
    # 允许 '-'：它会进 Python 字符串字面量和文件名，两者都安全；真正危险的
    # 只有引号、反斜杠、换行（能把字面量提前闭合）。应用名带连字符是为了和
    # 包名保持一致（nb-markdown），固件本身对目录名没有这个限制。
    if not re.fullmatch(r'[A-Za-z_][A-Za-z0-9_-]*', app):
        sys.exit('gen_stub: bad application name %r (letters, digits, dash, underscore)' % app)
    if not arena.isdigit():
        sys.exit('gen_stub: arena must be a decimal number, got %r' % arena)
    src = open(tpl).read()
    # the header lives next to the templates, in the same SDK tree
    import os
    header = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(tpl))),
                          'sdk', 'include', 'hp_fwtable.h')
    n = numbers(header)
    for key, val in (('@FW_BASE@', '0x%08X' % n['base']),
                     ('@FW_TABLE_OFF@', '0x%X' % n['off']),
                     ('@FW_STRIDE@', '%d' % n['stride']),
                     ('@FW_ID_MIN@', '0x%05X' % n['idmin']),
                     ('@FW_ROM_CLEAN_LINE@', '0x%08X' % n['clean']),
                     ('@FW_ROM_DRAIN@', '0x%08X' % n['drain']),
                     ('@FW_ROM_INVALIDATE_I@', '0x%08X' % n['inval']),
                     ('@APP@', app), ('@IMAGE@', image), ('@ARENA@', arena)):
        src = src.replace(key, val)
    open(out, 'w').write(src)
    left = re.findall(r'@[A-Z_]+@', src)
    if left:
        sys.exit('gen_stub: unsubstituted %s' % left)
    return 0

sys.exit(main())
