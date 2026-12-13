/* nbapp_lib.c -- open a module file, make it runnable, call it by index.
 *
 * THE CONTRACT, AND WHY EACH CLAUSE IS THERE:
 *
 *   1. A module is a FILE, not code in the application.  It is opened with
 *      nb_open(), so a bare name resolves next to the application folder.
 *
 *   2. It is linked at address 0, so every offset in its header means "this
 *      far into the image".  Loading it means copying the image into one block
 *      and adding that block's address to the words the packer listed.  Those
 *      words are R_ARM_ABS32 relocations -- absolute pointers inside FreeType's
 *      module and driver class tables, which no amount of careful C can remove.
 *      Applying ONLY that kind is the difference between a generalisation of
 *      the old "no relocations at all" rule and a loader that pretends to be a
 *      dynamic linker.  nblpack still refuses everything else, by name.
 *
 *   3. .bss is not in the file.  It is zeroed here, because "uninitialised
 *      means zero" is a promise the C code inside the module was compiled
 *      against.
 *
 *   4. The caches are flushed BEFORE the first call.  The heap reuses the same
 *      addresses between launches, and a stale instruction-cache line means we
 *      execute the previous occupant of that memory -- invisible in an
 *      emulator, fatal on hardware.
 *
 *   5. Entries are called by INDEX.  There is no symbol table, no string
 *      matching, no "look up nbfreetype_draw" anywhere: an index the header
 *      declared, an offset that was validated against the image size, and a
 *      function pointer.  A module whose api_version this runtime does not
 *      know is refused rather than called into.
 *
 * TWO CONTAINER FORMATS: NBL1 (legacy: 4 entries, never any relocation) and
 * NBL2 (entry table of any size, relocation table, explicit .bss window).  Both
 * are supported so the older test library in nbl/mini keeps loading.
 */
#include <nbapp.h>

#define NBL1_MAGIC  0x314C424Eu      /* 'NBL1' */
#define NBL2_MAGIC  0x324C424Eu      /* 'NBL2' */

/* The api_version this runtime implements.  `nb_lib_open()` requires this
 * major and minor 0; `nb_lib_open_req()` takes the caller's requirement. */

/* Sanity ceilings.  A header is attacker-shaped input: it comes off a card. */
#define NB_LIB_MAX_CODE  (4u * 1024u * 1024u)   /* 引擎级模块（nmarkdown）约 1.5 MB */
#define NB_LIB_MAX_BSS   (1024u * 1024u)
#define NB_LIB_MAX_RELOC 16384
#define NB_LIB_MAX_IMAGE (8u * 1024u * 1024u)   /* 映像 + .bss 的总上限 */

typedef struct {
    unsigned magic, api_version, code_size, bss_size, reloc_count, n_funcs;
    unsigned func[4];
} nbl1_hdr;

typedef struct {
    unsigned magic, api_version, code_size, bss_off, bss_size, reloc_count,
             n_funcs;
} nbl2_hdr;

static int fail(nb_lib *lib, int why)
{
    lib->why = why;
    return why;
}

int nb_lib_open(nb_lib *lib, const char *name)
{
    /* "any 1.x": the historical contract, kept for the test libraries. */
    return nb_lib_open_req(lib, name, NBL_VER(NBL_ABI_MAJOR, 0u));
}

/* "x.nbl" -> "x.nso" 或反之；不是这两种后缀就输出空串（没有第二个候选）。 */
static void swap_module_ext(const char *name, char *out, unsigned cap)
{
    unsigned n = 0;
    if (!name || cap < 8) { if (cap) out[0] = 0; return; }
    while (name[n] && n + 6 < cap) { out[n] = name[n]; ++n; }
    out[n] = 0;
    if (n < 4 || out[n - 4] != '.') { out[0] = 0; return; }
    if (out[n - 3] == 'n' && out[n - 2] == 'b' && out[n - 1] == 'l') {
        out[n - 1] = 'o'; out[n - 2] = 's';          /* .nbl -> .nso */
    } else if (out[n - 3] == 'n' && out[n - 2] == 's' && out[n - 1] == 'o') {
        out[n - 1] = 'l'; out[n - 2] = 'b';          /* .nso -> .nbl */
    } else {
        out[0] = 0;
    }
}

