/* nbapp.c -- the runtime half of the SDK.  An application never calls these
 * entry points directly; it implements nb_main() and the build links this in.
 *
 * What it buys the application author:
 *
 *   - an entry point that survives being loaded at an address it was not
 *     linked at (see self_base() below);
 *   - one heap carve-out, so the firmware's leaky allocator sees a single
 *     request per session instead of one per allocation;
 *   - graphics/input/time already initialised, with the failures reported
 *     rather than silently ignored.
 */
#include <nbapp.h>
#include <hp_fwtable.h>
#include <hp_gfx.h>
#include <hp_sys.h>
#include "nbapp_arena.h"   /* nbl_ctx：分配器上下文（尺寸必须一致） */
#include <prime_hook.h>    /* prime_flush_code_range / 钩子 */
/* Input is read straight from the firmware event structure.  The input
 * hook machinery belongs to applications that own the OS event loop; a small
 * app only wants "did a key go down". */

/* --- the boot record the loader fills in, at image offset 0 --------------- */
#define NB_BOOT_MAGIC 0x4E424150u   /* 'NBAP' */

typedef struct nb_boot {
    uint32_t magic;
    uint32_t app_dir;      /* guest pointer to the ASCII path, or 0        */
    uint32_t arena;        /* out: NOT used -- the runtime carves its own  */
    uint32_t arena_size;
    uint32_t flags;        /* bit0 = 装载器不要释放映像（见 nb_start 退出段） */
    uint32_t inflight;     /* 固件此刻有几个线程在我们的回调里；装载器复用时等它归零 */
    uint32_t saved_slot[4];/* 安装钩子时保存的槽原始 16 字节，供下次会话还原 */
    uint32_t reserved[6];
} nb_boot;

__attribute__((section(".nbboot"), used, aligned(8)))
volatile uint32_t nb_boot_area[16];

/* --- the arena -----------------------------------------------------------
 *
 * 上下文类型必须是分配器自己的 nbl_ctx。这里曾经声明了一个"看起来够用"的
 * 16 字节结构体，而 nbl_arena_init/nbl_alloc 会写到偏移 16..31（allocs/frees/
 * failures/last_error）——紧挨着的 g_ms 每次分配都被写成分配计数，于是
 * nb_millis() 返回的是"分配了几次"，自动重复的 320/400 ms 判定随之失效。
 * 下面的 _Static_assert 让这件事不会再悄悄发生。
 */
static nbl_ctx g_heap;
_Static_assert(sizeof(nbl_ctx) >= 32, "arena context must hold the allocator's counters");
static uint32_t g_ms;

/* The image is linked at 0, so `&symbol` is a link-time constant and says
 * nothing about where we were loaded.  A named label inside the asm block
 * gives the run-time address of that exact instruction; subtracting its
 * link-time offset leaves the load address. */
extern char __image_end[];   /* nbapp.ld：映像真实结尾（链接期常量） */
extern char __data_start[];  /* nbapp.ld：.data 起点（其前是只读段）  */

/* Where the image really is.
 *
 * This used to read the program counter and subtract the link-time address of a
 * label.  That was wrong in a way that fails silently: the address of a symbol
 * gets a relocation, so the loader rebases it too, and the two terms cancel to
 * zero.  The whole boot-record channel (application directory, arena size, the
 * "do not free me" flag) read address 0 and nobody noticed, because every
 * example happened to work on the compile-time defaults.
 *
 * .nbboot is placed at image offset 0 by nbapp.ld, so the runtime address of
 * nb_boot_area IS the load address.  One symbol, no arithmetic.
 */
__attribute__((noinline)) static uint32_t self_base(void)
{
    return (uint32_t)(uintptr_t)nb_boot_area;
}

static nb_boot *boot_record(void)
{
    return (nb_boot *)self_base();              /* record is at offset 0 */
}

/* 退出时的释放策略（真机三分测试结论见 nb_release_resources）：
 *   0=都不释放 1=只释放帧缓冲 2=只释放 arena 3=都释放
 * 默认 3：单独释放任一笔都不重启；映像永远保留（放出映像会约 1/3 概率重启）。 */

/* 退出时是否保留映像（0 = 还原槽后释放，1 = 保留）。
 *
 * 两种都能用，区别只在"泄漏"和"回退余地"：
 *   0（默认）还原槽 → 等静默 → 释放映像：每次启动只占 loader 残留，不增长。
 *   1        还原槽 → 保留映像：与历史"安全版"一致，代价是每会话 81 KB。
 * 真机若在 0 下仍偶发重启，把这一项改 1 就是已验证可用的退路。 */
#ifndef NB_KEEP_IMAGE
#define NB_KEEP_IMAGE 0
#endif

/* --- allocator ---------------------------------------------------------- */
void *nbl_alloc(void *ctx, uint32_t bytes);
int   nbl_free(void *ctx, void *ptr);
int   nbl_arena_init(void *ctx, uint8_t *base, uint32_t size);
uint32_t nbl_usable(void *ctx, void *ptr);

#define NB_ARENA_DEFAULT (48u * 1024u)
#define NB_ARENA_MIN     (8u * 1024u)

static int heap_take(uint32_t bytes);
static void nb_release_resources(int keep_arena);
uint32_t nb_leak_bytes(void);        /* 定义在后面，退出路径要用来做自检 */

static uint32_t g_want;
static int g_quit;                 /* nb_quit() 置位；所有阻塞等待都检查它 */
static int g_exit_code;            /* nb_start 的返回码，见 nb_set_exit_code */

void nb_set_exit_code(int code) { g_exit_code = code; }

static int fw_block_is(const void *q);
static uint32_t fw_block_size(const void *q);

uint32_t nb_alloc_size(void *p)
{
    /* 块的可用字节数（边界标签里就有），realloc 需要它做拷贝 */
    if (!p) return 0u;
    if (fw_block_is(p)) return fw_block_size(p);
    return (g_heap.arena && p) ? nbl_usable(&g_heap, p) : 0u;
}

/* ---- firmware-heap fallback -------------------------------------------
 *
 * The old code returned a raw hp_sys_malloc() block when the arena could not
 * serve a request, but nb_free() only ever returned memory *to the arena*.
 * A fallback block was therefore never freed: a slow, regular leak of the
 * firmware heap -- exactly what "device free memory drops in steps" looks
 * like.  Fallback blocks now carry an 8-byte header (magic + size) so that
 * nb_free()/nb_alloc_size()/realloc() can recognise and handle them.
 *
 * AND: NB_ARENA_MAX used to clamp every arena request to 1 MB without saying
 * so, so an app asking for 2 MB silently got 1 MB and then fell back for the
 * rest.  The cap is now 8 MB, and nb_heap_size() reports what was really
 * obtained.
 */
