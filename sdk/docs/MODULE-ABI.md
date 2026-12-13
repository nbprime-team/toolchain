# 模块 ABI 与版本语义

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（LCD 已人工审查）**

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

`nb_lib_open()` 等价于 `NBL_VER(NBL_ABI_MAJOR, 0)`，即"任意 1.x"。

## 3. 入口表就是 ABI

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
| 全量验证 | 已构建模块仍与 ledger 一致，**且入口顺序用 ELF 符号表验证** | `nbverify` → `nbabi.py check toolchain/abi <modules>` |

为什么验证要看 ELF：容器里只有偏移，没有名字，**只比较数量是看不出重排的**
（排列有 n! 种，数量只有一个）。`nbabi.py check` 会用 `arm-none-eabi-nm`
取 ELF 里 `entries[i]` 的地址，与容器里第 i 个偏移比对——不等就是重排。
即使某次构建漏掉了 `--abi-ledger`，这一关仍然能抓住。

当前受管模块（`toolchain/abi/` 里各有一份 ledger）：`nb-freetype`、`nbui`、`nmd`、
`nblua`、`libmath`。

```bash
python3 toolchain/tools/nbabi.py check toolchain/abi nb-freetype/build/nb-freetype.nbl
python3 toolchain/tools/nbabi.py emit  nb-freetype/build/nb-freetype.nbl --names ...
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

装载器按顺序找（`nbapp_lib.c`）：

| 顺序 | 位置 | 用途 |
|---|---|---|
| 1 | **应用目录** | 私有库：只给这一个应用用，随应用一起装/删 |
| 2 | `C:\nblibs\` | 共享库：多个应用共用一份，**DATA 之外**，系统"清内存"不会删 |
| 3 | `\nblibs\` | 同上，不带盘符的写法 |

**应用默认不打包库**。构建时 `MODULES :=` 只用来生成 `deps.txt`（从模块头读出
名字与版本），打包时写成 `requires = <name>-<version>`，部署时自动补齐。要发
私有库时 `BUNDLE_MODULES=1`，模块拷进应用目录，装载器会先找到它。

后缀：应用映像 `.nbe`，模块 `.nbl`。`.nso` 是历史后缀，运行时两种都认，
新构建只产出 `.nbe`/`.nbl`。

## 8. 版本号怎么定

- 第一次发布：`1.0`。
- 只在末尾追加入口：`1.1`、`1.2`……调用方不需要改。
- 修改已有入口的语义/签名，或删除入口：`2.0`，并同步更新所有调用方的
  `NBL_VER(2, 0)`；旧应用会在装载时被具名拒绝，而不是跑进错误分支。
