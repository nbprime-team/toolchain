> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（未人工审查）**

> 列出**没有被人工读过**的代码与文档，以及各自被什么验证过。
> 判定只有一条：**有没有人逐行读过并确认**。构建通过、门禁通过、模拟器跑通
> 都只证明"没有以已知方式坏掉"。

生成时间：2026-12-13。范围：工作区，排除 `legacy/`、`docs/`、`.github/`
（后两者人类所有，AI 未写入）。

## 一、验证状态

| 档 | 含义 | 覆盖 |
|---|---|---|
| **D0 真机** | 在 HP Prime G1 上跑过 | `nb-markdown` 启动/渲染/滚动/退出；`C:\nblibs` 可写可读；模块装载、缓存刷写、输入钩子的历史结论 |
| **D1 模拟器** | 真固件模拟器里跑通 | `nb verify` 的 32 项：全部构建、nbstress 30 例稳定性、nmarkdown 8 帧+返回 0、ABI/VFP/版本门禁 |
| **D2 只过构建/静态检查** | 编译 + `nbrules`/`nbabi` 等 | 大部分 SDK、工具、示例 |
| **D3 没验证** | 只是写出来了 | 文档、脚本 |

## 二、按风险排序

### A. 高风险：每次启动都在跑

| 文件 | 内容 | 验证 |
|---|---|---|
| `toolchain/sdk/src/nbapp/nbapp.c` | 启动、arena、输入环、退出协议 | D1 + D0 间接 |
| `toolchain/sdk/src/nbapp/nbapp_lib.c` | 模块装载：版本、重定位、缓存刷新 | D1 |
| `toolchain/sdk/src/nbapp/nbapp_arena.c` | 分配器 | D1（宿主 ASan 200k 次） |
| `toolchain/sdk/src/nbapp/nbapp_libc.c` | 应用侧 libc | D2 |
| `toolchain/sdk/src/prime_hook.c` | 固件槽补丁与缓存维护 | D0 间接 |
| `toolchain/sdk/platform/prime_input.S` | 特权 memcpy、clean_range、ROM 调用 | D0 间接 |
| `toolchain/sdk/platform/nbapp.ld` | 应用链接脚本 | D1 |

### B. 中风险：判定逻辑（错了会让门禁说谎）

| 文件 | 内容 | 验证 |
|---|---|---|
| `toolchain/tools/nbverify.sh` | 全量门禁 | 32 项跑通 |
| `toolchain/tools/nbabi.py` | ABI ledger 校验（含 ELF 符号表核对顺序） | 故意重排能抓到 |
| `toolchain/tools/nblpack.py` | 模块打包 + ledger 检查 | 故意重排能拒绝 |
| `toolchain/tools/nbversion.py` | 版本一致性 | 自检 ok |
| `toolchain/tools/nbrules.sh` | 静态规则 R1–R5 | R4/R5 用故意破坏验证过 |
| `toolchain/tools/nbdeps.py` | 从模块头读依赖 | 产出被 `deps.txt` 使用 |
| `toolchain/tools/nb` | 工作区入口 | 子命令手工跑过 |
| `nb-pkg/nb_pkg/*.py` | 包管理器 | 12 个单测 + 手工部署 |
| `nb-pkg/tests/*.py` | 上述单测 | 12/12 通过 |

### C. 文档：**已由 LCD 人工审查**

文档已全部人工审阅，状态标在各文件头（`已人工审查`）。其中三类需要后续动作：

| 标记 | 文件 | 处理 |
|---|---|---|
| **待迁移** | `toolchain/GUIDE.md`、`toolchain/sdk/docs/{STYLE,hook_abi}.md` | 迁入 `docs` 仓库 |
| **待重写** | `toolchain/sdk/README.md`、`primeshim/NOTES-fidelity.md`、`nb-freetype/README.md` | 现有内容已过时，重写前不要当依据 |
| **未审查** | `nb-package-index/{PACKAGES,PACKAGES-DESIGN}.md`、`nb-package-index/resources/prime-sans/readme.md`、`toolchain/sdk/src/unifont/readme.md` | 待审 |

**代码未审查**：A、B 两节列出的所有源文件仍是 AI 生成、未人工审查的状态。
本轮只把文档过了一遍。

未动：`nb-code/README.md`（1637 行，编辑器手册）与 `nb-code/calc/main_notes.md`
（342 行）——属于另一个仓库，引用的是该项目自己的文件。

## 三、本轮新增或改动的全部文件

共 133 个：