#define NB_FW_MAGIC 0x4E424642u       /* 'NBFB' */
#define NB_FW_HDR   8u

static uint32_t g_fallbacks;
static uint32_t g_fail_max;
static uint32_t g_fw_live;       /* 当前仍占用的固件堆字节（回退块） */
static uint32_t g_fw_peak;      /* 失败请求里最大的那个 */

/* 回退块**必须能全部还回去**，否则退出就是漏的。
 *
 * 以前这里只有一个字节计数器：知道漏了多少，却没有办法把块还掉——
 * 而 nb_release_resources() 只还 arena 和帧缓冲，于是每一个回退块都成了
 * 退出后永久丢失的固件堆。现在留一张小表，退出时逐块 free；表满只是放弃
 * 记录（计入 unlisted），不会因为记账失败而少还内存。 */
#define NB_FW_TRACK 48
static void *g_fw_block[NB_FW_TRACK];
static int   g_fw_blocks;
static uint32_t g_fw_unlisted;   /* 表满没记上的块数（应恒为 0） */

uint32_t nb_alloc_fallbacks(void) { return g_fallbacks; }
uint32_t nb_fw_live(void) { return g_fw_live; }      /* 泄漏看这个：应保持平稳 */
uint32_t nb_fw_peak(void) { return g_fw_peak; }
uint32_t nb_alloc_fail_max(void) { return g_fail_max; }

static void *fw_block_alloc(uint32_t n)
{
    uint32_t *p = (uint32_t *)hp_sys_malloc(n + NB_FW_HDR);
    if (!p) return 0;
    p[0] = NB_FW_MAGIC;
    p[1] = n;
    ++g_fallbacks;
    g_fw_live += n;
    if (g_fw_live > g_fw_peak) g_fw_peak = g_fw_live;
    {
        int i;
        for (i = 0; i < NB_FW_TRACK; ++i) {
            if (g_fw_block[i] == 0) { g_fw_block[i] = p; ++g_fw_blocks; break; }
        }
        if (i == NB_FW_TRACK) ++g_fw_unlisted;
    }
    return (void *)((unsigned char *)p + NB_FW_HDR);
}

static int fw_block_is(const void *q)
{
    const uint32_t *p;
    if (!q) return 0;
    p = (const uint32_t *)((const unsigned char *)q - NB_FW_HDR);
    return p[0] == NB_FW_MAGIC;
}

static uint32_t fw_block_size(const void *q)
{
    const uint32_t *p = (const uint32_t *)((const unsigned char *)q - NB_FW_HDR);
    return p[1];
}

static void fw_block_free(void *q)
{
    if (fw_block_is(q)) {
        uint32_t n = fw_block_size(q);
        uint32_t *h = (uint32_t *)((unsigned char *)q - NB_FW_HDR);
        g_fw_live = (g_fw_live >= n) ? g_fw_live - n : 0;
        {
            int i;
            for (i = 0; i < NB_FW_TRACK; ++i) {
                if (g_fw_block[i] == h) { g_fw_block[i] = 0; --g_fw_blocks; break; }
            }
        }
        h[0] = 0; h[1] = 0;          /* 清 magic：重复释放会被 fw_block_is 挡住 */
        hp_sys_free(h);
    }
}

void *nb_alloc(uint32_t n)
{
    void *p;
    if (!g_heap.arena)                 /* first use: one carve-out, then ours */
        heap_take(g_want);
    if (!g_heap.arena)                 /* arena refused: firmware block instead */
        return fw_block_alloc(n);
    p = nbl_alloc(&g_heap, n);
    if (!p) { if (n > g_fail_max) g_fail_max = n; p = fw_block_alloc(n); }
    return p;
}

void nb_free(void *p)
{
    if (!p) return;
    if (fw_block_is(p)) { fw_block_free(p); return; }
    nbl_free(&g_heap, p);
}

uint32_t nb_heap_used(void) { return g_heap.used; }
uint32_t nb_heap_peak(void) { return g_heap.watermark; }
uint32_t nb_heap_size(void) { return g_heap.arena_size; }   /* 0 = arena 没拿到 */
/* arena 的地址。同一个应用连续启动两次，如果第二次拿到**同一个地址**，
 * 说明上一次真的还回去了；地址不同就是没还（固件堆里那块永久丢了）。
 * 真机上也能用：把它写进屏幕，按两次启动对比即可。 */
uint32_t nb_heap_addr(void) { return (uint32_t)(uintptr_t)g_heap.arena; }

/* 固件堆的"往返"探测：要一块、还回去、再要同样大的一块，看是不是同一个
 * 地址。同一个地址 = 固件真的把内存收回去并复用了；不同地址 = 这块内存
 * 在固件堆里永久丢了（每次启动漏这么多）。
 *
 * 这是**唯一**能在真机上直接验证"归还到底生效没有"的手段：没有空闲内存
 * 查询服务，但地址会说话。返回 1 = 往返正常，0 = 没还回来。 */
int nb_fw_roundtrip(uint32_t bytes)
{
    void *a = hp_sys_malloc(bytes);
    void *b;
    if (!a) return -1;                 /* 固件根本给不出这么大的块 */
    hp_sys_free(a);
    b = hp_sys_malloc(bytes);
    if (!b) return 0;
    hp_sys_free(b);
    return a == b ? 1 : 0;
}

#define NB_ARENA_MAX (8u * 1024u * 1024u)  /* 8 MB 上限；之前 1 MB 的硬顶会把 2 MB 请求静默截断 */

/* 帧缓冲：320*240*4。像素从**固件堆**申请，不是 arena（见 nb_fb）。 */
#define FB_BYTES     (320u * 240u * 4u)

static int heap_take(uint32_t bytes)
{
    uint32_t try_size = bytes;

    if (try_size > NB_ARENA_MAX) try_size = NB_ARENA_MAX;
    while (try_size >= NB_ARENA_MIN) {
        void *p = hp_sys_malloc(try_size);
        if (p) {
            if (nbl_arena_init(&g_heap, (uint8_t *)p, try_size) == 0)
                return 1;
            hp_sys_free(p);
            return 0;
        }
        try_size /= 2;          /* the firmware heap may not have it all   */
    }
    return 0;
}

