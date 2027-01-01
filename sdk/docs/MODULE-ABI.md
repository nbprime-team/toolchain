# 模块 ABI 与版本语义

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（已人工审查）**

> 适用对象：所有通过 `nblpack.py` 打包、由 `nb_lib_open*()` 装载的 `.nbl` 模块。
> 本文是**规范**，不是说明。实现见 `toolchain/tools/nblpack.py`、
> `toolchain/tools/nbabi.py`、`toolchain/sdk/src/nbapp/nbapp_lib.c`。

## 1. 容器头（唯一事实）

```
+0   u32 magic        'NBL2'
+4   u32 api_version  (major << 16) | minor      ← 本模块**提供**的版本
+8   u32 code_size
+12  u32 bss_off
+16  u32 bss_size
+20  u32 reloc_count
+24  u32 n_funcs
+28  u32 func[n_funcs]       入口偏移，**按索引调用**
...  u32 reloc[reloc_count]
...  code[code_size]
```

`NBL1`（40 字节头、4 个固定入口、零重定位）是遗留格式，只为
`toolchain/examples/modules/mini` 的样板继续支持。新模块一律 NBL2。

## 2. 三条版本规则

| 规则 | 含义 | 谁执行 |
|---|---|---|
| **major 不同 → 拒绝** | 已有入口的语义变了或消失了。装载器返回 `NB_LIB_E_VERSION`，**绝不尝试运行** | `nb_lib_open_req()` |
| **minor 只增不改，且只允许在末尾追加** | 老应用能在新库上继续跑 | 构建期（`nblpack --abi-ledger`） |
| **build 不参与比较** | 自由字段，仅用于溯源 | — |

调用方用自己**编写时**的版本打开：

```c
int rc = nb_lib_open_req(&lib, "nb-freetype.nbl", NBL_VER(1, 2));
/* 模块是 1.3 → 通过；1.1 → NB_LIB_E_MINOR；2.x → NB_LIB_E_VERSION */
```

`nb_lib_open()` 等价于 `NBL_VER(NBL_ABI_MAJOR, 0)`。

**设备上选哪个目录**（`sdk/src/nbapp/nbapp_lib.c` 的 `pick_version`）：

1. 优先选**与 required 相同的 `MAJ.MIN`** 的版本目录，其中 `PATCH` 取最高
   （PATCH 是完全兼容修订，自动取最高）；
2. 没有该 `MAJ.MIN` 时才回退到同 `MAJ` 里更高的 `MIN`（这是部署时
   `deploy --allow-minor` 显式放行的结果）；`0.x` 的 MIN 是破坏性的，**不回退**；
3. `MAJ` 永远不跨越；
4. 两段目录名（`1.4`）按 `PATCH=0` 识别，老设备目录仍可用。

资源查找（`nb_res_path`）用同一条规则。于是「MIN 要显式放行、PATCH 自动
取最高」在部署和装载两侧是同一个语义。

**包版本用三段 `MAJ.MIN.PATCH`（见 `nb-pkg/README.md` 与 `nb-package-index/LICENSE-POLICY.md`）**：
`MAJ.MIN` 是上面的 ABI 版本；PATCH 是包修订（完全兼容的 bugfix/体积优化/哈希更新），
不进入 `NBL_VER`。包管理器默认自动取同 `MAJ.MIN` 的最高 PATCH；
更高 MIN 需 `deploy --allow-minor` 显式放行；MAJ 永不跨越。

## 3. 入口表就是 ABI

应用层通过版本化头（`include/<lib>/<M>.<m>/`）里的具名 wrapper 调入口；wrapper 用
`nb_lib_entry_checked()` 校验生命周期句柄，`nb_lib_entry()` 是底层接口。
`nb_open_lib()` / `nb_close_lib()` 管理 lib 的生命周期（见 `nbapp.h`）。

入口**按索引**调用：`nb_lib_entry(lib, i)`。因此：

