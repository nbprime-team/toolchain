# 工作区结构

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**

> `nbprime-team` 是 **GitHub 组织**，不是一个仓库。工作区**也不是仓库**：
> 它只是一个约定——各仓库 clone 在同一层目录下，入口是 `toolchain/tools/nb`。

## 一、为什么没有"工作区仓库"

工作区级的东西（`nb` 入口、`VERSION`、`repos.txt`、地图）必须有个仓库才能
版本化。与其造一个只放转发器的元仓库，不如放进**本来就必然存在的**仓库。

`toolchain` 是唯一一个所有开发路径都必须 clone 的仓库（编译器、SDK、构建门禁
都在里面），所以入口归它：

| 东西 | 位置 | 理由 |
|---|---|---|
| `nb`（统一入口） | `toolchain/tools/nb` | 纯转发，属于工具 |
| `VERSION`（平台版本） | `toolchain/VERSION` | 平台版本就是"这套 SDK 的版本" |
| `repos.txt`（组件清单） | `toolchain/repos.txt` | 读它的 `nb repos` 就在 toolchain 里 |
| 跨仓库构建 | `nb build` / `nb verify` | 顶层不需要单独一份 Makefile |

组织的说明（仓库地图）放在 `.github`（人类所有）。

## 二、组件

```
<workspace>/                  ← 只是一个目录，没有 .git
├── toolchain/                ★ 入口：编译器、SDK、构建模板、构建门禁、nb
├── primeshim/                真固件模拟器（含 nbrun.py）
├── nb-pkg/                   包管理器（可单独 clone 使用）
├── nb-package-index/         分发的包 + 小应用源码
├── nb-freetype/              FreeType 渲染器模块
├── nb-lang/                  Lua/TCC 收拢点（含 prime-lua/、prime-tcc/）
├── nb-markdown/              nmarkdown 引擎移植
├── nb-code/                  代码编辑器
├── nb-manager/               文件管理器
├── docs/                     人类所有，AI 只读
├── .github/                  组织 profile，AI 只读
└── legacy/                   只读归档
```

`nbl/` 已解散：`module.mk`/`module.ld` 进 `toolchain/templates/`，ABI ledger 进
`toolchain/abi/`，`nbui`/`mini` 成为 `toolchain/examples/modules/` 下的范例。

## 三、日常用法

```bash
# 建议在 shell 里加一个别名，避免每次都打全路径
alias nb="$PWD/toolchain/tools/nb"

nb build            # 构建模块 + 应用
nb verify           # 宿主自检 + 静态规则 + 构建 + 模拟器 + 稳定性
nb emu nb-markdown  # 在模拟器里跑一个已部署的应用
nb pkg verify nb-package-index
nb repos            # 按 repos.txt 自检各组件（存在/origin/干净）
```

## 四、新增组件

1. 在组织下建仓库，clone 到工作区同一层；
2. 在 `toolchain/repos.txt` 登记一行（目录、origin、默认分支、标志、职责）；
3. `nb repos` 应当 0 处不符。

顶层不再新增任何文件——有跨仓库的东西，就放进 `toolchain`。

## 五、首次推送

新仓库先在组织下建空仓库，再：

```bash
cd nb-freetype && git remote add origin https://github.com/nbprime-team/nb-freetype.git && git push -u origin main
cd ../nb-lang   && git remote add origin https://github.com/nbprime-team/nb-lang.git   && git push -u origin main
```

其余仓库已有 origin，各自把当前分支推到同名远端分支：

```bash
for d in toolchain primeshim nb-pkg nb-package-index nb-markdown nb-manager \
         nb-code legacy nb-lang/prime-tcc nb-lang/prime-lua; do
    ( cd "$d" && git push origin HEAD ) || echo "失败：$d"
done
```

`docs`、`.github` 人类所有，AI 不推送。