/* --- screen ------------------------------------------------------------- */
void nb_cls(nb_color c) { hp_clear((hp_color)c); }
void nb_pixel(int x, int y, nb_color c) { hp_pixel(x, y, (hp_color)c); }
void nb_fill(int x, int y, int w, int h, nb_color c) { hp_fill_rect(x, y, w, h, (hp_color)c); }
void nb_frame(int x, int y, int w, int h, nb_color c) { hp_rect(x, y, w, h, (hp_color)c); }
void nb_line(int x0, int y0, int x1, int y1, nb_color c) { hp_line(x0, y0, x1, y1, (hp_color)c); }
void nb_text(int x, int y, const char *s, nb_color c) { hp_text(x, y, s, (hp_color)c); }

/* 写代码后的缓存维护只有一处实现：prime_hook.c 的 prime_flush_code_range。
 * 这里过去有一份"按行调用 ROM 例程"的副本，既没有 callee-saved 保护，也
 * 把失败报告成一次屏幕打印——调用方以为成功。 */
void nb_flush_code(void *addr, int bytes)
{
    if (!prime_flush_code_range(addr, bytes > 0 ? (unsigned)bytes : 0u))
        nb_print("[flush] cache helpers not recognised; code not flushed");
}

unsigned nb_self_base(void) { return (unsigned)(uintptr_t)self_base(); }
const unsigned *nb_boot_words(void) { return (const unsigned *)(uintptr_t)self_base(); }

void nb_circle(int cx, int cy, int r, nb_color c) { hp_circle(cx, cy, r, (hp_color)c); }
void nb_fill_circle(int cx, int cy, int r, nb_color c) { hp_fill_circle(cx, cy, r, (hp_color)c); }
int  nb_screen_w(void) { return hp_gfx_w(); }
int  nb_screen_h(void) { return hp_gfx_h(); }

/* --- a very small formatter -------------------------------------------- */
static char *put_c(char *o, char c) { *o++ = c; return o; }

static char *put_s(char *o, const char *s)
{
    while (*s) *o++ = *s++;
    return o;
}

static char *put_u(char *o, uint32_t v, int base, int width, int pad)
{
    char tmp[12];
    int n = 0;
    const char *digits = "0123456789abcdef";
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = digits[v % (uint32_t)base]; v /= (uint32_t)base; }
    while (n < width) tmp[n++] = (char)pad;
    while (n) *o++ = tmp[--n];
    return o;
}

int nb_printf_at(int x, int y, nb_color c, const char *fmt, ...)
{
    char buf[128];
    char *o = buf;
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);

    while (*fmt && o < buf + sizeof buf - 12) {
        if (*fmt != '%') { *o++ = *fmt++; continue; }
        ++fmt;
        int width = 0, pad = ' ';
        if (*fmt == '0') { pad = '0'; ++fmt; }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt++ - '0'); }
        int neg = 0;
        uint32_t v;
        switch (*fmt) {
        case 'd':
            { int32_t sv = __builtin_va_arg(ap, int32_t);
              if (sv < 0) { neg = 1; v = (uint32_t)(-sv); } else v = (uint32_t)sv; }
            if (neg) *o++ = '-';
            o = put_u(o, v, 10, width, pad);
            break;
        case 'u': o = put_u(o, __builtin_va_arg(ap, uint32_t), 10, width, pad); break;
        case 'x': o = put_u(o, __builtin_va_arg(ap, uint32_t), 16, width, pad); break;
        case 'c': *o++ = (char)__builtin_va_arg(ap, int); break;
        case 's': o = put_s(o, __builtin_va_arg(ap, const char *)); break;
        case '%': *o++ = '%'; break;
        default:  *o++ = '%'; *o++ = *fmt; break;
        }
        if (*fmt) ++fmt;
    }
    *o = 0;
    __builtin_va_end(ap);
    hp_text(x, y, buf, (hp_color)c);
    return (int)(o - buf);
}

/* --- line printer ------------------------------------------------------- */
#define NB_LINE_H 14
static int g_px = 6, g_py = 6;
static nb_color g_pc = 0x000000;

void nb_print_at(int x, int y) { g_px = x; g_py = y; }
void nb_print_color(nb_color c) { g_pc = c; }
void nb_print_clear(void) { hp_clear(0xFFFFFF); g_px = 6; g_py = 6; }

void nb_print(const char *s)
{
    int h = nb_screen_h();
    if (g_py + NB_LINE_H > h) {          /* wrap: same as PPL's PRINT */
        hp_clear(0xFFFFFF);
        g_py = 6;
    }
    hp_text(g_px, g_py, s, (hp_color)g_pc);
    g_py += NB_LINE_H;
}

/* Same formatter as nb_printf(x,y,colour,...) but at the line cursor. */
void nb_printf(const char *fmt, ...)
{
    char buf[128];
    char *o = buf;
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);

    while (*fmt && o < buf + sizeof buf - 12) {
        if (*fmt != '%') { *o++ = *fmt++; continue; }
        ++fmt;
        switch (*fmt) {
        case 'd': { int32_t v = __builtin_va_arg(ap, int32_t);
                    if (v < 0) { *o++ = '-'; o = put_u(o, (uint32_t)(-v), 10, 0, ' '); }
                    else o = put_u(o, (uint32_t)v, 10, 0, ' '); break; }
        case 'u': o = put_u(o, __builtin_va_arg(ap, uint32_t), 10, 0, ' '); break;
        case 'x': o = put_u(o, __builtin_va_arg(ap, uint32_t), 16, 0, '0'); break;
        case 's': o = put_s(o, __builtin_va_arg(ap, const char *)); break;
        case 'c': *o++ = (char)__builtin_va_arg(ap, int); break;
        default:  *o++ = '%'; *o++ = *fmt; break;
        }
        if (*fmt) ++fmt;
    }
    *o = 0;
    __builtin_va_end(ap);
    nb_print(buf);
}

/* --- input ------------------------------------------------------------- */
/* INPUT.
 *
 * TWO attempts, two lessons, both learned on hardware:
 *
 *   (1) Patch the firmware's get_event stub at table[0x1003F] with a
 *       trampoline.  Works -- cube3d uses touch this way -- but whether events
 *       arrive depends on WHEN the firmware calls that stub, and while the
 *       patch is installed the OS's own event path runs through our image.  If
 *       the app is killed, the stub is left pointing at freed memory: a machine
 *       that needs a hard reset.
 *
 *   (2) Poll svc 0x10034, which a service-name table calls GetSysKeyState.
 *       The stub exists (verified by disassembly), but a NAME IS NOT A
 *       SIGNATURE.  Called with whatever was in r0..r3, it took the machine
 *       down and rebooted it.
 *
 * THE RULE NOW: the SDK does not call a service whose id *and* calling
 * convention have not been established from the firmware.  Input therefore has
 * exactly one supported implementation -- the event hook -- and it is opt-in
 * per application (HOOK=1).  A build without it reports nb_input_ok() == 0 and
 * returns no keys; silently doing something clever is how we got here.
 */
