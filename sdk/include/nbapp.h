/* nbapp.h -- the whole application SDK in one header.
 *
 * Write ONE function.  Everything else is the build's job:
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
 * `make` then produces hello.hpappdir/ ready to drag onto the calculator.
 *
 * WHAT YOU DO NOT HAVE TO WRITE: the entry point, the loader glue, the heap,
 * the arena bookkeeping, the graphics and input init, the error handling, the
 * .hpapp/.hpappprgm metadata, or the main.py stub.  If you find yourself
 * writing any of those, it belongs in this SDK instead.
 *
 * DESIGN RULES (they are not negotiable, because your app will be loaded at an
 * address it was not linked at, on a machine with no MMU):
 *
 *   - no threads, no signals, no OS services you did not ask for;
 *   - everything you get from nb_alloc() comes from one block we carve out
 *     once, so the firmware's leaky heap sees a single request per session;
 *   - every call that can fail says so; nothing returns a plausible zero.
 */
#ifndef NBAPP_H
#define NBAPP_H

#include <stdint.h>
#include <stddef.h>

/* ------------------------------------------------------------------ colours
 * 0xRRGGBB.  The screen is 320x240, 16-bit colour, written directly. */
typedef uint32_t nb_color;

#define NB_BLACK   0x000000u
#define NB_WHITE   0xFFFFFFu
#define NB_RED     0xC00000u
#define NB_GREEN   0x00A000u
#define NB_BLUE    0x0000C0u
#define NB_GREY    0x808080u
#define NB_YELLOW  0xE0C000u

/* -------------------------------------------------------------------- keys
 * ONLY "no key" is defined here.
 *
 * The numbers reported earlier (Esc 0, arrows 1-4, Enter 12) turned out to be
 * readings from the WRONG event field -- the scan code lives at BYTE offset 34
 * (the high half of the word at byte 32), not at word index 34.  With the
 * parsing fixed the real codes are still being measured.
 *
 * Inventing names for unverified codes is how the SDK silently lies, so there
 * are none: nb_key() returns NB_KEY_NONE or the firmware's raw code, and an
 * application decides what it means.  Names go in once a device has confirmed
 * them.
 */
#define NB_KEY_NONE   (-1)

/* Key codes -- the firmware's physical scan codes, from hp_input.h's table
 * (hardware verified) and confirmed by the old keymon's measurements
 * (archive/org-docs/keymap.md: apps=177, plot=178, num=179, arrows=2..5,
 * backspace=12, enter=13, space=32 -- identical numbers).
 *
 * ON and ESC *do* reach an application that has the event hook installed: the
 * original apps (legacy .../primetcc/examples/mandelbrot.c) exit on
 * `key == HP_KEY_ON || key == HP_KEY_ESC`, i.e. 0x83 / 0x01.  The earlier
 * remark "ON/Esc cannot be measured" only meant the old keymon quit before it
 * could print them.  Without the hook the firmware consumes them and leaves
 * the app, which is why polling never sees them.
 */
#define NB_KEY_NONE      (-1)
#define NB_KEY_ESC       0x01
#define NB_KEY_LEFT      0x02
#define NB_KEY_UP        0x03
#define NB_KEY_RIGHT     0x04
#define NB_KEY_DOWN      0x05
#define NB_KEY_BACKSPACE 0x0C
#define NB_KEY_ENTER     0x0D
#define NB_KEY_SPACE     0x20
#define NB_KEY_ON        0x83      /* ON / Cancel: the other exit key */
#define NB_KEY_HOME      0xE047    /* reported by the old keymon as 57415 */

/* function keys */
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

/* "the user asked to leave" -- both exit keys, same test the originals used */
#define NB_KEY_IS_EXIT(k) ((k) == NB_KEY_ESC || (k) == NB_KEY_ON)

/* ============================== the application ========================== */

/* YOU implement this.  Returning from it exits the application cleanly and
 * hands the screen back to the firmware. */
void nb_main(void);

/* Optional: called once before nb_main() if you define it (weak). */
void nb_init(void);

/* Leave early from anywhere; never returns. */
void nb_quit(void);
/* Poll this in long loops so the app can leave politely. */
int  nb_should_quit(void);
/* 设置 nb_start 的返回码：装载器会打印 "[loader] <app> returned N"。
 * 真机上没有控制台、写盘也可能失败，这一行是最可靠的诊断通道。 */
void nb_set_exit_code(int code);

