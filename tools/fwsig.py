#!/usr/bin/env python3
"""fwsig.py -- recover firmware service calling conventions from the ROM.

输入：primeshim/build/fw/firmware-services.csv（id / name / handler）
      primeshim/firmware/20250915/PRIME_OS.ROM
      toolchain/sdk/docs/FIRMWARE-SIGNATURES.md（已有签名的 id，用来跳过 / 校准）
输出：stdout 的 CSV 行；--out <file> 写文件。

方法（与 FIRMWARE-SIGNATURES.md 同一套）：
  * 从 handler 线性反汇编，遇到无条件 tail branch 就跟着走；
  * 对 r0..r3 做 read-before-write：读之前没被写过的 rN 就是参数；
  * 参数如果被用作访存基址（[rN…]）就是指针；
  * prologue 把 r0..r3 压栈（push {r0..r3}）→ 标 SPILL，要人工看；
  * bl 之后 r0..r3 视为被写（clobber）。
"""
import argparse, csv, re, struct, subprocess, sys

ROM_BASE = 0x30000000
CONDS = ('eq','ne','cs','hs','cc','lo','mi','pl','vs','vc','hi','ls','ge','lt','gt','le','al')
BASES = ('ldrsb','ldrsh','ldrd','ldr','ldrb','ldrh','ldrt','strd','strh','strb','str','stm','ldm',
         'push','pop','movw','movt','mov','mvn','add','sub','adc','sbc','rsb','rsc','and','orr',
         'eor','bic','cmp','cmn','tst','teq','mul','mla','umull','smull','lsl','lsr','asr','ror',
         'bx','blx','bl','b','svc','swi','clz','rev')
REGRE = re.compile(r'\b(r(?:1[0-5]|[0-9])|lr|pc|ip|sp)\b')

def reglist(txt):
    """parse '{r4, r5, lr}' or '{r4-r11, lr}' -> set of reg names"""
    out = set()
    inner = txt.strip().strip('{}')
    for part in inner.split(','):
        part = part.strip()
        if not part:
            continue
        m = re.fullmatch(r'(r\d+|lr|pc|ip|sp)\s*-\s*(r\d+|lr|pc|ip|sp)', part)
        if m:
            a, b = m.group(1), m.group(2)
            if a.startswith('r') and b.startswith('r'):
                for i in range(int(a[1:]), int(b[1:]) + 1):
                    out.add('r%d' % i)
            continue
        if re.fullmatch(r'r\d+|lr|pc|ip|sp', part):
            out.add(part)
    return out

def classify(mn):
    """return (base, has_s)"""
    for b in sorted(BASES, key=len, reverse=True):
        if mn == b:
            return b, False
        if mn == b + 's':
            return b, True
        for c in CONDS:
            if mn == b + c:
                return b, False
            if mn == b + 's' + c or mn == b + c + 's':
                return b, True
    return mn, False

def parse_lines(text):
    insns = []
    for line in text.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(.+)$', line)
        if not m:
            continue
        addr = int(m.group(1), 16)
        body = m.group(3).strip()
        parts = body.split(None, 1)
        mn = parts[0].lower()
        ops = parts[1] if len(parts) > 1 else ''
        insns.append((addr, mn, ops))
    return insns