#define NB_FRAME_MAX 8

/* shared by both builds: nb_delay() opens a new frame, and counters are
 * diagnostic either way */
static int g_polled;
static int g_keys[NB_FRAME_MAX];
static int g_nkeys;
static volatile uint32_t g_events;

#if defined(NB_INPUT_KEYMASK) && NB_INPUT_KEYMASK
extern int hp_svc_test_key_event(void *out);
static unsigned g_mask_raw;          /* 最近一次读到的键盘掩码（诊断/映射用） */
#endif

uint32_t nb_input_events(void) { return g_events; }

#if !defined(NB_INPUT_HOOK) || !NB_INPUT_HOOK
/* KEY INPUT -- by polling the firmware's key state.  No patch, no hook.
 *
 *     svc 0x10034  GetSysKeyState(void *block)   block = 2 x u16
 *
 * The signature is not a guess: the handler was disassembled and it stores two
 * halves of a key word through the pointer it is given.  An earlier version of
 * this file called it with no argument at all, which is why it hard-reset a
 * calculator -- the firmware wrote through whatever r0 happened to hold.
 *
 * What the 32 bits mean (which bit is which key) is still unknown; nb_key()
 * reports the bit number + 1 of the lowest newly-pressed bit, and keymon prints
 * the raw word so the mapping can be read off a device one key at a time.
 */
extern void hp_svc_getkeystate(void *block);

static unsigned g_keyblk[2];       /* 2 x u16, written by the firmware */
static unsigned g_mask_prev;
static unsigned g_mask_now;
static int g_input_state = -1;

#if defined(NB_INPUT_PEND) && NB_INPUT_PEND
/* GetPendEvent 轮询所需的极小工具（钩子构建里自带同名函数，这里独立一份） */
extern int hp_svc_get_pend_event(void *ev);
extern int hp_svc_test_pend_event(void *ev);
extern void hp_svc_clear_all_events(void);
static unsigned p_rd16(const unsigned char *p, int o) { return (unsigned)p[o] | ((unsigned)p[o + 1] << 8); }
static unsigned p_rd32(const unsigned char *p, int o) { return p_rd16(p, o) | (p_rd16(p, o + 2) << 16); }
static nb_touch_point p_pts[NB_FRAME_MAX];
static int p_npts;
static unsigned p_last_type, p_last_key;   /* 最近一个事件的原始字段，供界面诊断 */
#endif

static void pump(void)
{
    unsigned mask, fresh;
    int bit;

    if (g_polled) return;
    g_polled = 1;
    g_nkeys = 0;

#if defined(NB_INPUT_HOOK) && NB_INPUT_HOOK
    /* 事件由钩子回调（nb_on_event）直接写进 ring；这里不取事件、不碰固件。 */
#endif

#if defined(NB_INPUT_PEND) && NB_INPUT_PEND
    /* 非阻塞事件轮询：**不修改固件任何字节**。
     *
     * 主源用 TestPendEvent (0x10046)：旧工程的注释写着它"非阻塞探测 + 处理挂起
     * 事件，返回 1=有事件已处理 / 0=无"，事件缓冲是完整的 ui_event_t(72 B)，
     * 与 GetEvent 同布局。GetPendEvent(0x10040) 旧工程标注"语义不明"，只当备选，
     * 因为它有可能把事件吞掉。
     */
    {
        union { unsigned char b[72]; unsigned w[18]; } evb;   /* ui_event_t：必须 4 字节对齐 */
        unsigned char *ev = evb.b;
        int rounds = 0;

        while (rounds++ < 8 && hp_svc_test_pend_event(ev) != 0) {
            unsigned type = p_rd32(ev, 4);
            ++g_events;
            p_last_type = type;
            if (type == 0x00100010u) {
                p_last_key = p_rd16(ev, 34);
                if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = (int)p_last_key;
            } else if (type == 15u) {
                unsigned count = p_rd16(ev, 24), i;
                if (count > 8u) count = 8u;
                for (i = 0; i < count; ++i) {
                    const unsigned char *m = ev + 28 + i * 12;
                    if (p_rd16(m, 4) != 0u) continue;
                    if (p_npts < NB_FRAME_MAX) {
                        p_pts[p_npts].kind = (int)p_rd16(m, 0);
                        p_pts[p_npts].x = (int)p_rd16(m, 6);
                        p_pts[p_npts].y = (int)p_rd16(m, 8);
                        ++p_npts;
                    }
                }
            }
        }
        if (!g_nkeys && !p_npts) {
            if (hp_svc_get_pend_event(ev) != 0) {     /* 备选源（语义未明，仅兜底）*/
                unsigned type = p_rd32(ev, 4);
                ++g_events;
                p_last_type = type;
                if (type == 0x00100010u) {
                    if (p_rd32(ev, 28) == 16u) {
                        p_last_key = p_rd16(ev, 34);
                        if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = (int)p_last_key;
                    }
                }
            }
        }
        if (g_nkeys || p_npts) return;
    }
#endif

#if defined(NB_INPUT_KEYMASK) && NB_INPUT_KEYMASK
    /* 0x1004B TestKeyEvent：把两半键盘矩阵合成 32 位掩码写进 out+8。
     * 不碰固件、不装钩子——因此没有"槽悬空"和"事件线程被卡住"这两类问题。 */
    {
        unsigned buf[8];
        int i;
        for (i = 0; i < 8; ++i) buf[i] = 0;
        hp_svc_test_key_event(buf);
        mask = buf[2];                       /* out+8 */
        g_mask_raw = mask;
    }
    g_mask_now = mask;
    fresh = mask & ~g_mask_prev;
    g_mask_prev = mask;
    if (fresh) {
        ++g_events;
        /* 位 → 键码。位表取自 prime-player 在真机上实测的 KEY_EVENTS：
         *   ENTER=30  BACK/ESC=4  UP=2  DOWN=12  LEFT=7  RIGHT=8  HELP=3
         * 这几个位对应的是 hpprime.keyboard() 的同一份掩码。 */
        if (fresh & (1u << 2))  { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x03; }
        if (fresh & (1u << 12)) { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x05; }
        if (fresh & (1u << 7))  { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x02; }
        if (fresh & (1u << 8))  { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x04; }
        if (fresh & (1u << 30)) { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x0D; }
        if (fresh & (1u << 4))  { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x01; }
        if (fresh & (1u << 3))  { if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = 0x95; }
    }
    return;
#endif

    g_keyblk[0] = 0;
    g_keyblk[1] = 0;
    hp_svc_getkeystate(g_keyblk);

    mask = (g_keyblk[0] & 0xFFFFu) | ((g_keyblk[1] & 0xFFFFu) << 16);
    g_mask_now = mask;
    fresh = mask & ~g_mask_prev;
    g_mask_prev = mask;
    ++g_events;

    for (bit = 0; bit < 32; ++bit)
        if (fresh & (1u << bit)) {
            if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = bit + 1;
            break;
        }
}