/* ============================== screen =================================== */

void nb_cls(nb_color c);
void nb_pixel(int x, int y, nb_color c);
void nb_fill(int x, int y, int w, int h, nb_color c);
void nb_frame(int x, int y, int w, int h, nb_color c);
void nb_line(int x0, int y0, int x1, int y1, nb_color c);
void nb_text(int x, int y, const char *s, nb_color c);
void nb_circle(int cx, int cy, int r, nb_color c);
void nb_fill_circle(int cx, int cy, int r, nb_color c);

/* Flush the data cache and invalidate the instruction cache for a range.
 * Call this after writing machine code anywhere. Verify-before-call: if the
 * ROM's cache helpers are not where we expect, it does nothing and says so. */
void nb_flush_code(void *addr, int bytes);

/* Where this image was actually loaded, and the boot record the loader wrote.
 * Diagnostic only. */
unsigned nb_self_base(void);
const unsigned *nb_boot_words(void);

/* --- firmware font ------------------------------------------------------
 * The firmware image ships a real bitmap font (BDF text, HP_mini 6x8).  These
 * parse it IN PLACE -- nothing is embedded or copied -- and draw into the same
 * framebuffer as the rest of the SDK.  Call nb_fwfont_attach_scan() once.
 *
 * If the font is absent, nb_text_fw() silently falls back to the built-in 5x8
 * font, so text never disappears. */
int  nb_fwfont_attach(const char *bdf, unsigned span);
int  nb_fwfont_attach_scan(void);
int  nb_fwfont_ready(void);
int  nb_fwfont_height(void);
int  nb_fwfont_width(const char *s);
int  nb_text_fw(int x, int baseline, const char *s, nb_color c, int scale);

/* --- line printer -------------------------------------------------------
 * The shape most PPL / MicroPython code is written in: print a line, print the
 * next one below it, wrap at the bottom.  nb_print() advances by one line. */
void nb_print(const char *s);            /* one line at the cursor        */
void nb_printf(const char *fmt, ...);    /* formatted, one line           */
void nb_print_at(int x, int y);          /* move the cursor               */
void nb_print_color(nb_color c);         /* colour for following lines    */
void nb_print_clear(void);               /* clear screen and rewind       */
/* Small formatter: %d %u %x %s %c, no libc needed. Returns the width drawn. */
int  nb_printf_at(int x, int y, nb_color c, const char *fmt, ...);
int  nb_screen_w(void);
int  nb_screen_h(void);

/* ============================== input ==================================== */

/* --- off-screen frame buffer and one blit -------------------------------
 * For applications that redraw the whole screen (3D, games).  Costs
 * 320*240*4 bytes from the arena -- raise ARENA in the Makefile if you use it. */
nb_color *nb_fb(void);            /* NULL if the arena is too small */
void      nb_present(void);       /* copy the whole buffer to the LCD     */

/* --- touch -------------------------------------------------------------- */
#define NB_TOUCH_DOWN 1
#define NB_TOUCH_MOVE 2
#define NB_TOUCH_UP   8

typedef struct nb_touch_point { int x, y, kind; } nb_touch_point;

/* How many touch points arrived since the last call (0 otherwise). */
int nb_touch_count(void);
/* Read one of them; returns 1 when it exists. */
int nb_touch_at(int index, int *x, int *y, int *kind);

/* Call once per frame if you want keys and touch from the same snapshot;
 * nb_key()/nb_touch_*() poll on their own otherwise. */
int  nb_poll(void);
/* 1 when input is actually available; call it if a key never arrives. */
int  nb_input_ok(void);
/* How many times the firmware called our input callback.  0 means the hook is
 * installed but the OS is not dispatching to it -- a different problem from
 * "we received events and parsed them wrongly". */
uint32_t nb_input_events(void);
/* Raw keyboard bitmask from the firmware (svc 0x10034).  nb_key() reports the
 * BIT NUMBER + 1 of the lowest newly-pressed bit, which is stable per firmware
 * and enough for edge detection. */
unsigned nb_key_mask(void);

/* Scan code of the first key pressed since the last poll, or NB_KEY_NONE.
 *
 * FRAME CONTRACT: nb_key()/nb_touch_*() take one snapshot per frame.  The
 * snapshot is released by nb_poll() or nb_delay().  If your loop never calls
 * either -- e.g. the throttling lives inside a shared library that sleeps with
 * its own SVC -- call nb_poll() at the top of every iteration, or keys will
 * stop arriving after the first frame.  (Since 2026-12 the snapshot also
 * releases itself as soon as a new event is queued, so a missing nb_poll() is
 * no longer fatal; call it anyway, it is what makes "one frame" well defined.) */
