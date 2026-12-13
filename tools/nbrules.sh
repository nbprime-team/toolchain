#!/bin/bash
# nbrules -- 静态检查三条"踩出来的"稳定性规则
#
#   R1 每个应用必须能自己退出（有 for(;;) 就必须有 nb_millis/帧上限/break）
#   R2 退出路径不得 free（进程即将消失，释放是"退出即重启"的已知根因）
#   R3 波形：中断/回调上下文里不得写内存（人工判断，这里只列出可疑函数）
#   R4 模块构建必须对照 ABI ledger（入口表按索引调用，重排是静默破坏）
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
fail=0
DIRS="$ROOT/toolchain/examples"
for sub in examples tools tests library-demos experiments; do [ -d "$ROOT/nb-package-index/$sub" ] && DIRS="$DIRS $ROOT/nb-package-index/$sub"; done
for f in $(find $DIRS -name "*.c" -not -path "*/build/*" 2>/dev/null); do
  rel=${f#$ROOT/}
  # R1：有无限循环就必须有**时间/帧数上限**或明确的退出键判断。
  # 判据必须是"时间/帧上限或退出键判断"，不能只看有没有 break（任何 switch 都能骗过）。
  if grep -q "for *( *;; *)" "$f"; then
    if ! grep -qE "nb_millis *\( *\) *[<>]|LIMIT_MS|frames *[<>]|NB_KEY_IS_EXIT|nb_quit *\(" "$f"; then
      echo "R1 无自我退出: $rel"; fail=$((fail+1))
    fi
  fi
  # R2：主循环之后还出现 free 类调用
  tail_after_loop=$(awk '/for *\( *;; *\)/{seen=1} seen' "$f" | tail -25)
  if echo "$tail_after_loop" | grep -qE "nb_free *\(|nb_lib_close *\(|T\.close *\("; then
    echo "R2 退出路径释放内存: $rel"; fail=$((fail+1))
  fi
done
# R4：任何调用 nblpack.py 的构建都必须带 --abi-ledger，否则重排/删除入口
# 不会被任何门禁发现（容器里只有偏移，没有名字）。
for mk in $(grep -rl "nblpack.py" --include=Makefile --include=*.mk --include=Makefile.* "$ROOT" 2>/dev/null | grep -v "/build/" | grep -v "/legacy/"); do
  rel=${mk#$ROOT/}
  if ! grep -q "abi-ledger" "$mk"; then
    echo "R4 模块构建未对照 ABI ledger: $rel"; fail=$((fail+1))
  fi
done

# R5：每个受管模块都必须有一份 ledger。删掉 ledger 就没人能发现重排——
# 自动 seed 只在**第一次**构建时是对的，之后它就是"把破坏记录下来当标准"。
for m in nb-freetype nbui nmd libmath nblua; do
  [ -f "$ROOT/toolchain/abi/$m.json" ] || { echo "R5 缺少 ABI ledger: toolchain/abi/$m.json"; fail=$((fail+1)); }
done

echo "nbrules: $fail 处违规"
exit "$fail"