int nb_input_ok(void) { g_input_state = 1; return 1; }   /* polling needs no setup */
unsigned nb_key_mask(void) { pump(); return g_mask_now; }
int nb_poll(void) { g_polled = 0; pump(); return g_nkeys; }
int nb_key(void) { pump(); return g_nkeys ? g_keys[0] : NB_KEY_NONE; }
int nb_key_count(void) { pump(); return g_nkeys; }
int nb_key_at(int index)
{
    pump();
    return (index >= 0 && index < g_nkeys) ? g_keys[index] : NB_KEY_NONE;
}
uint32_t nb_input_dropped(void) { return 0; }   /* 这条路径没有环，不会丢 */
#if defined(NB_INPUT_PEND) && NB_INPUT_PEND
int nb_touch_count(void) { pump(); return p_npts; }
int nb_touch_at(int i, int *x, int *y, int *kind)
{
    pump();
    if (i < 0 || i >= p_npts) return 0;
    if (x) *x = p_pts[i].x;
    if (y) *y = p_pts[i].y;
    if (kind) *kind = p_pts[i].kind;
    return 1;
}
#else
int nb_touch_count(void) { return 0; }        /* touch needs the event path */
int nb_touch_at(int i, int *x, int *y, int *k) { (void)i; (void)x; (void)y; (void)k; return 0; }
#endif

#else  /* ---- hook build: full events, including touch ---- */

#define NB_RING 64
#define NB_KIND_KEY   1
#define NB_KIND_TOUCH 2
typedef struct { unsigned short kind, a, b, c; } nb_ring_item;

static volatile nb_ring_item g_ring[NB_RING];
static volatile int g_head, g_tail;
static nb_touch_point g_pts[NB_FRAME_MAX];
static int g_npts;
static int g_hook_state = -1;

/* BYTE offsets, exactly as sdk/src/hp_input.c does it.  Reading these as
 * 32-bit word indices is what scrambled the key codes: the scan code lives at
 * BYTE 34, which is the high half of the word at BYTE 32 -- not data[34]. */
static unsigned rd16(const unsigned char *p, int off)
{
    return (unsigned)p[off] | ((unsigned)p[off + 1] << 8);
}
static unsigned rd32(const unsigned char *p, int off)
{
    return rd16(p, off) | (rd16(p, off + 2) << 16);
}

static volatile uint32_t g_dropped;      /* 环满丢掉的事件数（应恒为 0） */

static void ring_push(unsigned kind, unsigned a, unsigned b, unsigned c)
{
    int next = (g_head + 1) % NB_RING;
    if (next == g_tail) { ++g_dropped; return; }
    g_ring[g_head].kind = (unsigned short)kind;
    g_ring[g_head].a = (unsigned short)a;
    g_ring[g_head].b = (unsigned short)b;
    g_ring[g_head].c = (unsigned short)c;
    g_head = next;
}

/* 返回 get_event 的 1/0 —— 固件的桩本来就把这个值留在 r0 交给调用者；
 * 我们的替身若返回 void，会把 r0 覆盖成垃圾，固件于是认为"没有事件"，
 * 再也不来敲这个 slot（这正是真机上"按键完全没反应"的原因）。 */
/* 把事件内容搬进环形队列。**只解码，不取事件**——
 * 取事件由调用的一方负责（见下面两个入口的区别）。 */
static void nb_decode_event(const unsigned char *p)
{
    unsigned type, count, i;

    ++g_events;
    type = rd32(p, 4);
    if (type == 0x00100010u) {
        if (rd32(p, 28) == 16u)                 /* key down */
            ring_push(NB_KIND_KEY, rd16(p, 34), 0, 0);
        return;
    }
    if (type != 15u) return;
    count = rd16(p, 24);
    if (count > 8u) count = 8u;
    for (i = 0; i < count; ++i) {
        const unsigned char *m = p + 28 + i * 12;
        if (rd16(m, 4) != 0u) continue;         /* invalid slot */
        ring_push(NB_KIND_TOUCH, rd16(m, 0), rd16(m, 6), rd16(m, 8));
    }
}

/* 常驻中继用：中继**已经**替我们调过 get_event(ev) 了，这里只解码。
 *
 * 以前这里还多调了一次 prime_sys_get_event()——那是"钩子直接顶替固件桩"的
 * 老架构需要的（桩被替换掉，回调必须自己取）。换成中继之后，第二次调用会
 * **阻塞等待下一个事件**，把 OS 事件线程卡在这里：真机表现就是按键不灵敏，
 * 以及一按键就重启。 */
static volatile unsigned g_in_hook;

/* 槽被完全替换，所以回调必须自己取事件。
 *
 * g_in_hook（映像内）与 b->inflight（启动记录里）同步维护：退出时用前者等
 * 静默，装载器用后者判断"能不能覆盖这块映像"。 */
static int nb_on_event(void *event)
{
    int got;
    nb_boot *b = boot_record();

    ++g_in_hook;                          /* 第一条指令就计数，尽量缩小窗口 */
    b->inflight = g_in_hook;
    got = prime_sys_get_event(event);
    nb_decode_event((const unsigned char *)event);
    --g_in_hook;
    b->inflight = g_in_hook;
    return got;
}

static void ensure_hook(void)
{
    nb_boot *b = boot_record();

    if (g_hook_state >= 0) return;
    g_hook_state = prime_hook_install(nb_on_event) ? 1 : 0;
    if (g_hook_state == 1) {
        /* 把槽的原始 16 字节也交给装载器。下一次会话若发现槽还指着我们
         * （上一次没走完退出流程），它可以先还原槽再覆盖映像。 */
        prime_hook_saved_slot(b->saved_slot);
        b->inflight = 0;
    }
    g_tail = g_head;
}

