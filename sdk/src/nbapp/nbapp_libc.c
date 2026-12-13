/* nbapp_libc.c -- the handful of libc names the SDK and your code expect,
 * wired to the application's own arena.
 *
 * Why this exists: the firmware's malloc is the single most fragile part of
 * the platform (it leaks, and it fragments under repeated large requests).
 * An application that calls malloc() should get memory from its own carve-out,
 * not from there -- so `malloc` here IS `nb_alloc`.  Same for free.
 *
 * Anything not listed is deliberately absent: a byte-for-byte libc is exactly
 * the "system code" this SDK is meant to remove from application authors'
 * plates.
 */
#include <nbapp.h>

void *nb_alloc(uint32_t bytes);
void  nb_free(void *ptr);
uint32_t nb_alloc_size(void *ptr);

void *memset(void *d, int c, size_t n);   /* 定义在本文件后面 */

void *malloc(size_t n) { return nb_alloc((uint32_t)n); }
void *calloc(size_t n, size_t sz)
{
    /* 必须清零：FreeType 与 md4c 都假定 calloc 返回全 0。直接转发 malloc
     * 等于把堆里的旧数据当结构体初值用。 */
    uint32_t total;
    void *p;
    if (n && sz > (size_t)(0xFFFFFFFFu / n)) return 0;   /* 乘法回绕 */
    total = (uint32_t)(n * sz);
    p = nb_alloc(total);
    if (p) memset(p, 0, total);
    return p;
}
void  free(void *p) { if (p) nb_free(p); }

size_t strlen(const char *s)
{
    const char *p = s;
    while (*p) ++p;
    return (size_t)(p - s);
}

void *memcpy(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    unsigned char *d = dst;
    const unsigned char *s = src;
    if (d < s) { while (n--) *d++ = *s++; }
    else { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; ++x; ++y; }
    return 0;
}

/* The hook library expects these from an application entry point; a small
 * application has no use for them. */
__attribute__((weak)) void hp_stage_marker(const char *s) { (void)s; }
__attribute__((weak)) int  hp_c_main(void) { return 0; }

/* ---- 补齐 md4c 需要的那几个（qsort/bsearch/strchr/realloc） ------------- */

/* weak：有的应用自带 libc 垫片（例如 Lua 的解释器），那份定义优先。
 * 模块形态链接时没有 SDK 的 libc，用不到这里。 */
__attribute__((weak)) char *strchr(const char *s, int c)
{
    if (!s) return 0;
    while (*s) { if (*s == (char)c) return (char *)s; ++s; }
    return (c == 0) ? (char *)s : 0;
}

void *realloc(void *p, size_t n)
{
    /* 没有系统的 realloc：新块 + 按旧块可用大小拷贝。旧大小来自 arena 的
     * 边界标签（nb_alloc_size），所以拷贝长度是准的，不会越界读。 */
    void *q;
    size_t old;
    if (!p) return malloc(n);
    if (!n) { free(p); return 0; }
    old = nb_alloc_size(p);
    if (old >= n) return p;                  /* 已经够大 */
    q = malloc(n);
    if (!q) return 0;
    memcpy(q, p, old);
    free(p);
    return q;
}

static void swap_bytes(char *a, char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; ++i) { char t = a[i]; a[i] = b[i]; b[i] = t; }
}

/* 简单快速排序（插入排序处理小段）——md4c 用它排序引用定义 */
void qsort(void *base, size_t nmemb, size_t size,
           int (*cmp)(const void *, const void *))
{
    char *b = (char *)base;
    size_t i, j;
    if (!base || !cmp || nmemb < 2 || !size) return;
    for (i = 1; i < nmemb; ++i) {
        for (j = i; j > 0 && cmp(b + (j - 1) * size, b + j * size) > 0; --j)
            swap_bytes(b + (j - 1) * size, b + j * size, size);
    }
}

void *bsearch(const void *key, const void *base, size_t nmemb, size_t size,
              int (*cmp)(const void *, const void *))
{
    const char *b = (const char *)base;
    size_t lo = 0, hi = nmemb;
    if (!key || !base || !cmp || !size) return 0;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int r = cmp(key, b + mid * size);
        if (r == 0) return (void *)(b + mid * size);
        if (r < 0) hi = mid; else lo = mid + 1;
    }
    return 0;
}
