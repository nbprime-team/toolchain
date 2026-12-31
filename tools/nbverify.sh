#!/bin/bash
# nbverify -- 一条命令验证整棵树：模块 → 应用 → 真固件冒烟 → 稳定性套件
#
#   ./toolchain/tools/nbverify.sh            # 全量
#   ./toolchain/tools/nbverify.sh --quick    # 跳过模拟器（只构建）
#
# 退出码 0 = 全部通过。任何一项失败都会打印 FAIL 行并让退出码非 0。
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
export PATH="$ROOT/toolchain/armtc-tools:$PATH"
QUICK=0; [ "${1:-}" = "--quick" ] && QUICK=1
fail=0; pass=0
say()  { printf '%-46s %s\n' "$1" "$2"; }
ok()   { say "$1" "ok"; pass=$((pass+1)); }
bad()  { say "$1" "FAIL"; fail=$((fail+1)); }

# ---- 1. 模块 ----
for m in nb-freetype/build/nb-freetype.nbl nb-lang/lua/build/nblua.nbl nb-lang/tcc/build/nbtcc.nbl toolchain/examples/modules/nbui/build/nbui.nbl toolchain/examples/modules/mini/libmath.nbl nb-package-index/src/libs/superchinese/build/superchinese.nbl nb-package-index/src/libs/nbfont/build/nbfont.nbl; do
  if [ -f "$ROOT/$m" ]; then
    ok "module $(basename "$m") $(stat -c%s "$ROOT/$m") B"
  else
    bad "module $m 缺失（先跑 nb build）"
  fi
done

# ---- 2. 应用目录 ----
build_all() {
  local dir=$1
  for d in "$dir"/*/; do
    [ -f "$d/Makefile" ] || continue
    local n; n=$(basename "$d")
    if ( cd "$d" && make >/dev/null 2>&1 ); then ok "build $n"; else bad "build $n"; fi
  done
}
[ -d "$ROOT/toolchain/examples" ] && build_all "$ROOT/toolchain/examples"
for sub in src/libs src/apps experiments; do
  [ -d "$ROOT/nb-package-index/$sub" ] && build_all "$ROOT/nb-package-index/$sub"
done

# ---- 2b. 模块头必须能过装载器的判据 -------------------------------------
#
# 装载器会拒绝"离谱"的模块头，但判据必须是**真实的布局规律**：.bss 正常就排在
# code 之后（中间还有对齐填充），所以 bss_off > code_size 是合法且常见的。
# 这条检查用与 nbapp_lib.c 相同的谓词过一遍所有已构建模块，防止再出现
# "把每个正常模块都拒掉"这类回归。
check_module_headers() {
  python3 - "$ROOT" <<'PY'
import struct, sys, glob, os
root = sys.argv[1]
bad = 0; n = 0
for path in glob.glob(os.path.join(root, '**', 'build', '**', '*.nb[el]'), recursive=True):
    d = open(path, 'rb').read(28)
    if len(d) < 28: continue
    magic, ver, code, bss_off, bss_size, relocs, entries = struct.unpack('<IIIIIII', d)
    if magic not in (0x324C424E, 0x314C424E):   # NBL2 / NBL1
        continue
    n += 1
    end = bss_off + bss_size
    if end > 8 * 1024 * 1024 or relocs > 8192 or entries == 0:
        print('  BAD  %-52s bss_end=%#x relocs=%d entries=%d' %
              (os.path.relpath(path, root), end, relocs, entries))
        bad += 1
print('module headers: %d checked, %d rejected' % (n, bad))
sys.exit(1 if bad else 0)
PY
}
if check_module_headers; then ok "module headers"; else bad "module headers"; fi

# ---- 2b. 模块里不许有 VFP/NEON 指令 ---------------------------------------
# 工具链的默认 multilib 是 arm/v5te/softfp：调用约定是软的，内部照样用 FPU
# 指令。而 HP Prime G1 的 ARM926EJ-S **没有 VFP**，执行到就是未定义指令异常
# ——真机重启、模拟器（QEMU 实现了 VFP）却一切正常。
# 唯一允许的例外是 ARM unwinder 保存 VFP 寄存器的那几条，它只在抛异常时才跑
# （模块本来就关掉了异常）。
check_no_vfp() {
  python3 - "$ROOT" <<'PY'
import os, re, subprocess, sys, glob
root = sys.argv[1]
TOOLS = os.path.join(root, 'toolchain', 'armtc-tools')
objdump = os.path.join(TOOLS, 'arm-none-eabi-objdump')
nm = os.path.join(TOOLS, 'arm-none-eabi-nm')
# ARMv5 上不存在的协处理器指令：VFP（v*）与 NEON（q*/d* 形式的 vldm/vstm 等）
VFP = re.compile(r'\t(v[a-z]+|f[a-z]+)\t')
ALLOW = ('__gnu_Unwind_Save_VFP', '__gnu_Unwind_Restore_VFP')
bad = 0
checked = 0
for elf in glob.glob(os.path.join(root, '**', 'build', '**', '*.elf'),
                     recursive=True):
    if not os.path.isfile(elf):
        continue
    try:
        dis = subprocess.run([objdump, '-d', elf], capture_output=True,
                             text=True, timeout=180).stdout
    except Exception:
        continue
    checked += 1
    syms = []
    for line in subprocess.run([nm, '-C', '--defined-only', elf],
                               capture_output=True, text=True).stdout.splitlines():
        parts = line.split(None, 2)
        if len(parts) < 3:
            continue
        try:
            syms.append((int(parts[0], 16), parts[2].strip()))
        except ValueError:
            pass
    syms.sort()
    def owner(addr):
        lo, hi, best = 0, len(syms) - 1, None
        while lo <= hi:
            mid = (lo + hi) // 2
            if syms[mid][0] <= addr:
                best = syms[mid]
                lo = mid + 1
            else:
                hi = mid - 1
        return best[1] if best else '?'
    hits = {}
    for line in dis.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+\t(\S+)', line)
        if not m or not VFP.match('\t' + m.group(2) + '\t'):
            continue
        name = owner(int(m.group(1), 16))
        if any(a in name for a in ALLOW):
            continue
        hits[name] = hits.get(name, 0) + 1
    for name, count in sorted(hits.items()):
        print('  VFP  %-52s %-40s %d' %
              (os.path.relpath(elf, root), name[:40], count))
        bad += 1
print('vfp/neon: %d images checked, %d with forbidden instructions' %
      (checked, bad))
sys.exit(1 if bad else 0)
PY
}
if check_no_vfp; then ok "no VFP/NEON in images"; else bad "no VFP/NEON in images"; fi