int nb_input_ok(void) { ensure_hook(); return g_hook_state == 1; }

unsigned nb_key_mask(void)
{
#if defined(NB_INPUT_KEYMASK) && NB_INPUT_KEYMASK && !(defined(NB_INPUT_HOOK) && NB_INPUT_HOOK)
    pump();
    return g_mask_raw;
#else
    /* 事件通道下没有"键盘掩码"这个量：真机实测 TestKeyEvent 在原生应用里
     * 不返回有效掩码。这里如实返回 0，而不是返回一个从未被赋值的变量。 */
    return 0;
#endif
}

static void pump(void)
{
    /* 一帧内多次 nb_key() 必须给同一个答案（这是 g_polled 的用途），
     * 所以"已抽过"就返回上一份快照。
     *
     * 但**期间来了新事件就必须重新抽**。以前这里只看 g_polled，而 g_polled
     * 只有 nb_poll() / nb_delay() 会清；于是"循环里只调 nb_key()、节流交给
     * 共享库（库内部走 svc sleep）"的应用，从第一次之后快照就永远停在空的
     * 状态上——按键全被吃掉，而屏幕、渲染、退出码全都正常。真机上 nmarkdown
     * 就这么"能显示、不响应"了很久。这个条件让任何调用方都不会再卡死：
     * 环里没新事件 = 沿用本帧快照；有新事件 = 立刻重抽。 */
    if (g_polled && g_head == g_tail) return;
    g_polled = 1;
    g_nkeys = 0;
    g_npts = 0;
    ensure_hook();
    while (g_tail != g_head) {
        nb_ring_item it = g_ring[g_tail];
        g_tail = (g_tail + 1) % NB_RING;
        if (it.kind == NB_KIND_KEY) {
            if (g_nkeys < NB_FRAME_MAX) g_keys[g_nkeys++] = (int)it.a;
        } else if (g_npts < NB_FRAME_MAX) {
            g_pts[g_npts].kind = (int)it.a;
            g_pts[g_npts].x = (int)it.b;
            g_pts[g_npts].y = (int)it.c;
            g_npts++;
        }
    }
}

int nb_poll(void) { g_polled = 0; pump(); return g_nkeys + g_npts; }
int nb_key(void) { pump(); return g_nkeys ? g_keys[0] : NB_KEY_NONE; }
/* 一帧里可能来了不止一个键。以前只有 nb_key()，多出来的键被静默丢掉——
 * 快速连按（或按住不放）时这就是"按键丢失"的来源。 */
int nb_key_count(void) { pump(); return g_nkeys; }
int nb_key_at(int index)
{
    pump();
    return (index >= 0 && index < g_nkeys) ? g_keys[index] : NB_KEY_NONE;
}
uint32_t nb_input_dropped(void) { return g_dropped; }
int nb_touch_count(void) { pump(); return g_npts; }
int nb_touch_at(int index, int *x, int *y, int *kind)
{
    pump();
    if (index < 0 || index >= g_npts) return 0;
    if (x) *x = g_pts[index].x;
    if (y) *y = g_pts[index].y;
    if (kind) *kind = g_pts[index].kind;
    return 1;
}

#endif /* NB_INPUT_HOOK */

int nb_wait_key_ms(int ms)
{
    int waited = 0;
    for (;;) {
        int k = nb_key();
        if (k != NB_KEY_NONE) return k;
        if (g_quit) return NB_KEY_NONE;          /* nb_quit() 必须能打断等待 */
        if (ms >= 0 && waited >= ms) return NB_KEY_NONE;
        nb_delay(8);
        waited += 8;
    }
}

int nb_wait_key(void) { return nb_wait_key_ms(-1); }
/* 等"离开"键：ESC(0x01) 或 ON(0x83)，与原版应用的特判一致。
 * 注意：这两个键在**没有装钩子**时会被固件消费、应用看不到；钩子装上后
 * 它们会作为普通按键事件到达（原版 mandelbrot.c 就是这么退出的）。 */
void nb_wait_esc(void) { while (!NB_KEY_IS_EXIT(nb_wait_key())) { } }

/* --- time --------------------------------------------------------------- */
void nb_delay(int ms)
{
    if (ms > 0) { hp_sys_sleep((unsigned)ms); g_ms += (uint32_t)ms; }
    g_polled = 0;              /* the next call sees a fresh event snapshot */
}

uint32_t nb_millis(void) { return g_ms; }

/* --- files -------------------------------------------------------------- */
void *nb_open(const char *name, const char *mode)
{
    const char *dir;
    char path[192];
    char *o = path;
    unsigned fd;

    /* A bare name means "a file next to this application".  The firmware's
     * relative paths resolve against its own working directory, which is not
     * what an application means, so the app directory is prepended here. */
    if (!name) return 0;
    dir = nb_app_dir();
    if (name[0] != '\\' && name[0] != '/' && !(name[0] && name[1] == ':') && dir[0]) {
        const char *p = dir;
        while (*p && o < path + sizeof path - 2) *o++ = *p++;
        if (o > path && o[-1] != '\\') *o++ = '\\';
        while (*name && o < path + sizeof path - 1) *o++ = *name++;
        *o = 0;
        name = path;
    }

    fd = hp_sys_fopen(name, mode);
    if (!fd && mode && (mode[0] == 'w' || mode[0] == 'a' || mode[0] == 'r')) {
        /* 有的固件版本的 fopen 不认 "b"：真机上 "wb" 直接失败，
         * 去掉它再试一次（文本/二进制在这台机器上没有区别）。 */
        char m[4];
        int i = 0, j;
        for (j = 0; mode[j] && i < 3; ++j)
            if (mode[j] != 'b') m[i++] = mode[j];
        m[i] = 0;
        fd = hp_sys_fopen(name, m);
    }
    return fd ? (void *)(uintptr_t)fd : 0;
}

int nb_read(void *f, void *dst, int bytes)
{
    /* fread(buf, nmemb, size, fd) returns the number of ITEMS read, so the
     * item size must be 1 for the return value to be a byte count -- which is
     * what this function promises.  Getting that backwards makes every read
     * report "1 byte" and look like a short file. */
    return (int)hp_sys_fread((unsigned)(uintptr_t)dst, 1, (unsigned)bytes,
                             (unsigned)(uintptr_t)f);
}

int nb_write(void *f, const void *src, int bytes)
{
    return (int)hp_sys_fwrite((unsigned)(uintptr_t)src, 1, (unsigned)bytes,
                              (unsigned)(uintptr_t)f);
}