int  nb_key(void);
/* How many keys arrived in this frame's snapshot (>= 1 when nb_key() is not
 * NB_KEY_NONE).  A frame can carry several keys; nb_key() only gives the first. */
int  nb_key_count(void);
/* The index-th key of this frame's snapshot, or NB_KEY_NONE. */
int  nb_key_at(int index);
/* Events dropped because the 64-entry ring was full.  Must stay 0; a rising
 * value means the app is not draining input often enough. */
uint32_t nb_input_dropped(void);
/* Block until a key is pressed; returns its code. */
int  nb_wait_key(void);
/* Block until a key is pressed or `ms` elapse; NB_KEY_NONE on timeout. */
int  nb_wait_key_ms(int ms);
/* Block until Esc.  The polite way out of an example. */
void nb_wait_esc(void);

/* ============================== time ===================================== */

void     nb_delay(int ms);
uint32_t nb_millis(void);          /* milliseconds since the app started */

/* ============================== memory =================================== */

/* One carve-out, then our own allocator: the firmware's heap sees a single
 * request per session no matter how much you allocate after that. */
void *nb_alloc(uint32_t bytes);
void  nb_free(void *ptr);
/* 退出时还欠固件堆多少字节（正常为 0）。诊断"每次启动漏一点"用：
 * 在 nb_main() 返回前读它，非 0 就是本应用没还干净。 */
uint32_t nb_leak_bytes(void);
/* arena 的地址：连续两次启动若相同，说明上一次把 arena 还回去了。 */
uint32_t nb_heap_addr(void);
/* 固件堆往返探测：1 = 归还后被复用，0 = 没还回来，-1 = 固件给不出这么大。 */
int nb_fw_roundtrip(uint32_t bytes);
uint32_t nb_fw_blocks_live(void);   /* 仍在使用的固件回退块数 */
uint32_t nb_fw_unlisted(void);      /* 记账表满而没记上的块数（应为 0） */

uint32_t nb_heap_used(void);
uint32_t nb_heap_size(void);   /* bytes carved out of the firmware heap */
int      nb_cache_ok(void);     /* 固件缓存例程可识别 = 1（写代码后能真正刷新） */
uint32_t nb_alloc_size(void *p);      /* 块的可用字节数（realloc 用）      */
uint32_t nb_alloc_fallbacks(void);    /* 回退到固件堆的次数；>0 = arena 不够 */
unsigned nb_last_event_type(void);    /* 最近事件的 type 字段（诊断用）   */
unsigned nb_last_event_key(void);     /* 最近按键的原始码（诊断用）       */
void     nb_clear_events(void);       /* 清空挂起事件（PEND 模式）        */
uint32_t nb_alloc_fail_max(void);
uint32_t nb_fw_live(void);            /* 当前占用固件堆的字节；泄漏看它   */
uint32_t nb_fw_peak(void);            /* 固件堆占用峰值                   */
uint32_t nb_heap_peak(void);

/* ============================== files ==================================== */

/* Paths are ASCII and relative to the application folder unless they start
 * with a drive letter, e.g. "log.txt" or "C:\\DATA\\notes.txt". */
void *nb_open(const char *name, const char *mode);   /* NULL on failure */
int   nb_read(void *f, void *dst, int bytes);
int   nb_write(void *f, const void *src, int bytes);
int   nb_seek(void *f, int offset, int whence);
int   nb_size(void *f);
void  nb_close(void *f);

/* Append one line to <app>/log.txt -- the quickest way to see what happened
 * when the screen is busy or the app died early. */
void nb_log(const char *s);
void nb_logf(const char *fmt, ...);

/* ============================== loaded modules ===========================
 * A module is a separate file on the card -- a font rasteriser, a widget
 * library -- that an application opens AT RUN TIME and calls through an offset
 * table.  None of its code is linked into the application, and no symbol is
 * resolved at run time; that is the whole point of it being a module.
 *
 * What the runtime does for you, once per module, in nb_lib_open():
 *
 *   - copies the image out of the file into one block from your arena;
 *   - zeroes the image's .bss (it is not in the file);
 *   - applies the relocations the module declared (adds the load address to
 *     each listed word) -- and applies nothing it was not told about, because
 *     a loader without a dynamic linker must refuse what it cannot do;
 *   - flushes the caches, since the image was just written to memory that may
 *     have held other code a moment ago.
 *
 * Load the same file twice and you get two independent instances.  Close it
 * and every byte comes back to your arena: `nb_heap_used()` before and after a
 * cycle is the test that says whether it really did.
 */
