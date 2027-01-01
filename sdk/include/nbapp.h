/* nbapp.h -- 应用程序 SDK 的全部公开 API。
 *
 * 一个应用只写一个函数：
 *
 *     #include <nbapp.h>
 *
 *     void nb_main(void)
 *     {
 *         nb_cls(NB_WHITE);
 *         nb_text(8, 8, "hello from nbapp", NB_BLACK);
 *         nb_wait_key();
 *     }
 *
 * `make` 后得到 hello.hpappdir/，拖到计算器上即可。
 *
 * 你不需要写：入口点、装载器胶水、堆、arena 记账、图形/输入初始化、
 * .hpapp/.hpappprgm 元数据、main.py 桩。你不需要知道：钩子怎么装、
 * 事件怎么解码、cache 怎么刷、arena 多大、模块 ABI 长什么样——这些都
 * 在 SDK 里面。
 *
 * 三条约束（不是建议，是因为没有 MMU 且映像不在链接地址上）：
 *   - 没有线程/信号；不要调你没有要的 OS 服务；
 *   - nb_alloc() 的字节全部来自启动时一次划走的 arena；
 *   - 能失败的调用都会如实告诉你；不会用"看着像 0"的返回值敷衍。
 *
 * 排查问题用的计数器在 <nbapp_diag.h>，写应用时不用看。
 */
#ifndef NBAPP_H
#define NBAPP_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ 颜色
 * 0xRRGGBB。屏幕 320x240。 */
typedef uint32_t nb_color;

#define NB_BLACK   0x000000u
#define NB_WHITE   0xFFFFFFu
#define NB_RED     0xC00000u
#define NB_GREEN   0x00A000u
#define NB_BLUE    0x0000C0u
#define NB_GREY    0x808080u
#define NB_YELLOW  0xE0C000u

/* ------------------------------------------------------------------ 按键
 * 固件扫描码。nb_key() 没键时返回 NB_KEY_NONE。 */
#define NB_KEY_NONE      (-1)
#define NB_KEY_ESC       0x01
#define NB_KEY_LEFT      0x02
#define NB_KEY_UP        0x03
#define NB_KEY_RIGHT     0x04
#define NB_KEY_DOWN      0x05
#define NB_KEY_BACKSPACE 0x0C
#define NB_KEY_ENTER     0x0D
#define NB_KEY_SPACE     0x20
#define NB_KEY_ON        0x83      /* ON / Cancel：另一个退出键 */
#define NB_KEY_HOME      0xE047

/* 功能键 */
#define NB_KEY_APPS      0xB1
#define NB_KEY_PLOT      0xB2
#define NB_KEY_NUM       0xB3
#define NB_KEY_VIEW      0xB4
#define NB_KEY_CAS       0xB5
#define NB_KEY_ALPHA     0xB6
#define NB_KEY_MINUS     0xB7
#define NB_KEY_DOT       0xB8
#define NB_KEY_SYMB      0x91
#define NB_KEY_MENU      0x93
#define NB_KEY_HELP      0x95
#define NB_KEY_SHIFT     0x8B

/* "用户要走了"：Esc 或 ON */
#define NB_KEY_IS_EXIT(k) ((k) == NB_KEY_ESC || (k) == NB_KEY_ON)

/* -------------------------------------------------------------- 应用入口 */

/* 你实现这个。从它返回 = 干净退出，屏幕交还固件。 */
void nb_main(void);
/* 可选：nb_main() 之前调一次（weak，定义了就调）。 */
void nb_init(void);

/* 随时从任意位置要求退出；不返回。 */
void nb_quit(void);
/* 长循环里轮询它，好让应用能被礼貌地结束。 */
int  nb_should_quit(void);
/* 设退出码；装载器会打印 "<app> returned N"。真机上最可靠的诊断通道。 */
void nb_set_exit_code(int code);

/* -------------------------------------------------------------- 屏幕 */

void nb_cls(nb_color c);
void nb_pixel(int x, int y, nb_color c);
void nb_fill(int x, int y, int w, int h, nb_color c);
void nb_frame(int x, int y, int w, int h, nb_color c);
void nb_line(int x0, int y0, int x1, int y1, nb_color c);
void nb_text(int x, int y, const char *s, nb_color c);
void nb_circle(int cx, int cy, int r, nb_color c);
void nb_fill_circle(int cx, int cy, int r, nb_color c);
int  nb_screen_w(void);
int  nb_screen_h(void);

