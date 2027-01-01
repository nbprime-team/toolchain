# 版本管理

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（已人工审查）**

> 规范。实现：根目录 `VERSION`、`toolchain/tools/nbversion.py`、
> `nbverify` 的版本检查、各模块的 `toolchain/abi/*.json`。

## 1. 三个层次，不要混

| 层 | 在哪里 | 管什么 | 谁改 |
|---|---|---|---|
| **平台版本** | 根目录 `VERSION`（`X.Y.Z`） | 整个仓库"现在是什么状态" | 每次发布 |
| **ABI 版本** | `NBL_ABI_MAJOR/MINOR`（`nbapp.h`）、`toolchain/abi/<module>.json` | 二进制兼容性：能不能换库不换应用 | 改接口时 |
| **包版本** | `packages/<kind>/<name>/<ver>/pkg.cfg` | 每个应用/载荷自己的版本，`MAJ.MIN.PATCH` | 发新包时 |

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
- **minor 只增、只在末尾追加**；装载器优先选调用方要求的那个 `MAJ.MIN` 族
  （PATCH 取最高），没有该族才回退到同 major 更高的 MIN（部署时
  `--allow-minor` 显式放行的结果）；**major 不同直接拒绝**。
- **入口表顺序就是 ABI**，ledger + ELF 符号表双向校验。

宿主回调表（`nmd_host` 这类）自带 `abi` 字段，模块在入口处先检查再读字段。

## 4. 包版本（`MAJ.MIN.PATCH`）

- 目录名与 `pkg.cfg` 的 `version` 必须一致：`packages/<kind>/<name>/<MAJ.MIN.PATCH>/`。
- **`MAJ.MIN` 是 API 版本**：冻结在精确 minor 的版本化头文件
  `include/<lib>/<M>.<m>/` 与 `toolchain/abi/<module>.json`；入口只追加。
- **`PATCH` 是完全兼容的包修订**（bugfix、体积优化、哈希更新，不改入口、不改
  语义）；默认取同 `MAJ.MIN` 最高的 PATCH。
- `MIN` 是 API 不变但可能超资源阈值/行为风险 → `deploy --allow-minor` 显式放行；
  `MAJ` 是 API 破坏 → 永不跨越。每个 `MAJ.MIN` 一份资源阈值：PATCH 不超阈值，
  超阈值但 API 不变升 MIN，改 API 升 MAJ。
- **发布过的版本不可变**；修复发新 PATCH/MIN/MAJ，用 git tag 追溯。
- 设备上默认**多版本共存**、不自动删旧；`deploy --prune` 才清同 `MAJ.MIN`
  更旧的 PATCH，不同 `MAJ.MIN` 永不动。
- 包名一律 `nb-` 开头，见 `nb-package-index/PACKAGES.md`。
- 载荷哈希在 `hashes.txt`，`nb-pkg verify` 强制校验；远端包（`payload_url`）
  的 `hashes.txt` 只来自它自己的 release 资产，`hash --write` 不会覆盖它。

## 5. 工具链基线

`toolchain/VERSIONS.md` 固定交叉工具链的**精确版本与 sha256**，永不使用"最新版"。
任何"它能构建"的说法都必须指向那一份基线。

## 6. 检查

```bash
cat VERSION                                   # 当前平台版本
nb version          # 汇总：平台 + 各模块 ABI + 工具链基线
nb version --check  # 门禁：格式、单调性、与 ledger 一致性
```

`nbverify` 会调用 `--check`；`make dist` 把 `VERSION` 一起打进去。
