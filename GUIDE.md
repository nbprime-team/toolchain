# nbapp 开发指南

> HP Prime G1（ARM926EJ-S，无 MMU，ARMv5TEJ 软浮点）上的原生应用开发。
> 一个应用 = **一个 `nb_main()` 函数 + 三行 Makefile**。装载器、入口点、堆、
> 图形/输入初始化、元数据、`main.py` 全部由 SDK 负责。
>
> 这份文档是入口。深一点的笔记在 `toolchain/sdk/NOTES-*.md`。
> **状态：beta。** 边界和已知缺口见 §9，别跳过。

---

## 0. 一条命令

```bash
./nb              # 全部动作的入口（build / verify / rules / abi / version / emu / pkg / new / dist）
./nb help
```

下面出现的 `make ...` 都等价，`./nb` 只是把常用动作收成动词。

## 1. 五分钟上手

```bash
# 0) 环境自检（会真的生成并编译一个项目，不只是检查文件存在）
toolchain/tools/nbdoctor.sh

# 1) 新建
toolchain/tools/nbnew.py myapp          # 生成 myapp/{myapp.c, Makefile}

# 2) 编译
cd myapp && make                        # -> build/myapp.hpappdir/

# 3) 上机
make deploy CALC=/mnt/f/.../C/DATA      # 或者直接把 .hpappdir 拖进去
#    计算器：Apps -> myapp -> 回车
```

生成的项目**默认不装钩子、不碰固件、自己三秒后退出**——第一次上机不可能把机器
搞到需要重启。想用键盘，Makefile 里把 `HOOK := 0` 改成 `1` 或改用轮询（见 §5）。

## 2. 你的第一个应用

```c
#include <nbapp.h>

void nb_main(void)
{
    nb_print_clear();
    nb_print("hello");
    nb_printf("heap: %u bytes", nb_heap_size());

    nb_fill(20, 60, 200, 60, NB_YELLOW);
    nb_frame(20, 60, 200, 60, NB_BLACK);

    nb_delay(2000);            /* 两秒后自己退出 */
}
```

`make` 后产物约 14 KB，其中 ~13 KB 是 SDK，你的代码通常几百字节。

## 3. 三条硬规则

| # | 规则 | 为什么 |
|---|---|---|
| 1 | **没有 GC，内存有上限**：`malloc` 来自启动时一次性切出的 arena（默认 48 KB，`ARENA=` 可调）。`malloc`/`free` 已经接到 arena 上了 | 固件的堆会泄漏，我们只向它要一次 |
| 2 | **没有操作系统**：没有线程、没有异常恢复。**每个应用必须能自己退出** | 无 MMU，一个死循环就要人去按复位 |
| 3 | **SDK 不调用没验证过签名的服务** | 拿名字当签名用过一次，把真机打重启过 |

推论：任何循环里都要有 `if (nb_millis() > LIMIT) break;`。示例程序全部带自我超时
（`keys` 20 秒、`rects` 180 帧、`hello` 4 秒）。

**唯一的例外是交互式阅读器**（`nmdapp`）：它的主循环在模块里，每帧轮询输入并
响应退出键，**加自超时会打断正常阅读**。这类应用的退出保证来自"输入通道可用 +
退出键被当作普通按键送到应用"，而不是时间上限。要新增同类例外，必须同时满足：
① 循环每轮都轮询输入；② 退出键能被送达；③ 在应用 README 里写明这一点。

### 3.0 启动时间花在哪（2026-12 实测）

装载一个模块的启动成本按大小排：

| 项 | 量级 | 说明 |
|---|---|---|
| **重定位表的读取方式** | **决定性的** | 以前每条 4 字节读一次，2614 条重定位 = 2614 次 SVC 进固件文件层。改成 256 条一批（1 KB 栈缓冲）后，模拟器里"启动到首帧"从 **6.0 s 降到 1.35 s** |
| 模块本体的读取 | 与模块大小成正比 | 884 KB 一次 `nb_read`，受 NAND 读速限制；小模块（175 KB）快 5 倍 |
| 缓存维护 | 每 32 字节一次 ROM 调用 | 884 KB ≈ 2.7 万次 `clean_line` |
| 引擎自身的初始化 | 固定 | 字体面解析、文本系统、首屏排版与绘制 |