/* 离屏帧缓冲：整屏重绘（3D、游戏）用。320*240*4 字节，从固件堆取，
 * 不用 ARENA。nb_fb() 之前一切都是直接画在屏幕上的。 */
nb_color *nb_fb(void);            /* NULL = 拿不到（内存不够） */
void      nb_present(void);       /* 把整屏一次推上 LCD */

/* 写完机器码后刷 cache（手工写代码时才需要）。 */
void nb_flush_code(void *addr, int bytes);

/* --- 固件字体 ------------------------------------------------------------
 * 固件里有一份真的位图字体（BDF，HP_mini 6x8），原地解析、不复制。
 * 找不到字体时 nb_text_fw() 退回内置 5x8，文字不会消失。 */
int  nb_fwfont_attach(const char *bdf, unsigned span);
int  nb_fwfont_attach_scan(void);       /* 自动找固件字体；找不到就试一次 */
int  nb_fwfont_ready(void);
int  nb_fwfont_height(void);
int  nb_fwfont_width(const char *s);
int  nb_text_fw(int x, int baseline, const char *s, nb_color c, int scale);

/* --- 行打印机 ------------------------------------------------------------
 * print 一行、自动换行，和 PPL / MicroPython 的写法一样。 */
void nb_print(const char *s);
void nb_printf(const char *fmt, ...);
void nb_print_at(int x, int y);
void nb_print_color(nb_color c);
void nb_print_clear(void);
/* 小格式化器（%d %u %x %s %c，无 libc），返回画了多少像素宽。 */
int  nb_printf_at(int x, int y, nb_color c, const char *fmt, ...);

/* -------------------------------------------------------------- 输入 */

#define NB_TOUCH_DOWN 1
#define NB_TOUCH_MOVE 2
#define NB_TOUCH_UP   8

typedef struct nb_touch_point { int x, y, kind; } nb_touch_point;

/* 本帧的触摸事件数 / 取第 index 个（返回 1 = 有）。 */
int nb_touch_count(void);
int nb_touch_at(int index, int *x, int *y, int *kind);

/* 一帧的输入快照：nb_key()/nb_touch_*() 各自取快照，nb_poll()/nb_delay()
 * 结束一帧。每帧开头调一次 nb_poll() 最省心。 */
int  nb_poll(void);
/* 1 = 输入通道可用。按键一直不来时先看它。 */
int  nb_input_ok(void);

int  nb_key(void);                /* 本帧第一个键，或 NB_KEY_NONE        */
int  nb_key_count(void);          /* 本帧有几个键                       */
int  nb_key_at(int index);        /* 本帧第 index 个键                  */
int  nb_key_at(int index);        /* 本帧第 index 个键                  */
/* 本帧"抬起"的键（按下用 nb_key_*）。编辑器要靠抬起做按键跟踪/连发。 */
int  nb_key_up_count(void);
int  nb_key_up_at(int index);
int  nb_wait_key(void);           /* 阻塞到有键                          */
int  nb_wait_key_ms(int ms);      /* 阻塞到有键或超时（NB_KEY_NONE）     */
void nb_wait_esc(void);           /* 阻塞到 Esc                          */

/* -------------------------------------------------------------- 时间 */

void     nb_delay(int ms);
uint32_t nb_millis(void);         /* 应用启动以来的毫秒 */

/* 墙上时钟（固件 GetSysTime，0x100A5）：
 *   year/month/dow(0=周日)/day/hour/minute/second 都是 u16。
 * 返回 1 = 读到了；0 = 没有时钟（字段不可信）。 */
typedef struct nb_systime {
    unsigned short year, month, dow, day, hour, minute, second, reserved;
    uint32_t subsec;              /* +0x10 的亚秒/运行计数器（单位未定） */
} nb_systime;

int  nb_time_get(nb_systime *t);
/* Unix 秒；-1 = 机器不回答。 */
long nb_time_now(void);

/* -------------------------------------------------------------- 内存 */

/* 一次划走的 arena，之后都是我们自己的分配器：固件堆一个会话只被问一次。 */
void *nb_alloc(uint32_t bytes);
void  nb_free(void *ptr);

/* -------------------------------------------------------------- 文件 */

/* 相对应用目录（"log.txt"），或带盘符的绝对路径（"C:\\DATA\\notes.txt"）。 */
void *nb_open(const char *name, const char *mode);   /* NULL = 失败 */
int   nb_read(void *f, void *dst, int bytes);
int   nb_write(void *f, const void *src, int bytes);
int   nb_seek(void *f, int offset, int whence);
int   nb_size(void *f);
void  nb_close(void *f);

