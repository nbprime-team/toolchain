# 版本管理

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**

> 规范。实现：根目录 `VERSION`、`toolchain/tools/nbversion.py`、
> `nbverify` 的版本检查、各模块的 `toolchain/abi/*.json`。

## 1. 三个层次，不要混

| 层 | 在哪里 | 管什么 | 谁改 |
|---|---|---|---|
| **平台版本** | 根目录 `VERSION`（`X.Y.Z`） | 整个仓库"现在是什么状态" | 每次发布 |
| **ABI 版本** | `NBL_ABI_MAJOR/MINOR`（`nbapp.h`）、`toolchain/abi/<module>.json` | 二进制兼容性：能不能换库不换应用 | 改接口时 |
| **包版本** | `packages/<name>-<ver>/pkg.cfg` | 每个应用/载荷自己的版本 | 发新包时 |

三者**不是**同一个数字，也不要求同步。应用可以停在 `1.2`，而平台已经是 `0.7.0`。

## 2. 平台版本（`VERSION`）

语义版本，但判据是**对外契约**而不是代码量：

| 位 | 什么时候加 | 例子 |
|---|---|---|
| **MAJOR** | 已发布的 ABI 变了：应用必须重编，或模块必须重发 | 模块 major 从 1 → 2；`nb_main` 契约变化 |
| **MINOR** | 新增能力，旧应用照跑 | 新模块、新 SDK 函数、新包 |
| **PATCH** | 只修 bug / 改文档 / 改构建 | 修一个崩溃、补一条门禁 |

规则：

1. **`VERSION` 是发布判据，不是提交判据。** 一次提交可以不改它，`make dist` 前必须改。
2. 改 ABI 的提交**必须**同时改 `NBL_ABI_MAJOR/MINOR` 与对应模块的 ledger，
   并在同一个提交里抬平台 MAJOR。
3. `VERSION` 只能增加，不能回退。

## 3. ABI 版本

细则在 [`MODULE-ABI.md`](MODULE-ABI.md)。三条速记：

- **major 不同 → 装载器具名拒绝**（`NB_LIB_E_VERSION`），绝不"试着跑"。
- **minor 只增、只在末尾追加**；调用方要求 `minor >= 自己的`，旧应用因此能跑在新库上。
- **入口表顺序就是 ABI**，ledger + ELF 符号表双向校验。

宿主回调表（`nmd_host` 这类）自带 `abi` 字段，模块在入口处先检查再读字段。

## 4. 包版本

- 目录名与 `pkg.cfg` 的 `name/version` 必须一致：`<name>-<version>/`。
- **发布过的版本目录只增不改**；改动发新版本号。
- 包名一律 `nb-` 开头，见 `nb-package-index/PACKAGES.md`。
- 载荷哈希在 `hashes.txt`，`nb-pkg verify` 强制校验。

## 5. 工具链基线

`toolchain/VERSIONS.md` 固定交叉工具链的**精确版本与 sha256**，永不使用"最新版"。
任何"它能构建"的说法都必须指向那一份基线。

## 6. 检查

```bash
cat VERSION                                   # 当前平台版本
python3 toolchain/tools/nbversion.py          # 汇总：平台 + 各模块 ABI + 工具链基线
python3 toolchain/tools/nbversion.py --check  # 门禁：格式、单调性、与 ledger 一致性
```

`nbverify` 会调用 `--check`；`make dist` 把 `VERSION` 一起打进去。
