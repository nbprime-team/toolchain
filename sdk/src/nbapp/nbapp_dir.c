/* nbapp_dir.c -- 目录枚举（固件的 finder）。
 *
 * 固件的 finder 是"多遍扫描"：同一个目录要用几个属性掩码各扫一遍才看得全
 * （0x37 看普通文件，长名/隐藏文件在别的掩码下）。每遍都能看见相同的文件，
 * 所以这里按小写名字去重。这几个掩码与做法来自 nb-code 的 Python 启动器在
 * 真机上的实测。
 *
 * 固件接口（宽字版）：
 *   wfindfirst(u16 pattern, void *ctx, unsigned mask) -> 0 成功 / 非 0 没了
 *   wfindnext(void *ctx)                              -> 0 有下一条 / 非 0 结束
 *   findclose(void *ctx)
 *
 * ctx 是 256 字节的块，只用到前 40 字节：
 *   +8  LFN 指针（UTF-16LE 的长名）
 *   +12 SFN 指针（8.3 名）
 *   +20 size（u32）
 *   +37 attr（u8；0x10 = 目录）
 */
#include <nbapp.h>

extern unsigned hp_svc_wfindfirst(unsigned pat16, unsigned ctx, unsigned mask);
extern unsigned hp_svc_wfindnext(unsigned ctx);
extern unsigned hp_svc_findclose(unsigned ctx);

#define NB_DIR_CTX     256
#define NB_DIR_SEEN    512      /* 去重表大小（每项一个 32 位散列） */
#define NB_DIR_PAT     200      /* UTF-16 缓冲区里的字符数（200 个 char=100 字） */

typedef struct nb_dir_state {
    unsigned char ctx[NB_DIR_CTX];
    unsigned char pat16[2 * NB_DIR_PAT];
    unsigned char mask_i;
    int           pass_on;
    unsigned      seen[NB_DIR_SEEN];
    unsigned      nseen;
    unsigned      bad;
    unsigned      size;
    int           isdir;
    char          name[96];
} nb_dir_state;