/* 删除 / 改名。返回固件原始返回码，0 = 成功。 */
int   nb_file_remove(const char *name);
int   nb_file_rename(const char *from, const char *to);

/* 往 <app>/log.txt 追加一行——屏幕忙或程序早死时最快看到发生了什么。
 * 默认不编译（LOG=0）；make LOG=1 打开。 */
void nb_log(const char *s);
void nb_logf(const char *fmt, ...);

/* -------------------------------------------------------------- 目录 */

/* 枚举一个目录（名字是 UTF-8，最长 96 字节）。固件的 finder 要用几个属性
 * 掩码各扫一遍才看得全，nb_dir_* 把这件事故在里面：每次 next 返回一条，
 * 按名字去重，`.` / `..` 跳过。
 *
 *   nb_dir d;
 *   if (nb_dir_open(&d, "C:\\DATA")) {
 *       char name[96]; unsigned size; int isdir;
 *       while (nb_dir_next(&d, name, sizeof name, &size, &isdir)) { ... }
 *       nb_dir_close(&d);
 *   }
 *
 * d 里有不能自己构造的状态；open 后必须 close（状态来自 nb_alloc）。
 */
typedef struct nb_dir { void *st; } nb_dir;

int  nb_dir_open(nb_dir *d, const char *path);   /* 1 = 打开了 */
int  nb_dir_next(nb_dir *d, char *name, unsigned cap,
                 unsigned *size, int *is_dir);   /* 1 = 有一条 */
void nb_dir_close(nb_dir *d);

/* -------------------------------------------------------------- 模块
 * 模块是卡片上独立的一个文件（字体光栅器、控件库……），运行时打开，
 * 按序位（index）调用。它不链接进应用，运行时也不解析符号。
 *
 * nb_lib_open() 干的事：把映像拷进 arena 里的一块；把 .bss 清零（它不在
 * 文件里）；贴上模块声明的重定位；刷 cache。同一个文件开两次是两个实例。
 * nb_lib_close() 之后那块字节全部回到 arena。
 */
#define NB_LIB_MAX_ENTRIES 16

enum {
    NB_LIB_OK = 0,
    NB_LIB_E_ARG = 1,
    NB_LIB_E_OPEN = 2,
    NB_LIB_E_SHORT = 3,
    NB_LIB_E_MAGIC = 4,
    NB_LIB_E_VERSION = 5,
    NB_LIB_E_SIZE = 6,
    NB_LIB_E_MEM = 7,
    NB_LIB_E_READ = 8,
    NB_LIB_E_RELOC = 9,
    NB_LIB_E_MINOR = 10,
    NB_LIB_E_STATE = 11      /* 生命周期不对：已关闭、常驻库被要求关闭等 */
};

typedef struct nb_lib {
    unsigned char *base;     /* 映像基址，0 = 没装                 */
    unsigned size;           /* 从 arena 拿走的字节（code + bss）  */
    unsigned api_version;    /* 模块自报的接口版本                 */
    int      n_entries;
    int      why;            /* 上次失败的 NB_LIB_E_*              */
    unsigned entry[NB_LIB_MAX_ENTRIES];
} nb_lib;

/* api_version = (major << 16) | minor。major 不同 = 拒绝；
 * 同一 major 里入口只追加：模块 minor >= 调用方要求的 minor 即可用。
 * 设备上的版本目录用三段 MAJ.MIN.PATCH（见 nb-pkg/README.md）：
 *   - 优先选**与 required 同一 MAJ.MIN** 的目录里 PATCH 最高的那份
 *     （PATCH 是完全兼容修订，自动取最高）；
 *   - 没有该 MAJ.MIN 时才回退到同 major 里更高的 MIN（这是部署时
 *     `--allow-minor` 显式放行的结果，0.x 的 MIN 不参与回退）；
 *   - 两段目录名（"1.4"）按 PATCH=0 识别，老的设备目录仍然可用。 */
#define NBL_VER(major, minor) ((((unsigned)(major)) << 16) | \
                               ((unsigned)(minor) & 0xFFFFu))
#define NBL_VER_MAJOR(v)      (((unsigned)(v) >> 16) & 0xFFFFu)
#define NBL_VER_MINOR(v)      ((unsigned)(v) & 0xFFFFu)
#define NBL_ABI_MAJOR         1u
#define NBL_ABI_MINOR         0u