def analyse(handler, rom, max_insns=600):
    """returns dict(args=[...], ptr=[...], spill=bool, tail=int|None, cond=bool, bl=bool)"""
    state = {'r0': 'unknown', 'r1': 'unknown', 'r2': 'unknown', 'r3': 'unknown'}
    args, ptrs = set(), set()
    spill = False
    cond_seen = False
    calls = 0
    pt_args = 0
    work = [handler]           # addresses still to analyse
    seen = set()
    n = 0
    sp_words = 0
    push_slots = []            # register pushed at [sp+4i] right after the last push
    stack_args = 0
    while work and n < max_insns:
        addr = work.pop(0)
        if addr in seen:
            continue
        seen.add(addr)
        # disassemble one instruction at a time? use a window and index
        text = disasm(rom, addr, addr + 16)
        insns = parse_lines(text)
        if not insns:
            continue
        a, mn, ops = insns[0]
        base, _ = classify(mn)
        n += 1

        def read(reg):
            if reg in state and state[reg] == 'unknown':
                args.add(reg)
                state[reg] = 'arg'
        def write(reg):
            if reg in state:
                state[reg] = 'clobbered'

        if base in ('b',):
            # 无条件：只在函数入口（纯 thunk，前两条指令）才跟进去；
            # 函数体里后面的 b 是尾调用，跟进去会把别人的代码算成我们的参数。
            target = re.match(r'\s*(0x[0-9a-f]+)', ops)
            if target and ('eq' in mn or 'ne' in mn or any(c in mn for c in CONDS[:16])):
                cond_seen = True
                work.append(a + 4)
            elif target:
                if n <= 2:
                    work.append(int(target.group(1), 16))
            else:
                work.append(a + 4)
            continue
        if base == 'bl' or base == 'blx':
            calls += 1
            for r in ('r0', 'r1', 'r2', 'r3'):
                state[r] = 'clobbered'
            work.append(a + 4)
            continue
        if base == 'bx':
            regs = REGRE.findall(ops)
            for r in regs:
                read(r)
            continue
        if base == 'push':
            lst = reglist(ops)
            spilled = [r for r in ('r0', 'r1', 'r2', 'r3') if r in lst]
            if spilled:
                spill = True
            # 只把"函数入口处"的 push 当作参数保护（prologue）；
            # 尾跳之后那段代码的 push 属于被调者，不能当我们的参数。
            if a == handler and spilled:
                for r in spilled:
                    if state.get(r) == 'unknown':
                        args.add(r); state[r] = 'arg'
            sp_words += len(lst)
            # 槽位：push 后 [sp+4i] = lst[i]（按 push 列表顺序）
            push_slots = list(lst)
            work.append(a + 4)
            continue
        if base == 'pop' or base == 'ldm':
            lst = reglist(ops)
            for r in lst:
                write(r)
            if base == 'pop':
                sp_words -= len(lst)
            work.append(a + 4)
            continue
        if base == 'stm':
            lst = reglist(ops)
            for r in lst:
                read(r)
            work.append(a + 4)
            continue
        if base in ('cmp', 'cmn', 'tst', 'teq'):
            for r in REGRE.findall(ops):
                read(r)
            work.append(a + 4)
            continue
        if base in ('ldr', 'ldrb', 'ldrh', 'ldrsb', 'ldrsh', 'ldrd', 'ldrt'):
            # dest operand(s) then [base...]
            ops2 = ops.split('[', 1)
            dest = ops2[0].strip().rstrip(',')
            for r in REGRE.findall(dest):
                write(r)
            if len(ops2) > 1:
                mem = '[' + ops2[1]
                for r in REGRE.findall(mem):
                    if state.get(r) == 'arg':
                        ptrs.add(r)
                    read(r)
                # [sp, #N] 读的是被推栈的参数 / 第 5 个以后的栈参数
                mm = re.search(r'\[sp(?:\s*,\s*#?(\d+))?\]', mem)
                if mm:
                    off = int(mm.group(1) or 0)
                    rel = off - 4 * sp_words
                    if rel >= 0:
                        stack_args = max(stack_args, rel // 4 + 5)
                    else:
                        slot = (-rel) // 4
                        if 0 <= slot < len(push_slots):
                            rg = push_slots[slot]
                            if rg in state:
                                args.add(rg); state[rg] = 'arg'
                        else:
                            spill = True
            work.append(a + 4)
            continue
        if base in ('str', 'strb', 'strh', 'strd'):
            for r in REGRE.findall(ops):
                read(r)
            # the base register of the store is a pointer use
            m = re.search(r'\[(r\d+)', ops)
            if m and m.group(1) in state:
                ptrs.add(m.group(1))
            work.append(a + 4)
            continue
        if base in ('mov', 'mvn', 'movw', 'movt'):
            parts = ops.split(',')
            if parts:
                d = parts[0].strip()
                for r in REGRE.findall(d):
                    write(r)
                for r in REGRE.findall(','.join(parts[1:])):
                    read(r)
            work.append(a + 4)
            continue
        # sp 调整：sub sp, sp, #N / add sp, sp, #N / sub sp, #N
        if re.match(r'sp\b', ops.split(',')[0].strip()) and base in ('sub', 'add'):
            mm2 = re.search(r'#(\d+)', ops)
            if mm2:
                n2 = int(mm2.group(1)) // 4
                sp_words += n2 if base == 'sub' else -n2
            work.append(a + 4)
            continue
        # generic data processing: dest = operand 0
        parts = ops.split(',')
        if parts:
            d = parts[0].strip()
            if re.fullmatch(r'r\d+', d) and base not in ('mul', 'mla', 'umull', 'smull'):
                write(d)
                for r in REGRE.findall(','.join(parts[1:])):
                    read(r)
                work.append(a + 4)
                continue
        for r in REGRE.findall(ops):
            read(r)
        work.append(a + 4)

    nargs = max(len(args), stack_args)
    return dict(args=sorted(args), ptr=sorted(ptrs), spill=spill, cond=cond_seen,
                calls=calls, nargs=nargs, pt=pt_args, stack_args=stack_args)

_dis_cache = {}
def disasm(rom_path, start, stop):
    key = (start, stop)
    if key in _dis_cache:
        return _dis_cache[key]
    out = subprocess.run(['arm-none-eabi-objdump', '-D', '-b', 'binary', '-m', 'arm',
                          '--adjust-vma=0x%08x' % ROM_BASE,
                          '--start-address=0x%08x' % start,
                          '--stop-address=0x%08x' % stop,
                          rom_path], capture_output=True, text=True).stdout
    _dis_cache[key] = out
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--csv', default='primeshim/build/fw/firmware-services.csv')
    ap.add_argument('--rom', default='primeshim/firmware/20250915/PRIME_OS.ROM')
    ap.add_argument('--md', default='toolchain/sdk/docs/FIRMWARE-SIGNATURES.md')
    ap.add_argument('--todo', action='store_true', help='only live services without a documented signature')
    ap.add_argument('--out', default='')
    a = ap.parse_args()

    rom = open(a.rom, 'rb').read()
    def w(off): return struct.unpack_from('<I', rom, off)[0]

    rows = list(csv.DictReader(open(a.csv)))
    sig_ids = set(int(m, 16) for m in re.findall(r'`0x(1[0-9A-Fa-f]{4})`', open(a.md, encoding='utf-8').read()))

    out_rows = []
    for r in rows:
        ident = int(r['svc_id'], 16)
        h = int(r['handler_addr'], 16)
        w0 = w(h - ROM_BASE); w1 = w(h - ROM_BASE + 4)
        dead = (w0 == 0xE3A00000 and w1 == 0xE12FFF1E) or w0 == 0xE12FFF1E
        if a.todo and (dead or ident in sig_ids):
            continue
        res = analyse(h, a.rom)
        tags = []
        if res['spill']: tags.append('SPILL')
        if res['cond']: tags.append('COND')
        if res['calls']: tags.append('BL%d' % res['calls'])
        out_rows.append((ident, r['name'], h, ','.join(res['args']), ','.join(res['ptr']),
                         res['nargs'], ' '.join(tags)))

    wtr = csv.writer(sys.stdout)
    for row in out_rows:
        wtr.writerow(['0x%05x' % row[0], row[1], '0x%08x' % row[2], row[3], row[4], row[5], row[6]])
    if a.out:
        with open(a.out, 'w', newline='') as f:
            w = csv.writer(f)
            w.writerow(['svc_id', 'name', 'handler', 'args', 'ptr', 'nargs', 'flags'])
            for row in out_rows:
                w.writerow(['0x%05x' % row[0], row[1], '0x%08x' % row[2], row[3], row[4], row[5], row[6]])
        print('wrote', a.out, file=sys.stderr)

if __name__ == '__main__':
    main()