# ---- 2c. 模块 ABI：入口表顺序与版本必须与 ledger 一致 ----------------------
# 入口是按索引调用的，重排/删除是静默的 ABI 破坏（调用方仍调同一个索引，
# 落进另一个函数）。ledger 在 toolchain/abi/，规范见 toolchain/sdk/docs/MODULE-ABI.md。
check_module_abi() {
  local ledger="$ROOT/toolchain/abi"
  [ -d "$ledger" ] || { echo "abi: no ledger directory"; return 1; }
  local mods=()
  local m
  # 列在 ledger 里的每个模块都必须存在并被检查；缺一个就是失败，
  # 不能"没构建就跳过"（跳过等于门禁没跑）。
  local missing=0
  for m in "$ROOT/nb-freetype/build/nb-freetype.nbl" \
           "$ROOT/toolchain/examples/modules/nbui/build/nbui.nbl" \
           "$ROOT/nb-markdown/build/nmd/nmd.nbl" \
           "$ROOT/toolchain/examples/modules/mini/libmath.nbl" \
           "$ROOT/nb-lang/lua/build/nblua.nbl" \
           "$ROOT/nb-lang/tcc/build/nbtcc.nbl" \
           "$ROOT/nb-package-index/src/libs/superchinese/build/superchinese.nbl" \
           "$ROOT/nb-package-index/src/libs/nbfont/build/nbfont.nbl"; do
    if [ -f "$m" ]; then
      mods+=("$m")
    else
      echo "  MISSING $(basename "$m")"
      missing=1
    fi
  done
  if [ ${#mods[@]} -eq 0 ]; then
    echo "abi: no modules built at all"
    return 1
  fi
  python3 "$ROOT/toolchain/tools/nbabi.py" check "$ledger" "${mods[@]}" || missing=1
  return $missing
}
if check_module_abi; then ok "module ABI (entry order + version)"; else bad "module ABI (entry order + version)"; fi

# ---- 2d. 版本一致性（规范见 toolchain/sdk/docs/VERSIONING.md）-------------
if python3 "$ROOT/toolchain/tools/nbversion.py" --check >/dev/null 2>&1; then
  ok "version consistency ($(cat "$ROOT/toolchain/VERSION" 2>/dev/null | tr -d '\n'))"
else
  python3 "$ROOT/toolchain/tools/nbversion.py" --check 2>&1 | sed 's/^/     /'
  bad "version consistency"
fi

# ---- 2e. 宿主侧自检（不碰模拟器，--quick 也跑） ----------------------------
# 这些测试编译的是**同一个源码**（nb-code 的 CORE_SRCS 就是镜像里的那几份），
# 跑在 PC 上只是为了快、能细看。以前一个都没被 nbverify 调用：README 写着
# "跑 make test-host"，门禁却只构建、不跑——回归就这么溜过去了。
run_host_test() {          # $1=要显示的名字  $2=摘要正则  $3...=命令
  local label=$1 pattern=$2; shift 2
  local log; log=$(mktemp)
  if "$@" >"$log" 2>&1; then
    local summary
    summary=$(grep -oE "$pattern" "$log" 2>/dev/null | tail -1)
    ok "$label${summary:+ ($summary)}"
  else
    tail -20 "$log" | sed 's/^/     /'
    bad "$label"
  fi
  rm -f "$log"
}

if [ -f "$ROOT/nb-code/Makefile" ]; then
  run_host_test "nb-code test-strings" "ok   strings.*" \
    make -C "$ROOT/nb-code" test-strings
  run_host_test "nb-code test-host" "[0-9]+ checks, [0-9]+ failure" \
    make -C "$ROOT/nb-code" test-host
else
  bad "nb-code 测试（没有 nb-code/）"
fi
if [ -f "$ROOT/toolchain/sdk/Makefile" ]; then
  run_host_test "toolchain/sdk host_test (arena)" "^OK$" \
    make -C "$ROOT/toolchain/sdk" test
else
  bad "toolchain/sdk host_test（没有 toolchain/sdk/Makefile）"
fi
if [ -f "$ROOT/primeshim/Makefile" ]; then
  run_host_test "primeshim test (device.c)" "[0-9]+ checks, [0-9]+ failure" \
    make -C "$ROOT/primeshim" test
else
  bad "primeshim test（没有 primeshim/）"
fi

# ---- 3. 模拟器冒烟 + 稳定性 ----
if [ "$QUICK" = "0" ]; then
  DATA="$ROOT/primeshim/runtime/prime_data/C/DATA"
  # 共享库放在 C:\nblibs（DATA 之外）。应用目录不再自带模块，所以跑任何
  # 依赖模块的应用之前，这里必须先把库同步过去。
  NBLIBS="$ROOT/primeshim/runtime/prime_data/C/nblibs"
  mkdir -p "$NBLIBS"
  # 新布局：<name>/<version>/<name>.nbl + <name>/versions。版本取自容器头
  # 的 api_version（major.minor），与装载器读到的一致。
  sync_mod() {
    [ -f "$1" ] || return 0
    python3 - "$1" "$NBLIBS" <<'PY'
import os, shutil, struct, sys
src, root = sys.argv[1], sys.argv[2]
name = os.path.splitext(os.path.basename(src))[0]
d = open(src, "rb").read(8)
api = struct.unpack_from("<I", d, 4)[0]
ver = "%d.%d" % ((api >> 16) & 0xFFFF, api & 0xFFFF)
nd = os.path.join(root, name)
os.makedirs(os.path.join(nd, ver), exist_ok=True)
shutil.copy2(src, os.path.join(nd, ver, os.path.basename(src)))
vers = sorted(x for x in os.listdir(nd) if os.path.isdir(os.path.join(nd, x)))
with open(os.path.join(nd, "versions"), "w", encoding="utf-8") as f:
    for v in vers:
        f.write(v + "\n")
PY
  }
  for m in "$ROOT"/nb-freetype/build/*.nbl "$ROOT"/toolchain/examples/modules/nbui/build/*.nbl \
           "$ROOT"/nb-markdown/build/nmd/*.nbl "$ROOT"/nb-lang/lua/build/*.nbl \
           "$ROOT"/toolchain/examples/modules/mini/*.nbl "$ROOT"/nb-lang/tcc/build/*.nbl; do
    sync_mod "$m"
  done
  deploy() { [ -d "$ROOT/$1/build/$(basename "$1").hpappdir" ] && cp -r "$ROOT/$1/build/$(basename "$1").hpappdir" "$DATA/" 2>/dev/null; }
  deploy "nb-package-index/src/apps/nbhello"
  deploy "nb-package-index/src/apps/nbstress"
  cd "$ROOT/primeshim"
  out=$(timeout 240 python3 nbrun.py --app nbstress --out /tmp/nbverify --watch 55 2>&1 | tail -1)
  case "$out" in *CRASH*) bad "emulator nbstress (${out})";; *) ok "emulator nbstress ($(echo $out | cut -c1-40))";; esac
  # ---- nmarkdown 引擎：装载 + 首屏 + 滚动 + 退出 -------------------------
  #
  # 模拟器不能把按键送进固件的输入钩子（未建模），所以真按键在这里验不了。
  # 自检构建（SELFTEST=1）按脚本喂事件，验的是**应用侧唯一要负责的那部分**：
  # 事件映射、565 上屏、以及引擎收到 Quit 后能正常返回。判据写在 nmdsf.txt。
  if [ -f "$ROOT/nb-markdown/Makefile.nmd" ]; then
    if ( cd "$ROOT/nb-markdown" && make -f Makefile.nmd >/dev/null 2>&1 ); then
      ok "build nmd.nbl (engine module)"
    else
      bad "build nmd.nbl (engine module)"
    fi
    if ( cd "$ROOT/nb-markdown" && make -f Makefile.nmdapp SELFTEST=1 APP=nmdsf >/dev/null 2>&1 ); then
      rm -rf "$DATA/nmdsf.hpappdir"; cp -r "$ROOT/nb-markdown/build/nmdsf.hpappdir" "$DATA/" 2>/dev/null
      rm -f "$DATA/nmdsf.hpappdir/nmdsf.txt"
      ( cd "$ROOT/primeshim" && timeout 240 python3 nbrun.py --app nmdsf --out /tmp/nbverify-nmd --watch 20 >/dev/null 2>&1 )
      # 应用用相对路径写文件（固件会把相对名补成应用目录），所以文件在 appdir 里
      summary=$(cat "$DATA/nmdsf.hpappdir/nmdsf.txt" 2>/dev/null)
      # 退出时必须把内存还干净：SDK 在归还后自检，漏了就把退出码改成 199。
      # 这里再从诊断文件确认一次"归还前还欠多少"与"回退块为 0"。
      leakline=$(cat "$DATA/nmdsf.hpappdir/leak.txt" 2>/dev/null)
      presents=$(echo "$summary" | sed -n 's/^p=\([0-9]*\).*/\1/p')
      rc=$(echo "$summary" | sed -n 's/.*rc=\([-0-9]*\).*/\1/p')
      # 写成 p=008 是定宽方便人读；比较前按十进制归一化（10# 前缀防八进制）
      [ -n "$presents" ] && presents=$((10#$presents))
      [ -n "$rc" ] && rc=$((10#$rc))
      if [ -n "$presents" ] && [ "$presents" -ge 4 ] && [ "$rc" -eq 0 ]; then
        ok "nmarkdown: $presents frames, engine returned 0"
        case "$leakline" in
          *"fwlive=0 fall=0"*)
            ok "nmarkdown: no firmware-heap fallback ($leakline)" ;;
          "")
            : ;;                      # 非 STAGE 构建不写这行
          *)
            bad "nmarkdown: firmware-heap fallback ($leakline)" ;;
        esac
      else
        bad "nmarkdown scroll/exit (summary: ${summary:-none})"
      fi
    else
      bad "build nmdsf (self-test app)"
    fi
  fi

  res=$(grep -h "RESULT" "$DATA"/nbstress.hpappdir/log.txt 2>/dev/null | tail -1)
  case "$res" in *"pass 30 fail 0"*) ok "stability: $res";; *) say "stability" "FAIL/无日志: ${res:-none}"; fail=$((fail+1));; esac
fi

echo
say "合计" "$pass 通过 / $fail 失败"
if [ "${QUICK:-0}" = "1" ]; then
  say "注意" "quick 模式**跳过了模拟器与稳定性检查**，这不等于全部通过"
  echo "nbverify: 构建通过（未做运行验证）"
  exit "$fail"
fi
[ "$fail" -eq 0 ] && echo "nbverify: 全部通过（含模拟器）" || echo "nbverify: 有失败项"
exit "$fail"