static unsigned hash_lower(const char *s)
{
    unsigned h = 2166136261u;
    while (*s) {
        unsigned c = (unsigned char)*s++;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

/* UTF-16LE -> UTF-8（从 `p` 处的指针读），截断到 cap-1 字节 */
static void utf16_to_utf8(const unsigned short *p, char *out, unsigned cap)
{
    unsigned n = 0;
    while (p && p[0] && n + 1 < cap) {
        unsigned c = p[0];
        if (c < 0x80) {
            out[n++] = (char)c;
        } else if (c < 0x800) {
            if (n + 2 >= cap) break;
            out[n++] = (char)(0xC0 | (c >> 6));
            out[n++] = (char)(0x80 | (c & 0x3F));
        } else {
            if (n + 3 >= cap) break;
            out[n++] = (char)(0xE0 | (c >> 12));
            out[n++] = (char)(0x80 | ((c >> 6) & 0x3F));
            out[n++] = (char)(0x80 | (c & 0x3F));
        }
        ++p;
    }
    out[n] = 0;
}

static void build_pattern(unsigned char *pat16, const char *path)
{
    unsigned n = 0, i;
    const char *q = path;
    while (*q && n + 3 < NB_DIR_PAT) {
        pat16[2 * n] = (unsigned char)q[0];
        pat16[2 * n + 1] = (unsigned char)(q[0] ? 0 : 0);
        ++n; ++q;
    }
    /* path 末尾不是 '\' 就补一个 '\'，再补 '*' */
    if (n > 0 && path[n - 1] != '\\' && path[n - 1] != '/') {
        pat16[2 * n] = '\\'; pat16[2 * n + 1] = 0; ++n;
    }
    pat16[2 * n] = '*'; pat16[2 * n + 1] = 0; ++n;
    pat16[2 * n] = 0; pat16[2 * n + 1] = 0;
    for (i = 0; i < n; ++i) { /* nothing */ }
}

int nb_dir_open(nb_dir *d, const char *path)
{
    nb_dir_state *s;
    if (!d) return 0;
    d->st = 0;
    if (!path) return 0;
    s = (nb_dir_state *)nb_alloc((uint32_t)sizeof(nb_dir_state));
    if (!s) return 0;
    {
        unsigned i;
        unsigned char *b = (unsigned char *)s;
        for (i = 0; i < sizeof(nb_dir_state); ++i) b[i] = 0;
    }
    build_pattern(s->pat16, path);
    s->mask_i = 0;
    s->pass_on = 0;
    s->nseen = 0;
    d->st = s;
    return 1;
}

/* 读 ctx 里当前那一条：名字 / 大小 / 是否目录。1 = 有名字 */
static int take_entry(nb_dir_state *s)
{
    unsigned lfn = *(unsigned *)(s->ctx + 8);
    unsigned sfn = *(unsigned *)(s->ctx + 12);
    unsigned size = *(unsigned *)(s->ctx + 20);
    unsigned attr = s->ctx[37];
    const unsigned short *np = (const unsigned short *)(uintptr_t)(lfn ? lfn : sfn);

    if (np == 0) return 0;
    utf16_to_utf8(np, s->name, (unsigned)sizeof s->name);
    if (s->name[0] == 0) return 0;
    if ((s->name[0] == '.' && s->name[1] == 0) ||
        (s->name[0] == '.' && s->name[1] == '.' && s->name[2] == 0))
        return 0;
    s->size = size;
    s->isdir = (attr & 0x10u) ? 1 : 0;
    return 1;
}

int nb_dir_next(nb_dir *d, char *name, unsigned cap, unsigned *size, int *is_dir)
{
    static const unsigned masks[3] = { 0x37u, 0xFFu, 0x00u };
    nb_dir_state *s;
    if (!d || !d->st) return 0;
    s = (nb_dir_state *)d->st;

    for (;;) {
        unsigned r;
        if (!s->pass_on) {
            if (s->mask_i >= 3) return 0;            /* 三个掩码都扫完了 */
            r = hp_svc_wfindfirst((unsigned)(uintptr_t)s->pat16,
                                  (unsigned)(uintptr_t)s->ctx,
                                  masks[s->mask_i++]);
            if (r != 0) continue;                    /* 这一遍没东西，下一掩码 */
            s->pass_on = 1;
        } else {
            r = hp_svc_wfindnext((unsigned)(uintptr_t)s->ctx);
            if (r != 0) {                             /* 这一遍结束 */
                hp_svc_findclose((unsigned)(uintptr_t)s->ctx);
                s->pass_on = 0;
                continue;
            }
        }

        if (!take_entry(s)) {
            /* 固件没回答（或回答了空名）：连续空转就放弃这一遍——
             * 没有这个上限，一个不返回"结束"的 finder 会把这里变成死循环。 */
            if (++s->bad > 64u) {
                hp_svc_findclose((unsigned)(uintptr_t)s->ctx);
                s->pass_on = 0;
            }
            continue;
        }
        s->bad = 0;
        {
            unsigned h = hash_lower(s->name), i;
            int dup = 0;
            for (i = 0; i < s->nseen; ++i)
                if (s->seen[i] == h) { dup = 1; break; }
            if (dup) continue;
            if (s->nseen < NB_DIR_SEEN) s->seen[s->nseen++] = h;
        }
        if (name && cap) {
            unsigned i;
            for (i = 0; i + 1 < cap && s->name[i]; ++i) name[i] = s->name[i];
            name[i] = 0;
        }
        if (size) *size = s->size;
        if (is_dir) *is_dir = s->isdir;
        return 1;
    }
}

void nb_dir_close(nb_dir *d)
{
    nb_dir_state *s;
    if (!d || !d->st) return;
    s = (nb_dir_state *)d->st;
    if (s->pass_on) hp_svc_findclose((unsigned)(uintptr_t)s->ctx);
    nb_free(s);
    d->st = 0;
}
