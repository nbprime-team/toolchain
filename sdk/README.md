# toolchain/sdk —— Prime 用户程序 SDK

> ⚠️ **DeepSeek V4.1 Flash AI 生成 / 辅助创作（已人工审查，待重写）**

工作区内的**唯一权威源**：应用、模块、移植项目都引用本目录，不各自保留副本。

## 1. 两个面

SDK 对外有两个面，按"你写的是什么"选：

| 面 | 头 | 运行时 | 适用 |
|---|---|---|---|
| **应用面 `nbapp`** | `include/nbapp.h` | `src/nbapp/` | 普通应用。实现 `nb_main()`，SDK 负责启动、arena、输入、退出 |
| **底层面 `hp_*`** | `include/hp_*.h`、`prime.h` | `src/hp_*.c` | 需要直接操作固件的地方（TCC 运行时、旧移植项目） |

应用**只用 `nbapp`**；`hp_*` 是它下面的实现层，也是 TCC 编译用户程序时的 C 库。
入口文档：[`GUIDE.md`](../GUIDE.md)。

### 应用面（`nbapp`）

| 文件 | 职责 |
|---|---|
| `include/nbapp.h` | 唯一 API：绘制、输入、内存、模块装载、文件、时间 |
| `src/nbapp/nbapp.c` | 启动 `nb_start`、arena、输入环、退出协议 |
| `src/nbapp/nbapp_arena.c` | 分配器（边界标签 + 首次适配 + 合并） |
| `src/nbapp/nbapp_lib.c` | 模块装载：版本检查、重定位、缓存刷新 |
| `src/nbapp/nbapp_libc.c` | 应用侧 libc（malloc/calloc/realloc/qsort/字符串） |
| `src/nbapp/nbapp_fwfont.c` | 固件 BDF 字体 |
| `platform/nbapp.ld` | 应用链接脚本 |
| `../templates/nbapp.mk` | 应用构建规则（相对本目录） |

### 底层面（`hp_*`）

| 层 | 目录 | 内容 |
|---|---|---|
| L0 契约层 | `include/` | `prime.h`、`stdbool.h`、`prime_hook.h`、`hp_*.h` |
| L0′ TCC 专用头 | `include/tcc/` | **仅供 TCC 自身编译**；不要加入应用 `-I` |
| L1 实现层 | `src/` | `hp_rt.c`、`hp_string.c`、`hp_math.c`、`hp_gfx.c`、`hp_input.c`、`prime_hook.c` 等 |
| L1 数学库 | `src/openlibm/` | openlibm（BSD），经 `-D` 重命名为 `hp_sin`/`hp_cos`/… |
| L2 平台层 | `platform/` | `prime_input.S`、`hp_svc.s`、`rt_svc.s`、`prime_dyn.ld` |
| 文档 | `docs/` | 模块 ABI、版本规则、常见错误、固件服务与签名、文档风格 |

应用 Makefile 引用方式（`nbapp` 面由 `../templates/nbapp.mk` 封装）：

```make
include $(SDK)/templates/nbapp.mk
```

## 2. 模块清单（抽象层次 → 状态）

| 模块 | 头（L0） | 实现（L1/L2） | 状态 |
|---|---|---|---|
| 基础运行时（输出/内存/字符串） | `prime.h` | `hp_rt.c` | ✅ 完整 |
| C 字符串扩展 | `hp_string.h` | `hp_string.c` | ✅ 完整 |
| 数学 | `hp_math.h` | `hp_math.c` + `src/openlibm/` | ✅ 完整 |
| 绘图 | `hp_gfx.h` | `hp_gfx.c` | ✅ 完整 |
| 输入 | `hp_input.h` | `hp_input.c` + `hp_input_svc.c` | ✅ 完整 |
| 输入钩子 | `prime_hook.h` | `prime_hook.c` | ✅ 完整 |
| 字体 | `hp_fonts.h` | `hp_fonts.c` + `hp_fonts_data.c` | ✅ 完整 |
| 控件（GUI） | `hp_gui.h` | `hp_gui.c` | ✅ 完整 |
| 图像（PNG） | `hp_image.h` | `hp_image.c` | ✅ 完整 |
| Q16.16 定点 | `hp_fixmath.h` | `hp_fixmath.c` | ✅ 完整 |
| 随机/噪声 | `hp_random.h` | `hp_random.c` | ✅ 完整 |
| 校验/编解码 | `hp_codec.h` | `hp_codec.c` | ✅ 完整 |
| 安全间接调用 | `hp_icall.h` | `hp_icall.c` | ✅ 完整 |
| 固件 SVC 封装 | `hp_sys.h` | `hp_sys.c` | ✅ 完整 |
| TCC 自身运行时 | `hp_libc.h`、`stdio.h`、`sys/*.h` | `hp_libc.c`、`hp_vsnprintf.c`、`platform/hp_svc.s` | ✅ 完整 |
| 软浮点/AEABI 辅助 | — | `rt_softfloat.c`（+ 由 `nb-lang/prime-tcc` 打包 libgcc 的 `_aeabi_*`） | ✅ 完整 |