教训：**先用"有没有成千上万次小 SVC"去查启动慢，而不是先怀疑 flash 慢。**
一次 4 字节的 `fread` 和一次 884 KB 的 `fread` 走的是同一条固件路径，前者的
固定开销被放大 2614 倍。

### 3.1 内存的归还协议（所有应用统一，2026-12 定稿）

真机上的内存只有两个池子：**固件堆**（所有人共用、会泄漏）和**我们的 arena**
（启动时从固件堆一次性切走，之后应用的所有 `malloc` 都从它出）。
标准做法只有一句话：**只切一块、只从它要、退出时整块还。**

```
启动   heap_take(ARENA)              ← 第一次 nb_alloc 时切走，只有这一次问固件
运行   nb_alloc / malloc / new       ← 全部落在 arena 里
       例外：帧缓冲（320x240x4）直接从固件堆要，因为它是"屏幕"，不是数据
退出   还原事件槽 → 等 inflight 归零
       → 还回退块 → 还 arena → 还帧缓冲
       → 自检：nb_leak_bytes() 必须为 0，否则退出码改成 199
```

四条约束，违反任何一条都会变成"每次启动漏一点"：

| 约束 | 为什么 | 怎么查 |
|---|---|---|
| **不许在 arena 之外分配** | 那块内存退出时没人还 | `nb_fw_live()` 应为 0（arena 满时的回退块） |
| **`ARENA` 只给需要的量** | 一次要 2 MB，固件堆就被挖出一个 2 MB 的洞；要 800 KB 只挖 800 KB | 诊断横幅的 `heap 已用/总量` |
| **退出必须走到归还那段** | 应用被强杀/卡死就没有归还 | `[loader] <app> returned N`：0 = 干净，199 = 没还干净 |
| **模块也不许自己向固件要** | 模块的 `new` 走宿主 arena，直接 `svc malloc` 的部分不会跟着还 | 模块里 `g_fw_svc_live` 应为 0（非 0 会报 `STAGE 46`） |

`nb_leak_bytes()` 在 `nb_main()` 返回后、真正归还**之前**算的是"还欠多少"，
归还之后必须归零；SDK 在归还后自己做这个断言，**不通过就把退出码改成 199**——
于是"漏没漏"在真机上是一条能看见的证据，不需要文件系统、不需要内存指示器。

两个可直接用的探针：

```c
nb_leak_bytes();            /* 还欠固件堆多少（退出前读，归还后应为 0） */
nb_fw_roundtrip(1572864);   /* 要一块→还回去→再要同样大：1 = 固件真的复用了 */
```

`nb_fw_roundtrip()` 是唯一能在真机上验证"固件到底有没有把大块收回去"的手段：
没有空闲内存查询服务，但**地址会说话**。

## 4. API 参考

### 生命周期

| 函数 | 说明 |
|---|---|
| `void nb_main(void)` | **你实现这个**。返回即退出 |
| `void nb_init(void)` | 可选：`nb_main` 之前跑一次（弱符号，定义即生效） |
| `void nb_quit(void)` / `int nb_should_quit(void)` | 请求退出 / 在长循环里检查 |

### 屏幕（320×240，颜色 `0xRRGGBB`）

| 函数 | 说明 |
|---|---|
| `nb_cls(c)` | 清屏 |
| `nb_pixel(x,y,c)` | 画点 |
| `nb_line(x0,y0,x1,y1,c)` | 直线 |
| `nb_fill(x,y,w,h,c)` / `nb_frame(...)` | 实心矩形 / 边框 |
| `nb_circle(cx,cy,r,c)` / `nb_fill_circle(...)` | 圆 |
| `nb_text(x,y,s,c)` | 文字，SDK 内置 5×8 点阵（无需资源文件） |
| `nb_fwfont_attach_scan()` | 挂上**固件自带**的 BDF 字体（就地解析，不拷贝不内嵌） |
| `nb_text_fw(x, y_baseline, s, c, scale)` | 用固件字体绘制；`scale` 为整数放大（1/2/3…）；找不到字体时自动回落 |
| `nb_fwfont_height()` / `nb_fwfont_width(s)` | 固件字体的高度 / 一串字的宽度 |
| `nb_printf_at(x,y,c,fmt,…)` | 定位格式化文字，支持 `%d %u %x %s %c` |
| `nb_screen_w()` / `nb_screen_h()` | 320 / 240 |