| 文件 | 行数 |
|---|---|
| `nb-code/PRIME-NOTES.md` | 71 |
| `nb-freetype/Makefile` | 39 |
| `nb-freetype/README.md` | 116 |
| `nb-freetype/calc/nbfreetype_ftmodule.h` | 7 |
| `nb-freetype/demo/Makefile` | 10 |
| `nb-freetype/demo/nbfreetype.c` | 186 |
| `nb-freetype/include/nbfreetype.h` | 138 |
| `nb-freetype/src/nbfreetype.c` | 793 |
| `nb-lang/README.md` | 16 |
| `nb-lang/lua/Makefile` | 56 |
| `nb-lang/lua/bin/Makefile` | 8 |
| `nb-lang/lua/port/nblua_libc.c` | 437 |
| `nb-manager/README.md` | 177 |
| `nb-markdown/MIGRATION-NOTES.md` | 10 |
| `nb-markdown/Makefile` | 37 |
| `nb-markdown/Makefile.nbapp` | 15 |
| `nb-markdown/Makefile.nmd` | 118 |
| `nb-markdown/Makefile.nmdapp` | 37 |
| `nb-markdown/Makefile.probe` | 10 |
| `nb-markdown/README.md` | 69 |
| `nb-markdown/app/nb-markdown.c` | 729 |
| `nb-markdown/app/nbmd.c` | 720 |
| `nb-markdown/app/nmdprobe.c` | 65 |
| `nb-markdown/doc.md` | 45 |
| `nb-markdown/docs/EXAMPLES.md` | 72 |
| `nb-markdown/port/PORTING.md` | 97 |
| `nb-markdown/port/nmd_arena_libc.c` | 42 |
| `nb-markdown/port/nmd_ftshim.cpp` | 74 |
| `nb-markdown/port/nmd_host.h` | 109 |
| `nb-markdown/port/nmd_platform.cpp` | 679 |
| `nb-markdown/port/nmd_shaper.cpp` | 180 |
| `nb-markdown/port/nmd_softfp.cpp` | 135 |
| `nb-markdown/port/prime_upsilon_main.cpp` | 287 |
| `nb-package-index/PACKAGES-DESIGN.md` | 36 |
| `nb-package-index/PACKAGES.md` | 134 |
| `nb-package-index/README.md` | 55 |
| `nb-package-index/REPO_LAYOUT.md` | 34 |
| `nb-package-index/packages/apps/cube3d-1.0/payload/cube3d.hpappdir/icon.png` | 17 |
| `nb-package-index/packages/apps/cube3d-1.0/payload/cube3d.hpappdir/main.py` | 196 |
| `nb-package-index/packages/apps/graph-1.0/payload/graph.hpappdir/icon.png` | 21 |
| `nb-package-index/packages/apps/graph-1.0/payload/graph.hpappdir/main.py` | 196 |
| `nb-package-index/packages/apps/keymon-1.0/payload/keymon.hpappdir/icon.png` | 18 |
| `nb-package-index/packages/apps/keymon-1.0/payload/keymon.hpappdir/main.py` | 196 |
| `nb-package-index/packages/apps/nb-markdown-0.1/payload/nb-markdown.hpappdir/doc.md` | 45 |
| `nb-package-index/packages/apps/nb-markdown-0.1/payload/nb-markdown.hpappdir/icon.png` | 10 |
| `nb-package-index/packages/apps/nb-markdown-0.1/payload/nb-markdown.hpappdir/main.py` | 196 |
| `nb-package-index/packages/apps/paint-1.0/payload/paint.hpappdir/icon.png` | 21 |
| `nb-package-index/packages/apps/paint-1.0/payload/paint.hpappdir/main.py` | 196 |
| `nb-package-index/packages/apps/suika-1.0/payload/suika.hpappdir/icon.png` | 21 |
| `nb-package-index/packages/apps/suika-1.0/payload/suika.hpappdir/main.py` | 196 |
| `nb-package-index/resources/prime-sans/readme.md` | 47 |
| `nb-package-index/scripts/sync_examples.py` | 33 |
| `nb-package-index/src/README.md` | 19 |
| `nb-package-index/src/apps/cube3d/Makefile` | 12 |
| `nb-package-index/src/apps/cube3d/cube3d.c` | 301 |
| `nb-package-index/src/apps/cube3d/icon.png` | 17 |
| `nb-package-index/src/apps/fwfont/Makefile` | 3 |
| `nb-package-index/src/apps/fwfont/fwfont.c` | 48 |
| `nb-package-index/src/apps/graph/Makefile` | 6 |
| `nb-package-index/src/apps/graph/icon.png` | 21 |
| `nb-package-index/src/apps/keymon/Makefile` | 6 |
| `nb-package-index/src/apps/keymon/icon.png` | 18 |
| `nb-package-index/src/apps/markdown/Makefile` | 9 |
| `nb-package-index/src/apps/markdown/README.md` | 6 |
| `nb-package-index/src/apps/markdown/markdown.c` | 289 |
| `nb-package-index/src/apps/nbdash/Makefile` | 10 |
| `nb-package-index/src/apps/nbdash/nbdash.c` | 232 |
| `nb-package-index/src/apps/nbhello/Makefile` | 19 |
| `nb-package-index/src/apps/nbhello/nbhello.c` | 187 |
| `nb-package-index/src/apps/nbstress/Makefile` | 11 |
| `nb-package-index/src/apps/nbstress/nbstress.c` | 314 |
| `nb-package-index/src/apps/paint/Makefile` | 6 |
| `nb-package-index/src/apps/suika/Makefile` | 6 |
| `nb-pkg/README.md` | 128 |
| `nb-pkg/nb_pkg/artifacts.py` | 101 |
| `nb-pkg/nb_pkg/cli.py` | 234 |
| `nb-pkg/nb_pkg/device.py` | 244 |
| `nb-pkg/nb_pkg/diag.py` | 220 |
| `nb-pkg/nb_pkg/manifest.py` | 184 |
| `nb-pkg/nb_pkg/net.py` | 81 |
| `nb-pkg/tests/test_device.py` | 95 |
| `nb-pkg/tests/test_nbpkg.py` | 119 |
| `primeshim/NOTES-fidelity.md` | 74 |
| `primeshim/src/system_shim.c` | 1146 |
| `toolchain/GUIDE.md` | 418 |
| `toolchain/README.md` | 146 |
| `toolchain/UNAUDITED.md` | 202 |
| `toolchain/VERSIONS.md` | 135 |
| `toolchain/WORKSPACE.md` | 85 |
| `toolchain/abi/libmath.json` | 12 |
| `toolchain/abi/nb-freetype.json` | 18 |
| `toolchain/abi/nblua.json` | 13 |
| `toolchain/abi/nbui.json` | 17 |
| `toolchain/abi/nmd.json` | 9 |
| `toolchain/examples/input/input.c` | 58 |
| `toolchain/examples/modules/mini/Makefile` | 3 |
| `toolchain/examples/modules/mini/libmath.mk` | 21 |
| `toolchain/examples/modules/mini/shlibtest.c` | 111 |
| `toolchain/examples/modules/nbui/Makefile` | 12 |
| `toolchain/examples/modules/nbui/nbui.c` | 297 |
| `toolchain/examples/modules/nbui/nbui.h` | 99 |
| `toolchain/sdk/Makefile` | 18 |
| `toolchain/sdk/README.md` | 148 |
| `toolchain/sdk/docs/FIRMWARE-SERVICES.md` | 82 |
| `toolchain/sdk/docs/FIRMWARE-SIGNATURES.md` | 348 |
| `toolchain/sdk/docs/MODULE-ABI.md` | 153 |
| `toolchain/sdk/docs/PITFALLS.md` | 197 |
| `toolchain/sdk/docs/STYLE.md` | 49 |
| `toolchain/sdk/docs/SYSCALLS.md` | 30 |
| `toolchain/sdk/docs/VERSIONING.md` | 65 |
| `toolchain/sdk/docs/hook_abi.md` | 92 |
| `toolchain/sdk/include/nbapp.h` | 361 |
| `toolchain/sdk/src/hp_gfx.c` | 763 |
| `toolchain/sdk/src/hp_gui.c` | 300 |
| `toolchain/sdk/src/nbapp/nbapp.c` | 1149 |
| `toolchain/sdk/src/nbapp/nbapp_fwfont.c` | 207 |
| `toolchain/sdk/src/nbapp/nbapp_lib.c` | 357 |
| `toolchain/sdk/src/nbapp/nbapp_libc.c` | 139 |
| `toolchain/sdk/src/prime_hook.c` | 189 |
| `toolchain/sdk/src/unifont/readme.md` | 46 |
| `toolchain/sdk/test/host_test.c` | 185 |
| `toolchain/templates/module.mk` | 113 |
| `toolchain/templates/nbapp.mk` | 140 |
| `toolchain/tools/gen_stub.py` | 59 |
| `toolchain/tools/mknso.py` | 136 |
| `toolchain/tools/nbabi.py` | 307 |
| `toolchain/tools/nbdeps.py` | 53 |
| `toolchain/tools/nbdist.sh` | 43 |
| `toolchain/tools/nblpack.py` | 356 |
| `toolchain/tools/nbnew.py` | 86 |
| `toolchain/tools/nbrules.sh` | 44 |
| `toolchain/tools/nbverify.sh` | 251 |
| `toolchain/tools/nbversion.py` | 162 |

## 四、"验证过"不等于"审查过"

- `nb verify` 全绿：证明构建、装载、渲染、稳定性、ABI、VFP、版本一致性没有
  已知问题；不证明逻辑正确。
- 模拟器跑通：不证明真机行为（输入分发、时序、cache、NAND 速度未建模）。
- 真机跑通：只证明"这一条路径在这一版固件上没崩"。

## 五、建议审查顺序

1. `nbapp.c` 的**退出协议**（还原槽 → 等 inflight → 释放）——错了就是重启；
2. `nbapp_lib.c` 的版本检查与重定位；
3. `nb-pkg` 的 `device.deploy`（整目录替换、依赖补齐）；
4. 门禁脚本本身——门禁说谎比没有门禁更糟；
5. 文档。