int nb_lib_open_req(nb_lib *lib, const char *name, unsigned required)
{
    void *f;
    unsigned hdr[10];
    unsigned magic, api_version, code_size = 0, bss_off = 0, bss_size = 0;
    unsigned reloc_count = 0, n_funcs = 0;
    unsigned i, need, cap;
    unsigned char *img;
    unsigned reloc_off = 0, code_off = 0;
    int got, legacy;

    if (!lib) return NB_LIB_E_ARG;
    lib->base = 0;
    lib->size = 0;
    lib->api_version = 0;
    lib->n_entries = 0;
    lib->why = NB_LIB_E_ARG;
    if (!name) return NB_LIB_E_ARG;

    /* 共享库目录：一份模块服务所有应用，而不是每个应用塞一份。
     *
     * 搜索顺序（真机上不同固件对路径的写法要求不一样，所以都试）：
     *   1. 应用目录（自足安装，nb_open 会给裸名字补前缀）
     *   2. C:\nblibs\<name>          —— DATA 之外（系统"清内存"不会删）
     *   3. \nblibs\<name>
     *   4. C:\DATA\nblibs\<name> 及无盘符、正斜杠两种写法
     *
     * 后缀兼容：模块的规范后缀是 `.nbl`（可装载库），`.nso` 是历史后缀。
     * 两种都认，所以改名不会让已经装在计算器上的旧文件失效；新构建只产出
     * `.nbl`。名字先按原样试，再试换过后缀的那一个。 */
    {
        char swapped[96];
        const char *variants[2];
        unsigned nv = 1, v;
        swapped[0] = 0;
        swap_module_ext(name, swapped, (unsigned)sizeof swapped);
        variants[0] = name;
        if (swapped[0]) { variants[1] = swapped; nv = 2; }

        for (v = 0; v < nv && !f; ++v) {
            /* 顺序 = 从"最不怕被清"到"最方便"：
             *   C:\nblibs\ / \nblibs\  —— DATA 之外，Clearing Memory 不会删
             *   C:\DATA\nblibs\ 等      —— DATA 之内，卸载应用时一起清
             * 只改搜索顺序不影响安全：找不到就继续往下试。 */
            static const char *dirs[] = {
                "C:\\nblibs\\",
                "\\nblibs\\",
                "C:\\DATA\\nblibs\\",
                "\\DATA\\nblibs\\",
                "C:/DATA/nblibs/"
            };
            unsigned d;
            f = nb_open(variants[v], "rb");
            for (d = 0; d < sizeof dirs / sizeof dirs[0] && !f; ++d) {
                char alt[128];
                int i = 0, j;
                for (j = 0; dirs[d][j] && i < (int)sizeof alt - 2; ++j) alt[i++] = dirs[d][j];
                for (j = 0; variants[v][j] && i < (int)sizeof alt - 1; ++j) alt[i++] = variants[v][j];
                alt[i] = 0;
                f = nb_open(alt, "rb");
            }
        }
    }
    if (!f) return fail(lib, NB_LIB_E_OPEN);

    got = nb_read(f, hdr, 8);
    if (got != 8) { nb_close(f); return fail(lib, NB_LIB_E_SHORT); }
    magic = hdr[0];
    api_version = hdr[1];
    if (magic != NBL1_MAGIC && magic != NBL2_MAGIC) {
        nb_close(f);
        return fail(lib, NB_LIB_E_MAGIC);
    }
    legacy = (magic == NBL1_MAGIC);
    lib->api_version = api_version;

    /* Version semantics (toolchain/sdk/docs/MODULE-ABI.md):
     *
     *   major differs      -> incompatible, refuse by name.  Never "try it and
     *                         see": calling index N of a module that has a
     *                         different meaning for index N is a crash with a
     *                         plausible-looking stack.
     *   minor too old      -> the caller needs an entry this module does not
     *                         have yet.  Also refuse, and say which side is
     *                         behind so the fix is obvious.
     *   minor newer        -> fine.  Append-only is what makes it fine. */
    if (NBL_VER_MAJOR(api_version) != NBL_VER_MAJOR(required)) {
        nb_close(f);
        return fail(lib, NB_LIB_E_VERSION);
    }
    if (NBL_VER_MINOR(api_version) < NBL_VER_MINOR(required)) {
        nb_close(f);
        return fail(lib, NB_LIB_E_MINOR);
    }

    if (legacy) {
        /* +8: code_size, bss_size, reloc_count, n_funcs, func[4]  (40 total) */
        if (nb_read(f, &hdr[2], 32) != 32) {
            nb_close(f); return fail(lib, NB_LIB_E_SHORT);
        }
        code_size = hdr[2];
        bss_size = hdr[3];
        reloc_count = hdr[4];
        n_funcs = hdr[5];
        bss_off = code_size;
        /* a v1 image must have no relocations: that was its whole promise */
        if (reloc_count) { nb_close(f); return fail(lib, NB_LIB_E_RELOC); }
        if (n_funcs > 4) n_funcs = 4;
        for (i = 0; i < n_funcs; ++i) lib->entry[i] = hdr[6 + i];
        code_off = 40;                 /* NBL1: the image follows the header */
    } else {
        if (nb_read(f, &hdr[2], 20) != 20) {
            nb_close(f); return fail(lib, NB_LIB_E_SHORT);
        }
        code_size = hdr[2];
        bss_off = hdr[3];
        bss_size = hdr[4];
        reloc_count = hdr[5];
        n_funcs = hdr[6];
        if (n_funcs > NB_LIB_MAX_ENTRIES) {
            nb_close(f); return fail(lib, NB_LIB_E_SIZE);
        }
        for (i = 0; i < n_funcs; ++i) {
            if (nb_read(f, &lib->entry[i], 4) != 4) {
                nb_close(f); return fail(lib, NB_LIB_E_SHORT);
            }
        }
        /* NBL2 order: header, entry table, relocation table, then the image.
         * The relocation table is therefore BEHIND the image in the file, so
         * the reading below seeks instead of trusting the cursor -- getting
         * this wrong reads the first 4 bytes of code as a relocation offset,
         * which is exactly the kind of bug that looks like a corrupt module. */
        reloc_off = 28 + 4 * n_funcs;
        code_off = reloc_off + 4 * reloc_count;
    }

    if (code_size == 0 || code_size > NB_LIB_MAX_CODE ||
        bss_size > NB_LIB_MAX_BSS || reloc_count > NB_LIB_MAX_RELOC ||
        n_funcs == 0) {
        nb_close(f);
        return fail(lib, NB_LIB_E_SIZE);
    }

    /* .bss may start after a padding gap, so the extent is the larger end --
     * code_size + bss_size under-allocates exactly when there is a gap. */
    need = code_size;
    if (bss_size) {
        /* 头部是"从卡上来的、可以被构造的"输入，所以要防回绕——但判据**不能**
         * 是 bss_off <= code_size：.bss 正常就排在 .data 之后，也就是排在
         * code_size 之后（nb-freetype 的 bss_off 比 code_size 大 4 字节，
         * 因为 .bss 之前还有对齐填充）。之前那样写会把每一个正常模块都拒掉，
         * 真机表现就是"分配完就 return 0，连界面都没进"。
         *
         * 正确的判据只有两条：加起来不越界（64 位算），且大得离谱就拒。 */
        const uint64_t bss_end = (uint64_t)bss_off + (uint64_t)bss_size;
        if (bss_end > (uint64_t)NB_LIB_MAX_IMAGE) {
            nb_close(f);
            return fail(lib, NB_LIB_E_SIZE);
        }
        if ((uint32_t)bss_end > need) need = (uint32_t)bss_end;
    }
    cap = (need + 7u) & ~7u;

    img = (unsigned char *)nb_alloc(cap);
    if (!img) { nb_close(f); return fail(lib, NB_LIB_E_MEM); }

    if (nb_seek(f, (int)code_off, 0) != 0) {
        nb_close(f); nb_free(img); return fail(lib, NB_LIB_E_READ);
    }
    if (nb_read(f, img, (int)code_size) != (int)code_size) {
        nb_close(f);
        nb_free(img);
        return fail(lib, NB_LIB_E_READ);
    }

    /* zero the window the image does not carry */
    for (i = 0; i < bss_size; ++i) img[bss_off + i] = 0;
    if (cap > need) {                       /* padding: keep it defined too */
        for (i = need; i < cap; ++i) img[i] = 0;
    }

    /* The one relocation kind this runtime can apply: add the load address to
     * a word.  Every offset was range-checked by the packer and is checked
     * again here, because the file is on removable storage. */
    if (reloc_count && nb_seek(f, (int)reloc_off, 0) != 0) {
        nb_close(f); nb_free(img); return fail(lib, NB_LIB_E_READ);
    }
    /* 分批把重定位表读进来，而不是每条 4 字节读一次。
     *
     * 以前这里是 reloc_count 次 `nb_read(f, &off, 4)`：一个 884 KB 的模块有
     * 两千多条重定位，就是两千多次 SVC 进固件文件层——每次都要过一遍缓冲和
     * 加锁。启动慢有很大一部分在这里，而且它是**固定开销**，跟模块大小无关。
     * 现在按 128 条一批读（512 B 栈缓冲），SVC 次数降到 1/128。批次大小是
     * 权衡过的：`nb_lib_open` 跑在固件给的栈上（不是应用自己那块大栈），
     * 缓冲不能再大。
     * 缓冲放在栈上，不占用映像里的 .bss（那块已经清零，不能再被表覆盖）。 */
    if (reloc_count) {
        unsigned char batch[128 * 4];
        unsigned left = reloc_count;
        while (left) {
            const unsigned n = left < 128u ? left : 128u;
            const unsigned want = n * 4u;
            const unsigned got = (unsigned)nb_read(f, batch, (int)want);
            unsigned k;
            if (got != want) {
                nb_close(f); nb_free(img); return fail(lib, NB_LIB_E_SHORT);
            }
            for (k = 0; k < n; ++k) {
                unsigned off, w;
                unsigned char *p;
                const unsigned char *t = batch + k * 4u;
                off = (unsigned)t[0] | ((unsigned)t[1] << 8) |
                      ((unsigned)t[2] << 16) | ((unsigned)t[3] << 24);
                if ((off & 3u) || off > need - 4u) {
                    nb_close(f); nb_free(img); return fail(lib, NB_LIB_E_RELOC);
                }
                p = img + off;
                w = (unsigned)p[0] | ((unsigned)p[1] << 8) |
                    ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
                w += (unsigned)img;
                p[0] = (unsigned char)(w);
                p[1] = (unsigned char)(w >> 8);
                p[2] = (unsigned char)(w >> 16);
                p[3] = (unsigned char)(w >> 24);
            }
            left -= n;
        }
    }
    nb_close(f);

    /* the entry offsets must land inside the code, or we would be jumping into
     * the zeroed window (or past the block) on the first call */
    for (i = 0; i < n_funcs; ++i) {
        if (lib->entry[i] >= code_size) {
            nb_free(img);
            return fail(lib, NB_LIB_E_SIZE);
        }
        lib->entry[i] += (unsigned)img;      /* absolute, resolved once */
    }

    lib->base = img;
    lib->size = cap;
    lib->n_entries = (int)n_funcs;

    /* Code was written a microsecond ago, possibly over the previous image.
     * Without this the CPU may execute the bytes that used to be here. */
    nb_flush_code(img, (int)cap);
    lib->why = NB_LIB_OK;
    return NB_LIB_OK;
}

void *nb_lib_entry(const nb_lib *lib, int index)
{
    if (!lib || !lib->base || index < 0 || index >= lib->n_entries) return 0;
    return (void *)(uintptr_t)lib->entry[index];
}

int nb_lib_close(nb_lib *lib)
{
    if (!lib) return NB_LIB_E_ARG;
    /* freeing a zeroed or already-closed structure is not an error: teardown
     * paths should not have to remember whether a load happened */
    if (lib->base) nb_free(lib->base);
    lib->base = 0;
    lib->size = 0;
    lib->n_entries = 0;
    lib->why = NB_LIB_OK;
    return NB_LIB_OK;
}