### 行打印（PPL 的 `PRINT` 那种）

| 函数 | 说明 |
|---|---|
| `nb_print(s)` | 打一行，光标下移；到底自动清屏 |
| `nb_printf(fmt,…)` | 同上，格式化 |
| `nb_print_clear()` / `nb_print_at(x,y)` / `nb_print_color(c)` | 清屏、移动光标、设颜色 |

### 整帧渲染（3D / 游戏）

| 函数 | 说明 |
|---|---|
| `nb_color *nb_fb()` | 320×240×4 字节帧缓冲；**失败返回 NULL**（arena 太小时） |
| `nb_present()` | 把整帧刷到屏幕 |

### 输入

| 函数 | 说明 |
|---|---|
| `int nb_key()` | 本帧新按下的键；无则 `NB_KEY_NONE`（**-1**） |
| `int nb_key_count()` / `int nb_key_at(i)` | 本帧一共几个键 / 第 i 个（一帧可能来多个键） |
| `nb_wait_key()` / `nb_wait_key_ms(ms)` / `nb_wait_esc()` | 阻塞等待 |
| `unsigned nb_key_mask()` | 固件原始按键字（32 位），用于标定 |
| `int nb_poll()` / `nb_input_ok()` / `nb_input_events()` | 每帧刷新 / 输入是否可用 / 回调计数 |
| `unsigned nb_input_dropped()` | 环满丢掉的事件数，应恒为 0 |
| `nb_touch_count()` / `nb_touch_at(i,&x,&y,&kind)` | 触摸点，**需要 `HOOK := 1`** |

> ⚠️ **`NB_KEY_ESC/LEFT/UP/RIGHT/DOWN/ENTER` 目前是 PROVISIONAL**。
> 它们是从一次"读错字段"的构建里量出来的。用 `keymon` 示例按几个键读原始码，
> 标定后再采信。`NB_KEY_NONE` 是唯一确定的常量。

### 时间

| 函数 | 说明 |
|---|---|
| `nb_delay(ms)` | 延时（真机单位待标定，见 §9） |
| `nb_millis()` | 应用启动以来的毫秒数（随 `nb_delay` 累加） |

### 内存

| 函数 | 说明 |
|---|---|
| `nb_alloc(n)` / `nb_free(p)` | 来自 arena；`malloc`/`free`/`calloc` 已接到这里 |
| `nb_heap_used()` / `nb_heap_size()` / `nb_heap_peak()` | 用量 / 预留量 / 峰值 |

### 文件

| 函数 | 说明 |
|---|---|
| `void *nb_open(name, mode)` | **裸文件名 = 应用目录里的文件**（SDK 自动加前缀）；也可写绝对路径；失败返回 NULL |
| `nb_read/nb_write/nb_seek/nb_size/nb_close` | 返回值都是**字节数**（不是"读了几次"） |
| `nb_log(s)` / `nb_logf(fmt,…)` | 写 `<应用目录>/log.txt`；**默认编译关闭**（`LOG := 1`），因为原生上下文写文件可能阻塞 |

### 其它

| 函数 | 说明 |
|---|---|
| `nb_app_dir()` | 应用目录的绝对路径 |
| `nb_version(&major,&minor)` | 运行时版本 |

## 5. 抗锯齿真字体（nb-freetype 模块）

内置 5×8 和固件 BDF 都够用，但界面要好看就要 **nb-freetype**：FreeType 2.14 裁剪版，
**以模块形式装载**（不链进应用），字体从**计算器自己的** `A:\programs\misc\armfir.dat`
里读——**不随应用分发任何字体数据**。

```bash
cp -r nb-freetype/demo myapp && cd myapp && make   # 唯一被真机验证过的模块用法
```

生成的代码就是四步（每一步都会**干净地失败**并回落到内置字体）：

```c
nb_lib_open_req(&lib, "nb-freetype.nbl", NBL_VER(1, 0)); /* 1 模块（按版本要求） */
face = read_face("A:\\programs\\misc\\armfir.dat", 0x3F220C, 102196); /* 2 字体 */
T.bind(&mem, 200*1024); h = T.open(face, len, 18, &err); /* 3 绑定自己的 arena */
T.draw(h, x, baseline, "Prime Sans", colour, &spec);     /* 4 画 */
```

