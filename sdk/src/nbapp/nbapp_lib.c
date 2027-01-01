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

/* 把 "nmd.nbl" 变成 "nmd"（去掉 .nbl/.nso）；其它名字原样返回。 */
static void module_base(const char *name, char *out, unsigned cap)
{
    unsigned n = 0;
    if (!name || cap < 2) { if (cap) out[0] = 0; return; }
    while (name[n] && n + 1 < cap) { out[n] = name[n]; ++n; }
    out[n] = 0;
    if (n > 4 && out[n - 4] == '.' &&
        ((out[n - 3] == 'n' && out[n - 2] == 'b' && out[n - 1] == 'l') ||
         (out[n - 3] == 'n' && out[n - 2] == 's' && out[n - 1] == 'o')))
        out[n - 4] = 0;
}

/* 解析 "M.m" / "M.m.p"（缺省 PATCH=0）；成功返回 1。 */
static int parse_ver(const char *s, unsigned *major, unsigned *minor,
                     unsigned *patch)
{
    unsigned a = 0, b = 0, c = 0;
    int digits = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') { a = a * 10u + (unsigned)(*s - '0'); ++s; digits = 1; }
    if (!digits || *s != '.') return 0;
    ++s;
    digits = 0;
    while (*s >= '0' && *s <= '9') { b = b * 10u + (unsigned)(*s - '0'); ++s; digits = 1; }
    if (!digits) return 0;
    if (*s == '.') {
        ++s;
        digits = 0;
        while (*s >= '0' && *s <= '9') { c = c * 10u + (unsigned)(*s - '0'); ++s; digits = 1; }
        if (!digits) return 0;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r') ++s;
    if (*s) return 0;
    *major = a;
    *minor = b;
    *patch = c;
    return 1;
}

/* 读 <prefix>/<name>/versions，挑一个版本目录。
 *
 * 规则（与 nb-pkg 的 MAJ.MIN.PATCH 模型一致）：
 *   1. 同一个 MAJ.MIN 里 PATCH 完全兼容 -> 取 PATCH 最高的；
 *   2. 优先选**与 required 相同的 MAJ.MIN**；没有这个族时才回退到同 MAJ 里
 *      MIN 更高的最高版本（部署时 `--allow-minor` 显式放行的结果）。
 *      required 的 MAJ 为 0 时**不回退**（0.x 的 MIN 是破坏性的）；
 *   3. MAJ 永远不跨越。
 *
 * 选中的目录名**原样**写进 ver（设备上可能叫 "1.4" 也可能叫 "1.4.2"）。
 * 成功返回 1；没有该文件或没有满足的版本返回 0。 */
static int pick_version(const char *prefix, const char *base, unsigned req_major,
                        unsigned req_minor, char *ver, unsigned vcap)
{
    char path[192];
    char buf[512];
    char best_exact[32], best_minor[32];
    unsigned i = 0, j, len;
    void *f;
    int have_exact = 0, have_minor = 0;
    unsigned exact_patch = 0, minor_minor = 0, minor_patch = 0;
    const char *pick;

    best_exact[0] = 0;
    best_minor[0] = 0;
    for (j = 0; prefix[j] && i + 1 < sizeof path; ++j) path[i++] = prefix[j];
    for (j = 0; base[j] && i + 1 < sizeof path; ++j) path[i++] = base[j];
    for (j = 0; j < 9 && i + 1 < sizeof path; ++j) path[i++] = "\\versions"[j];
    path[i] = 0;

    f = nb_open(path, "rb");
    if (!f) return 0;
    len = (unsigned)nb_read(f, buf, (int)sizeof buf - 1);
    nb_close(f);
    if (len == 0) return 0;
    buf[len] = 0;

    i = 0;
    while (i < len) {
        char line[32];
        unsigned k = 0, ma = 0, mi = 0, pa = 0;
        while (i < len && buf[i] != '\n') {
            if (buf[i] != '\r' && k + 1 < sizeof line) line[k++] = buf[i];
            ++i;
        }
        if (i < len) ++i;
        while (k && (line[k - 1] == ' ' || line[k - 1] == '\t')) --k;
        line[k] = 0;
        if (!parse_ver(line, &ma, &mi, &pa)) continue;
        if (ma != req_major) continue;
        if (mi == req_minor) {
            if (!have_exact || pa > exact_patch) {
                have_exact = 1;
                exact_patch = pa;
                for (j = 0; line[j] && j + 1 < sizeof best_exact; ++j)
                    best_exact[j] = line[j];
                best_exact[j] = 0;
            }
        } else if (req_major != 0 && mi > req_minor) {
            if (!have_minor || mi > minor_minor ||
                (mi == minor_minor && pa > minor_patch)) {
                have_minor = 1;
                minor_minor = mi;
                minor_patch = pa;
                for (j = 0; line[j] && j + 1 < sizeof best_minor; ++j)
                    best_minor[j] = line[j];
                best_minor[j] = 0;
            }
        }
    }
    if (!have_exact && !have_minor) return 0;
    pick = have_exact ? best_exact : best_minor;
    for (j = 0; pick[j] && j + 1 < vcap; ++j) ver[j] = pick[j];
    ver[j] = 0;
    return 1;
}

/* 拼 "<prefix><base>/<ver>/<variant>" 并尝试打开。 */
static void *open_versioned(const char *prefix, const char *base,
                            const char *ver, const char *variant)
{
    char path[192];
    unsigned i = 0, j;
    for (j = 0; prefix[j] && i + 1 < sizeof path; ++j) path[i++] = prefix[j];
    for (j = 0; base[j] && i + 1 < sizeof path; ++j) path[i++] = base[j];
    path[i++] = '\\';
    for (j = 0; ver[j] && i + 1 < sizeof path; ++j) path[i++] = ver[j];
    path[i++] = '\\';
    for (j = 0; variant[j] && i + 1 < sizeof path; ++j) path[i++] = variant[j];
    path[i] = 0;
    return nb_open(path, "rb");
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
     *   2. C:\nblibs\<name>          —— 共享库区（DATA 之外，系统"清内存"不会删）
     *   3. \nblibs\<name>            —— 同上，不带盘符的写法
     *
     * 应用目录排在第一位是有意的：**私有库**可以随应用一起放，应用自己先找到
     * 自己那份；共享库才落到 C:\nblibs\。C:\DATA\nblibs\ 不再搜索——DATA 会被
     * 系统的"清内存"清掉，把共享库放那里等于每次清理后都要重装。
     *
     * 后缀兼容：模块的规范后缀是 `.nbl`（可装载库），`.nso` 是历史后缀。
     * 两种都认，所以改名不会让已经装在计算器上的旧文件失效；新构建只产出
     * `.nbl`。名字先按原样试，再试换过后缀的那一个。 */
    {
        char swapped[96];
        char base[64];
        char ver[24];
        const char *variants[2];
        unsigned nv = 1, v;
        swapped[0] = 0;
        swap_module_ext(name, swapped, (unsigned)sizeof swapped);
        variants[0] = name;
        if (swapped[0]) { variants[1] = swapped; nv = 2; }
        module_base(name, base, (unsigned)sizeof base);

        /* 新布局：<name>/<version>/<name>.nbl。版本由 versions 文件模糊匹配
         * 精确 MAJ.MIN 优先、PATCH 最高；没有该族才回退到更高 MIN
         * （见 pick_version）。私有库先看应用目录（相对路径），共享库再看
         * C:\nblibs 与 \nblibs。 */
        for (v = 0; v < nv && !f; ++v) {
            if (pick_version("", base, NBL_VER_MAJOR(required),
                             NBL_VER_MINOR(required), ver, sizeof ver))
                f = open_versioned("", base, ver, variants[v]);
            if (!f && pick_version("C:\\nblibs\\", base, NBL_VER_MAJOR(required),
                                   NBL_VER_MINOR(required), ver, sizeof ver))
                f = open_versioned("C:\\nblibs\\", base, ver, variants[v]);
            if (!f && pick_version("\\nblibs\\", base, NBL_VER_MAJOR(required),
                                   NBL_VER_MINOR(required), ver, sizeof ver))
                f = open_versioned("\\nblibs\\", base, ver, variants[v]);
        }

        /* 旧布局兼容：扁平的 C:\nblibs\<name> 与应用目录里的 <name>。 */
        for (v = 0; v < nv && !f; ++v) {
            static const char *dirs[] = {
                "C:\\nblibs\\",
                "\\nblibs\\"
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
         * 因为 .bss 之前还有对齐填充）。把判据写成 bss_off > code_size 会
         * 拒绝掉每一个正常模块，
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
     * 按条读（`nb_read(f, &off, 4)` 每条形一次）会让一个 884 KB 的模块付出
     * 两千多次 SVC 进固件文件层，每次都要过一遍缓冲和加锁。这是**固定开销**，
     * 跟模块大小无关，也是启动慢的主要来源。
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


/* --- module lifecycle handles (1.0) -----------------------------------
 *
 * 版本化头文件（include/<lib>/<M>.<m>/）导出的具名函数一律要求
 * nb_lib_ctx *。于是 open / close 与调用被绑在一起：
 *   - 没 nb_open_lib 就没有 ctx，调用不过编译；
 *   - close 之后 ctx 的 magic 清零，nb_lib_entry_checked 立即拒绝；
 *   - 忘了 close：nb_main 返回后 nb_close_all_libs() 逆序兜底；
 *   - RESIDENT（常驻服务）由 SDK 持有会话，应用关不掉，退出也不清理。
 *
 * 句柄表是静态的、**单调分配**：每次 open 取下一个槽，close 不回收，
 * 所以「关闭后的旧句柄」永远不可能和下一次 open 的句柄同名（不会把新库
 * 当成旧库用）。一个应用一次运行最多 NB_LIB_CTX_MAX 次 open；用尽报
 * NB_LIB_E_MEM。槽位表（装 nb_lib 与映像）只有 NB_OPEN_LIB_SLOTS 个，
 * 关闭后可复用——旧句柄已经失效，碰不到复用后的槽。
 */
#define NB_OPEN_LIB_SLOTS 8
#define NB_CTX_MAGIC      0x584C424Eu    /* 'NBLX' */

struct nb_lib_ctx {
    unsigned magic;      /* NB_CTX_MAGIC = 有效；close 后清 0            */
    unsigned serial;     /* 与槽位的 serial 配对                        */
    unsigned slot;       /* 槽位下标                                     */
    unsigned flags;      /* NB_LIB_APP_SCOPED / NB_LIB_RESIDENT         */
};

typedef struct {
    nb_lib   lib;
    unsigned serial;     /* 0 = 槽位空闲                                */
    unsigned flags;
} nb_lib_slot;

static nb_lib_slot g_lib_slots[NB_OPEN_LIB_SLOTS];
static struct nb_lib_ctx g_lib_ctx[NB_LIB_CTX_MAX];
static unsigned g_ctx_next;      /* 单调分配游标 */
static unsigned g_serial;
static int g_last_err;

int nb_lib_last_error(void)
{
    return g_last_err;
}

int nb_lib_why(const nb_lib_ctx *c)
{
    if (!c || c->magic != NB_CTX_MAGIC || c->slot >= NB_OPEN_LIB_SLOTS)
        return NB_LIB_E_ARG;
    return g_lib_slots[c->slot].lib.why;
}

nb_lib_ctx *nb_open_lib(const nb_lib_desc *desc)
{
    unsigned i;
    int rc;
    struct nb_lib_ctx *c;
    nb_lib_slot *s = 0;

    g_last_err = NB_LIB_E_ARG;
    if (!desc || !desc->name) return 0;
    if (g_ctx_next >= NB_LIB_CTX_MAX) { g_last_err = NB_LIB_E_MEM; return 0; }
    for (i = 0; i < NB_OPEN_LIB_SLOTS; ++i) {
        if (!g_lib_slots[i].serial) { s = &g_lib_slots[i]; break; }
    }
    if (!s) { g_last_err = NB_LIB_E_MEM; return 0; }
    rc = nb_lib_open_req(&s->lib, desc->name, desc->required);
    if (rc != NB_LIB_OK) { g_last_err = rc; return 0; }

    c = &g_lib_ctx[g_ctx_next++];
    c->magic = NB_CTX_MAGIC;
    c->serial = ++g_serial;
    c->slot = i;
    c->flags = desc->flags;
    s->serial = c->serial;
    s->flags = desc->flags;
    g_last_err = NB_LIB_OK;
    return c;
}

int nb_close_lib(nb_lib_ctx *c)
{
    nb_lib_slot *s;
    int rc;

    if (!c || c->magic != NB_CTX_MAGIC) return NB_LIB_E_ARG;
    if (c->slot >= NB_OPEN_LIB_SLOTS) return NB_LIB_E_ARG;
    s = &g_lib_slots[c->slot];
    if (!s->serial || s->serial != c->serial) {
        c->magic = 0;
        return NB_LIB_E_STATE;
    }
    if (c->flags & NB_LIB_RESIDENT) {
        /* 常驻服务不归应用关：句柄保持有效，便于继续调用 */
        s->lib.why = NB_LIB_E_STATE;
        return NB_LIB_E_STATE;
    }
    rc = nb_lib_close(&s->lib);
    s->serial = 0;
    s->flags = 0;
    c->magic = 0;
    return rc;
}

void *nb_lib_entry_checked(nb_lib_ctx *c, int index)
{
    nb_lib_slot *s;

    if (!c || c->magic != NB_CTX_MAGIC) return 0;
    if (c->slot >= NB_OPEN_LIB_SLOTS) return 0;
    s = &g_lib_slots[c->slot];
    if (!s->serial || s->serial != c->serial) return 0;
    if (index < 0 || index >= s->lib.n_entries) return 0;
    return (void *)(uintptr_t)s->lib.entry[index];
}

int nb_close_all_libs(void)
{
    unsigned i;
    int n = 0;

    /* 单调分配 -> 下标越大打开越晚；逆序关就是 LIFO（先关后开的依赖方） */
    for (i = NB_LIB_CTX_MAX; i-- > 0; ) {
        struct nb_lib_ctx *c = &g_lib_ctx[i];
        if (c->magic != NB_CTX_MAGIC) continue;
        if (c->flags & NB_LIB_RESIDENT) continue;
        if (nb_close_lib(c) == NB_LIB_OK) ++n;
    }
    return n;
}

/* --- resources ---------------------------------------------------------
 *
 * Shared resources live in C:\nbres\<name>\<version>\<file>.  A resource
 * pack may ship several versions; the caller names the minimum it needs and
 * gets the highest installed version with the same major (minor >= required).
 * Private resources are looked up first, next to the application.
 */
int nb_res_path(const char *name, unsigned required, const char *file,
                char *out, unsigned cap)
{
    char ver[24];
    char path[192];
    unsigned i = 0, j;
    const char *prefixes[3];
    unsigned p, n;

    if (!name || !file || !out || cap < 2) return 0;
    prefixes[0] = "";                    /* 私有：应用目录下的 <name>/<version>/ */
    prefixes[1] = "C:\\nbres\\";
    prefixes[2] = "\\nbres\\";
    n = 3;

    for (p = 0; p < n; ++p) {
        if (!pick_version(prefixes[p], name, NBL_VER_MAJOR(required),
                          NBL_VER_MINOR(required), ver, (unsigned)sizeof ver))
            continue;
        i = 0;
        for (j = 0; prefixes[p][j] && i + 1 < cap; ++j) out[i++] = prefixes[p][j];
        for (j = 0; name[j] && i + 1 < cap; ++j) out[i++] = name[j];
        if (i + 1 < cap) out[i++] = '\\';
        for (j = 0; ver[j] && i + 1 < cap; ++j) out[i++] = ver[j];
        if (i + 1 < cap) out[i++] = '\\';
        for (j = 0; file[j] && i + 1 < cap; ++j) out[i++] = file[j];
        out[i] = 0;
        (void)path;
        return 1;
    }
    return 0;
}

void *nb_res_open(const char *name, unsigned required, const char *file,
                  const char *mode)
{
    char path[192];
    if (!nb_res_path(name, required, file, path, (unsigned)sizeof path))
        return 0;
    return nb_open(path, mode);
}