- 重排 `ENTRIES :=` 是 ABI 破坏——所有调用方仍在调同一个索引，落进另一个函数，
  参数个数还对得上，于是表现为"偶发崩溃、只在某个二进制上复现"；
- 删除入口是 ABI 破坏——调用方读到表外。

这两种情况**构建期拒绝**，不是警告。ledger 存在 `toolchain/abi/<module>.json`：

```bash
# 首次：写入（模块第一次构建时自动 seed）
python3 toolchain/tools/nblpack.py build/x.elf build/x.nbl \
        --version 0x10000 --entries a,b,c --abi-ledger toolchain/abi

# 破坏时（示意）
nblpack: REFUSING: nbui breaks its ABI ledger (toolchain/abi/nbui.json)
    entry 2 nbui_begin -> nbui_panel
    the entry table is called by INDEX; see toolchain/sdk/docs/MODULE-ABI.md
```

追加入口时必须同时抬 minor（`--version 0x10001`），否则同样拒绝。
确实要破坏时用 `--abi-allow-break`，并同步修改所有调用方。

## 4. 检查与门禁

| 时机 | 检查 | 命令 |
|---|---|---|
| 构建 | 入口顺序/数量/版本 vs ledger | `nblpack.py --abi-ledger`（`toolchain/templates/module.mk` 默认开启） |
| 全量验证 | 已构建模块仍与 ledger 一致，**且入口顺序用 ELF 符号表验证** | `nb abi`（`nb verify` 里也会跑） |

为什么验证要看 ELF：容器里只有偏移，没有名字，**只比较数量是看不出重排的**
（排列有 n! 种，数量只有一个）。`nb abi` 会用 `arm-none-eabi-nm`
取 ELF 里 `entries[i]` 的地址，与容器里第 i 个偏移比对——不等就是重排。
即使某次构建漏掉了 `--abi-ledger`，这一关仍然能抓住。

当前受管模块（`toolchain/abi/` 里各有一份 ledger）：`nb-freetype`、`nbui`、`nmd`、
`nblua`、`libmath`。

```bash
nb abi              # 检查所有已构建模块与 ledger 是否一致
nb version --check  # 版本一致性
```

## 5. 库的划分

| 层 | 模块 | 职责 | 依赖 |
|---|---|---|---|
| 运行期 | （无） | 运行时在 SDK 里，静态链进应用，见 `toolchain/sdk/docs/MODULE-ABI.md` | — |
| 渲染 | `nb-freetype` | 字形栅格化、抗锯齿缓存 | 无（自带 FreeType） |
| 控件 | `nbui` | 面板/按钮/表格，**不含 FreeType**，文字经宿主表 | 宿主提供文字绘制 |
| 应用引擎 | `nmd` | Markdown 解析/排版/绘制 | 自带字体包 |
| 语言运行时 | `nblua` | Lua 5.4.7 解释器（模块形态） | 无 |

**新增库的准入条件**（四条同时满足才允许做成共享模块）：

1. 被**两个以上**应用使用，或体积大到重复装载不划算；
2. 能接受"按索引调用 + 无符号表"的约束；
3. 有明确的所有者仓库，且**只在该仓库构建**；
4. 有 ledger 条目，并纳入 `nbverify`。

不满足第 1 条的，直接静态链进应用——共享库的代价（装载、重定位、缓存刷新、
ABI 维护）只在大到能摊薄时才值得。

## 6. 宿主表（回调结构体）的版本

模块与应用之间的回调表（如 `nmd_host`）是**双向**契约，容器头的
`api_version` 只描述"模块提供什么"，描述不了"应用提供了什么"。所以这张表
**自带版本号，并且是第一个字段**：

```c
typedef struct nmd_host {
    unsigned abi;                 /* 必须是 NMD_HOST_ABI */
    int  (*poll_event)(void);
    ...
} nmd_host;
```

模块在入口处**读任何字段之前**检查：

```c
if (host->abi < NMD_HOST_ABI) return NMD_E_ABI;   /* 具名拒绝，不越界读 */
```