int nb_seek(void *f, int offset, int whence)
{
    return (int)hp_sys_fseek((unsigned)(uintptr_t)f, (unsigned)offset, whence);
}

int nb_size(void *f) { return (int)hp_sys_filesize((unsigned)(uintptr_t)f); }
void nb_close(void *f) { hp_sys_fclose((unsigned)(uintptr_t)f); }

/* --- misc --------------------------------------------------------------- */
const char *nb_app_dir(void)
{
    nb_boot *b = boot_record();
    return (b->magic == NB_BOOT_MAGIC && b->app_dir) ? (const char *)(uintptr_t)b->app_dir : "";
}

void nb_version(int *major, int *minor) { if (major) *major = 1; if (minor) *minor = 0; }

int  nb_should_quit(void) { return g_quit; }
/* 置退出标志。所有阻塞等待都检查它，所以从任意回调/任意位置调用都会生效。 */
void nb_quit(void) { g_quit = 1; }

/* --- entry -------------------------------------------------------------- */
__attribute__((weak)) void nb_init(void) { }

__attribute__((section(".text.start"), used))
int nb_start(void)
{
    nb_boot *b = boot_record();

    g_ms = 0;
    g_heap.arena = 0;
    g_heap.arena_size = 0;
    g_heap.used = 0;
    g_heap.watermark = 0;

    /* 1) screen.  Everything below draws through hp_gfx, so it comes first. */
    if (!hp_gfx_init())
        return 1;

    /* 2) memory is only RESERVED here, not taken: the arena is carved out on
     *    the first nb_alloc(), so an application that never allocates never
     *    touches the firmware's allocator. */
    g_want = (b->magic == NB_BOOT_MAGIC && b->arena_size) ? b->arena_size
                                                         : NB_ARENA_DEFAULT;

    /* 3) the application.  Input is not touched either: the hook is installed
     *    on the first nb_key()/nb_touch_*() call. */
    nb_init();
    nb_main();

#if defined(NB_INPUT_HOOK) && NB_INPUT_HOOK
    if (g_hook_state == 1) {
        int i2;

        /* 1) 还原槽。prime_hook_remove 会按范围 clean 后写回原始 16 字节，
         *    所以内存里不再残留指向本映像的 trampoline —— 这正是过去
         *    "退出后约 1/3 概率重启"的来源：脏在 D-cache 里的 trap 在之后
         *    某次淘汰时被写回内存，槽又变回"跳向已释放的映像"。
         *
         * 2) 等固件里还在我们回调中的线程走完（g_in_hook 归零）。
         *
         * 3) 按 NB_KEEP_IMAGE 决定映像去留。默认释放：槽已还原、也没有线程
         *    在映像里，映像此刻不可达，释放是安全的。 */
        prime_hook_remove();
        for (i2 = 0; i2 < 40; ++i2) {
            if (g_in_hook == 0) break;
            hp_sys_sleep(10);
        }
        b->inflight = 0;
        /* 只有"槽已还原 + 没有线程在映像里"同时成立才敢释放。任何一条不成立
         * 就保留映像：多占 81 KB 是可接受的代价，重启不是。 */
        if (NB_KEEP_IMAGE || g_in_hook != 0)
            b->flags |= 1u;                    /* 装载器不要释放映像 */
        else
            b->flags &= ~1u;
    }
#endif

    /* 钩子已经还原、也等过静默期了，现在把帧缓冲/arena 交还固件。
     * 若上面发现"OS 线程可能还在我们的代码里"，就不能还 arena（映像要继续留着）。 */
#if defined(NB_NO_EXIT_FREE) && NB_NO_EXIT_FREE
    /* 对照构建：退出时什么都不还。用来二分"重启是释放引起的还是中继引起的"。 */
    (void)nb_release_resources;
#else
    /* 注意：bit0 只表示"不要释放**映像**"（由装载器读），
     * 不能拿来当 arena 的开关——之前混用导致 arena 每次都被留下（1 MB/次）。
     * arena 与帧缓冲每次退出都还，与 bit0 无关。 */
    nb_release_resources(0);

    /* 还完之后必须**确实是 0**。以前这一步没有检查，于是"退出时漏了一块"
     * 只能靠人在真机上看内存指示器才发现。现在漏了就把退出码改成 199——
     * 装载器会打印 `[loader] <app> returned 199`，一条不需要文件系统的
     * 硬证据。返回码本来就是 0 的才改，不覆盖应用自己的错误码。 */
    if (nb_leak_bytes() != 0 && g_exit_code == 0) g_exit_code = 199;
#endif

    /* 把"我们写过的内存"写回主存，然后才还给固件。
     *
     * 只清两段：启动记录（flags/saved_slot）与 .data/.bss。.text/.rodata 是
     * 只读的，脏不了，扫它们纯属浪费——整块 158 KB 扫一遍会让退出肉眼可见地
     * 变慢，而实际需要写回的只有几十 KB。
     *
     * 为什么必须清：装载器下一次是用**旁路缓存**的方式往里写代码、零 .bss，
     * 我们残留的脏行若在那之后才淘汰，就会把它的内容盖掉。 */
    prime_clean_range((void *)(uintptr_t)nb_boot_area, 64u);
    /* __data_start/__image_end 是链接期绝对值（映像按 0 链接），**不是**运行期
     * 地址：必须加上本映像的加载地址，否则这段 clean 会跑到 ROM 的同一偏移上，
     * 一声不响地什么都不做。nb_boot_area 是真符号，所以上面那行不需要加。 */
    prime_clean_range((void *)(uintptr_t)(self_base() + (uintptr_t)__data_start),
                      (unsigned)(uintptr_t)__image_end -
                      (unsigned)(uintptr_t)__data_start);

    /* 返回码由应用决定：装载器会把它打印成 "[loader] <app> returned N"。
     * 这是真机上**唯一不依赖文件系统**的诊断通道——没有控制台、写盘又可能
     * 失败，但这一行一定会出现。 */
    return g_exit_code;
}

int nb_cache_ok(void) { return prime_cache_ok(); }

/* Logging is OFF by default.  Writing a file from inside a native app means an
 * SVC into the firmware's file layer, which on this platform can block (and on
 * one firmware build it did, during bring-up).  Turn it on when you need it:
 *     make LOG=1
 * and read <app>/log.txt afterwards. */

/* --- frame buffer ------------------------------------------------------- */
static nb_color *g_fb;
static hp_grob    *g_grob;