## 3. 统一 ABI 约定

**`size_t` 单一契约**：`prime.h`、`hp_string.h`、`hp_sys.h`、`stdio.h` 共用同一组
guard，避免多个头同时包含时重复定义：

```c
#ifndef PRIME_SIZE_T_DEFINED
#define PRIME_SIZE_T_DEFINED
#define SIZE_T_DEFINED
#if defined(__SIZE_TYPE__)
typedef __SIZE_TYPE__ size_t;
#else
typedef unsigned int size_t;
#endif
#endif
```

新增任何定义 `size_t` 的头，都必须使用同一 guard。

## 4. 依赖的外部符号（须由 L2 或应用提供）

| 符号 | 提供者 |
|---|---|
| `prime_sys_get_lcd` / `prime_sys_sleep` / `prime_sys_get_event` | `platform/prime_input.S` |
| `prime_privileged_memcpy` | `platform/prime_input.S` |
| `hp_svc_*`（固件堆、fopen 等） | `platform/rt_svc.s` |
| `prime_hook_install` / `prime_hook_remove` / `prime_hook_active` | `src/prime_hook.c` |

## 5. 取事件

`prime_sys_get_event` 走 **SVC #0x1003f**，**不能在普通循环里轮询**——原生固件下
它只在事件分发路径中有效（直接轮询会卡死）。做法：用 `prime_hook_install()` 把
固件入口 `0x307FBFA0` 换成指向你回调的 trampoline，**回调内自行调用
`prime_sys_get_event()`**。

用 `nbapp` 时这一步由 SDK 完成，应用只需要 `nb_key()` / `nb_touch_*()`。

> SDK 的钩子住在**常驻块**里（`src/nbapp/nb_relay.c` 编译成位置无关 blob，
> 拷进固件堆的块，永不释放）：槽指向常驻块的 trampoline，退出不还原槽，
> 下一会话从槽反查回来复用。所以退出时应用映像/arena 可以照常释放。

```c
#include "prime_hook.h"

static void on_event(void *event) {
    prime_sys_get_event(event);       /* 取事件（SVC #0x1003f） */
    ...解析事件...
}

prime_hook_install(on_event);
while (!quit) { render(); prime_sys_sleep(20); }
prime_hook_remove();                  /* 退出前还原固件原始代码 */
```

细节见 [`docs/hook_abi.md`](docs/hook_abi.md)。`nb-package-index/src/apps/` 下的
应用（`suika`、`cube3d`、`paint`、`graph`、`keymon`）都按此方式使用。

## 6. 复核命令

```bash
# 逐头核对"声明但无实现"（应为空）
cd toolchain/sdk
python3 - <<'EOF'
import re, glob, os
def syms(t): return set(re.findall(r'\b(hp_[a-z0-9_]+)\s*\(', t))
src = ''.join(open(c, encoding='utf-8').read() for c in glob.glob('src/*.c'))
defined = syms(src)
for h in sorted(glob.glob('include/hp_*.h')):
    miss = sorted(syms(open(h, encoding='utf-8').read()) - defined)
    if miss: print(os.path.basename(h), len(miss), ','.join(miss))
EOF
# 说明：hp_math.h 的超越函数由 src/openlibm/ 在编译期重命名后提供（见 nb-lang/prime-tcc/Makefile 的 OLM_RENAMES）
```

## 7. 维护约定

1. 本目录是 C 核心库的**唯一权威源**，改动会影响 `nb-lang/prime-tcc` 与全部应用；
   `prime-tcc` **不保留副本**，其 `Makefile` 直接引用本目录；构建 `.hpappdir` 时由
   `make deploy` 把头文件与产物拷入部署目录。
2. 补实现时**以头文件契约为准**，并同步更新本文件。
3. 契约与 ABI 约定见 [`../../nb-lang/prime-tcc/API_ABI_CONTRACT.md`](../../nb-lang/prime-tcc/API_ABI_CONTRACT.md)。
4. 分层调整（新增/移动文件）后，同步 `toolchain/templates/app.mk`、
   `../templates/nbapp.mk` 与 `nb-lang/prime-tcc/Makefile` 的路径。