#define NB_LIB_MAX_ENTRIES 16

/* What can go wrong, in the order it is checked.  Every failure is a number an
 * application can show on screen -- "it did not load" is not a diagnosis. */
enum {
    NB_LIB_OK = 0,
    NB_LIB_E_ARG = 1,        /* null structure or name           */
    NB_LIB_E_OPEN = 2,       /* no such file next to the app     */
    NB_LIB_E_SHORT = 3,      /* file smaller than its header     */
    NB_LIB_E_MAGIC = 4,      /* not a module container           */
    NB_LIB_E_VERSION = 5,    /* api_version this runtime cannot  */
    NB_LIB_E_SIZE = 6,       /* code/bss/entry counts implausible */
    NB_LIB_E_MEM = 7,        /* the arena refused the image      */
    NB_LIB_E_READ = 8,       /* short read                       */
    NB_LIB_E_RELOC = 9,      /* a relocation points outside the image */
    NB_LIB_E_MINOR = 10      /* module's minor is older than we require */
};

typedef struct nb_lib {
    unsigned char *base;     /* image base, 0 when not loaded            */
    unsigned size;           /* bytes taken from the arena (code + bss)  */
    unsigned api_version;    /* what the module says it provides         */
    int      n_entries;
    int      why;            /* NB_LIB_E_* of the last attempt            */
    unsigned entry[NB_LIB_MAX_ENTRIES];
} nb_lib;

/* Load `name` (resolved next to the application, like nb_open).  Returns
 * NB_LIB_OK or the reason; lib->why holds the same number afterwards. */
/* ---- module version semantics -------------------------------------------
 *
 * api_version = (major << 16) | minor, written by nblpack.py.
 *
 *   major  incompatible change: the loader refuses (NB_LIB_E_VERSION).
 *   minor  append-only growth: a module is usable when its minor is >= the
 *          minor the caller requires, so an old app runs on a newer library.
 *
 * Open with the version you were written against; the loader tells you by name
 * when it cannot honour it.  `nb_lib_open()` means "any 1.x" and is kept for
 * the test libraries that predate this.
 *
 * See toolchain/sdk/docs/MODULE-ABI.md. */
#define NBL_VER(major, minor) ((((unsigned)(major)) << 16) | \
                               ((unsigned)(minor) & 0xFFFFu))
#define NBL_VER_MAJOR(v)      (((unsigned)(v) >> 16) & 0xFFFFu)
#define NBL_VER_MINOR(v)      ((unsigned)(v) & 0xFFFFu)
#define NBL_ABI_MAJOR         1u
#define NBL_ABI_MINOR         0u

int  nb_lib_open(nb_lib *lib, const char *name);
/* Same, but refuse a module older than `required` (see NBL_VER). */
int  nb_lib_open_req(nb_lib *lib, const char *name, unsigned required);
/* Address of entry `index`, or NULL.  This is the ONLY way in. */
void *nb_lib_entry(const nb_lib *lib, int index);
/* Give the image back to the arena.  Safe on a zeroed struct. */
int  nb_lib_close(nb_lib *lib);

/* ============================== diagnostics ============================== */

/* Name of the running application folder, or "" if the loader did not say. */
const char *nb_app_dir(void);
/* ---- resources ---------------------------------------------------------
 *
 * Shared resources live in `C:\nbres\<name>\<version>\<file>` (packages of
 * kind `res`).  A resource pack may ship several versions; the caller names
 * the minimum it needs and gets the highest installed version with the same
 * major and minor >= required.  Private resources are looked up first, next
 * to the application (`<app>.hpappdir/<name>/<version>/`).
 *
 *   nb_res_path("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf", buf, sizeof buf)
 *   nb_res_open("prime-sans", NBL_VER(1, 0), "PrimeSans.ttf", "rb")
 */
int  nb_res_path(const char *name, unsigned required, const char *file,
                 char *out, unsigned cap);
void *nb_res_open(const char *name, unsigned required, const char *file,
                  const char *mode);

/* Version of the runtime the app is running on. */
void nb_version(int *major, int *minor);

#endif /* NBAPP_H */
