# 从 MicroPython / PPL 迁移到 nbapp

> 目标读者：写过 `hpprime` 脚本或 PPL 程序，想把东西做成原生应用的人。
> 你不需要懂 ARM、链接脚本、装载器——那些都在 SDK 里。

## 三步开始

```bash
toolchain/tools/nbnew.py myapp      # 生成 myapp/{myapp.c, Makefile}
cd myapp && make                    # -> build/myapp.hpappdir/
make deploy CALC=<挂载的 C/DATA>     # 计算器上 Apps -> myapp
```

生成的 `myapp.c` 里只有一个函数叫 `nb_main()`。**你只写它。**

---

## 一、心智模型：三条硬规则

| # | 规则 | 为什么 |
|---|---|---|
| 1 | **没有垃圾回收，也没有无限内存**：`malloc` 来自启动时一次性切出的 arena（默认 48 KB，`ARENA=` 可调） | 固件的堆会泄漏，我们只向它要一次 |
| 2 | **没有操作系统**：没有线程、没有 `sleep` 以外的调度、没有异常恢复。程序自己负责退出 | 无 MMU，崩溃=整机受影响，所以我们要求**每个应用自己超时退出** |
| 3 | **不要相信没验证过的东西**：SDK 不会替你调用"看起来应该有"的固件服务 | 拿名字当签名用过一次，把真机打重启过 |

## 二、PPL → nbapp 对照

| PPL | nbapp | 说明 |
|---|---|---|
| `PRINT("hi")` | `nb_print("hi")` | 逐行打印，自动下移、到底换屏 |
| `PRINT(3.14)` | `nb_printf("%d", 314)` | 没有浮点格式化（软浮点，无 libc） |
| `MSGBOX("hi")` | `nb_print("hi"); nb_delay(1500);` | 没有模态框；自己控制停留时间 |
| `INPUT(x)` | ⏳ 待做 | 需要键盘字符串输入，键码表还没标定 |
| `WAIT(2)` | `nb_delay(2000)` | 单位是**毫秒** |
| `RECT()`, `LINE()`, `PIXON()` | `nb_frame()`, `nb_line()`, `nb_pixel()` | 坐标同屏 320×240，左上角原点 |
| `TEXTOUT_P(s,x,y,c)` | `nb_text(x,y,s,c)` | 颜色是 `0xRRGGBB` |
| `B→A` | 直接赋值 | 没有矩阵/列表语法，用 C |
| `EXPORT name()` | `void nb_main(void)` | 一个应用一个入口 |
| 蓝键退出 | **自己写** `nb_wait_key()` / `nb_delay()` | 固件不会替你退出 |

## 三、MicroPython → nbapp 对照

| `hpprime` / Python | nbapp |
|---|---|
| `hpprime.strblit(x,y,"hi")` | `nb_text(x, y, "hi", NB_BLACK)` |
| `hpprime.fillrect(x,y,w,h,c)` | `nb_fill(x, y, w, h, c)` |
| `hpprime.drawrect` | `nb_frame(x, y, w, h, c)` |
| `hpprime.line` | `nb_line(x0,y0,x1,y1,c)` |
| `hpprime.circle` | `nb_circle(cx,cy,r,c)` / `nb_fill_circle(...)` |
| `hpprime.pixon(x,y,c)` | `nb_pixel(x, y, c)` |
| `hpprime.getpixel` | ⏳ 待做 |
| `hpprime.keyboard()` | `nb_key()` （返回扫描码，见下） |
| `hpprime.ticks()` | `nb_millis()` |
| `time.sleep(0.1)` | `nb_delay(100)` |
| `f = open("x.txt","w")` | `void *f = nb_open("x.txt","wb")` 等 |
| `eval("...")` / `PPL(...)` | ❌ 不支持：原生代码里没有解释器 |
| `print(...)` | `nb_print(...)` / `nb_printf(...)` |
| 列表 / 字典 | ❌ 自己实现或用静态数组 |
| 异常 | ❌ 用返回码 |

**字符串不用特殊处理**：镜像里可以有字符串常量（构建会自动生成重定位表）。

## 四、按键

```c
int k;
for (;;) {
    k = nb_key();                 /* NB_KEY_NONE 表示这一帧没有新按键 */
    if (k != NB_KEY_NONE) {       /* 否则是固件报告的原始扫描码      */
        nb_printf_at(6, 40, NB_BLACK, "code %d", k);
    }
    if (nb_millis() > 20000) break;   /* 永远给自己留一条退路 */
    nb_delay(30);
}
```

- 按键需要 `HOOK := 1`（Makefile 里一行）。它会安装事件钩子——这是**目前唯一在真机验证过**的输入路径。
- **Esc 的码值和其他键不同**，而且 `0` 也可能是有效码，所以"没有按键"用 `NB_KEY_NONE`（-1）表示。
- 已知键码表还没标定完。`keymon` 示例会把原始码显示出来，按一个键读一个。

## 五、文件

路径相对应用目录，或写绝对路径：

```c
void *f = nb_open("data.txt", "wb");
if (f) { nb_write(f, "hello", 5); nb_close(f); }

void *r = nb_open("C:\\DATA\\notes.txt", "rb");
int n = nb_size(r);
```

## 六、调试

| 手段 | 用法 |
|---|---|
| 屏幕上打日志 | `nb_print("...")` / `nb_printf("%d", x)` |
| 文件日志 | Makefile 加 `LOG := 1`，运行后看 `<应用目录>/log.txt`（默认关：原生上下文写文件可能阻塞） |
| 模拟器跑 | 拷贝到 `runtime/prime_data/C/DATA/` 后用 `primeshim/nbrun.py --app <名字>` |
| 看装载是否成功 | 控制台会打印 `[loader] <app>: N B at 0x... M reloc(s)` |

## 七、常见症状 → 原因

| 症状 | 原因 |
|---|---|
| 全黑屏 | `nb_fb()` 拿不到 300 KB（`ARENA` 太小），或 `hp_gfx_init` 失败 |
| 打了字但立刻消失 | 固件重画了控制台窗口：应用退出后控制台会夺回屏幕，这是正常的 |
| 卡住、必须重启 | 应用没有自我超时。**每个应用都要有 `if (nb_millis() > X) break;`** |
| 退出后重启 | 装了钩子但退出时固件仍在执行我们的代码（SDK 已做静默期 + 保留镜像） |
| 按键没反应 | 忘了 `HOOK := 1`，或键码判断用了 `if (k)`（Esc 可能是 0，请用 `!= NB_KEY_NONE`） |
| 改了 `nbapp.h` 没生效 | 已修：`nbapp.mk` 现在跟踪头文件依赖 |

## 八、一个完整的例子

```c
#include <nbapp.h>

void nb_main(void)
{
    int x = 0, dir = 4, frames = 0;

    nb_print_clear();
    for (;;) {
        nb_cls(0x000000);
        nb_fill(x, 100, 24, 24, 0x00FF00);
        nb_printf_at(6, 6, 0xFFFFFF, "frame %d", frames);

        x += dir;
        if (x > 296 || x < 0) dir = -dir;
        frames++;

        if (frames > 120) break;      /* ~2 秒后自己退出 */
        nb_delay(16);
    }
}
```

编译产物约 14 KB，其中 13 KB 是 SDK，你的代码几百字节。
