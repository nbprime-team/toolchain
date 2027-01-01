# nbapp 开发指南

> ⚠️ **AI 生成 / 辅助创作：DeepSeek V4.1 Flash（未人工审查）**

HP Prime G1（ARM926EJ-S，无 MMU，ARMv5TEJ 软浮点）原生应用开发速查。
一个应用 = 一个 `nb_main()` 函数 + 三行 Makefile；装载器、入口、arena、图形/输入、
元数据、`main.py` 都由 SDK 提供。API 权威定义在
[`sdk/include/nbapp.h`](sdk/include/nbapp.h)，实现与细节在 `sdk/src/nbapp/`。

| 文档 | 内容 |
|---|---|
| 本文 | 写应用的速查清单 |
| [`sdk/README.md`](sdk/README.md) | SDK 分层与文件地图 |
| [`sdk/docs/MODULE-ABI.md`](sdk/docs/MODULE-ABI.md) | 模块入口表、生命周期句柄、版本闸门 |
| [`sdk/docs/VERSIONING.md`](sdk/docs/VERSIONING.md) | 平台 / ABI / 包版本规则 |
| [`sdk/docs/PITFALLS.md`](sdk/docs/PITFALLS.md) | 常见错误：症状 → 原因 → 规则 |
| [`sdk/docs/STYLE.md`](sdk/docs/STYLE.md) | 文档写法 |

## 快速开始

```bash
nb doctor                     # 环境自检（会真的编译一个项目）
toolchain/tools/nbnew.py myapp
cd myapp && make              # -> build/myapp.hpappdir/
make deploy CALC=<盘>/C/DATA  # 或把 .hpappdir 直接拷进 C:\DATA\
# 计算器：Apps -> myapp -> 回车
```

`nb` 是统一入口（`build / verify / rules / abi / version / emu / pkg / new / dist /
doctor / repos`）；`nb help` 列出全部动词。`make` 与 `nb` 做的事相同。

```c
#include <nbapp.h>

void nb_main(void)
{
    nb_print_clear();
    nb_print("hello");
    nb_fill(20, 60, 200, 60, NB_YELLOW);
    nb_delay(2000);            /* 两秒后自己退出 */
}
```

## 三条硬规则

1. **内存有上限**：应用只向固件要一次 arena（`ARENA=`，默认 48 KB），
   `malloc`/`calloc`/`realloc`/`free` 都落在 arena 上；帧缓冲 `nb_fb()`
   直接从固件堆要，不占 `ARENA`。
2. **没有操作系统**：没有线程、没有异常恢复。每个应用必须能自己退出——
   所有循环都要有 `if (nb_millis() > LIMIT) break;`。唯一例外是交互式阅读器
   （主循环在模块里，每帧轮询输入并能收到退出键）；新增例外要在应用 README 写明。
3. **只调用验证过签名/行为的服务**；不确定的固件服务不要用。

退出协议：`nb_main()` 返回后 SDK 按逆序关闭应用库、还原输入钩子、归还 arena /
帧缓冲，并自检 `nb_leak_bytes()`；退出码 `0` = 干净，`199` = 没还干净
（装载器打印 `[loader] <app> returned N`）。

## API 速查

完整声明、参数与返回值以 [`nbapp.h`](sdk/include/nbapp.h) 为准。

| 组 | 接口 |
|---|---|
| 生命周期 | `nb_main`（由你实现）、`nb_init`（可选）、`nb_quit` / `nb_should_quit`、`nb_set_exit_code` |
| 屏幕 320×240 | `nb_cls`、`nb_pixel`、`nb_fill` / `nb_frame`、`nb_line`、`nb_circle` / `nb_fill_circle`、`nb_text`、`nb_printf_at`、`nb_screen_w` / `nb_screen_h` |
| 行打印 | `nb_print`、`nb_printf`、`nb_print_at`、`nb_print_color`、`nb_print_clear` |
| 整帧 | `nb_fb`（失败返回 NULL）、`nb_present` |
| 固件字体 | `nb_fwfont_attach` / `nb_fwfont_attach_scan`、`nb_fwfont_ready` / `height` / `width`、`nb_text_fw` |
| 输入 | `nb_poll`、`nb_input_ok`、`nb_key`、`nb_key_count` / `nb_key_at`、`nb_key_up_count` / `nb_key_up_at`、`nb_wait_key` / `nb_wait_key_ms`、`nb_wait_esc` |
| 触摸 | `nb_touch_count`、`nb_touch_at`（需要 `HOOK := 1`） |
| 时间 | `nb_delay`、`nb_millis`、`nb_time_get` |
| 内存 | `nb_alloc` / `nb_free`，用量与峰值见 `nbapp_diag.h` |
| 文件/目录 | `nb_open`、`nb_read`、`nb_write`、`nb_seek`、`nb_size`、`nb_close`、`nb_file_remove`、`nb_file_rename`、`nb_dir_open` / `nb_dir_next` / `nb_dir_close` |
| 日志 | `nb_log` / `nb_logf`（写 `<应用目录>/log.txt`，`LOG := 1` 才开） |
| 模块 | `nb_open_lib`、`nb_close_lib`、`nb_lib_entry_checked`、`nb_lib_why`、`nb_lib_last_error`；底层 `nb_lib_open*` / `nb_lib_entry` / `nb_lib_close` |
| 资源 | `nb_res_path`、`nb_res_open` |
| 其它 | `nb_app_dir`、`nb_version`、`nb_flush_code`（写代码后刷 cache） |