规则：只在末尾追加字段时把 `NMD_HOST_ABI` +1（旧应用会得到 `NMD_E_ABI`，
提示"应用需要更新"）；改语义或删字段时同时抬模块 major。

## 7. 模块放哪里

装载器按顺序找（`nbapp_lib.c`），每个位置都是 `<name>/<version>/<name>.nbl`：

| 顺序 | 位置 | 用途 |
|---|---|---|
| 1 | **应用目录** `<name>/<version>/` | 私有库：只给这一个应用用，随应用一起装/删 |
| 2 | `C:\nblibs\<name>\<version>\` | 共享库：多个应用共用一份，**DATA 之外**，系统"清内存"不会删 |
| 3 | `\nblibs\<name>\<version>\` | 同上，不带盘符的写法 |

**版本是模糊匹配**：调用方写 `NBL_VER(major, minor)`，装载器读
`<name>/versions`（部署工具写的一行一个版本），在同 major、minor ≥ required
的已装版本里取最高的那个。没有 `versions` 文件时退回旧布局（扁平的
`C:\nblibs\<name>.nbl` 或应用目录里的 `<name>.nbl`），所以旧安装不会失效。
模块头里的 `api_version` 仍要过第 4 节的版本检查：目录名只是声明。

**库的私有资源**与库同目录：`<name>/<version>/` 下，模块用宿主给的应用目录
拼相对路径读取。资源（`C:\nbres\`）走同一形状，见第 9 节。

**应用默认不打包库**。构建时 `MODULES :=` 只用来生成 `deps.txt`（从模块头读出
名字与版本），打包时写成 `requires = <name>-<version>`，部署时自动补齐。要发
私有库时 `BUNDLE_MODULES=1`，模块拷进应用目录，装载器会先找到它。

后缀：应用映像 `.nbe`，模块 `.nbl`（装载器也识别 `.nso`），
新构建只产出 `.nbe`/`.nbl`。

## 8. 版本号怎么定

- 第一次发布：`1.0`。
- 只在末尾追加入口：`1.1`、`1.2`……调用方不需要改。
- 修改已有入口的语义/签名，或删除入口：`2.0`，并同步更新所有调用方的
  `NBL_VER(2, 0)`；旧应用会在装载时被具名拒绝，而不是跑进错误分支。

## 9. 资源

共享资源包（`kind = res`）部署到 `C:\nbres\<name>\<version>\`，格式保持原生
（TTF/BDF/PNG…），由读它的库按内容嗅探。API：

```c
nb_res_path("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf", buf, sizeof buf);
nb_res_open("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf", "rb");
```

查找顺序：应用目录下的 `<name>/<version>/`（私有）→ `C:\nbres\`（共享），
版本匹配规则与模块相同（读 `<name>/versions`）。资源包里放什么、怎么打包见
`nb-package-index/PACKAGES.md`。

## 10. 内存归属

**一个进程一份 arena，映像只借不拥有。**

- arena 由最外层应用在 boot 记录里给出大小（`ARENA :=`），第一次 `nb_alloc()`
  时向固件要一块连续内存，退出时整块归还；
- `.nbl` 模块不创建自己的 arena：它通过宿主表里的 `alloc/free/realloc/alloc_size`
  使用调用方的 arena，返回时按需释放；泄漏由 `nb_leak_bytes()` 检查（非 0 则
  退出码 199）；
- `.nbe` 是进程，不是库：**不要用 `.nbe` 调 `.nbe`**。需要复用功能时把它做成
  `.nbl`。这样可以保证任何时候只有一份 arena，不需要分块、预算或 mark/release；
- 分配器就是 `nbapp_arena.c`：单块、边界标签、首次适配、合并（约 200 行，
  8 字节对齐）。它没有全局状态，可移植，宿主侧有 ASan/UBSan 自检；
- 固件堆只在 arena 给不出时作最后兜底（`nb_alloc_fallbacks()` 计数），退出时
  逐块归还；正常应用应当为 0。