int  nb_lib_open(nb_lib *lib, const char *name);
int  nb_lib_open_req(nb_lib *lib, const char *name, unsigned required);
void *nb_lib_entry(const nb_lib *lib, int index);   /* 唯一入口 */
int  nb_lib_close(nb_lib *lib);                     /* 零值结构上也安全 */

/* ------------------------------------------------- 模块生命周期（1.0 起）
 *
 * 底层 nb_lib_* 的 open / close 和按 index 调用之间没有强制关系：忘了 open、
 * close 之后再调、忘了 close，编译器都拦不住。应用应当用下面的句柄，并配合
 * 版本化头文件（`include/<lib>/<M>.<m>/`）里的具名导出函数：
 *
 *     nb_lib_ctx *c = nb_open_lib(SC_LIB);   // 打开 + 版本闸门
 *     sc_open(c, dict, size);                // 具名 wrapper，不碰下标
 *     nb_close_lib(c);                       // 可省略：nb_main 返回时兜底
 *
 * 规则：
 *   - 没有 nb_open_lib 就没有 ctx；具名导出函数第一个参数是 ctx，忘 open
 *     过不了编译；
 *   - close 之后旧 ctx 失效：nb_lib_entry_checked() 校验 magic/序号，返回 0，
 *     wrapper 立刻报错，不会跳到已经还给 arena 的内存；
 *   - 忘了 close 不会泄漏：nb_main() 返回后 SDK 按打开逆序关闭所有
 *     APP_SCOPED 库（nb_close_all_libs()，应用一般不用自己调）；
 *   - RESIDENT（常驻服务）不归应用关：nb_close_lib() 拒绝（NB_LIB_E_STATE），
 *     退出兜底也会跳过它。常驻库的会话由 SDK 持有，应用拿到的只是只读句柄。
 *
 * 每次 open 消耗一个句柄槽（NB_LIB_CTX_MAX），close 不会回收槽位——这样
 * 「关闭后的旧句柄」永远不会和下一次 open 的句柄重名。槽用尽返回 0。 */
#define NB_LIB_APP_SCOPED 1u
#define NB_LIB_RESIDENT   2u
#define NB_LIB_CTX_MAX    16

typedef struct nb_lib_desc {
    const char *name;       /* 模块文件名，如 "superchinese.nbl" */
    unsigned    required;   /* NBL_VER(MAJ, MIN)：精确 API 的最低保证 */
    unsigned    flags;      /* NB_LIB_APP_SCOPED / NB_LIB_RESIDENT */
} nb_lib_desc;

typedef struct nb_lib_ctx nb_lib_ctx;   /* 不透明；句柄属于 SDK */

/* 成功返回句柄；失败返回 0，原因用 nb_lib_last_error() 取。 */
nb_lib_ctx *nb_open_lib(const nb_lib_desc *desc);
/* NB_LIB_OK；ctx 无效返回 NB_LIB_E_ARG；常驻库返回 NB_LIB_E_STATE。 */
int  nb_close_lib(nb_lib_ctx *c);
/* 校验 ctx 仍有效、index 在模块入口表内，返回 open 时解析好的绝对地址；
 * 任何一项不满足返回 0。 */
void *nb_lib_entry_checked(nb_lib_ctx *c, int index);
/* 该 ctx 最近一次失败原因（NB_LIB_E_*），成功/无错为 0；ctx 无效为 E_ARG。 */
int  nb_lib_why(const nb_lib_ctx *c);
/* 最近一次 nb_open_lib() 失败的原因（成功为 0）。 */
int  nb_lib_last_error(void);
/* 退出兜底：按打开逆序关闭所有 APP_SCOPED 库，跳过 RESIDENT；返回关闭个数。 */
int  nb_close_all_libs(void);

/* -------------------------------------------------------------- 资源
 * 共享资源在 C:\nbres\<name>\<version>\<file>；私有资源先在应用目录找
 * (<app>.hpappdir/<name>/<version>/)。required 语义同模块版本：优先同
 * MAJ.MIN 的最高 PATCH，没有才回退到更高的 MIN（0.x 不回退）。 */
int  nb_res_path(const char *name, unsigned required, const char *file,
                 char *out, unsigned cap);
void *nb_res_open(const char *name, unsigned required, const char *file,
                  const char *mode);

/* -------------------------------------------------------------- 其它 */

/* 当前应用的目录名（"C:\DATA\xxx.hpappdir"），没有则 ""。 */
const char *nb_app_dir(void);
/* 运行时版本（当前 1.0）。 */
void nb_version(int *major, int *minor);

#ifdef __cplusplus
}
#endif

#endif /* NBAPP_H */