颜色 `0xRRGGBB`（`NB_WHITE` 等见 `nbapp.h`）；键码 `NB_KEY_*`，`NB_KEY_NONE` 表示
本帧没有键，`NB_KEY_IS_EXIT(k)` 判退出键（Esc / ON）。

## 模块（共享库）

应用用**精确 minor 的版本化头**（`include/<lib>/<M>.<m>/`）和生命周期句柄，
不手写模块文件名、版本号或入口下标：

```c
#include <superchinese/1.0/superchinese.h>

nb_lib_ctx *lib = nb_open_lib(SC_LIB);      /* 打开 + 版本闸门 */
rc = sc_open(lib, dict, size);              /* 具名 wrapper */
n  = sc_query(lib, "nihao", out, 8);
sc_close(lib);
nb_close_lib(lib);                          /* 可省：nb_main 返回时 SDK 兜底 */
```

- `nb_open_lib()` 失败返回 0，原因用 `nb_lib_last_error()` 取；
- 每个具名 wrapper 先过 `nb_lib_entry_checked()`（ctx 有效且未关闭、入口在范围内），
  再按打开时解析好的绝对地址调用；`nb_close_lib()` 之后旧句柄立即失效；
- 生命周期：`NB_LIB_APP_SCOPED`（应用退出自动释放）/ `NB_LIB_RESIDENT`
  （常驻服务由 SDK 持有，应用关不掉，退出也不清理）；
- 设备目录：`C:\nblibs\<name>\<MAJ.MIN.PATCH>\`（资源在 `C:\nbres`），应用目录优先；
- 版本：`MAJ.MIN` 是 API（版本化头 + `toolchain/abi/<module>.json` 冻结），
  `PATCH` 是完全兼容修订。装载器优先选与 required 同 `MAJ.MIN` 的目录里 PATCH
  最高的，没有该族才回退到同 MAJ 更高 MIN（`0.x` 不回退）；major 不符/minor 太旧
  都具名拒绝。规则见 `sdk/docs/MODULE-ABI.md` 与 `VERSIONING.md`；
- 写模块：`templates/module.mk` + `toolchain/abi/<module>.json`，入口只追加；
  示例见 `toolchain/examples/modules/` 与 `nb-package-index/src/libs/`。

## 输入

- 触摸和完整按键事件需要 `HOOK := 1`（SDK 在退出时还原固件钩子）。
- 一帧的边界由 `nb_poll()` 或 `nb_delay()` 标记；循环末尾没有 `nb_delay()` 时
  每轮开头调一次 `nb_poll()`。一帧可能有多个键，用 `nb_key_count()` / `nb_key_at(i)`
  全部取走。
- 退出键用 `NB_KEY_IS_EXIT(k)`；`nb_key()` 无键返回 `NB_KEY_NONE`。
- 键码与事件结构见 `sdk/docs/hook_abi.md`。

## 构建选项与产物

```make
APP   := myapp
ARENA := 49152       # 应用 arena（字节）
HOOK  := 1           # 1 = 装事件钩子（触摸需要）
LOG   := 0           # 1 = nb_log 写文件（调试用）
MODULES := ...       # 可选：用来生成 deps.txt（运行时不需要）
EXTRA_CFLAGS := ...  # 头文件路径等
SDK   ?= <到 toolchain 的相对路径>
include $(SDK)/templates/nbapp.mk
```

产物 `build/myapp.hpappdir/`：`main.py`（装载器）、`myapp.nbe`（映像）、
`myapp.hpapp`、`myapp.hpappprgm`、`myapp.hpappnote`、`icon.png`。
`make deploy CALC=<盘>/C/DATA` 直接拷到设备。

## 调试与验证

| 手段 | 做法 |
|---|---|
| 屏幕 / 文件日志 | `nb_print*`；`LOG := 1` 后看 `<应用目录>/log.txt` |
| 真机模拟器 | `primeshim/nbrun.py --app myapp`（部署目录在 `primeshim/runtime/prime_data/C/DATA/`） |
| 退出是否干净 | 装载器打印 `[loader] myapp returned 0`；`199` = 内存未还净 |
| 构建门禁 | `nb build`、`nb verify`、`nb rules`、`nb abi`、`nb version --check`、`nb pkg-check` |
| 模拟器边界 | 装载/重定位/堆/错误路径可信；输入、时序、缓存一致性以真机为准（见 `primeshim/NOTES-fidelity.md`） |

## 已知边界

- 无 MMU、无线程、无异常恢复；一个死循环只能复位。
- 无 libc 浮点格式化（`%f` 不支持）；无字符串输入 API（用 `nb_key*` 自己拼）。
- 模块不能直接 `nb_alloc`（那是应用侧符号）：内存由宿主回调/arena 提供。
- 中文全字库（`PrimeSansFull.ttf` 4.6 MB）装不进单块 arena；按需读字体见
  `nb-freetype`（`nbfreetype_open_file`）。
- 写机器码后必须 `nb_flush_code()`；其余陷阱见 `sdk/docs/PITFALLS.md`。

## 上机前自查

- [ ] 每个 `for(;;)` 都有 `if (nb_millis() > LIMIT) break;`
- [ ] `nb_key()` 判断用 `!= NB_KEY_NONE`，退出键用 `NB_KEY_IS_EXIT(k)`
- [ ] `nb_fb()`、`nb_open()`、`nb_open_lib()` 的返回值都判了失败
- [ ] 失败路径也会退出（不会把机器留在钩子状态）
- [ ] 模块用版本化头 + `nb_open_lib()`，用完 `nb_close_lib()`（或依赖退出兜底）