| 数字 | 值 |
|---|---|
| nb-freetype.nbl | **175,236 B**（镜像 + 头/重定位），装载占 ~175 KB |
| 每个应用的 arena | **448 KB**（`ARENA := 458752`）＝ 模块 171 KB + 字体面 ~100 KB + 模块工作集 ~90 KB |
| 拉丁面 | Prime Sans Bold 102,196 B / Mono 44,220 B |
| 中文面 | `PrimeSansFull.ttf` 4.6 MB，**单块 arena 装不下（上限 8 MB，但固件堆给不出这么大一块）** |

模块查找顺序：**应用目录 → `C:\DATA\nblibs\`**。所以两种装法都行：每应用自带一份，
或者全局共享一份放在 `nblibs`（省 174 KB/应用，升级一处生效）。

**按版本打开**：`nb_lib_open_req(&lib, name, NBL_VER(major, minor))` 要求模块
至少是那个 minor；major 不符返回 `NB_LIB_E_VERSION`，minor 太旧返回
`NB_LIB_E_MINOR`，都是具名拒绝，不会跑进错的分支。`nb_lib_open()` 等价于
"任意 1.x"。规则见 [`sdk/docs/MODULE-ABI.md`](sdk/docs/MODULE-ABI.md)。

依赖关系示例：`nbui`（面板/按钮库）依赖 nb-freetype，`nbdash` 再依赖两者——
**同一个模块可以被多个依赖方共用**，`nbdash` 页脚就是一句话："two .nso files, one screen"。

### 上机验证步骤（三步，任何一步失败都能看出来）

1. **模块**：`build/myapp.hpappdir/` 里必须有 `nb-freetype.nbl`；漏了的话应用会显示
   `module MISSING` 并回落到内置字体（不会崩）。
2. **字体**：确保 `A:\programs\misc\armfir.dat` 存在（它就是固件自带的资源包）。
   缺失/被截断时应用显示 `font MISSING`，同样不崩。
3. **显示**：应看到抗锯齿标题 + 一行 `æøå αβγ ©`；底部两行给出
   `module … B  glyphs … B (peak … B)` 与 `arena … of … B`，可用来确认没有内存增长。

自己验稳的话，跑 `nbstress`：屏幕会逐条打印 30 个用例，最后一行必须是
`RESULT pass 30 fail 0`，同时 `<应用目录>/log.txt` 留档。

## 6. 输入

**键码是实测值**（`hp_input.h` 的扫描码表，硬件验证；旧 keymon 的测量表与之完全一致）：

| 键 | 码 | 键 | 码 |
|---|---|---|---|
| **Esc** | `0x01` | **ON** | `0x83` |
| ← ↑ → ↓ | `0x02 0x03 0x04 0x05` | Enter | `0x0D` |
| Backspace | `0x0C` | 空格 | `0x20` |
| Apps | `0xB1` | Plot/Num/View/CAS | `0xB2/0xB3/0xB4/0xB5` |
| Menu/Symb/Help | `0x93/0x91/0x95` | Shift/Alpha | `0x8B/0xB6` |

退出键用 `NB_KEY_IS_EXIT(k)` 判（= Esc 或 ON），和环境里原版应用的特判一致。

**关键约束：输入必须装事件钩子（`HOOK := 1`）。**

- 不装钩子时只能轮询 `GetSysKeyState`，而它在应用前台**恒返回 0**（反汇编确认：
  它只是把一块全局状态的两个 u16 拷出来，那块在应用运行时是 0）——这就是
  "按键完全没反应"的原因。
- 装了钩子后，**Esc/ON 也会作为普通按键事件到达**（原版 `mandelbrot.c` 就是
  `key == HP_KEY_ON || key == HP_KEY_ESC` 退出的）；不装钩子时这两个键会被固件
  直接消费、应用看不到。

```c
int k;
for (;;) {
    k = nb_key();                    /* NB_KEY_NONE = 这一帧没有新按键 */
    if (k != NB_KEY_NONE) {
        if (NB_KEY_IS_EXIT(k)) break;         /* Esc 或 ON */
        nb_printf_at(6, 40, NB_BLACK, "key 0x%02x", k);
    }
    if (nb_millis() > 20000) break;  /* 永远留一条退路 */
    nb_delay(30);
}
```

### 帧契约（踩过一次，记在这里）

`nb_key()` 取的是**一帧一份快照**，而"这一帧结束了"这件事由 `nb_poll()` 或
`nb_delay()` 标记——**不是**由 `nb_key()` 自己。所以：

| 循环形态 | 该怎么做 |
|---|---|
| 循环末尾有 `nb_delay(...)`（范例、nbmd、绝大多数应用） | 什么都不用改 |
| 循环末尾**没有** `nb_delay()`（节流在共享库里、库内部走 SVC sleep） | 每轮开头调一次 `nb_poll()` |

第二种情况踩过：nmarkdown 宿主应用把轮询交给引擎模块，模块用自己那份
`svc sleep` 节流，应用的 `nb_delay()` 从未被调用 → 快照从第一帧起就冻在空状态
→ **屏幕一切正常，按键完全没反应**，而且模拟器永远发现不了（自检的事件是脚本
直接喂给引擎的，不经过 `nb_key()`）。

自 2026-12 起 SDK 做了兜底：`pump()` 在"环里有新事件"时会自己重抽，所以漏调
`nb_poll()` 不再致命。但**别依赖兜底**——`nb_poll()` 才是"一帧"的定义。

### 一帧多个键

一帧里可能来好几个键（快速连按、或按住不放）。`nb_key()` 只给第一个，
剩下的用 `nb_key_count()` / `nb_key_at(i)` 取。引擎类应用会连续 poll 直到
拿不到事件，必须把本帧的每个键都发出去，否则第二个键会被下一帧冲掉。

## 7. 从 PPL / MicroPython 迁过来

| PPL | nbapp |
|---|---|
| `PRINT("hi")` | `nb_print("hi")` |
| `MSGBOX("hi")` | `nb_print("hi"); nb_delay(1500);` |
| `WAIT(2)` | `nb_delay(2000)`（毫秒） |
| `RECT(); LINE(); PIXON()` | `nb_frame(); nb_line(); nb_pixel()` |
| `TEXTOUT_P(s,x,y,c)` | `nb_text(x,y,s,c)` |
| `INPUT(x)` | ⏳ 待做（需要键盘字符串输入） |

| `hpprime` | nbapp |
|---|---|
| `hpprime.strblit(x,y,s)` | `nb_text(x,y,s,c)` |
| `hpprime.fillrect/ drawrect/ line/ circle` | `nb_fill/ nb_frame/ nb_line/ nb_circle` |
| `hpprime.keyboard()` | `nb_key()` |
| `hpprime.ticks()` | `nb_millis()` |
| `time.sleep(0.1)` | `nb_delay(100)` |
| `open(...)` | `nb_open(...)` 等 |
| `eval()/PPL()` | ❌ 原生代码里没有解释器 |
| 列表 / 字典 / 异常 | ❌ 用静态数组 / 返回码 |

完整对照与陷阱表：`toolchain/sdk/notes/NOTES-migration.md`。

## 8. 构建选项

> 构建不需要预先 `export PATH`：`nbapp.mk` 会优先用仓库自带的
> `toolchain/armtc-tools`，`mknso.py` / `nblpack.py` 也会自己找到 binutils。
> 换一个干净 shell 直接 `make` 即可。

```make
APP   := myapp
ARENA := 49152      # 应用自己的堆（字节）；用 nb_fb() 时不需要加大
HOOK  := 0          # 1 = 装事件钩子（触摸需要）
LOG   := 0          # 1 = nb_log 写文件（调试用，可能阻塞）
SDK   ?= <到 toolchain 的相对路径>
include $(SDK)/templates/nbapp.mk
```

产物 `build/myapp.hpappdir/` 含 6 个文件：`main.py`（装载器）、`myapp.nso`（镜像）、
`myapp.hpapp`、`myapp.hpappprgm`、`myapp.hpappnote`、`icon.png`。

## 9. 调试

| 手段 | 做法 |
|---|---|
| 屏幕打印 | `nb_print` / `nb_printf` / `nb_printf_at` |
| 文件日志 | `LOG := 1`，运行后看 `<应用目录>/log.txt` |
| 装载是否成功 | 控制台打印 `[loader] myapp: N B at 0x… M reloc(s)` |
| 模拟器 | 拷贝到 `primeshim/runtime/prime_data/C/DATA/`，`primeshim/nbrun.py --app myapp` |
| 服务签名 | `toolchain/sdk/notes/NOTES-firmware-signatures.md`（141 条，来自反汇编） |
| 固件字体 | `nb_fwfont_attach_scan()` + `nb_text_fw()`；见 `toolchain/sdk/notes/NOTES-firmware-fonts.md` / `toolchain/sdk/notes/NOTES-primesans.md` |
| 写机器码后必须刷新缓存 | `nb_flush_code(addr, bytes)`（会先校验 ROM 里的 cache 助手） |

**模拟器的边界**：装载/重定位/堆/错误路径可信；**输入、时序、缓存一致性只能真机验证**。
日志里出现 `primeshim: not modelled:` 就说明这次运行依赖了未建模的部分。

## 10. 已知缺口（请按此预期使用）

| 缺口 | 影响 | 现状 |
|---|---|---|
| 键码 → 键名映射未标定 | `NB_KEY_*` 里除 `NB_KEY_NONE` 外都不可信 | 用 `keymon` 按键读原始码即可标定 |
| `nb_delay` 单位未验证 | 所有时序可能整体偏快/偏慢 | 真机对照 `keys` 屏幕上的 `elapsed` |
| 触摸只能走钩子 | 装钩子会改固件 16 字节（退出还原） | cube3d 在真机上验证可用 |
| 字符串输入（`INPUT`）缺失 | 需要自己用 `nb_key` 拼 | 待键码标定后做 |
| 浮点格式化缺失 | `%f` 不支持（软浮点、无 libc） | 用整数缩放 |
| 共享库已跑通最小实现，未接入构建系统 | 仍需应用手动 `nb_open` + 校验 + `nb_flush_code` | `nbl/mini/`：0 重定位库、版本校验、双实例，模拟器验证通过 |
| 742 个服务里 56% 是空桩 | 很多 API "存在"但什么都不做 | 见签名笔记 §1 |
| 固件的字体**服务**不可用 | ROM 里没有注册字体对象，文字入口解引用不存在的状态区 | 改用固件映像里自带的 BDF 字体：`nb_fwfont_attach_scan()`（已在模拟器验证） |
| 固件 UI 的 TrueType 字体**无法直接调用** | 已逐条封死（度量可调、像素拿不到） | 已用 **nb-freetype**（FreeType 模块）解决：同样不分发字体，见 §5 |
| 中文面装不进设备 | `PrimeSansFull.ttf` 4.6 MB，固件堆给不出这么大的连续块 | 构建期子集化 / 按窗口流式读取 |

## 11. 上机前自查清单

- [ ] 每个 `for(;;)` 都有 `if (nb_millis() > LIMIT) break;`
- [ ] 按键判断用 `!= NB_KEY_NONE`，不是 `if (k)`
- [ ] `nb_fb()` 的返回值判了 NULL
- [ ] 所有 `nb_open` 的返回值判了 NULL
- [ ] 失败路径也会退出（不会把机器留在钩子状态）

---

## 附：文件地图

| 位置 | 内容 |
|---|---|
| `toolchain/GUIDE.md` | 本文 |
| `toolchain/tools/nbnew.py` | 脚手架 |
| `toolchain/tools/nbdoctor.sh` | 自检 |
| `toolchain/templates/nbapp.mk` | 构建规则（唯一来源） |
| `toolchain/sdk/include/nbapp.h` | API 头文件（唯一来源） |
| `toolchain/sdk/src/nbapp/` | 运行时实现 |
| `toolchain/examples/` | hello / keys / rects |
| `nb-package-index/examples/` | keymon / graph / cube3d / paint |
| `toolchain/sdk/NOTES-*.md` | 迁移、不变量、固件签名、服务表 |
| `nbl/DESIGN.md` | 共享库设计 |
| `primeshim/NOTES-fidelity.md` | 模拟器能做到什么、做不到什么 |
