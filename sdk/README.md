# toolchain/sdk —— Prime 用户程序 SDK

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）**

工作区内 C 核心库的**唯一权威源**：应用、模块、TCC 运行时都引用本目录，不各自保留副本。
应用开发速查见 [`../GUIDE.md`](../GUIDE.md)；API 以 [`include/nbapp.h`](include/nbapp.h) 为准。

## 两个面

| 面 | 头 | 实现 | 适用 |
|---|---|---|---|
| **应用面 `nbapp`** | `include/nbapp.h` | `src/nbapp/` | 普通应用：实现 `nb_main()`，SDK 负责启动、arena、图形/输入、退出 |
| **底层面 `hp_*`** | `include/hp_*.h`、`prime.h`、`include/tcc/` | `src/hp_*.c`、`src/openlibm/`、`platform/` | 直接操作固件/写模块/TCC 运行时 |

应用只用 `nbapp`；`hp_*` 是它下面的实现层，也是 TCC 编译用户程序时的 C 库。

## 文件地图

| 位置 | 内容 |
|---|---|
| `include/nbapp.h` | 应用 API：屏幕、行打印、输入、时间、内存、文件、目录、模块、资源 |
| `include/nbapp_diag.h` | 诊断计数（heap 用量/峰值、arena、alloc fallbacks、leak） |
| `include/hp_*.h`、`include/prime.h` | `hp_*` 底层接口（绘图、字符串、数学、输入钩子、字体、固件 SVC） |
| `include/tcc/` | 仅供 TCC 自身编译的头，不要加入应用 `-I` |
| `src/nbapp/` | 运行时：启动/退出、arena、模块装载与生命周期、应用侧 libc、固件字体、目录 |
| `src/hp_*.c`、`src/openlibm/` | 底层实现（openlibm 经重命名提供 `hp_sin` 等） |
| `platform/` | `nbapp.ld`、`prime_dyn.ld`、`prime_input.S`、`hp_svc.s` 等链接/汇编层 |
| `docs/` | `MODULE-ABI.md`（模块入口与生命周期）、`VERSIONING.md`（版本规则）、`PITFALLS.md`、`SYSCALLS.md`、`FIRMWARE-SERVICES.md`、`FIRMWARE-SIGNATURES.md`、`hook_abi.md`、`STYLE.md` |

应用 Makefile：

```make
SDK ?= <到 toolchain 的相对路径>
include $(SDK)/templates/nbapp.mk
```

## 模块（共享库）

- 应用只包含**精确 minor 的版本化头**（`include/<lib>/<M>.<m>/`），用
  `nb_open_lib(描述符)` / `nb_close_lib()` / 具名 wrapper；`nb_main` 返回时 SDK 逆序关闭
  `APP_SCOPED` 库，`RESIDENT` 库由 SDK 持有。
- 装载器：版本闸门、`R_ARM_ABS32` 重定位、`.bss` 清零、cache 刷新、入口表解析成绝对地址；
  设备目录 `C:\nblibs\<name>\<MAJ.MIN.PATCH>\` 与 `C:\nbres`，应用目录优先。
- 规则与界面：`docs/MODULE-ABI.md`；版本/升级语义：`docs/VERSIONING.md`；
  坑：`docs/PITFALLS.md`。

## 输入与事件

`get_event` 的固件服务不能在普通循环里轮询；SDK 用常驻块里的钩子接管事件，应用只调
`nb_key*()` / `nb_touch_*()`。写模块或直接用 `hp_*` 时需要自己装钩子：
`prime_hook_install()`（细节见 `docs/hook_abi.md`）。

## 约定

- `size_t` 由 `PRIME_SIZE_T_DEFINED` 单一 guard 定义；新增定义 `size_t` 的头必须沿用。
- 本目录是唯一权威源：改头/实现会影响所有应用与 TCC 运行时，改完跑 `nb verify`。
- 接口以头文件契约为准；行为约束写进 `docs/PITFALLS.md`，不写历史。
