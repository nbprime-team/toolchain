#!/bin/bash
# nbdist -- 把所有已构建的应用收集到一个目录，只交付 build/ 下的产物
#
#   ./toolchain/tools/nbdist.sh [输出目录]     # 默认 <root>/dist
#
# 只会拷贝已经 make 过的 .hpappdir；模块依赖（nb-freetype.nso 等）在构建时
# 已经由 MODULES 拷进各自目录，所以 dist/ 里每个应用都是自足的。
set -u
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${1:-/home/lcd/nbprime-out}   # 默认不在仓库里生成交付目录
mkdir -p "$OUT"
n=0
for d in "$ROOT"/toolchain/examples/*/build/*.hpappdir \
         "$ROOT"/nb-package-index/examples/*/build/*.hpappdir \
         "$ROOT"/nb-package-index/tools/*/build/*.hpappdir \
         "$ROOT"/nb-package-index/tests/*/build/*.hpappdir \
         "$ROOT"/nb-package-index/library-demos/*/build/*.hpappdir \
         "$ROOT"/nb-package-index/experiments/*/build/*.hpappdir \
         "$ROOT"/nb-freetype/demo/build/*.hpappdir \
         "$ROOT"/nb-lang/lua/bin/build/*.hpappdir \
         "$ROOT"/nb-markdown/build/*.hpappdir; do
    [ -d "$d" ] || continue
    name=$(basename "$d")
    # 同名不同来源时，用“来源/名字”两级目录，而不是给名字加怪前缀
    case "$d" in
        */toolchain/examples/*) sub=examples ;;
        */nb-package-index/tools/*) sub=tools ;;
        */nb-package-index/tests/*) sub=tests ;;
        */nb-package-index/library-demos/*) sub=library-demos ;;
        */nb-package-index/experiments/*) sub=experiments ;;
        */nb-freetype/demo/*) sub=freetype-demo ;;
        */nb-lang/lua/bin/*) sub=lua ;;
        */nb-markdown/build/*) sub=markdown ;;
        *) sub=. ;;
    esac
    if [ "$sub" != "." ]; then mkdir -p "$OUT/$sub"; name="$sub/$name"; fi
    rm -rf "$OUT/$name"
    cp -r "$d" "$OUT/$name"
    printf '%-34s %8s\n' "$name" "$(du -sh "$OUT/$name" | cut -f1)"
    n=$((n+1))
done
echo "----"
echo "nbdist: $n 个应用到 $OUT"