nb_color *nb_fb(void)
{
    /* A full-frame buffer that is also the SDK's DRAW TARGET: every drawing
     * call lands here and nb_present() pushes it once, which is what removes
     * the erase-then-redraw flicker.
     *
     * The pixels come from the FIRMWARE heap, not the arena.  They used to come
     * from the arena and that silently broke every app that loads a module:
     * 320*240*4 = 307,200 B of framebuffer + a 175 KB module does not fit in a
     * 448 KB arena, so nb_lib_open() was refused and the app bailed out at
     * startup. */
    if (!g_grob) {
        unsigned  *px;
        hp_grob   *g  = (hp_grob *)hp_sys_malloc((unsigned)sizeof(hp_grob));
        unsigned   i;

        /* arena 先拿定：nb_fb() 往往在第一次 nb_alloc() 之前被调用，
         * 否则状态条会先显示 0K。 */
        if (!g_heap.arena) heap_take(g_want);
        px = (unsigned *)hp_sys_malloc(FB_BYTES);
        if (!px || !g) return 0;
        for (i = 0; i < 320u * 240u; ++i) px[i] = 0;
        g->w = 320;
        g->h = 240;
        g->px = px;
        g_grob = g;
        hp_grob_select(g_grob);
        g_fb = (nb_color *)px;
    }
    return g_fb;
}

/* 退出清理：把"我们借走的东西"全部还回去。
 *
 * 三样东西必须还，否则下一次启动会看到它们的残骸：
 *   1. **绘制目标**：固件把 g_tgt/g_tw/g_th 当全局用，我们 blit 完若不指回屏幕，
 *      退出后固件继续往我们的缓冲区画 —— 那块内存已经释放，就是不折不扣的重启。
 *   2. **帧缓冲**（320x240x4 + grob 头）：从固件堆申请的，不还就每次启动漏 300 KB。
 *   3. **arena**：整块从固件堆取走，不还就每次启动漏掉整个 arena（实测真机
 *      "系统内存有泄漏"就是它）。
 *
 * 注意次序：先指回屏幕，再释放缓冲，最后放 arena。 */
/* 退出时**还欠固件堆多少**。正常应为 0；非 0 就是每次启动的净泄漏。
 * 三个来源：回退块、arena、帧缓冲（+grob）。 */
uint32_t nb_leak_bytes(void)
{
    uint32_t n = g_fw_live;
    if (g_heap.arena) n += g_heap.arena_size;
    if (g_grob) n += (uint32_t)sizeof(hp_grob) + FB_BYTES;
    return n;
}
uint32_t nb_fw_blocks_live(void) { return (uint32_t)g_fw_blocks; }
uint32_t nb_fw_unlisted(void) { return g_fw_unlisted; }

static void nb_release_resources(int keep_arena)
{
    int i;

    /* 回退块先还：它们不在 arena 里，以前从来没被还过。 */
    for (i = 0; i < NB_FW_TRACK; ++i) {
        if (g_fw_block[i] != 0) {
            void *p = g_fw_block[i];
            g_fw_block[i] = 0;
            --g_fw_blocks;
            fw_block_free((void *)((unsigned char *)p + NB_FW_HDR));
        }
    }

    if (g_grob) {
        hp_grob_select(0);                     /* 目标必须回到屏幕，否则固件往我们的缓冲画 */
        if (g_grob->px) hp_sys_free(g_grob->px);
        hp_sys_free(g_grob);
        g_grob = 0;
        g_fb = 0;
    }
    if (!keep_arena && g_heap.arena) {          /* arena 归还固件 */
        hp_sys_free(g_heap.arena);
        g_heap.arena = 0;
        g_heap.arena_size = 0;
        g_heap.used = 0;
        g_heap.watermark = 0;
    }
}

void nb_present(void)
{
    if (!g_grob) return;
    hp_grob_select(0);                 /* blit 目标是屏幕 */
    hp_grob_blit(g_grob, 0, 0);
    hp_grob_select(g_grob);            /* 继续往缓冲里画 */
}

#if !defined(NB_LOG_ENABLE) || !NB_LOG_ENABLE
void nb_log(const char *s) { (void)s; }
void nb_logf(const char *fmt, ...) { (void)fmt; }
#else
void nb_log(const char *s)
{
    char path[96];
    const char *dir = nb_app_dir();
    int n = 0, i;

    /* relative paths do not resolve reliably from a native app -- the working
     * directory belongs to the loader -- so the log goes next to the image */
    if (!dir || !*dir) return;
    for (i = 0; dir[i] && n < (int)sizeof path - 10; ++i) path[n++] = dir[i];
    path[n++] = '\\';
    path[n++] = 'l'; path[n++] = 'o'; path[n++] = 'g';
    path[n++] = '.'; path[n++] = 't'; path[n++] = 'x'; path[n++] = 't';
    path[n] = 0;

    void *f = nb_open(path, "ab");
    if (!f) return;
    nb_write(f, s, (int)__builtin_strlen(s));
    nb_write(f, "\n", 1);
    nb_close(f);
}

void nb_logf(const char *fmt, ...)
{
    char buf[160];
    char *o = buf;
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    while (*fmt && o < buf + sizeof buf - 12) {
        if (*fmt != '%') { *o++ = *fmt++; continue; }
        ++fmt;
        switch (*fmt) {
        case 'd': { int32_t v = __builtin_va_arg(ap, int32_t);
                    if (v < 0) { *o++ = '-'; o = put_u(o, (uint32_t)(-v), 10, 0, ' '); }
                    else o = put_u(o, (uint32_t)v, 10, 0, ' '); break; }
        case 'u': o = put_u(o, __builtin_va_arg(ap, uint32_t), 10, 0, ' '); break;
        case 'x': o = put_u(o, __builtin_va_arg(ap, uint32_t), 16, 0, '0'); break;
        case 's': o = put_s(o, __builtin_va_arg(ap, const char *)); break;
        default:  *o++ = '%'; *o++ = *fmt; break;
        }
        if (*fmt) ++fmt;
    }
    *o = 0;
    __builtin_va_end(ap);
    nb_log(buf);
}
#endif

#if defined(NB_INPUT_PEND) && NB_INPUT_PEND
unsigned nb_last_event_type(void) { pump(); return p_last_type; }
unsigned nb_last_event_key(void)  { pump(); return p_last_key; }
void     nb_clear_events(void)    { hp_svc_clear_all_events(); p_last_type = p_last_key = 0; }
#else
unsigned nb_last_event_type(void) { return 0; }
unsigned nb_last_event_key(void)  { return 0; }
void     nb_clear_events(void)    { }
#endif
