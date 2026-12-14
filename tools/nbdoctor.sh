#!/bin/sh
# nbdoctor -- is this toolchain usable right now?
# Checks the pieces a new developer depends on, in the order they would break.
set -u
SDK=$(cd "$(dirname "$0")/.." && pwd)
fail=0
say() { printf '%-44s %s\n' "$1" "$2"; }
need() { [ -e "$2" ] && say "$1" "ok" || { say "$1" "MISSING ($2)"; fail=1; }; }

need "cross compiler (arm-none-eabi-gcc)" "$SDK/armtc-tools/arm-none-eabi-gcc"
need "SDK header (nbapp.h)"               "$SDK/sdk/include/nbapp.h"
need "build template (nbapp.mk)"          "$SDK/templates/nbapp.mk"
need "loader stub (nbapp_main.py)"        "$SDK/templates/nbapp_main.py"
need "container tool (mknso.py)"          "$SDK/tools/mknso.py"
need "firmware table (hp_fwtable.h)"      "$SDK/sdk/include/hp_fwtable.h"
need "scaffold tool (nbnew.py)"           "$SDK/tools/nbnew.py"

tmp=$(mktemp -d)
if "$SDK/tools/nbnew.py" probe "$tmp" >/dev/null 2>&1; then
    say "scaffold a project" "ok"
else
    say "scaffold a project" "FAILED"; fail=1
fi
if ( cd "$tmp/probe" && PATH="$SDK/armtc-tools:$PATH" make >/dev/null 2>&1 ); then
    say "build the scaffolded project" "ok"
    n=$(ls "$tmp"/probe/build/probe.hpappdir 2>/dev/null | wc -l)
    [ "$n" -ge 6 ] && say "app folder complete (6 files)" "ok" \
                   || { say "app folder complete" "only $n files"; fail=1; }
else
    say "build the scaffolded project" "FAILED"; fail=1
fi
rm -rf "$tmp"

[ "$fail" -eq 0 ] && echo "toolchain ready" || echo "toolchain NOT ready"
exit "$fail"
